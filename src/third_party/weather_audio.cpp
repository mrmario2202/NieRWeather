// weather_audio.cpp - see weather_audio.h for the contract.
#include "weather_audio.h"

#include <cmath>
#include <cstring>
#include <xmmintrin.h>

namespace wxa {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr int kChunk = 64;

inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
inline float smoothstep(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline float db(float d) { return std::pow(10.0f, d / 20.0f); }

// sin(2*pi*p) for p in [0,1), max abs error ~1e-3 (plenty for noisy ambience)
inline float sin2pi(float p) {
    float x = p * (2.0f * kPi) - kPi;               // [-pi, pi)
    float y = (4.0f / kPi) * x - (4.0f / (kPi * kPi)) * x * std::fabs(x);
    y = 0.225f * (y * std::fabs(y) - y) + y;
    return -y;                                      // sin(x - pi) = -sin(x)
}

// Knuth Poisson sampler; lambda is small here (< ~1 per 64-sample chunk).
inline int poisson(WeatherSynth::Rng& r, float lambda) {
    if (lambda <= 0.0f) return 0;
    if (lambda > 8.0f) {  // not expected; cheap normal approximation
        float g = (r.uni() + r.uni() + r.uni() - 1.5f) * 2.0f;
        int k = (int)(lambda + g * std::sqrt(lambda) + 0.5f);
        return k < 0 ? 0 : k;
    }
    float L = std::exp(-lambda), p = 1.0f;
    int k = 0;
    do { ++k; p *= r.uni(); } while (p > L && k < 32);
    return k - 1;
}

// ---- parameter metadata ----
enum Kind : uint8_t { kLin, kGain, kFreq, kRate };
enum Group : uint8_t { gBed, gDrop, gLeaf, gDrip, gWind, gGrit, gSurf, gThunder, gCount };

struct ParamInfo { const char* name; Kind kind; Group group; float def; };

const ParamInfo kInfo[WeatherSynth::NumParams] = {
    {"BedGain", kGain, gBed, 0}, {"BedHP", kFreq, gBed, 600}, {"BedLP", kFreq, gBed, 7000},
    {"BedMod", kLin, gBed, 0.2f}, {"BedGust", kLin, gBed, 0},
    {"DropRate", kRate, gDrop, 0}, {"DropGain", kGain, gDrop, 0}, {"DropFLo", kFreq, gDrop, 1500},
    {"DropFHi", kFreq, gDrop, 6000}, {"DropRing", kFreq, gDrop, 0.004f}, {"DropBubble", kLin, gDrop, 0.2f},
    {"LeafRate", kRate, gLeaf, 0}, {"LeafGain", kGain, gLeaf, 0}, {"LeafFLo", kFreq, gLeaf, 600},
    {"LeafFHi", kFreq, gLeaf, 2500}, {"LeafRing", kFreq, gLeaf, 0.005f},
    {"DripRate", kRate, gDrip, 0}, {"DripGain", kGain, gDrip, 0},
    {"WindGain", kGain, gWind, 0}, {"WindFreq", kFreq, gWind, 400}, {"WindQ", kFreq, gWind, 0.8f},
    {"WindGust", kLin, gWind, 0.5f}, {"WindGustRate", kFreq, gWind, 0.1f}, {"WindLow", kGain, gWind, 0},
    {"GritGain", kGain, gGrit, 0}, {"GritRate", kRate, gGrit, 0},
    {"SurfGain", kGain, gSurf, 0},
    {"ThunderRate", kRate, gThunder, 0}, {"ThunderGain", kGain, gThunder, 0},
    {"HollowGain", kGain, gWind, 0}, {"SandEq", kLin, gBed, 0},
};

// Per-layer normalisation: a continuous layer at preset gain "0 dB" (and the calibration settings in
// render_previews --calib) measures about -20 LUFS solo. Impact layers are normalised at their
// calibration rate. Re-measure with tools/analyze_wavs.py after changing any DSP.
constexpr float kBedNorm = 0.25f;
constexpr float kDropNorm = 1.0f;
constexpr float kLeafNorm = 2.0f;
constexpr float kDripNorm = 1.0f;
constexpr float kWindNorm = 0.54f;
constexpr float kWindLowNorm = 0.55f;
constexpr float kGritNorm = 0.44f;
constexpr float kSurfNorm = 0.9f;
constexpr float kThunderNorm = 0.75f;
constexpr float kHollowNorm = 0.5f;
constexpr float kCrackNorm = 2.5f;   // near crack peaks at about the -6 dBFS limiter threshold
// Sandstorm sand hiss + grit: broad -2 dB bell at 3.2 kHz (long-listening harshness), x + (g - 1) * bp(x).
// Scaled by the SandEq param (1 in sandstorm, 0 elsewhere) so it morphs with the weather.
constexpr float kSandEqHz = 3200.0f, kSandEqQ = 0.6f, kSandEqCut = 0.79433f;   // 10^(-2/20)

constexpr float kLimThresh = 0.5f;   // -6 dBFS
constexpr float kMuffleMinHz = 700.0f;
constexpr float kMuffleMaxHz = 20000.0f;

}  // namespace

// ------------------------------------------------------------------ names
static const char* const kNames[(int)Weather::Count] = {
    "none", "light_rain", "heavy_storm", "sea_storm", "sandstorm", "forest_drizzle",
    "village_rain", "night_drizzle", "snow", "overcast", "dust"};

const char* weatherName(Weather w) {
    int i = (int)w;
    return (i >= 0 && i < (int)Weather::Count) ? kNames[i] : "?";
}

bool weatherFromName(const char* s, Weather* out) {
    if (!s || !out) return false;
    for (int i = 0; i < (int)Weather::Count; ++i) {
        const char* a = kNames[i];
        const char* b = s;
        while (*a && *b) {
            char c = *b;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c == '-' || c == ' ') c = '_';
            if (c != *a) break;
            ++a; ++b;
        }
        if (!*a && !*b) { *out = (Weather)i; return true; }
    }
    return false;
}

const char* WeatherSynth::paramName(int i) { return (i >= 0 && i < NumParams) ? kInfo[i].name : "?"; }

void WeatherSynth::debugSetParamsImmediate(const float* p) {
    std::memcpy(cur_, p, sizeof cur_);
    std::memcpy(from_, p, sizeof cur_);
    std::memcpy(to_, p, sizeof cur_);
    fadePos_ = fadeLen_ = 0.0f;
}

// ------------------------------------------------------------------ helpers
void WeatherSynth::Svf::set(float fc, float q, float fs) {
    fc = clampf(fc, 10.0f, 0.45f * fs);
    float g = std::tan(kPi * fc / fs);
    k = 1.0f / (q < 0.05f ? 0.05f : q);
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

void WeatherSynth::Gust::step(float dt, float rate, Rng& r) {
    rate = rate < 0.005f ? 0.005f : rate;
    timer -= dt;
    if (timer <= 0.0f) {
        float u = r.uni();
        target = 0.12f + 0.88f * std::pow(u, 0.9f);
        timer = (0.4f + 1.2f * r.uni()) / rate;
    }
    float a = 1.0f - std::exp(-dt * rate * 2.5f);
    s1 += (target - s1) * a;
    s2 += (s1 - s2) * a;
}

void WeatherSynth::ImpactLayer::spawn(Rng& r, float fs, int chunk, float gain, float fLo, float fHi,
                                      float ring, float bubbleProb, float tickBurst, float bubbleFreqScale) {
    Voice& v = this->v[nextVoice];
    nextVoice = (nextVoice + 1) % kVoices;   // round-robin: steals the oldest (by then ~-60 dB) voice
    float u = r.uni();
    float size = u * u;                      // mostly small drops, a few big ones
    float a = gain * (0.22f + 0.78f * size);
    float lf = std::log(fHi) + (std::log(fLo) - std::log(fHi)) * (0.55f * size + 0.45f * r.uni());
    float f = clampf(std::exp(lf), 60.0f, 0.42f * fs);
    float w = 2.0f * kPi * f / fs;
    float ringT = ring * (0.6f + 0.8f * r.uni()) * (0.8f + 0.6f * size);
    float rr = std::exp(-1.0f / (ringT * fs));
    v.c1 = 2.0f * rr * std::cos(w);
    v.c2 = rr * rr;
    // normalise resonator peak gain to ~1, then compensate for the short excitation burst
    v.norm = (1.0f - rr) * std::sqrt(1.0f - 2.0f * rr * std::cos(2.0f * w) + rr * rr) * 6.0f;
    v.y1 = v.y2 = 0.0f;
    v.tAmp = a;
    v.tMul = std::exp(-1.0f / (tickBurst * fs));
    float life = 7.0f * (ringT > tickBurst ? ringT : tickBurst);
    v.bAmp = 0.0f;
    v.bMul = 1.0f;
    v.ph = 0.0f;
    v.dph = 0.0f;
    v.dphInc = 0.0f;
    if (r.uni() < bubbleProb) {
        float fb = clampf(f * bubbleFreqScale * (0.8f + 0.4f * r.uni()), 200.0f, 0.3f * fs);
        float d = 0.13f * fb + 0.0072f * std::pow(fb, 1.5f);   // van den Doel bubble damping (1/s)
        float tau = 2.5f / d;
        v.bAmp = a * 0.55f;
        v.bMul = std::exp(-1.0f / (tau * fs));
        v.dph = fb / fs;
        v.dphInc = v.dph * (0.15f * d) / fs;                     // rising chirp
        if (7.0f * tau > life) life = 7.0f * tau;
    }
    float p = r.uni();                       // independent equal-power pan per drop
    v.gL = std::cos(p * 0.5f * kPi);
    v.gR = std::sin(p * 0.5f * kPi);
    v.life = (int32_t)(life * fs) + 1;
    v.delay = (int32_t)(r.uni() * (float)chunk);
}

void WeatherSynth::ImpactLayer::process(float* L, float* R, int n, Rng& r) {
    for (int k = 0; k < kVoices; ++k) {
        Voice& v = this->v[k];
        if (v.life <= 0) continue;
        int i = 0;
        if (v.delay > 0) {               // drop starts part-way through this chunk
            if (v.delay >= n) { v.delay -= n; continue; }
            i = v.delay;
            v.delay = 0;
        }
        float tAmp = v.tAmp, y1 = v.y1, y2 = v.y2, bAmp = v.bAmp, ph = v.ph, dph = v.dph;
        const float tMul = v.tMul, c1 = v.c1, c2 = v.c2, norm = v.norm, bMul = v.bMul, dInc = v.dphInc;
        const float gL = v.gL, gR = v.gR;
        int32_t life = v.life;
        if (bAmp > 0.0f) {
            for (; i < n && life > 0; ++i, --life) {
                float x = r.bi() * tAmp;
                tAmp *= tMul;
                float y = norm * x + c1 * y1 - c2 * y2;
                y2 = y1; y1 = y;
                float s = y + bAmp * sin2pi(ph);
                ph += dph; if (ph >= 1.0f) ph -= 1.0f;
                dph += dInc; if (dph > 0.45f) { dph = 0.45f; bAmp = 0.0f; }
                bAmp *= bMul;
                L[i] += s * gL; R[i] += s * gR;
            }
        } else {
            for (; i < n && life > 0; ++i, --life) {
                float x = r.bi() * tAmp;
                tAmp *= tMul;
                float y = norm * x + c1 * y1 - c2 * y2;
                y2 = y1; y1 = y;
                L[i] += y * gL; R[i] += y * gR;
            }
        }
        v.tAmp = tAmp; v.y1 = y1; v.y2 = y2; v.bAmp = bAmp; v.ph = ph; v.dph = dph; v.life = life;
    }
}

bool WeatherSynth::ImpactLayer::active() const {
    for (int k = 0; k < kVoices; ++k) if (v[k].life > 0) return true;
    return false;
}

// ------------------------------------------------------------------ presets
// Values at intensity 1.0. Gains in dB relative to the layer's "0 dB" (~ -20 LUFS solo); unset = off.
void WeatherSynth::presetFor(Weather w, float intensity, float* p) const {
    for (int i = 0; i < NumParams; ++i) p[i] = kInfo[i].def;
    const float OFF = -1000.0f;
    float g[NumParams];
    for (int i = 0; i < NumParams; ++i) g[i] = OFF;
    auto set = [&](Param k, float v) { if (kInfo[k].kind == kGain) g[k] = v; else p[k] = v; };

    switch (w) {
    case Weather::LightRain:
        set(BedGain, -9); set(BedHP, 700); set(BedLP, 7500); set(BedMod, 0.25f); set(BedGust, 0.1f);
        set(DropRate, 140); set(DropGain, -5); set(DropFLo, 600); set(DropFHi, 7500); set(DropRing, 0.0025f);
        set(DropBubble, 0.12f);
        set(DripRate, 0.5f); set(DripGain, -14);
        set(WindGain, -20); set(WindFreq, 380); set(WindQ, 0.8f); set(WindGust, 0.6f); set(WindGustRate, 0.1f);
        set(WindLow, -28);
        break;
    case Weather::HeavyStorm:
        set(BedGain, -3); set(BedHP, 260); set(BedLP, 9000); set(BedMod, 0.25f); set(BedGust, 0.55f);
        set(DropRate, 420); set(DropGain, -11); set(DropFLo, 1400); set(DropFHi, 6500); set(DropRing, 0.003f);
        set(DropBubble, 0.25f);
        set(DripRate, 1.5f); set(DripGain, -14);
        set(WindGain, -7); set(WindFreq, 480); set(WindQ, 1.6f); set(WindGust, 0.8f); set(WindGustRate, 0.16f);
        set(WindLow, -14);
        set(ThunderRate, 1.1f); set(ThunderGain, -2);
        break;
    case Weather::SeaStorm:
        set(BedGain, -5); set(BedHP, 300); set(BedLP, 8500); set(BedMod, 0.25f); set(BedGust, 0.6f);
        set(DropRate, 260); set(DropGain, -14); set(DropFLo, 1000); set(DropFHi, 5000); set(DropRing, 0.003f);
        set(DropBubble, 0.6f);
        set(WindGain, -6); set(WindFreq, 520); set(WindQ, 1.9f); set(WindGust, 0.85f); set(WindGustRate, 0.18f);
        set(WindLow, -13);
        set(SurfGain, -4);
        set(ThunderRate, 0.8f); set(ThunderGain, -3);
        break;
    case Weather::Sandstorm:
        set(BedGain, -9); set(BedHP, 1800); set(BedLP, 11000); set(BedMod, 0.2f); set(BedGust, 0.9f);
        set(WindGain, -3); set(WindFreq, 620); set(WindQ, 2.4f); set(WindGust, 0.9f); set(WindGustRate, 0.2f);
        set(WindLow, -12);
        set(GritGain, -6); set(GritRate, 2600); set(SandEq, 1);
        break;
    case Weather::ForestDrizzle:
        set(BedGain, -16); set(BedHP, 1000); set(BedLP, 6000); set(BedMod, 0.2f);
        set(LeafRate, 110); set(LeafGain, -10); set(LeafFLo, 650); set(LeafFHi, 2600); set(LeafRing, 0.006f);
        set(DripRate, 2.2f); set(DripGain, -12);
        set(WindGain, -22); set(WindFreq, 950); set(WindQ, 0.6f); set(WindGust, 0.5f); set(WindGustRate, 0.08f);
        set(WindLow, -34);
        break;
    case Weather::VillageRain:
        set(BedGain, -12); set(BedHP, 500); set(BedLP, 6500); set(BedMod, 0.2f);
        set(DropRate, 70); set(DropGain, -11); set(DropFLo, 1200); set(DropFHi, 5000); set(DropRing, 0.004f);
        set(DropBubble, 0.4f);
        set(LeafRate, 30); set(LeafGain, -14); set(LeafFLo, 380); set(LeafFHi, 1400); set(LeafRing, 0.008f);
        set(DripRate, 1.3f); set(DripGain, -10);
        set(WindGain, -27); set(WindFreq, 350); set(WindQ, 0.7f); set(WindGust, 0.4f); set(WindGustRate, 0.07f);
        break;
    case Weather::NightDrizzle:
        set(BedGain, -15); set(BedHP, 1100); set(BedLP, 7000); set(BedMod, 0.2f);
        set(DropRate, 60); set(DropGain, -11); set(DropFLo, 800); set(DropFHi, 8500); set(DropRing, 0.012f);
        set(DropBubble, 0.08f);
        set(DripRate, 0.5f); set(DripGain, -16);
        set(WindGain, -25); set(WindFreq, 330); set(WindQ, 0.7f); set(WindGust, 0.5f); set(WindGustRate, 0.06f);
        break;
    case Weather::Snow:
        // 0.8.1: airy hiss +2 dB plus a hollow mid wind layer = ~+3 LU overall, most of it 200-2500 Hz
        // then all layers lowered 3.3 dB (same hiss/wind balance) so the bed sits ~1.1 LU under the city-rain bed
        set(BedGain, -18.3f); set(BedHP, 3000); set(BedLP, 11000); set(BedMod, 0.3f); set(BedGust, 0.7f);
        set(WindGain, -16.3f); set(WindFreq, 300); set(WindQ, 0.55f); set(WindGust, 0.45f); set(WindGustRate, 0.05f);
        set(WindLow, -26.3f);
        set(HollowGain, -14.3f);
        break;
    case Weather::Overcast:
        set(WindGain, -18); set(WindFreq, 260); set(WindQ, 0.6f); set(WindGust, 0.5f); set(WindGustRate, 0.05f);
        set(WindLow, -24);
        break;
    case Weather::Dust:
        set(WindGain, -21); set(WindFreq, 850); set(WindQ, 1.3f); set(WindGust, 0.35f); set(WindGustRate, 0.07f);
        set(WindLow, -32);
        set(GritGain, -24); set(GritRate, 250);
        break;
    default:
        break;
    }
    intensity = clampf(intensity, 0.0f, 1.0f);
    float gi = std::pow(intensity, 0.8f);
    float ri = 0.3f + 0.7f * intensity;
    for (int i = 0; i < NumParams; ++i) {
        if (kInfo[i].kind == kGain) p[i] = (g[i] <= -200.0f) ? 0.0f : db(g[i]) * gi;
        else if (kInfo[i].kind == kRate) p[i] *= (i == ThunderRate ? intensity : ri);
    }
}

// ------------------------------------------------------------------ lifecycle
WeatherSynth::WeatherSynth(float sampleRate, uint32_t seed) {
    rng_.s = seed ? seed : 0x9E3779B9u;
    fs_ = sampleRate > 8000.0f ? sampleRate : 48000.0f;
    cmd_.store(0);
    serial_.store(0);
    fadeSec_.store(60.0f);
    duckTarget_.store(0.0f);
    duckTau_.store(0.35f);
    master_.store(1.0f);
    muffleTarget_.store(0.0f);
    muffleTau_.store(1.0f);
    shelterDetailTarget_.store(1.f);
    zoneTarget_.store(1.f);
    zoneTau_.store(1.5f);
    thunderReq_.store(0);
    thunderDist_.store(0.85f);
    thunderPan_.store(NAN);
    idle_.store(true);
    reset();
}

void WeatherSynth::setSampleRate(float sampleRate) {
    fs_ = sampleRate > 8000.0f ? sampleRate : 48000.0f;
    reset();
}

void WeatherSynth::reset() {
    uint32_t keep = rng_.s;
    std::memset(&bedPinkL_, 0, sizeof(Pink)); std::memset(&bedPinkR_, 0, sizeof(Pink));
    Svf* svfs[] = {&bedHpL_, &bedHpR_, &bedLpL_, &bedLpR_, &windBpL_, &windBpR_, &windBp2L_, &windBp2R_,
                   &windLpL_, &windLpR_, &gritHpL_, &gritHpR_, &gritLpL_, &gritLpR_, &surfLpL_, &surfLpR_,
                   &mufL_, &mufR_, &hollowL_, &hollowR_, &sandEqL_, &sandEqR_};
    for (Svf* s : svfs) { std::memset(s, 0, sizeof(Svf)); s->set(1000.0f, 0.7f, fs_); }
    mufL_.set(kMuffleMaxHz, 0.6f, fs_); mufR_.set(kMuffleMaxHz, 0.6f, fs_);
    std::memset(&drops_, 0, sizeof(drops_));
    std::memset(&leaves_, 0, sizeof(leaves_));
    std::memset(&drips_, 0, sizeof(drips_));
    std::memset(&roof_, 0, sizeof(roof_));
    std::memset(&eaves_, 0, sizeof(eaves_));
    coverRng_.s = keep ^ 0xA511E9B3u;
    if (!coverRng_.s) coverRng_.s = 1;
    std::memset(&windPinkL_, 0, sizeof(Pink)); std::memset(&windPinkR_, 0, sizeof(Pink));
    windBrownL_.y = windBrownR_.y = surfBL_.y = surfBR_.y = 0.0f;
    hollowPrev_ = 0.0f;
    Gust* gs[] = {&bedLfo_, &gust_, &gustR_, &flutter_, &hollowLfo_};
    for (Gust* g : gs) { g->target = g->s1 = g->s2 = 0.5f; g->timer = 0.0f; }
    std::memset(thunder_, 0, sizeof(thunder_));
    thunderCooldown_ = 8.0f;
    surfPh_[0] = 0.0f; surfPh_[1] = 0.45f;
    surfRate_[0] = 1.0f / 8.0f; surfRate_[1] = 1.0f / 9.5f;
    surfPrev_[0] = surfPrev_[1] = 0.0f;
    bedModPrev_ = 0.0f; gustPrevL_ = gustPrevR_ = 0.5f;
    dcxL_ = dcyL_ = dcxR_ = dcyR_ = 0.0f;
    presetFor(Weather::None, 0.0f, cur_);
    std::memcpy(from_, cur_, sizeof cur_);
    std::memcpy(to_, cur_, sizeof cur_);
    fadePos_ = fadeLen_ = 0.0f;
    lastCmd_ = cmd_.load();
    thunderSeen_ = thunderReq_.load();
    duck_ = duckTarget_.load();
    gain_ = master_.load();
    muffle_ = muffleTarget_.load();
    shelterDetail_ = shelterDetailTarget_.load();
    zoneGain_ = zoneTarget_.load();
    lim_ = 1.0f;
    rng_.s = keep ? keep : 0x9E3779B9u;
}

// ------------------------------------------------------------------ control (any thread)
void WeatherSynth::setWeather(Weather w, float intensity, float fadeSeconds) {
    uint32_t iq = (uint32_t)std::lrint(clampf(intensity, 0.0f, 1.0f) * 65535.0f);
    uint32_t fq = 0xFFFFu;                                  // "use default fade"
    if (fadeSeconds >= 0.0f) fq = (uint32_t)std::lrint(clampf(fadeSeconds, 0.0f, 6553.0f) * 10.0f);
    uint32_t wi = (uint32_t)w < (uint32_t)Weather::Count ? (uint32_t)w : 0u;
    // serial makes repeated identical commands distinguishable (the fade restarts)
    uint64_t serial = (uint64_t)((serial_.fetch_add(1, std::memory_order_relaxed) + 1u) & 0xFFFFFFu);
    cmd_.store((serial << 40) | ((uint64_t)wi << 32) | ((uint64_t)iq << 16) | fq, std::memory_order_release);
}
void WeatherSynth::setFadeSeconds(float s) { fadeSec_.store(clampf(s, 0.0f, 6553.0f)); }
void WeatherSynth::setDuck(float amount, float seconds) {
    duckTau_.store(clampf(seconds, 0.005f, 30.0f));
    duckTarget_.store(clampf(amount, 0.0f, 1.0f));
}
void WeatherSynth::setMasterGain(float g) { master_.store(std::isfinite(g) ? clampf(g, 0.0f, 4.0f) : 0.0f); }
void WeatherSynth::setMuffle(float amount, float seconds) {
    muffleTau_.store(clampf(seconds, 0.005f, 30.0f));
    muffleTarget_.store(clampf(amount, 0.0f, 1.0f));
}
void WeatherSynth::setShelterDetailGain(float g) {
    shelterDetailTarget_.store(std::isfinite(g) ? clampf(g, 0.f, 2.f) : 1.f);
}
void WeatherSynth::setZoneGain(float g, float seconds) {
    zoneTau_.store(clampf(std::isfinite(seconds) ? seconds : 1.5f, 0.01f, 30.0f));
    zoneTarget_.store(std::isfinite(g) ? clampf(g, 0.25f, 4.0f) : 1.0f);
}
void WeatherSynth::triggerThunder(float d, float pan) {
    thunderDist_.store(clampf(d, 0.0f, 1.0f));
    thunderPan_.store(std::isfinite(pan) ? clampf(pan, -1.0f, 1.0f) : NAN);
    thunderReq_.fetch_add(1, std::memory_order_release);
}

// ------------------------------------------------------------------ audio thread
void WeatherSynth::pollControls() {
    uint64_t c = cmd_.load(std::memory_order_acquire);
    if (c != lastCmd_) {
        lastCmd_ = c;
        int w = (int)((c >> 32) & 0xFF);
        if (w >= (int)Weather::Count) w = 0;
        float inten = (float)((c >> 16) & 0xFFFF) * (1.0f / 65535.0f);
        uint32_t fq = (uint32_t)(c & 0xFFFF);
        float fade = fq == 0xFFFFu ? fadeSec_.load(std::memory_order_relaxed) : (float)fq * 0.1f;
        retarget((Weather)w, inten, fade);
    }
    uint32_t t = thunderReq_.load(std::memory_order_acquire);
    if (t != thunderSeen_) {
        thunderSeen_ = t;
        startThunder(thunderDist_.load(std::memory_order_relaxed), thunderPan_.load(std::memory_order_relaxed));
    }
}

void WeatherSynth::retarget(Weather w, float intensity, float fadeSec) {
    std::memcpy(from_, cur_, sizeof cur_);
    presetFor(w, intensity, to_);
    // A layer that is silent on one side of the morph should not sweep its filters/pitches:
    // copy its shape parameters from the audible side (gains and rates still morph).
    for (int g = 0; g < gCount; ++g) {
        float gf = 0.0f, gt = 0.0f;
        for (int i = 0; i < NumParams; ++i)
            if (kInfo[i].group == g && kInfo[i].kind == kGain) { gf += from_[i]; gt += to_[i]; }
        for (int i = 0; i < NumParams; ++i) {
            if (kInfo[i].group != g || kInfo[i].kind == kGain || kInfo[i].kind == kRate) continue;
            if (gf < 1e-6f) from_[i] = cur_[i] = to_[i];
            else if (gt < 1e-6f) to_[i] = from_[i];
        }
    }
    fadeLen_ = fadeSec;
    fadePos_ = 0.0f;
    if (fadeLen_ <= 0.0f) std::memcpy(cur_, to_, sizeof cur_);
}

void WeatherSynth::advanceFade(int n) {
    if (fadePos_ >= fadeLen_) return;
    fadePos_ += (float)n / fs_;
    float t = fadeLen_ > 0.0f ? smoothstep(fadePos_ / fadeLen_) : 1.0f;
    for (int i = 0; i < NumParams; ++i) {
        float a = from_[i], b = to_[i];
        switch (kInfo[i].kind) {
        case kGain:
            // both audible: constant dB/s glide; from/to silence: linear amplitude (with the smoothstep
            // this spreads the audible rise over the whole fade instead of front-loading it)
            cur_[i] = (a > 1e-5f && b > 1e-5f) ? a * std::pow(b / a, t) : a + (b - a) * t;
            break;
        case kFreq: cur_[i] = (a > 0.0f && b > 0.0f) ? a * std::pow(b / a, t) : a + (b - a) * t; break;
        default: cur_[i] = a + (b - a) * t; break;
        }
    }
    if (fadePos_ >= fadeLen_) std::memcpy(cur_, to_, sizeof cur_);
}

void WeatherSynth::startThunder(float d, float pan) {
    ThunderVoice* T = nullptr;
    for (int i = 0; i < kThunderVoices; ++i) if (!thunder_[i].active) { T = &thunder_[i]; break; }
    if (!T) return;  // all busy: drop the request rather than cutting a roll (would click)
    std::memset(T, 0, sizeof *T);
    d = clampf(d, 0.0f, 1.0f);
    Rng& r = rng_;
    T->nb = 3 + (int)(r.uni() * 4.0f);
    if (T->nb > 6) T->nb = 6;
    float spread = 0.6f + 2.4f * d;
    float maxEnd = 0.0f;
    for (int k = 0; k < T->nb; ++k) {
        float on = (k == 0) ? 0.0f : r.uni() * spread;
        float atk = (0.04f + 0.5f * d) * (0.5f + r.uni());
        float dec = (0.5f + 1.8f * d) * (0.6f + 0.8f * r.uni());
        T->on[k] = on * fs_;
        T->amp[k] = (k == 0) ? 1.0f : 0.35f + 0.65f * r.uni();
        T->atkC[k] = 1.0f - std::exp(-1.0f / (atk * fs_));
        T->decM[k] = std::exp(-1.0f / (dec * fs_));
        T->dec[k] = 1.0f;
        float end = on + 3.0f * atk + 8.0f * dec;   // envelope < -70 dB by then
        if (end > maxEnd) maxEnd = end;
    }
    if (maxEnd > 20.0f) maxEnd = 20.0f;
    T->len = (int32_t)(maxEnd * fs_);
    T->rel = (int32_t)(0.4f * fs_);                 // final release ramp: never ends with a step
    T->fc = 1200.0f - 900.0f * d;
    T->fcEnd = 85.0f;
    T->fcCoef = 1.2f;  // seconds
    float g = cur_[ThunderGain] > 0.0f ? cur_[ThunderGain] : db(-3.0f);
    T->gain = g * (1.25f - 0.6f * d) * kThunderNorm;
    // from the strike's side when known (distant rolls spread wider across the sky), else anywhere
    float p = std::isfinite(pan) ? 0.5f + (0.42f - 0.12f * d) * pan + 0.06f * r.bi() : 0.15f + 0.7f * r.uni();
    p = clampf(p, 0.05f, 0.95f);
    T->panL = std::cos(p * 0.5f * kPi) * 1.2f;
    T->panR = std::sin(p * 0.5f * kPi) * 1.2f;
    // Crack/clap: only strikes nearer than d = 0.5 (~1.15 km in game terms); strength and brightness fall
    // with distance, so near = sharp broadband crack then rumble, far = rumble only.
    const float nearAmt = d < 0.5f ? 1.0f - d / 0.5f : 0.0f;
    T->crack = nearAmt * std::sqrt(nearAmt) * kCrackNorm;
    if (T->crack > 0.0f) {
        // per-strike variation (once per strike, not per sample): +-1.5 dB level, +-6% brightness, +-12% echo timing
        T->crack *= db(1.5f * r.bi());
        const float cVar = 1.0f + 0.06f * r.bi(), tVar = 1.0f + 0.12f * r.bi();
        const float onC[4] = {0.0f, (0.012f + 0.03f * r.uni()) * tVar, (0.09f + 0.07f * r.uni()) * tVar, (0.21f + 0.12f * r.uni()) * tVar};
        const float ampC[4] = {1.0f, 0.45f + 0.3f * r.uni(), 0.4f, 0.22f};
        float cEnd = 0.0f;
        for (int k = 0; k < 4; ++k) {
            float atk = (k < 2 ? 0.0004f + 0.004f * d : 0.003f);       // near: ~0.5 ms leading edge
            float dec = (k < 2 ? 0.03f + 0.06f * d : 0.07f) * (0.8f + 0.4f * r.uni());
            T->cOn[k] = onC[k] * fs_;
            T->cAmp[k] = ampC[k];
            T->cAtkC[k] = 1.0f - std::exp(-1.0f / (atk * fs_));
            T->cDecM[k] = std::exp(-1.0f / (dec * fs_));
            T->cDec[k] = 1.0f;
            float end = onC[k] + 9.0f * dec;
            if (end > cEnd) cEnd = end;
        }
        T->crackLen = (int32_t)(cEnd * fs_);
        float cf = (6500.0f - 7000.0f * d) * cVar;
        T->crHp.set(150.0f, 0.6f, fs_);
        T->crLp.set(cf, 0.6f, fs_);
        T->slapLp.set(0.4f * cf, 0.6f, fs_);
    }
    T->lpL.set(T->fc, 0.8f, fs_); T->lpR.set(T->fc, 0.8f, fs_);
    T->subL.set(55.0f, 0.7f, fs_); T->subR.set(55.0f, 0.7f, fs_);
    T->active = true;
    thunderCooldown_ = 12.0f;
}

void WeatherSynth::discardTransientEvents() {
    thunderSeen_ = thunderReq_.load(std::memory_order_acquire);
    ImpactLayer* impacts[] = {&drops_, &leaves_, &drips_, &roof_, &eaves_};
    for (auto* layer : impacts) for (auto& voice : layer->v) voice.life = 0;
    for (auto& voice : thunder_) voice.active = false;
}

void WeatherSynth::render(float* out, uint32_t frames) {
    const unsigned csr = _mm_getcsr();
    _mm_setcsr(csr | 0x8040);  // FTZ | DAZ: no denormal stalls in decaying filters
    while (frames > 0) {
        int n = frames > (uint32_t)kChunk ? kChunk : (int)frames;
        pollControls();
        advanceFade(n);
        processChunk(out, n);
        out += 2 * n;
        frames -= (uint32_t)n;
    }
    _mm_setcsr(csr);
}

void WeatherSynth::processChunk(float* out, int n) {
    const float fs = fs_;
    const float dt = (float)n / fs;
    const float* P = cur_;
    Rng& r = rng_;

    const float gTarget = master_.load(std::memory_order_relaxed);
    const float dTarget = duckTarget_.load(std::memory_order_relaxed);
    const float detailTarget = shelterDetailTarget_.load(std::memory_order_relaxed);
    const double detailC = 1.0 - std::exp(-1.0 / (0.08 * fs));
    const float gC = 1.0f - std::exp(-1.0f / (0.08f * fs));
    const float zTarget = zoneTarget_.load(std::memory_order_relaxed);
    const float zC = 1.0f - std::exp(-1.0f / (zoneTau_.load(std::memory_order_relaxed) * fs));
    const float dC = 1.0f - std::exp(-1.0f / (duckTau_.load(std::memory_order_relaxed) * fs));

    bool thunderOn = false;
    for (int i = 0; i < kThunderVoices; ++i) thunderOn = thunderOn || thunder_[i].active;
    const bool fading = fadePos_ < fadeLen_;
    const bool anyLayer = P[BedGain] > 0 || P[DropGain] > 0 || P[LeafGain] > 0 || P[DripGain] > 0 ||
                          P[WindGain] > 0 || P[WindLow] > 0 || P[GritGain] > 0 || P[SurfGain] > 0 || P[HollowGain] > 0;
    const bool tails = thunderOn || drops_.active() || leaves_.active() || drips_.active() ||
                       roof_.active() || eaves_.active();
    idle_.store(!anyLayer && !tails && !fading, std::memory_order_relaxed);

    // Fully muted (paused, ducked to 0, master 0): skip synthesis; fades keep advancing in render().
    if (gain_ * (1.0f - duck_) < 1e-6f && gTarget * (1.0f - dTarget) < 1e-6f) {
        gain_ = gTarget; duck_ = dTarget; shelterDetail_ = detailTarget; zoneGain_ = zTarget;
        // A roll/delayed impact that becomes inaudible belongs to the past.
        // Do not freeze it through a cutscene/menu and replay it when sound returns.
        if (tails) {
            ImpactLayer* impacts[] = {&drops_, &leaves_, &drips_, &roof_, &eaves_};
            for (auto* layer : impacts) for (auto& voice : layer->v) voice.life = 0;
            for (auto& voice : thunder_) voice.active = false;
        }
        std::memset(out, 0, sizeof(float) * 2 * n);
        return;
    }
    if (!anyLayer && !tails) {
        zoneGain_ = zTarget;
        for (int i = 0; i < n; ++i) {
            gain_ += (gTarget - gain_) * gC; duck_ += (dTarget - duck_) * dC;
            shelterDetail_ += (detailTarget - shelterDetail_) * detailC;
            if (std::fabs(detailTarget - shelterDetail_) < 1e-6) shelterDetail_ = detailTarget;
        }
        dcxL_ = dcyL_ = dcxR_ = dcyR_ = 0.0f;
        std::memset(out, 0, sizeof(float) * 2 * n);
        return;
    }

    float* L = bufL_;
    float* R = bufR_;
    std::memset(L, 0, sizeof(float) * n);
    std::memset(R, 0, sizeof(float) * n);

    // ---- shared gust state (wind, rain sheets, grit) ----
    const float gustRate = P[WindGustRate];
    gust_.step(dt, gustRate, r);
    gustR_.step(dt, gustRate * 1.13f, r);
    flutter_.step(dt, gustRate * 6.0f, r);
    float fl = (flutter_.s2 - 0.5f) * 0.25f;
    float gL1 = clampf(0.75f * gust_.s2 + 0.25f * gustR_.s2 + fl, 0.0f, 1.2f);
    float gR1 = clampf(0.25f * gust_.s2 + 0.75f * gustR_.s2 + fl, 0.0f, 1.2f);
    float gL0 = gustPrevL_, gR0 = gustPrevR_;
    gustPrevL_ = gL1; gustPrevR_ = gR1;
    const float inv = 1.0f / (float)n;
    // Sandstorm: bed hiss and grit are summed into a side buffer that gets one 3.2 kHz bell (see kSandEq*).
    const float sandEq = P[SandEq];
    float sandL[kChunk], sandR[kChunk];
    float* HL = L;
    float* HR = R;
    if (sandEq > 0.0f) {
        std::memset(sandL, 0, sizeof(float) * n); std::memset(sandR, 0, sizeof(float) * n);
        HL = sandL; HR = sandR;
    }

    // ---- rain bed ----
    if (P[BedGain] > 0.0f) {
        bedLfo_.step(dt, 0.07f, r);
        float m = 1.0f + P[BedMod] * (bedLfo_.s2 - 0.5f) * 2.0f;
        float gb = (1.0f - P[BedGust]) + P[BedGust] * 1.6f * 0.5f * (gL1 + gR1);
        float target = P[BedGain] * kBedNorm * m * gb;
        float g0 = bedModPrev_, gStep = (target - g0) * inv;
        bedModPrev_ = target;
        bedHpL_.set(P[BedHP], 0.6f, fs); bedHpR_.set(P[BedHP], 0.6f, fs);
        bedLpL_.set(P[BedLP], 0.6f, fs); bedLpR_.set(P[BedLP], 0.6f, fs);
        for (int i = 0; i < n; ++i) {
            float g = g0 + gStep * (float)(i + 1);
            HL[i] += bedLpL_.lp(bedHpL_.hp(bedPinkL_.tick(r.bi()))) * g;
            HR[i] += bedLpR_.lp(bedHpR_.hp(bedPinkR_.tick(r.bi()))) * g;
        }
    } else {
        bedModPrev_ = 0.0f;
    }

    // ---- impacts ----
    if (P[DropGain] > 0.0f && P[DropRate] > 0.0f) {
        int k = poisson(r, P[DropRate] * dt);
        for (int j = 0; j < k; ++j)
            // rain on hard ground is a dry broadband tick: a very short ring and no bubble tones
            // (the resonant rings + Minnaert bubbles sounded like a pot of boiling water)
            drops_.spawn(r, fs, n, P[DropGain] * kDropNorm, P[DropFLo], P[DropFHi], std::fmin(P[DropRing], 0.0007f),
                         0.0f, 0.00025f, 0.35f);
    }
    if (P[LeafGain] > 0.0f && P[LeafRate] > 0.0f) {
        int k = poisson(r, P[LeafRate] * dt);
        for (int j = 0; j < k; ++j)
            leaves_.spawn(r, fs, n, P[LeafGain] * kLeafNorm, P[LeafFLo], P[LeafFHi], P[LeafRing], 0.0f, 0.0004f,
                          1.0f);
    }
    if (P[DripGain] > 0.0f && P[DripRate] > 0.0f) {
        int k = poisson(r, P[DripRate] * dt);
        for (int j = 0; j < k; ++j)
            drips_.spawn(r, fs, n, P[DripGain] * kDripNorm, 1400.0f, 4200.0f, 0.0016f, 0.0f, 0.0006f, 0.9f);   // soft "tap", no bloop
    }
    drops_.process(L, R, n, r);
    leaves_.process(L, R, n, r);
    drips_.process(L, R, n, r);

    // ---- wind ----
    if (P[WindGain] > 0.0f || P[WindLow] > 0.0f || P[HollowGain] > 0.0f) {
        // Hollow mid wind (snow): the wind's pink noise through a low-Q band-pass whose centre drifts
        // ~350-650 Hz over tens of seconds (random targets, never periodic); Q < 1 keeps it breathy, no whistle.
        float h0 = hollowPrev_, hs = 0.0f;
        const bool hollow = P[HollowGain] > 0.0f;
        if (hollow) {
            hollowLfo_.step(dt, 0.035f, r);
            const float m = hollowLfo_.s2;                       // ~0.12 .. 1, smooth
            const float fc = 320.0f + 340.0f * m;
            hollowL_.set(fc, 0.9f, fs); hollowR_.set(fc * 1.09f, 0.9f, fs);
            const float target = P[HollowGain] * kHollowNorm * (0.7f + 0.3f * m) * (0.85f + 0.15f * 0.5f * (gL1 + gR1));
            hs = (target - h0) * inv;
            hollowPrev_ = target;
        } else {
            hollowPrev_ = 0.0f;
        }
        const float depth = P[WindGust];
        auto env = [&](float g) { return (1.0f - depth) + depth * g * 1.67f; };
        float eL0 = env(gL0), eL1 = env(gL1), eR0 = env(gR0), eR1 = env(gR1);
        float fcL = P[WindFreq] * (0.65f + 0.7f * gL1), fcR = P[WindFreq] * (0.65f + 0.7f * gR1);
        windBpL_.set(fcL, P[WindQ], fs); windBpR_.set(fcR, P[WindQ], fs);
        windBp2L_.set(fcL * 2.3f, P[WindQ] * 1.6f, fs); windBp2R_.set(fcR * 2.3f, P[WindQ] * 1.6f, fs);
        windLpL_.set(60.0f + 220.0f * gL1, 0.7f, fs); windLpR_.set(60.0f + 220.0f * gR1, 0.7f, fs);
        const float wg = P[WindGain] * kWindNorm, lg = P[WindLow] * kWindLowNorm;
        const float sL = (eL1 - eL0) * inv, sR = (eR1 - eR0) * inv;
        const float q2 = P[WindQ] > 1.2f ? 0.35f : 0.2f;
        for (int i = 0; i < n; ++i) {
            float eL = eL0 + sL * (float)(i + 1), eR = eR0 + sR * (float)(i + 1);
            float pl = windPinkL_.tick(r.bi()), pr = windPinkR_.tick(r.bi());
            float wl = windBpL_.bpn(pl) + q2 * windBp2L_.bpn(pl);
            float wr = windBpR_.bpn(pr) + q2 * windBp2R_.bpn(pr);
            float rl = windLpL_.lp(windBrownL_.tick(r.bi()));
            float rr = windLpR_.lp(windBrownR_.tick(r.bi()));
            L[i] += (wl * wg + rl * lg * eL) * eL;
            R[i] += (wr * wg + rr * lg * eR) * eR;
            if (hollow) {
                const float h = h0 + hs * (float)(i + 1);
                L[i] += hollowL_.bpn(pl) * h;
                R[i] += hollowR_.bpn(pr) * h;
            }
        }
    } else {
        hollowPrev_ = 0.0f;
    }

    // ---- grit (sand / dust particles) ----
    if (P[GritGain] > 0.0f && P[GritRate] > 0.0f) {
        float p = clampf(P[GritRate] / fs, 0.0f, 0.5f);
        gritHpL_.set(2800.0f, 0.7f, fs); gritHpR_.set(2800.0f, 0.7f, fs);
        gritLpL_.set(11000.0f, 0.7f, fs); gritLpR_.set(11000.0f, 0.7f, fs);
        auto genv = [](float g) { float e = 0.2f + 2.0f * g * g; return e > 2.4f ? 2.4f : e; };
        float a0 = genv(0.5f * (gL0 + gR0)), a1 = genv(0.5f * (gL1 + gR1));
        float norm = P[GritGain] * kGritNorm / std::sqrt(p > 1e-4f ? p : 1e-4f) * 0.25f;
        float st = (a1 - a0) * inv;
        for (int i = 0; i < n; ++i) {
            float e = (a0 + st * (float)(i + 1)) * norm;
            float xl = 0.0f, xr = 0.0f;
            if (r.uni() < p) { float u = r.uni(); xl = (r.u32() & 1 ? 1.0f : -1.0f) * (0.2f + 0.8f * u * u); }
            if (r.uni() < p) { float u = r.uni(); xr = (r.u32() & 1 ? 1.0f : -1.0f) * (0.2f + 0.8f * u * u); }
            HL[i] += gritLpL_.lp(gritHpL_.hp(xl)) * e;
            HR[i] += gritLpR_.lp(gritHpR_.hp(xr)) * e;
        }
    }
    if (sandEq > 0.0f) {
        const float c = (kSandEqCut - 1.0f) * sandEq;
        sandEqL_.set(kSandEqHz, kSandEqQ, fs); sandEqR_.set(kSandEqHz, kSandEqQ, fs);
        for (int i = 0; i < n; ++i) {
            L[i] += sandL[i] + c * sandEqL_.bpn(sandL[i]);
            R[i] += sandR[i] + c * sandEqR_.bpn(sandR[i]);
        }
    }

    // ---- surf ----
    if (P[SurfGain] > 0.0f) {
        float w1[2];
        for (int c = 0; c < 2; ++c) {
            surfPh_[c] += dt * surfRate_[c];
            if (surfPh_[c] >= 1.0f) {
                surfPh_[c] -= 1.0f;
                surfRate_[c] = 1.0f / (6.0f + 5.0f * r.uni());
            }
            float ph = surfPh_[c];
            float shape = ph < 0.3f ? smoothstep(ph / 0.3f) : std::exp(-(ph - 0.3f) * 4.5f);
            w1[c] = 0.18f + 0.82f * shape;
        }
        surfLpL_.set(250.0f + 2200.0f * w1[0] * w1[0], 0.6f, fs);
        surfLpR_.set(250.0f + 2200.0f * w1[1] * w1[1], 0.6f, fs);
        float g = P[SurfGain] * kSurfNorm;
        float a0 = surfPrev_[0], b0 = surfPrev_[1];
        float a1 = std::pow(w1[0], 1.3f), b1 = std::pow(w1[1], 1.3f);
        surfPrev_[0] = a1; surfPrev_[1] = b1;
        float sa = (a1 - a0) * inv, sb = (b1 - b0) * inv;
        for (int i = 0; i < n; ++i) {
            float wl = 0.8f * surfBL_.tick(r.bi()) + 0.35f * r.bi();
            float wr = 0.8f * surfBR_.tick(r.bi()) + 0.35f * r.bi();
            L[i] += surfLpL_.lp(wl) * g * (a0 + sa * (float)(i + 1));
            R[i] += surfLpR_.lp(wr) * g * (b0 + sb * (float)(i + 1));
        }
    }

    // ---- thunder ----
    thunderCooldown_ -= dt;
    if (P[ThunderRate] > 0.0f && P[ThunderGain] > 0.0f && thunderCooldown_ <= 0.0f &&
        r.uni() < P[ThunderRate] / 60.0f * dt)
        startThunder(0.55f + 0.45f * r.uni());
    for (int v = 0; v < kThunderVoices; ++v) {
        ThunderVoice& T = thunder_[v];
        if (!T.active) continue;
        T.fc = T.fcEnd + (T.fc - T.fcEnd) * std::exp(-dt / T.fcCoef);
        T.lpL.set(T.fc, 0.8f, fs); T.lpR.set(T.fc, 0.8f, fs);
        const float invRel = 1.0f / (float)(T.rel > 0 ? T.rel : 1);
        for (int i = 0; i < n; ++i) {
            float e = 0.0f;
            for (int k = 0; k < T.nb; ++k) {
                if ((float)T.t < T.on[k]) continue;
                T.atk[k] += (1.0f - T.atk[k]) * T.atkC[k];
                T.dec[k] *= T.decM[k];
                e += T.amp[k] * T.atk[k] * T.dec[k];
            }
            int32_t left = T.len - T.t;
            if (left < T.rel) e *= (float)left * invRel;
            float c = r.bi();
            float bl = T.bl.tick(0.6f * c + 0.8f * r.bi());
            float br = T.br.tick(0.6f * c + 0.8f * r.bi());
            float bc = T.bc.tick(r.bi());
            float sl = T.lpL.lp(bl) + 0.9f * T.subL.lp(bc);
            float sr = T.lpR.lp(br) + 0.9f * T.subR.lp(bc);
            float cd = 0.0f, cs = 0.0f;
            if (T.crack > 0.0f) {
                if (T.t < T.crackLen) {
                    float ed = 0.0f, es = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        if ((float)T.t < T.cOn[k]) continue;
                        T.cAtk[k] += (1.0f - T.cAtk[k]) * T.cAtkC[k];
                        T.cDec[k] *= T.cDecM[k];
                        (k < 2 ? ed : es) += T.cAmp[k] * T.cAtk[k] * T.cDec[k];
                    }
                    float fade = T.crackLen - T.t < 480 ? (float)(T.crackLen - T.t) * (1.0f / 480.0f) : 1.0f;
                    cd = T.crHp.hp(T.crLp.lp(r.bi())) * ed * T.crack * fade;
                    cs = T.slapLp.lp(r.bi()) * es * T.crack * fade;
                } else {
                    T.crack = 0.0f;
                }
            }
            L[i] += (sl * e + cd) * T.gain * T.panL + cs * T.gain * T.panR;
            R[i] += (sr * e + cd) * T.gain * T.panR + cs * T.gain * T.panL;
            if (++T.t >= T.len) { T.active = false; break; }
        }
    }

    // ---- output: DC block, occlusion LP, gain/duck smoothing, peak limiter, soft clip ----
    {
        float mt = muffleTarget_.load(std::memory_order_relaxed);
        float mC = 1.0f - std::exp(-dt / muffleTau_.load(std::memory_order_relaxed));
        muffle_ += (mt - muffle_) * mC;
        if (std::fabs(mt - muffle_) < 1e-4f) muffle_ = mt;
        float fc = kMuffleMaxHz * std::pow(kMuffleMinHz / kMuffleMaxHz, muffle_);
        mufL_.set(fc, 0.6f, fs); mufR_.set(fc, 0.6f, fs);
    }
    const float mufGain = 1.0f - 0.6f * muffle_;
    // Local rain on the shelter stays distinct from the low-passed outdoor ambience.
    // Impact energy identifies rain (including leaf drizzle); snow/sand have no rain impacts.
    // Follow the morphed gains, so clearing weather also stops the roof sound naturally.
    const float rain = clampf((P[DropRate] * P[DropGain] + P[LeafRate] * P[LeafGain]) / 120.f, 0.f, 1.f);
    float localL[kChunk] = {}, localR[kChunk] = {};
    if (rain > 0.f && muffle_ > 0.f) {
        int taps = poisson(coverRng_, (45.f + 130.f * rain) * dt);
        for (int j = 0; j < taps; ++j)
            roof_.spawn(coverRng_, fs, n, 0.18f * rain, 450.f, 1800.f, 0.002f, 0.f, 0.0005f, 1.f);
        int drips = poisson(coverRng_, (1.f + 4.f * rain) * dt);
        for (int j = 0; j < drips; ++j)
            eaves_.spawn(coverRng_, fs, n, 0.32f * rain, 1000.f, 3300.f, 0.0016f, 0.f, 0.0006f, 1.f);
    }
    roof_.process(localL, localR, n, coverRng_);
    eaves_.process(localL, localR, n, coverRng_);
    const float Rdc = 1.0f - 2.0f * kPi * 15.0f / fs;
    const float relC = 1.0f - std::exp(-1.0f / (0.25f * fs));
    for (int i = 0; i < n; ++i) {
        gain_ += (gTarget - gain_) * gC;
        duck_ += (dTarget - duck_) * dC;
        // Float smoothing can stall just short of full duck, leaking quiet rain in menus.
        if (dTarget == 1.f && duck_ > 0.9999f) duck_ = 1.f;
        zoneGain_ += (zTarget - zoneGain_) * zC;
        float g = gain_ * (1.0f - duck_) * mufGain * zoneGain_;
        float yl = L[i] - dcxL_ + Rdc * dcyL_; dcxL_ = L[i]; dcyL_ = yl;
        float yr = R[i] - dcxR_ + Rdc * dcyR_; dcxR_ = R[i]; dcyR_ = yr;
        shelterDetail_ += (detailTarget - shelterDetail_) * detailC;
        if (std::fabs(detailTarget - shelterDetail_) < 1e-6) shelterDetail_ = detailTarget;
        const float localGain = gain_ * (1.0f - duck_) * muffle_ * (float)shelterDetail_;
        float ol = mufL_.lp(yl) * g + localL[i] * localGain;
        float orr = mufR_.lp(yr) * g + localR[i] * localGain;
        float pk = std::fabs(ol) > std::fabs(orr) ? std::fabs(ol) : std::fabs(orr);
        if (pk * lim_ > kLimThresh) lim_ = kLimThresh / pk;
        else lim_ += (1.0f - lim_) * relC;
        ol *= lim_; orr *= lim_;
        float al = std::fabs(ol), ar = std::fabs(orr);   // safety net only (limiter keeps |x| <= 0.5)
        if (al > 0.7f) ol = std::copysign(0.7f + 0.27f * std::tanh((al - 0.7f) / 0.27f), ol);
        if (ar > 0.7f) orr = std::copysign(0.7f + 0.27f * std::tanh((ar - 0.7f) / 0.27f), orr);
        out[2 * i] = ol;
        out[2 * i + 1] = orr;
    }
}

}  // namespace wxa
