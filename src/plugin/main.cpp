// NieRWeather - occasional, zone-specific weather for NieR:Automata.
// Loaded either by nier-mod-loader (d3d11.dll) from data\mods\plugins\NieRWeather\NieRWeather.dll as an EARLY plugin,
// or by NAMS (the YoRHa Protocol / YoRHa Continuum host, nams.exe) from nams\thirdparty\game\NieRWeather\.
#include "audio_out.h"
#include "common.h"
#include "config.h"
#ifdef NIERWEATHER_DEVTOOLS
#include "devtools.h"
#endif
#include "game.h"
#include "render.h"
#include "weather.h"
#include <string>

#define NIERWEATHER_VERSION "0.9.2"

namespace nw {

// The game's main window, once visible. Device/audio setup in the game must not race with ours
// (creating a D3D device while the game creates its own deadlocked the game at startup in testing).
static BOOL CALLBACK FindGameWindow(HWND h, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    wchar_t title[64];
    if (GetWindowTextW(h, title, 64) > 0 && wcsstr(title, L"NieR")) { *(HWND*)out = h; return FALSE; }
    return TRUE;
}

static bool WaitForGameWindow(DWORD timeoutMs) {
    DWORD start = GetTickCount();
    while (GetTickCount() - start < timeoutMs) {
        HWND h = nullptr;
        EnumWindows(FindGameWindow, (LPARAM)&h);
        if (h) return true;
        Sleep(250);
    }
    return false;
}

static const wchar_t* HostName() {
    static wchar_t exe[MAX_PATH] = L"";
    if (!exe[0]) {
        wchar_t path[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        const wchar_t* name = wcsrchr(path, L'\\');
        wcsncpy(exe, name ? name + 1 : path, MAX_PATH - 1);
    }
    return exe;
}

static DWORD WINAPI InitThread(LPVOID) {
    LogInit((std::wstring(PluginDir()) + L"NieRWeather.log").c_str());
    WriteDefaultConfigIfMissing();
    LoadConfig();
    ReloadConfigIfChanged();   // remember the file time
    Log("NieRWeather %s starting (plugin dir %ls)", NIERWEATHER_VERSION, PluginDir());
    const bool nams = GetModuleHandleW(L"game.bin") != nullptr;
    // under NAMS the game's module-name queries answer as NieRAutomata.exe, so name the host from game.bin instead
    if (nams) Log("host: NAMS (YoRHa Protocol), game loaded as game.bin");
    else Log("host: %ls", HostName());
    if (!g_cfg.enabled) { Log("disabled in NieRWeather.ini"); return 0; }
#ifdef NIERWEATHER_DEVTOOLS
    DevInit();
#endif

    if (!GameInit()) return 0;
    g_weather.Init();
    g_weather.ConfigurePersistence(std::wstring(PluginDir()) + L"NieRWeather.state");
    if (!WaitForGameWindow(180000)) { Log("game window not found - weather disabled"); return 0; }
    Log("game window visible; waiting for the game to finish creating its device");
    Sleep(6000);
    if (!AudioInit()) Log("audio unavailable - continuing without sound");
    if (!RenderInstallHooks()) { Log("render hooks failed - weather disabled"); return 0; }
#ifdef NIERWEATHER_DEVTOOLS
    DevInstallInputHook();
#endif
    Log("init complete");
    return 0;
}

// A second copy in the same game (installed for both nier-mod-loader and NAMS): say so in its own log and stay off.
static DWORD WINAPI DuplicateThread(LPVOID) {
    LogInit((std::wstring(PluginDir()) + L"NieRWeather.log").c_str());
    Log("NieRWeather %s: another copy is already running in this game (host %ls); this copy stays off. "
        "Remove one of the two installs.", NIERWEATHER_VERSION, HostName());
    return 0;
}

}  // namespace nw

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        // One copy per game process: with the mod installed for both nier-mod-loader and NAMS, a second copy would
        // hook the same swap chain and draw the weather twice. The first one loaded wins; this one stays idle.
        wchar_t name[64];
        swprintf(name, 64, L"Local\\NieRWeather.loaded.%lu", GetCurrentProcessId());
        HANDLE once = CreateMutexW(nullptr, FALSE, name);
        const bool duplicate = once && GetLastError() == ERROR_ALREADY_EXISTS;
        if (duplicate) CloseHandle(once);
        // otherwise the handle stays open for the life of the process
        HANDLE t = CreateThread(nullptr, 0, duplicate ? nw::DuplicateThread : nw::InitThread, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
