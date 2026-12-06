#include "audio_out.h"
#include "alert_ring.h"
#include "footsteps.h"
#include <xaudio2.h>
#include <atomic>
#include <thread>
#include <cstring>
#include <mutex>
#include <string>

namespace nw {

static constexpr uint32_t kRate = 48000;
static constexpr uint32_t kFrames = 480;      // 10 ms per buffer
static constexpr int kBuffers = 4;

static IXAudio2* g_xa = nullptr;
static IXAudio2MasteringVoice* g_master = nullptr;
static IXAudio2SourceVoice* g_src = nullptr;
static wxa::WeatherSynth* g_synth = nullptr;
static HANDLE g_bufferEvent = nullptr;
static std::atomic<bool> g_run{false};
using CreateFn = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
static CreateFn g_create = nullptr;
static bool g_engineCallbackRegistered = false;
static std::atomic<HRESULT> g_error{S_OK};
static std::atomic<bool> g_outputReady{false};
static std::atomic<uint32_t> g_outputGeneration{0}, g_recoveryCount{0}, g_transientDiscardCount{0};
// The event and synths live for the process, including after async shutdown.
// The detached worker alone touches engine/voice pointers after AudioInit.
static void SignalError(HRESULT hr) {
    g_outputReady.store(false);
    HRESULT expected = S_OK;
    g_error.compare_exchange_strong(expected, hr);
    if (g_bufferEvent) SetEvent(g_bufferEvent);
}

struct EngineCb : public IXAudio2EngineCallback {
    void STDMETHODCALLTYPE OnProcessingPassStart() override {}
    void STDMETHODCALLTYPE OnProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnCriticalError(HRESULT hr) override { SignalError(hr); }
};
static EngineCb g_engineCb;
static float g_buf[kBuffers][kFrames * 2];
static float g_thunderAt = -1.f, g_thunderDist = 0.8f, g_thunderX = 0.f, g_thunderZ = 0.f;
static std::atomic<float> g_stepGain{0.8f};
static float g_stepGainCurrent = 0.f; // worker-owned, short ramp avoids clicks on menu/config changes
void AudioSetFootstepGain(float g) { g_stepGain.store(std::isfinite(g) ? fmaxf(0.f, fminf(g, 4.f)) : 0.f); }

struct VoiceCb : public IXAudio2VoiceCallback {
    void STDMETHODCALLTYPE OnBufferEnd(void*) override { SetEvent(g_bufferEvent); }
    void STDMETHODCALLTYPE OnStreamEnd() override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) override {}
    void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT hr) override { SignalError(hr); }
};
static VoiceCb g_cb;

static void ReleaseEngine() {
    g_outputReady.store(false);
    if (g_src) { g_src->DestroyVoice(); g_src = nullptr; }
    if (g_master) { g_master->DestroyVoice(); g_master = nullptr; }
    if (g_xa) {
        if (g_engineCallbackRegistered) {
            g_xa->UnregisterForCallbacks(&g_engineCb);
            g_engineCallbackRegistered = false;
        }
        g_xa->Release();
        g_xa = nullptr;
    }
}

static HRESULT CreateEngine() {
    HRESULT hr = g_create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr)) return hr;
    hr = g_xa->RegisterForCallbacks(&g_engineCb);
    if (FAILED(hr)) return hr;
    g_engineCallbackRegistered = true;
    hr = g_xa->CreateMasteringVoice(&g_master, 2, kRate);
    if (FAILED(hr)) return hr;
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wf.nChannels = 2;
    wf.nSamplesPerSec = kRate;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = wf.nChannels * wf.wBitsPerSample / 8;
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
    return g_xa->CreateSourceVoice(&g_src, &wf, 0, 2.0f, &g_cb);
}

// Footsteps are mixed after WeatherSynth's limiter. Keep the combined source
// safe too, including maximum Volume/FootstepVolume and overlapping landings.
static void ProtectMix(float* samples, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        float x = samples[i];
        if (!std::isfinite(x)) { samples[i] = 0.f; continue; }
        float a = fabsf(x);
        if (a > 0.85f) samples[i] = copysignf(0.85f + 0.13f * tanhf((a - 0.85f) / 0.13f), x);
    }
}

static void MixFootsteps(float* out, uint32_t frames) {
    FootstepSynth* fs = Footsteps();
    if (!fs) return;
    float steps[kFrames * 2] = {};
    const float target = g_stepGain.load(std::memory_order_relaxed);
    const float c = 1.f - expf(-1.f / (0.03f * kRate));
    while (frames) {
        uint32_t n = frames < kFrames ? frames : kFrames;
        memset(steps, 0, n * 2 * sizeof(float));
        fs->Mix(steps, n, 1.f); // always drain voices while muted; do not replay old footsteps on resume
        for (uint32_t f = 0; f < n; ++f) {
            g_stepGainCurrent += (target - g_stepGainCurrent) * c;
            if (fabsf(target - g_stepGainCurrent) < 1e-6f) g_stepGainCurrent = target;
            out[2*f] += steps[2*f] * g_stepGainCurrent;
            out[2*f+1] += steps[2*f+1] * g_stepGainCurrent;
        }
        out += n * 2; frames -= n;
    }
}

// ---- weather alert ring (alert_ring.h): requested from any thread, generated here on the audio worker
static std::atomic<uint32_t> g_alertReq{0};
static std::atomic<float> g_alertGain{0.8f};
static std::atomic<bool> g_alertEnabled{true};
static float g_alertGainCurrent = 0.f; // worker-owned gain ramp
static bool g_alertStopping = false; // disabled rings never resume when re-enabled
static uint32_t g_alertSeen = 0;
static AlertRing g_ring;

void AudioSetAlertGain(float gain, bool enabled) {
    g_alertGain.store(std::isfinite(gain) ? fmaxf(0.f, fminf(gain, 2.f)) : 0.f);
    g_alertEnabled.store(enabled, std::memory_order_release);
}

void AudioPlayAlert(float gain) {
    g_alertGain.store(std::isfinite(gain) ? fmaxf(0.f, fminf(gain, 2.f)) : 0.f);
    g_alertReq.fetch_add(1, std::memory_order_release);
}

static void MixAlert(float* out, uint32_t frames) {
    const bool enabled = g_alertEnabled.load(std::memory_order_acquire);
    uint32_t req = g_alertReq.load(std::memory_order_acquire);
    if (!enabled) { g_alertSeen = req; g_alertStopping = true; }
    else if (req != g_alertSeen) {
        g_alertSeen = req; g_alertStopping = false; g_ring.Start(1.f);
    }
    const float target = enabled && !g_alertStopping ? g_alertGain.load(std::memory_order_relaxed) : 0.f;
    const float c = 1.f - expf(-1.f / (.015f * kRate));
    while (frames) {
        const uint32_t n = frames < kFrames ? frames : kFrames;
        float ring[kFrames * 2] = {};
        g_ring.Mix(ring, n, (float)kRate); // keep elapsed time advancing even at zero gain
        for (uint32_t f = 0; f < n; ++f) {
            g_alertGainCurrent += (target - g_alertGainCurrent) * c;
            if (fabsf(target - g_alertGainCurrent) < 1e-6f) g_alertGainCurrent = target;
            out[2*f] += ring[2*f] * g_alertGainCurrent;
            out[2*f+1] += ring[2*f+1] * g_alertGainCurrent;
        }
        if (g_alertStopping && g_alertGainCurrent == 0.f) g_ring.Discard();
        out += n * 2; frames -= n;
    }
}

static void DiscardTransientAudio() {
    // Worker/consumer ownership only; never reset producer counters or ambient/morph state.
    if (g_synth) g_synth->discardTransientEvents();
    if (auto* feet = Footsteps()) feet->DiscardTransientEvents();
    g_ring.Discard();
    g_alertSeen = g_alertReq.load(std::memory_order_acquire);
    g_alertGainCurrent = 0.f; g_alertStopping = false;
    g_transientDiscardCount.fetch_add(1);
}

// ---- focus mute: the game silences itself when it loses the foreground; mod audio follows. Checked on the audio
// worker (driven by XAudio2 buffer completion), so it works even while the game stops presenting. A process check
// survives window re-creation and counts in-process overlays as focused; no foreground window (lock screen, UAC) mutes.
static bool ProcessHasForeground() {
    DWORD pid = 0;
    // GetGUIThreadInfo(0) asks the system for the foreground thread's active window; Special K detours
    // GetForegroundWindow (and may report the game as foreground in background-render mode), not this call.
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    // No fallback: failure (secure desktop, elevated foreground window) or no active window means not us.
    HWND fg = GetGUIThreadInfo(0, &gti) ? gti.hwndActive : nullptr;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}
static bool (*g_focusProbe)() = ProcessHasForeground;   // offline checks substitute a fake
static float g_focusGainCur = 1.f;                      // worker-owned
static bool g_focusLast = true;
static std::atomic<bool> g_focused{true};               // diagnostics only
static std::atomic<float> g_focusGain{1.f};
static void ApplyFocusGain(float* s, uint32_t frames) {
    const bool focused = g_focusProbe();
    if (focused != g_focusLast) {
        g_focusLast = focused;
        g_focused.store(focused);
        Log(focused ? "audio: game regained focus - mod audio resumes" : "audio: game lost focus - mod audio muted");
    }
    const float target = focused ? 1.f : 0.f, step = 1.f / (0.12f * kRate);   // 120 ms ramp, no clicks
    if (g_focusGainCur == target) {
        if (target == 0.f) memset(s, 0, frames * 2 * sizeof(float));
    } else {
        for (uint32_t f = 0; f < frames; ++f) {
            g_focusGainCur = target > g_focusGainCur ? fminf(target, g_focusGainCur + step) : fmaxf(target, g_focusGainCur - step);
            s[2 * f] *= g_focusGainCur;
            s[2 * f + 1] *= g_focusGainCur;
        }
    }
    g_focusGain.store(g_focusGainCur, std::memory_order_relaxed);
}

// ---- mod-only audio dump: taps the final mix (post synth/footsteps/alert/ProtectMix, before the focus mute) into a WAV.
// Audio worker is the single producer (lock-free SPSC ring, no I/O or allocation); a writer thread drains.
// Format: IEEE float32, 2 ch, 48 kHz, 56-byte header (fmt + fact + data).
static constexpr uint64_t kDumpRing = 1u << 18;   // floats (~2.7 s), power of two
static constexpr float kDumpMaxSeconds = 120.f;
static float g_dumpRing[kDumpRing];
static std::atomic<bool> g_dumpRec{false};        // producer may tap
static std::atomic<bool> g_dumpBusy{false};       // writer thread alive / file open
static std::atomic<uint64_t> g_dumpWr{0}, g_dumpRd{0}, g_dumpTapped{0}, g_dumpDropped{0};
static std::atomic<uint64_t> g_dumpLimitFrames{0};
static std::atomic<bool> g_dumpInTap{false};      // producer is inside DumpTap (stop/restart handshake)
static std::atomic<bool> g_dumpGo{false};         // writer may start once Start has fully set up
static std::atomic<uint32_t> g_dumpError{0};      // Win32 error of the last dump's write failure (0 = none)
static std::mutex g_dumpMutex;
static std::wstring g_dumpPath;

// Wait-free for the producer; the stopper/writer wait for g_dumpInTap to clear (seq_cst Dekker pairing
// with g_dumpRec: a tap that raises InTap then still sees Rec==true is fully visible to the writer).
static void DumpTap(const float* s, uint32_t frames) {
    if (!g_dumpRec.load()) return;
    g_dumpInTap.store(true);
    if (!g_dumpRec.load()) { g_dumpInTap.store(false); return; }
    uint64_t done = g_dumpTapped.load(std::memory_order_relaxed);
    uint64_t n = frames;
    bool last = false;
    const uint64_t limit = g_dumpLimitFrames.load(std::memory_order_relaxed);
    if (done + n >= limit) { n = limit > done ? limit - done : 0; last = true; }
    const uint64_t floats = n * 2, wr = g_dumpWr.load(std::memory_order_relaxed);
    if (kDumpRing - (wr - g_dumpRd.load(std::memory_order_acquire)) < floats) {
        g_dumpDropped.fetch_add(n, std::memory_order_relaxed);
    } else {
        for (uint64_t i = 0; i < floats; ++i) g_dumpRing[(wr + i) & (kDumpRing - 1)] = s[i];
        g_dumpWr.store(wr + floats, std::memory_order_release);
    }
    g_dumpTapped.store(done + n, std::memory_order_relaxed);
    if (last) g_dumpRec.store(false);
    g_dumpInTap.store(false);
}

static bool WaitTapIdle(DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    while (g_dumpInTap.load()) {
        if (GetTickCount64() >= end) return false;
        Sleep(1);
    }
    return true;
}

static void DumpHeader(HANDLE h, uint64_t frames) {
    uint32_t bytes = (uint32_t)(frames * 8), hdr[14];
    auto tag = [&](int i, const char* t) { memcpy(&hdr[i], t, 4); };
    tag(0, "RIFF"); hdr[1] = 48 + bytes; tag(2, "WAVE");
    tag(3, "fmt "); hdr[4] = 16;
    hdr[5] = 3 | (2u << 16);                 // IEEE float, 2 channels
    hdr[6] = kRate; hdr[7] = kRate * 8;
    hdr[8] = 8 | (32u << 16);                // block align, bits
    tag(9, "fact"); hdr[10] = 4; hdr[11] = (uint32_t)frames;
    tag(12, "data"); hdr[13] = bytes;
    LARGE_INTEGER zero = {}, cur = {};
    SetFilePointerEx(h, zero, &cur, FILE_CURRENT);
    SetFilePointerEx(h, zero, nullptr, FILE_BEGIN);
    DWORD w; WriteFile(h, hdr, sizeof hdr, &w, nullptr);
    if (cur.QuadPart > 0) SetFilePointerEx(h, cur, nullptr, FILE_BEGIN);
}

static void DumpWriter(HANDLE h) {
    while (!g_dumpGo.load(std::memory_order_acquire)) Sleep(1);
    uint64_t frames = 0, bytesOut = 0, lastHdr = GetTickCount64();
    static float chunk[4096];
    bool failed = false;
    for (;;) {
        bool rec = g_dumpRec.load(), tapping = g_dumpInTap.load();
        uint64_t rd = g_dumpRd.load(std::memory_order_relaxed), wr = g_dumpWr.load(std::memory_order_acquire);
        if (wr == rd) {
            if (!rec) {
                if (!tapping) break;
                if (!WaitTapIdle(200)) break; // wedged producer: give up rather than hang stop
                continue;                     // re-read the ring: the in-flight tap may have published
            }
            if (GetTickCount64() - lastHdr >= 1000) { DumpHeader(h, frames); lastHdr = GetTickCount64(); }
            Sleep(10);
            continue;
        }
        uint64_t n = wr - rd; if (n > 4096) n = 4096;
        for (uint64_t i = 0; i < n; ++i) chunk[i] = g_dumpRing[(rd + i) & (kDumpRing - 1)];
        const char* p = (const char*)chunk;
        DWORD left = (DWORD)(n * 4);
        while (left) {
            DWORD w = 0;
            if (!WriteFile(h, p, left, &w, nullptr) || w == 0) { g_dumpError.store(GetLastError() ? GetLastError() : ERROR_WRITE_FAULT); failed = true; break; }
            p += w; left -= w; bytesOut += w;
        }
        if (failed) break;
        frames = bytesOut / 8;
        g_dumpRd.store(rd + n, std::memory_order_release);
    }
    if (failed) {
        g_dumpRec.store(false);
        WaitTapIdle(200);
        frames = bytesOut / 8;
        LARGE_INTEGER endPos = {}; endPos.QuadPart = 56 + (LONGLONG)(frames * 8);
        if (SetFilePointerEx(h, endPos, nullptr, FILE_BEGIN)) SetEndOfFile(h);
        Log("audio: dump FAILED (error %lu) %ls", (unsigned long)g_dumpError.load(), g_dumpPath.c_str());
    }
    DumpHeader(h, frames);
    CloseHandle(h);
    Log("audio: dump finished %ls frames=%llu dropped=%llu", g_dumpPath.c_str(),
        (unsigned long long)frames, (unsigned long long)g_dumpDropped.load());
    g_dumpBusy.store(false, std::memory_order_release);
}

static DWORD WINAPI DumpWriterThread(LPVOID h) { DumpWriter((HANDLE)h); return 0; }

static bool DumpNameOk(const wchar_t* n) {
    if (!n) return false;
    size_t len = wcslen(n);
    if (len == 0 || len > 64 || wcsstr(n, L"..") || n[0] == L'.') return false;
    for (size_t i = 0; i < len; ++i) {
        wchar_t c = n[i];
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_' || c == L'-' || c == L'.'))
            return false; // rejects separators, drive colons, spaces, wildcards
    }
    return true;
}

// Directory of the module containing this code (the plugin DLL; same as PluginDir()). Tests may set an override.
static std::wstring g_dumpDirOverride;
static std::wstring DumpBaseDir() {
    if (!g_dumpDirOverride.empty()) return g_dumpDirOverride;
    HMODULE m = nullptr;
    wchar_t path[MAX_PATH] = {};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&DumpBaseDir, &m) ||
        !GetModuleFileNameW(m, path, MAX_PATH)) return L"";
    std::wstring d = path;
    return d.substr(0, d.find_last_of(L"\\/") + 1);
}

bool AudioDumpActive() { return g_dumpBusy.load(std::memory_order_acquire); }
uint32_t AudioDumpError() { return g_dumpError.load(std::memory_order_acquire); }

// name: bare file name ([A-Za-z0-9_.-], <=64, no ".."); ".wav" appended if missing. Written to
// <plugin dir>\audiodump\ (falls back to %TEMP%\NieRWeather\audiodump\).
bool AudioDumpStart(const wchar_t* name, float maxSeconds) {
    if (!DumpNameOk(name) || !std::isfinite(maxSeconds) || maxSeconds <= 0.f) return false;
    if (maxSeconds > kDumpMaxSeconds) maxSeconds = kDumpMaxSeconds;
    std::lock_guard<std::mutex> lock(g_dumpMutex);
    if (g_dumpBusy.load(std::memory_order_acquire)) return false;
    if (!WaitTapIdle(200)) return false; // previous session's tap still in flight
    std::wstring file = name;
    if (file.size() < 4 || _wcsicmp(file.c_str() + file.size() - 4, L".wav") != 0) file += L".wav";
    std::wstring bases[2] = { DumpBaseDir(), L"" };
    wchar_t tmp[MAX_PATH + 1] = {};
    if (GetTempPathW(MAX_PATH, tmp)) {
        bases[1] = std::wstring(tmp) + L"NieRWeather\\";
        CreateDirectoryW(bases[1].c_str(), nullptr);
    }
    HANDLE h = INVALID_HANDLE_VALUE;
    for (auto& b : bases) {
        if (b.empty()) continue;
        std::wstring d = b + L"audiodump\\";
        CreateDirectoryW(d.c_str(), nullptr);
        h = CreateFileW((d + file).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { g_dumpPath = d + file; break; }
    }
    if (h == INVALID_HANDLE_VALUE) return false;
    DumpHeader(h, 0);
    LARGE_INTEGER end = {}; end.QuadPart = 56;
    SetFilePointerEx(h, end, nullptr, FILE_BEGIN);
    g_dumpWr.store(0); g_dumpRd.store(0); g_dumpTapped.store(0); g_dumpDropped.store(0);
    g_dumpError.store(0); g_dumpGo.store(false);
    uint64_t limit = (uint64_t)(maxSeconds * kRate);
    g_dumpLimitFrames.store(limit == 0 ? 1 : limit);
    g_dumpBusy.store(true, std::memory_order_release);
    // Exceptions are disabled in this build, so std::thread cannot report failure; CreateThread can.
    HANDLE th = CreateThread(nullptr, 0, DumpWriterThread, h, 0, nullptr);
    if (th) CloseHandle(th); // detached: process-lifetime safe, never joined
    else {
        CloseHandle(h);
        g_dumpRec.store(false);
        g_dumpBusy.store(false, std::memory_order_release);
        Log("audio: dump start failed (could not create writer thread)");
        return false;
    }
    g_dumpRec.store(true);                                  // publish recording only after setup succeeded
    g_dumpGo.store(true, std::memory_order_release);
    Log("audio: dump started %ls max=%.1fs", g_dumpPath.c_str(), maxSeconds);
    return true;
}

void AudioDumpStop() {
    std::lock_guard<std::mutex> lock(g_dumpMutex);
    g_dumpRec.store(false);
    WaitTapIdle(200); // bounded: the audio thread never blocks, we wait for it
    while (g_dumpBusy.load(std::memory_order_acquire)) Sleep(5);
}

static void RenderMix(float* buf, uint32_t frames) {
    g_synth->render(buf, frames);
    MixFootsteps(buf, frames);
    MixAlert(buf, frames);
    ProtectMix(buf, frames * 2);
    DumpTap(buf, frames);          // mod-only capture = what a focused player hears, independent of focus
    ApplyFocusGain(buf, frames);   // device output only
}

static HRESULT Submit(int i) {
    RenderMix(g_buf[i], kFrames);
    XAUDIO2_BUFFER b = {};
    b.AudioBytes = kFrames * 2 * sizeof(float);
    b.pAudioData = (const BYTE*)g_buf[i];
    return g_src->SubmitSourceBuffer(&b);
}

// Buffer/error callbacks may wake this wait early. Keep the backoff deadline,
// while letting shutdown interrupt it immediately.
static bool RecoveryWait(DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    while (g_run.load()) {
        ULONGLONG now = GetTickCount64();
        if (now >= end) return true;
        WaitForSingleObject(g_bufferEvent, (DWORD)(end - now));
    }
    return false;
}

static void AudioThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    constexpr DWORD delays[] = {250, 500, 1000, 2000, 2000};
    unsigned attempts = 0;
    bool prime = true;
    bool recovering = FAILED(g_error.load());
    int next = 0;
    ULONGLONG healthySince = GetTickCount64();
    while (g_run.load()) {
        HRESULT hr = g_error.load();
        if (FAILED(hr)) {
            // Destroy voices before reusing their backing buffers. Unregister
            // callbacks before clearing the old engine's error notification.
            ReleaseEngine();
            constexpr unsigned fastAttempts = sizeof(delays) / sizeof(delays[0]);
            DWORD delay = 30000;
            if (attempts < fastAttempts) {
                delay = delays[attempts++];
                Log("audio: recovery attempt %u (0x%08lx)", attempts, hr);
            } else if (attempts == fastAttempts) {
                ++attempts;
                Log("audio: output unavailable; continuing recovery every 30 seconds (0x%08lx)", hr);
            }
            recovering = true;
            if (!RecoveryWait(delay)) break;
            g_error.store(S_OK);
            hr = CreateEngine();
            if (FAILED(hr)) { SignalError(hr); continue; }
            prime = true;
            next = 0;
            healthySince = GetTickCount64();
        }
        if (!g_run.load()) break;
        if (prime) {
            if (recovering) DiscardTransientAudio();
            for (int i = 0; i < kBuffers && g_run.load() && SUCCEEDED(hr); ++i) {
                hr = Submit(next);
                next = (next + 1) % kBuffers;
            }
            if (SUCCEEDED(hr) && g_run.load()) hr = g_src->Start(0);
            if (SUCCEEDED(hr) && SUCCEEDED(g_error.load()) && g_run.load()) {
                g_outputGeneration.fetch_add(1);
                if (recovering) g_recoveryCount.fetch_add(1);
                g_outputReady.store(true);
            }
            if (SUCCEEDED(hr) && SUCCEEDED(g_error.load()) && g_run.load() && recovering) {
                Log("audio: output recovered (48 kHz stereo; buffers queued)");
                recovering = false;
            }
            prime = false;
        } else {
            WaitForSingleObject(g_bufferEvent, 100);
            if (!g_run.load()) break;
            if (FAILED(g_error.load())) continue;
            XAUDIO2_VOICE_STATE st = {};
            g_src->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            while (st.BuffersQueued < (UINT32)kBuffers && g_run.load() && SUCCEEDED(hr)) {
                hr = Submit(next);
                next = (next + 1) % kBuffers;
                ++st.BuffersQueued;
            }
        }
        if (FAILED(hr)) SignalError(hr);
        // Repeated immediate failures consume the fast retry budget, even when
        // engine creation succeeds. Rearm only after sustained healthy output.
        if (attempts && SUCCEEDED(hr) && SUCCEEDED(g_error.load()) &&
            GetTickCount64() - healthySince >= 5000) {
            Log("audio: recovery stable");
            attempts = 0;
        }
    }
    ReleaseEngine();
    g_run.store(false);
    Log("audio: worker stopped");
}

// Private factory override also lets the standalone check exercise startup failure.
static bool InitAudio(CreateFn create) {
    HMODULE xa = LoadLibraryExW(L"xaudio2_9.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!xa) { Log("audio: xaudio2_9.dll not available"); return false; }
    g_create = create ? create : (CreateFn)GetProcAddress(xa, "XAudio2Create");
    if (!g_create) { Log("audio: XAudio2Create missing"); return false; }
    g_bufferEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_bufferEvent) { Log("audio: event creation failed"); return false; }
    HRESULT hr = CreateEngine();
    if (FAILED(hr)) {
        Log("audio: output unavailable at startup; recovery active (0x%08lx)", hr);
        ReleaseEngine();
    }
    g_synth = new wxa::WeatherSynth((float)kRate);
    FootstepsInit((float)kRate);
    if (FAILED(hr)) SignalError(hr);
    g_run = true;
    std::thread(AudioThread).detach(); // process-lifetime worker, never joined under loader lock
    if (SUCCEEDED(hr)) Log("audio: XAudio2 started (48 kHz stereo)");
    return true;
}

bool AudioInit() { return InitAudio(nullptr); }

void AudioShutdown() {
    g_run.store(false);
    g_dumpRec.store(false); // writer thread finalises the WAV on its own
    if (g_bufferEvent) SetEvent(g_bufferEvent);
    // Async only: the worker releases its own resources. Process termination
    // can kill other threads before DllMain runs, so never join/wait here.
}

void AudioInjectOutputFault() {
    if (g_run.load()) SignalError(XAUDIO2_E_DEVICE_INVALIDATED);
}

void AudioLogStatus() {
    Log("cmd: audio running=%d ready=%d generation=%u recoveries=%u error=0x%08lx discards=%u focused=%d focusGain=%.2f",
        (int)g_run.load(), (int)g_outputReady.load(), g_outputGeneration.load(), g_recoveryCount.load(), g_error.load(), g_transientDiscardCount.load(),
        (int)g_focused.load(), g_focusGain.load(std::memory_order_relaxed));
}

wxa::WeatherSynth* Synth() { return g_synth; }

void AudioScheduleThunder(float delaySec, float distance01, float strikeX, float strikeZ) {
    if (g_thunderAt < 0.f) { g_thunderAt = delaySec; g_thunderDist = distance01; g_thunderX = strikeX; g_thunderZ = strikeZ; }
}

void AudioTick(float dt, float camX, float camZ, float camRightX, float camRightZ) {
    if (!g_outputReady.load()) { g_thunderAt = -1.f; return; }
    if (g_thunderAt >= 0.f) {
        g_thunderAt -= dt;
        if (g_thunderAt < 0.f && g_synth) {
            float dx = g_thunderX - camX, dz = g_thunderZ - camZ;
            float len = sqrtf(dx * dx + dz * dz), rl = sqrtf(camRightX * camRightX + camRightZ * camRightZ);
            float pan = (len > 1.f && rl > 1e-3f) ? (dx * camRightX + dz * camRightZ) / (len * rl) : NAN;
            g_synth->triggerThunder(g_thunderDist, pan);
        }
    }
}

}  // namespace nw
