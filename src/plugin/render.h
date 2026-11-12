// NieRWeather - D3D11 hooks and weather rendering.
#pragma once
#include "common.h"

namespace nw {

bool RenderInstallHooks();  // creates a dummy swapchain to find the DXGI vtable and hooks Present

// Window class of that throwaway swapchain. Special K (SK_Win32_IsDummyWindowClass) ignores swap chains whose window
// class starts with 'D'/'d' and contains "dummy"; any other name makes it adopt ours as the game's swap chain.
inline constexpr const wchar_t* kDummyWindowClass = L"DummyNieRWeatherHookWindow";
inline bool SpecialKIgnoresWindowClass(const wchar_t* cls) {
    if (!cls || (cls[0] != L'D' && cls[0] != L'd')) return false;
    for (const wchar_t* p = cls; *p; ++p) {
        static const wchar_t kWord[] = L"dummy";
        int i = 0;
        while (kWord[i] && p[i] && towlower(p[i]) == kWord[i]) ++i;
        if (!kWord[i]) return true;
    }
    return false;
}

}  // namespace nw
