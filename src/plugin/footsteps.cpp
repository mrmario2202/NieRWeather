#include "footsteps.h"
#include <cmath>
#include <cstring>

namespace nw {

static FootstepSynth* g_steps = nullptr;
FootstepSynth* Footsteps() { return g_steps; }
void FootstepsInit(float sampleRate) { if (!g_steps) g_steps = new FootstepSynth(sampleRate); }

FootstepSynth::FootstepSynth(float sampleRate) : fs_(sampleRate), rng_(0x6C8E9CF5u) {
    memset(v_, 0, sizeof(v_));
    memset(queue_, 0, sizeof(queue_));
}

float FootstepSynth::Uni() { rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5; return (rng_ >> 8) * (1.f / 16777216.f); }
float FootstepSynth::Bi() { return Uni() * 2.f - 1.f; }

void FootstepSynth::Trigger(StepKind kind, float gain, float pan, bool heavy) {
    uint32_t h = head_.load(std::memory_order_relaxed);
    if (h - tail_.load(std::memory_order_acquire) >= (uint32_t)kQueue) return;   // full: drop
    queue_[h % kQueue] = Event{(uint8_t)kind, (uint8_t)(heavy ? 1 : 0), gain, pan};
    head_.store(h + 1, std::memory_order_release);
}

void FootstepSynth::Start(const Event& e) {
    // steal the oldest voice if all are busy
    int idx = 0;
    int32_t best = -1;
    for (int i = 0; i < kVoices; ++i) {
        if (!v_[i].active) { idx = i; best = INT32_MAX; break; }
        if (v_[i].t > best) { best = v_[i].t; idx = i; }
    }
    Voice& v = v_[idx];
    memset(&v, 0, sizeof(v));
    v.active = true;
    v.kind = e.kind;
    v.heavy = e.heavy;
    float pan = e.pan < -1.f ? -1.f : (e.pan > 1.f ? 1.f : e.pan);
    v.gl = sqrtf(0.5f * (1.f - pan));
    v.gr = sqrtf(0.5f * (1.f + pan));
    v.gain = e.gain * (0.85f + 0.3f * Uni());
    const float ms = fs_ / 1000.f;
    if (e.kind == (uint8_t)StepKind::Snow) {
        v.len = (int32_t)((e.heavy ? 200.f : 140.f) * ms);
        v.nGrains = 9 + (int)(Uni() * 7.f);
        for (int g = 0; g < v.nGrains; ++g) {
            float u = Uni();
            v.grainAt[g] = (int32_t)(u * u * (e.heavy ? 150.f : 105.f) * ms);   // dense at the start
            v.grainLen[g] = (int32_t)((1.5f + 4.5f * Uni()) * ms);
            v.grainAmp[g] = (0.35f + 0.65f * Uni()) * (1.f - 0.5f * u);
        }
    } else {
        bool puddle = e.kind == (uint8_t)StepKind::Puddle;
        v.len = (int32_t)((puddle ? (e.heavy ? 420.f : 300.f) : (e.heavy ? 180.f : 120.f)) * ms);
        v.nDrops = puddle ? 5 + (int)(Uni() * 5.f) : 1 + (int)(Uni() * 3.f);
        if (v.nDrops > 10) v.nDrops = 10;
        for (int d = 0; d < v.nDrops; ++d) {
            float u = Uni();
            v.dropAt[d] = (int32_t)((puddle ? 25.f + u * 230.f : 8.f + u * 70.f) * ms);
            v.dropF[d] = puddle ? 700.f + 1100.f * Uni() : 2200.f + 2800.f * Uni();      // bubble "bloops" vs tiny ticks
            v.dropChirp[d] = puddle ? 1.f + 0.9f * Uni() : 1.f;                          // upward chirp (Minnaert bubble)
            v.dropDecay[d] = expf(-1.f / ((puddle ? 10.f + 18.f * Uni() : 3.f + 4.f * Uni()) * ms));
            v.dropAmp[d] = (puddle ? 0.22f : 0.12f) * (0.4f + 0.6f * Uni()) * (1.f - 0.4f * u);
        }
    }
}

void FootstepSynth::Mix(float* out, uint32_t frames, float master) {
    // drain the trigger queue
    uint32_t t = tail_.load(std::memory_order_relaxed);
    uint32_t h = head_.load(std::memory_order_acquire);
    while (t != h) { Start(queue_[t % kQueue]); ++t; }
    tail_.store(t, std::memory_order_release);

    const float ms = fs_ / 1000.f;
    for (int vi = 0; vi < kVoices; ++vi) {
        Voice& v = v_[vi];
        if (!v.active) continue;
        float g = v.gain * master;
        for (uint32_t n = 0; n < frames; ++n, ++v.t) {
            if (v.t >= v.len) { v.active = false; break; }
            float tm = v.t / ms;   // milliseconds since onset
            float s = 0.f;
            float w = Bi();
            if (v.kind == (uint8_t)StepKind::Snow) {
                // soft low thump + crunchy grains of high-passed noise
                float thump = expf(-tm / 25.f) * (tm < 2.f ? tm / 2.f : 1.f);
                v.lp1 += 0.035f * (w - v.lp1);
                s += v.lp1 * thump * 2.2f;
                float hp = w - v.hpPrev; v.hpPrev = w;
                v.hpOut = 0.6f * v.hpOut + 0.4f * hp;
                float grains = 0.f;
                for (int k = 0; k < v.nGrains; ++k) {
                    int32_t dt = v.t - v.grainAt[k];
                    if (dt >= 0 && dt < v.grainLen[k]) {
                        float ph = (float)dt / v.grainLen[k];
                        grains += v.grainAmp[k] * sinf(3.14159f * ph);
                    }
                }
                s += v.hpOut * grains * 0.55f;
            } else {
                bool puddle = v.kind == (uint8_t)StepKind::Puddle;
                // heel slap: band-limited noise burst (two one-pole LPs), sharper attack in puddles
                float atk = tm < 1.5f ? tm / 1.5f : 1.f;
                float slap = atk * expf(-tm / (puddle ? 28.f : 16.f));
                v.lp1 += (puddle ? 0.22f : 0.12f) * (w - v.lp1);
                v.lp2 += 0.5f * (v.lp1 - v.lp2);
                s += v.lp2 * slap * (puddle ? 1.6f : 1.5f);
                // squelch / splash wash: mid-high band (highpass of noise) with a short tail
                float hp = w - v.hpPrev; v.hpPrev = w;
                v.bp1 += 0.35f * (hp - v.bp1);
                float washEnv = (tm < 4.f ? tm / 4.f : 1.f) * expf(-tm / (puddle ? (v.heavy ? 110.f : 75.f) : 30.f));
                s += v.bp1 * washEnv * (puddle ? 0.65f : 0.42f);
                // droplets: decaying sines; puddle drops chirp upwards like bubbles
                for (int k = 0; k < v.nDrops; ++k) {
                    int32_t dt = v.t - v.dropAt[k];
                    if (dt < 0) continue;
                    float env = v.dropAmp[k] * powf(v.dropDecay[k], (float)dt);
                    if (env < 1e-4f) continue;
                    float f = v.dropF[k] * (1.f + (v.dropChirp[k] - 1.f) * fminf(dt / (12.f * ms), 1.f));
                    v.dropPh[k] += 6.2831853f * f / fs_;
                    if (v.dropPh[k] > 6.2831853f) v.dropPh[k] -= 6.2831853f;
                    s += sinf(v.dropPh[k]) * env;
                }
            }
            s *= g * 0.5f;
            // soft clip for safety
            s = s / (1.f + fabsf(s));
            out[2 * n] += s * v.gl;
            out[2 * n + 1] += s * v.gr;
        }
    }
}

}  // namespace nw
