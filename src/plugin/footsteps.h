// NieRWeather - procedural wet footstep sounds (damp ground, puddles, snow), mixed into the weather audio stream.
#pragma once
#include <atomic>
#include <cstdint>

namespace nw {

enum class StepKind : uint8_t { Damp = 0, Puddle = 1, Snow = 2 };

// Thread contract: Trigger() from ONE game thread; Mix() from the audio thread. Lock-free SPSC queue.
class FootstepSynth {
public:
    explicit FootstepSynth(float sampleRate = 48000.f);
    // gain ~0..1.5 (1 = normal step), pan -1..1, heavy = landing / run (bigger, longer)
    void Trigger(StepKind kind, float gain, float pan, bool heavy);
    void Mix(float* interleavedStereo, uint32_t frames, float master);
    // Consumer/audio thread only: discard expired queued events and playing voices after an output outage.
    void DiscardTransientEvents();

private:
    struct Event { uint8_t kind; uint8_t heavy; float gain, pan; };
    static constexpr int kQueue = 32;
    Event queue_[kQueue];
    std::atomic<uint32_t> head_{0}, tail_{0};

    struct Voice {
        bool active;
        uint8_t kind, heavy;
        int32_t t, len;
        float gain, gl, gr;
        // filters
        float lp1, lp2, bp1, bp2, hpPrev, hpOut;
        // droplets / grains
        int nDrops;
        int32_t dropAt[10];
        float dropF[10], dropAmp[10], dropDecay[10], dropChirp[10];
        float dropPh[10];
        int nGrains;
        int32_t grainAt[16], grainLen[16];
        float grainAmp[16];
    };
    static constexpr int kVoices = 8;
    Voice v_[kVoices];
    float fs_;
    uint32_t rng_;

    float Uni();   // [0,1)
    float Bi();    // [-1,1)
    void Start(const Event& e);
};

FootstepSynth* Footsteps();   // global instance (null until audio started)
void FootstepsInit(float sampleRate);

}  // namespace nw
