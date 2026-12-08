// NieRWeather - shared helpers: logging, timing, small math.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cmath>

namespace nw {

// ---------------------------------------------------------------- logging
void LogInit(const wchar_t* path);
void Log(const char* fmt, ...);

// ---------------------------------------------------------------- module paths
// Directory that contains NieRWeather.dll (with trailing backslash).
const wchar_t* PluginDir();

// ---------------------------------------------------------------- game window
// The game's main window: visible, in this process, "NieR" in the title. Reads titles with InternalGetWindowText,
// which sends no window messages, so it is safe on the render thread. The last window found is cached and
// re-checked; returns null while there is none.
HWND GameWindow();

// ---------------------------------------------------------------- timing
double NowSeconds();

// ---------------------------------------------------------------- math
struct float3 { float x, y, z; };
struct float4x4 { float m[4][4]; };  // row-major, row-vector convention (v * M), as the game stores it

inline float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth01(float t) { t = clamp01(t); return t * t * (3.f - 2.f * t); }
// exponential approach of `cur` to `target` with time constant `tau` seconds
inline float approach(float cur, float target, float dt, float tau) {
    if (tau <= 0.f) return target;
    return target + (cur - target) * expf(-dt / tau);
}
float4x4 Mul(const float4x4& a, const float4x4& b);
bool Invert(const float4x4& m, float4x4* out);

}  // namespace nw
