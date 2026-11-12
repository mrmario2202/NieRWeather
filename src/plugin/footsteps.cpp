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
        v.len = (int32_t)((puddle ? (e.heavy ? 380.f : 260.f) : (e.heavy ? 160.f : 110.f)) * ms);
        // spatter: short bursts of bright noise (water thrown up and landing), no pitched droplets
        v.nGrains = puddle ? 8 + (int)(Uni() * 6.f) : 2 + (int)(Uni() * 3.f);
        for (int g = 0; g < v.nGrains; ++g) {
            float u = Uni();
            v.grainAt[g] = (int32_t)((puddle ? 6.f + u * u * 200.f : 4.f + u * 45.f) * ms);
            v.grainLen[g] = (int32_t)((puddle ? 2.f + 7.f * Uni() : 1.5f + 3.f * Uni()) * ms);
            v.grainAmp[g] = (puddle ? 0.55f : 0.35f) * (0.35f + 0.65f * Uni()) * (1.f - 0.6f * u);
        }
    }
}

void FootstepSynth::DiscardTransientEvents() {
    // Only the consumer advances tail_; a producer that publishes later remains queued normally.
    tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release);
    for (auto& voice : v_) voice.active = false;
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
                // spatter grains: band-passed noise (~2-6 kHz), each a short smooth burst
                v.hpOut += 0.55f * (hp - v.hpOut);
                v.bp2 += 0.25f * (v.hpOut - v.bp2);
                float spat = v.hpOut - v.bp2;
                float grains = 0.f;
                for (int k = 0; k < v.nGrains; ++k) {
                    int32_t dt = v.t - v.grainAt[k];
                    if (dt >= 0 && dt < v.grainLen[k]) {
                        float ph = (float)dt / v.grainLen[k];
                        grains += v.grainAmp[k] * sinf(3.14159f * ph) * (1.f - ph);
                    }
                }
                s += spat * grains * 1.6f;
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
