// NieRWeather - the weather alert ring: an incoming-call style chirp, three rings of two quick tones (G6 then D6),
// with a soft click of static as the line opens, band-limited like a small radio speaker. Header-only so the
// offline test can render exactly what the game plays.
#pragma once
#include <cmath>
#include <cstdint>

namespace nw {

struct AlertRing {
    static constexpr float kOpen = 0.03f;    // static click
    static constexpr float kRing = 0.40f;    // one ring: tone A, gap, tone B, pause
    static constexpr float kBeep = 0.065f, kGap = 0.025f;
    static constexpr float kToneA = 1568.f, kToneB = 1175.f;
    static constexpr int kRings = 3;
    static constexpr float Length() { return kOpen + kRings * kRing; }

    int pos = -1;   // sample position, -1 = silent
    float gain = 0.f, hp = 0.f, hpX = 0.f, lp = 0.f;
    uint32_t rng = 0x2468ACE1u;

    void Start(float g) { pos = 0; gain = g; }
    bool Active() const { return pos >= 0; }
    void Discard() { pos = -1; gain = hp = hpX = lp = 0.f; }

    // adds the ring to interleaved stereo
    void Mix(float* out, uint32_t frames, float fs) {
        if (pos < 0) return;
        const float kTwoPi = 6.2831853f;
        const float hpC = std::exp(-kTwoPi * 380.f / fs), lpC = 1.f - std::exp(-kTwoPi * 3800.f / fs);
        const float level = 0.16f * gain;
        for (uint32_t f = 0; f < frames; ++f, ++pos) {
            float t = pos / fs;
            if (t >= Length()) { pos = -1; break; }
            float x = 0.f;
            if (t < kOpen) {
                rng = rng * 1664525u + 1013904223u;
                x = ((rng >> 9) * (1.f / 4194304.f) - 1.f) * 0.35f * (1.f - t / kOpen);
            } else {
                float r = std::fmod(t - kOpen, kRing);
                float freq = 0.f, local = 0.f;
                if (r < kBeep) { freq = kToneA; local = r; }
                else if (r >= kBeep + kGap && r < 2.f * kBeep + kGap) { freq = kToneB; local = r - kBeep - kGap; }
                if (freq > 0.f) {
                    float env = std::fmin(1.f, local / 0.003f) * std::fmin(1.f, (kBeep - local) / 0.010f);
                    float ph = kTwoPi * freq * t;
                    x = (std::sin(ph) + 0.22f * std::sin(3.f * ph)) * env;
                }
            }
            float h = hpC * (hp + x - hpX);   // radio band: one-pole high-pass, then low-pass
            hpX = x; hp = h;
            lp += (h - lp) * lpC;
            float y = lp * level;
            out[2 * f] += y;
            out[2 * f + 1] += y;
        }
    }
};

}  // namespace nw
