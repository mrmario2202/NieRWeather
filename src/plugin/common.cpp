#include "common.h"
#include <cstdarg>
#include <atomic>
#include <mutex>

namespace nw {

static FILE* g_log = nullptr;
static std::mutex g_logMutex;
static wchar_t g_pluginDir[MAX_PATH] = L"";

void LogInit(const wchar_t* path) {
    std::lock_guard<std::mutex> lk(g_logMutex);
    if (g_log) return;
    g_log = _wfopen(path, L"w");
}

void Log(const char* fmt, ...) {
    std::lock_guard<std::mutex> lk(g_logMutex);
    if (!g_log) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

extern "C" IMAGE_DOS_HEADER __ImageBase;

const wchar_t* PluginDir() {
    if (!g_pluginDir[0]) {
        GetModuleFileNameW((HMODULE)&__ImageBase, g_pluginDir, MAX_PATH);
        wchar_t* slash = wcsrchr(g_pluginDir, L'\\');
        if (slash) slash[1] = 0;
    }
    return g_pluginDir;
}

static bool IsNierWindow(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return false;
    wchar_t title[64];
    // InternalGetWindowText reads the stored caption; GetWindowText would send WM_GETTEXT to windows of this
    // process, which can block on a thread that is itself waiting for the presenting thread.
    return InternalGetWindowText(h, title, 64) > 0 && wcsstr(title, L"NieR") != nullptr;
}

static BOOL CALLBACK FindNierWindow(HWND h, LPARAM out) {
    if (!IsNierWindow(h)) return TRUE;
    *(HWND*)out = h;
    return FALSE;
}

HWND GameWindow() {
    static std::atomic<HWND> cached{nullptr};
    HWND h = cached.load();
    if (h && IsWindow(h) && IsNierWindow(h)) return h;
    h = nullptr;
    EnumWindows(FindNierWindow, (LPARAM)&h);
    cached.store(h);
    return h;
}

double NowSeconds() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)freq.QuadPart;
}

float4x4 Mul(const float4x4& a, const float4x4& b) {
    float4x4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float s = 0.f;
            for (int k = 0; k < 4; ++k) s += a.m[i][k] * b.m[k][j];
            r.m[i][j] = s;
        }
    return r;
}

bool Invert(const float4x4& src, float4x4* out) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            if (!std::isfinite(src.m[i][j])) return false;
    // Gauss-Jordan with partial pivoting (double precision for stability)
    double a[4][8];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 8; ++j) a[i][j] = j < 4 ? src.m[i][j] : (j - 4 == i ? 1.0 : 0.0);
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r)
            if (fabs(a[r][c]) > fabs(a[p][c])) p = r;
        if (fabs(a[p][c]) < 1e-12) return false;
        if (p != c)
            for (int j = 0; j < 8; ++j) { double t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t; }
        double inv = 1.0 / a[c][c];
        for (int j = 0; j < 8; ++j) a[c][j] *= inv;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            double f = a[r][c];
            if (f != 0.0)
                for (int j = 0; j < 8; ++j) a[r][j] -= f * a[c][j];
        }
    }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float v = (float)a[i][j + 4];
            if (!std::isfinite(v)) return false;
            out->m[i][j] = v;
        }
    return true;
}

}  // namespace nw
