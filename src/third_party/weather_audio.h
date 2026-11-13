// weather_audio.h - procedural weather ambience synthesizer (no samples, no copyrighted material).
//
// Self-contained: this header + weather_audio.cpp, C++17, depends only on the C/C++ runtime (and
// <xmmintrin.h> for the FTZ/DAZ flags). Drop both files into the plugin unchanged.
//
// Threading contract
//   * Control methods (setWeather, setFadeSeconds, setDuck, setMasterGain, setMuffle, setShelterDetailGain, triggerThunder)
//     are lock-free and wait-free; call them from any thread at any time. They only store atomics.
//   * render() must be called from ONE thread at a time (the audio thread / XAudio2 callback). It never
//     allocates, locks, waits or does I/O and only touches memory owned by the WeatherSynth object.
//     Control changes are picked up at 64-sample granularity (1.3 ms at 48 kHz).
//   * setSampleRate() / reset() must not run concurrently with render().
//
// Output: interleaved stereo float32. A smooth peak limiter (-6 dBFS) plus a soft clipper keep the
// output below 0.97 even with master gain > 1.
//
// Levels at intensity 1, master 1 (integrated loudness of the solo ambience, BS.1770):
//   heavy_storm / sea_storm ~ -21 LUFS, sandstorm ~ -22, light_rain ~ -26, village_rain ~ -27,
//   forest_drizzle ~ -29, night_drizzle ~ -30, snow ~ -24 (raised in 0.8.0/0.8.1), overcast ~ -36, dust ~ -38.
//   (see REPORT / tools/analyze_wavs.py; tune in-game with the config volume)
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>

namespace wxa {

enum class Weather : uint8_t {
    None = 0,
    LightRain,      // City Ruins shower: concrete ticks, some puddles, light breeze
    HeavyStorm,     // heavy rain + gusty wind + rain sheets + occasional distant thunder
    SeaStorm,       // Flooded City: storm over open water + surf swells
    Sandstorm,      // Desert: gusting wind, moan/whistle, sand hiss and grit
    ForestDrizzle,  // Forest Kingdom: soft hiss, drops tapping leaves, canopy drips
    VillageRain,    // Pascal's Village: gentle rain on wood, eaves drips, puddle plinks
    NightDrizzle,   // Amusement Park: fine drizzle, bright metallic tinks
    Snow,           // NieR Replicant callback: soft wind / hush, nothing hitting anything
    Overcast,       // Resistance Camp: faint low breeze only
    Dust,           // Factory / interiors (optional): airy draft with sparse grit
    Count
};

const char* weatherName(Weather w);                     // "light_rain", ...
bool weatherFromName(const char* name, Weather* out);   // case-insensitive; '-' and ' ' match '_'

class WeatherSynth {
public:
    explicit WeatherSynth(float sampleRate = 48000.0f, uint32_t seed = 0x9E3779B9u);

    // ---------------------------------------------------------------- control API (any thread)
    // Morph from whatever is audible now to weather `w` at `intensity` (0..1) over `fadeSeconds`
    // (< 0: use setFadeSeconds() default, initially 60 s; 0: jump). Calling again mid-fade restarts the
    // morph from the current state, so transitions are always continuous.
    // setWeather(Weather::None) fades everything out.
    void setWeather(Weather w, float intensity = 1.0f, float fadeSeconds = -1.0f);
    void setFadeSeconds(float seconds);
    // Duck: 0 = none, 1 = silent. `seconds` = smoothing time constant of this change
    // (suggested: pause menu 1.0 over 0.15 s, cutscene 1.0 over 1.5 s, dialogue 0.4 over 0.8 s).
    void setDuck(float amount, float seconds = 0.35f);
    // Final linear gain = user config volume * game SE/Environment volume curve. Smoothed (~80 ms).
    void setMasterGain(float linear);
    // Occlusion: 0 = open air, 1 = muffled (-8 dB, LP ~700 Hz).
    // During rain, blends in nearby roof taps and eaves drips after the distant-weather LP.
    void setMuffle(float amount, float seconds = 1.0f);
    // Nearby roof taps/eaves only: 0..2, default 1. Smoothed (~80 ms), independent of distant weather.
    void setShelterDetailGain(float linear);
    // Per-zone weather bed gain (linear, 0.25..4, default 1). Applied to the distant weather only (not the
    // shelter taps) on top of master/duck/muffle; glides with time constant `seconds` (no steps on zone change).
    void setZoneGain(float linear, float seconds = 1.5f);
    // Thunder roll now (debug / scripted). distance01: 0 = close crack, 1 = very distant rumble.
    // Below 0.5 the roll opens with a crack/clap (sharper and louder the nearer); from 0.5 it is rumble only.
    // Ignored while both thunder voices are busy (never cuts a roll short).
    // pan: -1 = left .. +1 = right (where the strike is); NaN = random
    void triggerThunder(float distance01 = 0.85f, float pan = NAN);

    // ---------------------------------------------------------------- audio thread
    void render(float* interleavedStereo, uint32_t frames);
    // Audio thread only. Drop expired impacts/thunder after an output outage; preserve weather,
    // morph, RNG, filters and control targets. Requests published later remain eligible.
    void discardTransientEvents();

    // ---------------------------------------------------------------- setup (not concurrently with render)
    void setSampleRate(float sampleRate);
    void reset();

    // True when nothing is audible and nothing is fading/decaying (caller may skip render and output 0).
    bool idle() const { return idle_.load(std::memory_order_relaxed); }
    float sampleRate() const { return fs_; }

    // ---------------------------------------------------------------- tools / tests (NOT thread-safe)
    static const char* paramName(int index);
    void presetParams(Weather w, float intensity, float* out) const { presetFor(w, intensity, out); }
    void debugSetParamsImmediate(const float* params);

    // ---------------------------------------------------------------- internals
    // (public only so that the helper structs below can be POD members; not part of the API)
    enum Param : int {
        BedGain, BedHP, BedLP, BedMod, BedGust,                          // rain bed (filtered pink noise)
        DropRate, DropGain, DropFLo, DropFHi, DropRing, DropBubble,      // hard-surface ticks + bubbles
        LeafRate, LeafGain, LeafFLo, LeafFHi, LeafRing,                  // leaf / wood taps
        DripRate, DripGain,                                              // eaves / canopy drips
        WindGain, WindFreq, WindQ, WindGust, WindGustRate, WindLow,      // wind
        GritGain, GritRate,                                              // sand / dust particles
        SurfGain,                                                        // surf swells
        ThunderRate, ThunderGain,                                        // thunder (rolls / minute)
        HollowGain,                                                      // snow: soft hollow mid wind (~300-700 Hz)
        SandEq,                                                          // sandstorm 3.2 kHz cut amount (0..1)
        NumParams
    };

    struct Rng {
        uint32_t s;
        inline uint32_t u32() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
        inline float uni() { return (u32() >> 8) * (1.0f / 16777216.0f); }           // [0,1)
        inline float bi() { return (int32_t)u32() * (1.0f / 2147483648.0f); }       // [-1,1)
    };
    struct Svf {  // Simper/Cytomic trapezoidal SVF
        float ic1, ic2, a1, a2, a3, k;
        void set(float fc, float q, float fs);
        inline void tick(float v0, float& lp, float& bp, float& hp) {
            float v3 = v0 - ic2;
            float v1 = a1 * ic1 + a2 * v3;
            float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            lp = v2; bp = v1; hp = v0 - k * v1 - v2;
        }
        inline float lp(float x) { float l, b, h; tick(x, l, b, h); return l; }
        inline float hp(float x) { float l, b, h; tick(x, l, b, h); return h; }
        inline float bpn(float x) { float l, b, h; tick(x, l, b, h); return b * k; }  // unity peak
    };
    struct Pink { float b0, b1, b2; inline float tick(float w) {   // Kellet-style 3-pole pink filter
        b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f;
        b2 = 0.57000f * b2 + w * 1.0526913f; return (b0 + b1 + b2 + w * 0.1848f) * 0.25f; } };
    struct Brown { float y; inline float tick(float w) { y = 0.9985f * y + 0.0545f * w; return y; } };
    struct Gust {  // random-target, 2nd-order smoothed control signal in ~[0.12, 1]
        float target, s1, s2, timer;
        void step(float dt, float rate, Rng& r);
    };
    struct Voice {
        float tAmp, tMul;                   // excitation burst envelope
        float c1, c2, norm, y1, y2;         // 2-pole resonator ("tick")
        float bAmp, bMul, ph, dph, dphInc;  // chirped bubble sine (Minnaert-style)
        float gL, gR;
        int32_t life;                       // samples left
        int32_t delay;                      // start offset inside the chunk it was spawned in
    };
    static constexpr int kVoices = 64;
    struct ImpactLayer {
        Voice v[kVoices];
        int nextVoice;
        void spawn(Rng& r, float fs, int chunk, float gain, float fLo, float fHi, float ring,
                   float bubbleProb, float tickBurst, float bubbleFreqScale);
        void process(float* L, float* R, int n, Rng& r);
        bool active() const;
    };
    static constexpr int kThunderVoices = 4;
    struct ThunderVoice {
        bool active;
        int32_t t, len, rel;
        int nb;
        float on[6], amp[6], atk[6], atkC[6], dec[6], decM[6];
        float fc, fcEnd, fcCoef, gain, panL, panR;
        // crack/clap for near strikes: 2 direct bursts + 2 duller slap-back echoes (opposite pan)
        float crack, cOn[4], cAmp[4], cAtk[4], cAtkC[4], cDec[4], cDecM[4];
        int32_t crackLen;
        Svf lpL, lpR, subL, subR, crHp, crLp, slapLp;
        Brown bl, br, bc;
    };

private:
    void pollControls();
    void retarget(Weather w, float intensity, float fadeSec);
    void advanceFade(int n);
    void processChunk(float* out, int n);
    void startThunder(float distance01, float pan = NAN);
    void presetFor(Weather w, float intensity, float* p) const;

    float fs_;
    Rng rng_;

    // morph state (audio thread only)
    float cur_[NumParams];
    float from_[NumParams];
    float to_[NumParams];
    float fadePos_, fadeLen_;  // seconds
    uint64_t lastCmd_;
    uint32_t thunderSeen_;

    // control mailboxes (written by any thread)
    std::atomic<uint64_t> cmd_;        // [63:40] serial, [39:32] weather, [31:16] intensity q16, [15:0] fade 0.1 s
    std::atomic<uint32_t> serial_;
    std::atomic<float> fadeSec_;
    std::atomic<float> duckTarget_, duckTau_, master_, muffleTarget_, muffleTau_, shelterDetailTarget_, zoneTarget_, zoneTau_;
    std::atomic<uint32_t> thunderReq_;
    std::atomic<float> thunderDist_;
    std::atomic<float> thunderPan_;
    std::atomic<bool> idle_;

    // smoothing / output stage
    double duck_; // float stalls before full mute at ordinary/slow smoothing time constants
    float gain_, muffle_, lim_, zoneGain_;
    double shelterDetail_; // persistent precision permits exact zero/default after smooth live changes
    Svf mufL_, mufR_;
    float dcxL_, dcyL_, dcxR_, dcyR_;

    // layers
    Pink bedPinkL_, bedPinkR_;
    Svf bedHpL_, bedHpR_, bedLpL_, bedLpR_;
    Gust bedLfo_;
    float bedModPrev_;

    ImpactLayer drops_, leaves_, drips_;
    ImpactLayer roof_, eaves_;
    Rng coverRng_; // separate stream: shelter detail never changes the outdoor weather sequence

    Pink windPinkL_, windPinkR_;
    Brown windBrownL_, windBrownR_;
    Svf windBpL_, windBpR_, windBp2L_, windBp2R_, windLpL_, windLpR_;
    Gust gust_, gustR_, flutter_;
    float gustPrevL_, gustPrevR_;
    Svf hollowL_, hollowR_;          // snow's hollow mid wind (fed by the wind's pink noise)
    Gust hollowLfo_;
    float hollowPrev_;

    Svf gritHpL_, gritHpR_, gritLpL_, gritLpR_;
    Svf sandEqL_, sandEqR_;         // sandstorm 3.2 kHz bell on sand hiss (bed) + grit

    Brown surfBL_, surfBR_;
    Svf surfLpL_, surfLpR_;
    float surfPh_[2], surfRate_[2], surfPrev_[2];

    ThunderVoice thunder_[kThunderVoices];
    float thunderCooldown_;

    float bufL_[64], bufR_[64];
};

}  // namespace wxa
