// Offline check: compile every NieRWeather shader entry point with d3dcompiler_47.dll.
#include <windows.h>
#include <d3dcompiler.h>
#include <cstdio>
#include "../src/plugin/shaders.h"
#include "../src/plugin/hud_shader.h"

int main() {
    HMODULE dc = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto compile = (decltype(&D3DCompile))GetProcAddress(dc, "D3DCompile");
    if (!compile) { printf("no d3dcompiler\n"); return 2; }
    const char* entries[][2] = {{"VS_Fullscreen", "vs_5_0"}, {"VS_Particles", "vs_5_0"}, {"PS_Atmosphere", "ps_5_0"},
                                {"PS_Particles", "ps_5_0"}, {"PS_Openness", "ps_5_0"}, {"PS_DebugDepth", "ps_5_0"},
                                {"PS_DebugOpen", "ps_5_0"}, {"PS_EnvUpdate", "ps_5_0"}, {"PS_EnvFade", "ps_5_0"}};
    int fails = 0;
    for (auto& e : entries) {
        ID3DBlob *code = nullptr, *err = nullptr;
        HRESULT hr = compile(nw::kShaderSource, sizeof(nw::kShaderSource) - 1, "NieRWeather.hlsl", nullptr, nullptr, e[0], e[1],
                             D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_WARNINGS_ARE_ERRORS, 0, &code, &err);
        printf("%-14s %s %s\n", e[0], SUCCEEDED(hr) ? "OK  " : "FAIL", err ? (const char*)err->GetBufferPointer() : "");
        if (FAILED(hr)) ++fails;
        if (code) code->Release();
        if (err) err->Release();
    }
    const char* hud[][2] = {{"VS_Hud", "vs_5_0"}, {"PS_Hud", "ps_5_0"}};
    for (auto& e : hud) {
        ID3DBlob *code = nullptr, *err = nullptr;
        HRESULT hr = compile(nw::kHudShaderSource, sizeof(nw::kHudShaderSource) - 1, "hud.hlsl", nullptr, nullptr, e[0], e[1],
                             D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_WARNINGS_ARE_ERRORS, 0, &code, &err);
        printf("%-14s %s %s\n", e[0], SUCCEEDED(hr) ? "OK  " : "FAIL", err ? (const char*)err->GetBufferPointer() : "");
        if (FAILED(hr)) ++fails;
        if (code) code->Release();
        if (err) err->Release();
    }
    return fails;
}
