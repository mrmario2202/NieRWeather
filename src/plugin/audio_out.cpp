#include "audio_out.h"
#include "alert_ring.h"
#include "footsteps.h"
#include <xaudio2.h>
#include <atomic>
#include <thread>
#include <cstring>

namespace nw {

static constexpr uint32_t kRate = 48000;
static constexpr uint32_t kFrames = 480;      // 10 ms per buffer
static constexpr int kBuffers = 4;

static IXAudio2* g_xa = nullptr;
static IXAudio2MasteringVoice* g_master = nullptr;
static IXAudio2SourceVoice* g_src = nullptr;
static wxa::WeatherSynth* g_synth = nullptr;
static HANDLE g_bufferEvent = nullptr;
static std::atomic<bool> g_run{false};
using CreateFn = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
static CreateFn g_create = nullptr;
static bool g_engineCallbackRegistered = false;
static std::atomic<HRESULT> g_error{S_OK};
static std::atomic<bool> g_outputReady{false};
static std::atomic<uint32_t> g_outputGeneration{0}, g_recoveryCount{0}, g_transientDiscardCount{0};
// The event and synths live for the process, including after async shutdown.
// The detached worker alone touches engine/voice pointers after AudioInit.
static void SignalError(HRESULT hr) {
    g_outputReady.store(false);
    HRESULT expected = S_OK;
    g_error.compare_exchange_strong(expected, hr);
    if (g_bufferEvent) SetEvent(g_bufferEvent);
}

struct EngineCb : public IXAudio2EngineCallback {
    void STDMETHODCALLTYPE OnProcessingPassStart() override {}
    void STDMETHODCALLTYPE OnProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnCriticalError(HRESULT hr) override { SignalError(hr); }
};
static EngineCb g_engineCb;
static float g_buf[kBuffers][kFrames * 2];
static float g_thunderAt = -1.f, g_thunderDist = 0.8f, g_thunderX = 0.f, g_thunderZ = 0.f;
static std::atomic<float> g_stepGain{0.8f};
static float g_stepGainCurrent = 0.f; // worker-owned, short ramp avoids clicks on menu/config changes
void AudioSetFootstepGain(float g) { g_stepGain.store(std::isfinite(g) ? fmaxf(0.f, fminf(g, 4.f)) : 0.f); }

struct VoiceCb : public IXAudio2VoiceCallback {
    void STDMETHODCALLTYPE OnBufferEnd(void*) override { SetEvent(g_bufferEvent); }
    void STDMETHODCALLTYPE OnStreamEnd() override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) override {}
    void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT hr) override { SignalError(hr); }
};
static VoiceCb g_cb;

static void ReleaseEngine() {
    g_outputReady.store(false);
    if (g_src) { g_src->DestroyVoice(); g_src = nullptr; }
    if (g_master) { g_master->DestroyVoice(); g_master = nullptr; }
    if (g_xa) {
        if (g_engineCallbackRegistered) {
            g_xa->UnregisterForCallbacks(&g_engineCb);
            g_engineCallbackRegistered = false;
        }
        g_xa->Release();
        g_xa = nullptr;
    }
}

static HRESULT CreateEngine() {
    HRESULT hr = g_create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr)) return hr;
    hr = g_xa->RegisterForCallbacks(&g_engineCb);
    if (FAILED(hr)) return hr;
    g_engineCallbackRegistered = true;
    hr = g_xa->CreateMasteringVoice(&g_master, 2, kRate);
    if (FAILED(hr)) return hr;
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wf.nChannels = 2;
    wf.nSamplesPerSec = kRate;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = wf.nChannels * wf.wBitsPerSample / 8;
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
    return g_xa->CreateSourceVoice(&g_src, &wf, 0, 2.0f, &g_cb);
}

// Footsteps are mixed after WeatherSynth's limiter. Keep the combined source
// safe too, including maximum Volume/FootstepVolume and overlapping landings.
static void ProtectMix(float* samples, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        float x = samples[i];
        if (!std::isfinite(x)) { samples[i] = 0.f; continue; }
        float a = fabsf(x);
        if (a > 0.85f) samples[i] = copysignf(0.85f + 0.13f * tanhf((a - 0.85f) / 0.13f), x);
    }
}

static void MixFootsteps(float* out, uint32_t frames) {
    FootstepSynth* fs = Footsteps();
    if (!fs) return;
    float steps[kFrames * 2] = {};
    const float target = g_stepGain.load(std::memory_order_relaxed);
    const float c = 1.f - expf(-1.f / (0.03f * kRate));
    while (frames) {
        uint32_t n = frames < kFrames ? frames : kFrames;
        memset(steps, 0, n * 2 * sizeof(float));
        fs->Mix(steps, n, 1.f); // always drain voices while muted; do not replay old footsteps on resume
        for (uint32_t f = 0; f < n; ++f) {
            g_stepGainCurrent += (target - g_stepGainCurrent) * c;
            if (fabsf(target - g_stepGainCurrent) < 1e-6f) g_stepGainCurrent = target;
            out[2*f] += steps[2*f] * g_stepGainCurrent;
            out[2*f+1] += steps[2*f+1] * g_stepGainCurrent;
        }
        out += n * 2; frames -= n;
    }
}

// ---- weather alert ring (alert_ring.h): requested from any thread, generated here on the audio worker
static std::atomic<uint32_t> g_alertReq{0};
static std::atomic<float> g_alertGain{0.8f};
static std::atomic<bool> g_alertEnabled{true};
static float g_alertGainCurrent = 0.f; // worker-owned gain ramp
static bool g_alertStopping = false; // disabled rings never resume when re-enabled
static uint32_t g_alertSeen = 0;
static AlertRing g_ring;

void AudioSetAlertGain(float gain, bool enabled) {
    g_alertGain.store(std::isfinite(gain) ? fmaxf(0.f, fminf(gain, 2.f)) : 0.f);
    g_alertEnabled.store(enabled, std::memory_order_release);
}

void AudioPlayAlert(float gain) {
    g_alertGain.store(std::isfinite(gain) ? fmaxf(0.f, fminf(gain, 2.f)) : 0.f);
    g_alertReq.fetch_add(1, std::memory_order_release);
}

static void MixAlert(float* out, uint32_t frames) {
    const bool enabled = g_alertEnabled.load(std::memory_order_acquire);
    uint32_t req = g_alertReq.load(std::memory_order_acquire);
    if (!enabled) { g_alertSeen = req; g_alertStopping = true; }
    else if (req != g_alertSeen) {
        g_alertSeen = req; g_alertStopping = false; g_ring.Start(1.f);
    }
    const float target = enabled && !g_alertStopping ? g_alertGain.load(std::memory_order_relaxed) : 0.f;
    const float c = 1.f - expf(-1.f / (.015f * kRate));
    while (frames) {
        const uint32_t n = frames < kFrames ? frames : kFrames;
        float ring[kFrames * 2] = {};
        g_ring.Mix(ring, n, (float)kRate); // keep elapsed time advancing even at zero gain
        for (uint32_t f = 0; f < n; ++f) {
            g_alertGainCurrent += (target - g_alertGainCurrent) * c;
            if (fabsf(target - g_alertGainCurrent) < 1e-6f) g_alertGainCurrent = target;
            out[2*f] += ring[2*f] * g_alertGainCurrent;
            out[2*f+1] += ring[2*f+1] * g_alertGainCurrent;
        }
        if (g_alertStopping && g_alertGainCurrent == 0.f) g_ring.Discard();
        out += n * 2; frames -= n;
    }
}

static void DiscardTransientAudio() {
    // Worker/consumer ownership only; never reset producer counters or ambient/morph state.
    if (g_synth) g_synth->discardTransientEvents();
    if (auto* feet = Footsteps()) feet->DiscardTransientEvents();
    g_ring.Discard();
    g_alertSeen = g_alertReq.load(std::memory_order_acquire);
    g_alertGainCurrent = 0.f; g_alertStopping = false;
    g_transientDiscardCount.fetch_add(1);
}

static HRESULT Submit(int i) {
    g_synth->render(g_buf[i], kFrames);
    MixFootsteps(g_buf[i], kFrames);
    MixAlert(g_buf[i], kFrames);
    ProtectMix(g_buf[i], kFrames * 2);
    XAUDIO2_BUFFER b = {};
    b.AudioBytes = kFrames * 2 * sizeof(float);
    b.pAudioData = (const BYTE*)g_buf[i];
    return g_src->SubmitSourceBuffer(&b);
}

// Buffer/error callbacks may wake this wait early. Keep the backoff deadline,
// while letting shutdown interrupt it immediately.
static bool RecoveryWait(DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    while (g_run.load()) {
        ULONGLONG now = GetTickCount64();
        if (now >= end) return true;
        WaitForSingleObject(g_bufferEvent, (DWORD)(end - now));
    }
    return false;
}

static void AudioThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    constexpr DWORD delays[] = {250, 500, 1000, 2000, 2000};
    unsigned attempts = 0;
    bool prime = true;
    bool recovering = FAILED(g_error.load());
    int next = 0;
    ULONGLONG healthySince = GetTickCount64();
    while (g_run.load()) {
        HRESULT hr = g_error.load();
        if (FAILED(hr)) {
            // Destroy voices before reusing their backing buffers. Unregister
            // callbacks before clearing the old engine's error notification.
            ReleaseEngine();
            constexpr unsigned fastAttempts = sizeof(delays) / sizeof(delays[0]);
            DWORD delay = 30000;
            if (attempts < fastAttempts) {
                delay = delays[attempts++];
                Log("audio: recovery attempt %u (0x%08lx)", attempts, hr);
            } else if (attempts == fastAttempts) {
                ++attempts;
                Log("audio: output unavailable; continuing recovery every 30 seconds (0x%08lx)", hr);
            }
            recovering = true;
            if (!RecoveryWait(delay)) break;
            g_error.store(S_OK);
            hr = CreateEngine();
            if (FAILED(hr)) { SignalError(hr); continue; }
            prime = true;
            next = 0;
            healthySince = GetTickCount64();
        }
        if (!g_run.load()) break;
        if (prime) {
            if (recovering) DiscardTransientAudio();
            for (int i = 0; i < kBuffers && g_run.load() && SUCCEEDED(hr); ++i) {
                hr = Submit(next);
                next = (next + 1) % kBuffers;
            }
            if (SUCCEEDED(hr) && g_run.load()) hr = g_src->Start(0);
            if (SUCCEEDED(hr) && SUCCEEDED(g_error.load()) && g_run.load()) {
                g_outputGeneration.fetch_add(1);
                if (recovering) g_recoveryCount.fetch_add(1);
                g_outputReady.store(true);
            }
            if (SUCCEEDED(hr) && SUCCEEDED(g_error.load()) && g_run.load() && recovering) {
                Log("audio: output recovered (48 kHz stereo; buffers queued)");
                recovering = false;
            }
            prime = false;
        } else {
            WaitForSingleObject(g_bufferEvent, 100);
            if (!g_run.load()) break;
            if (FAILED(g_error.load())) continue;
            XAUDIO2_VOICE_STATE st = {};
            g_src->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            while (st.BuffersQueued < (UINT32)kBuffers && g_run.load() && SUCCEEDED(hr)) {
                hr = Submit(next);
                next = (next + 1) % kBuffers;
                ++st.BuffersQueued;
            }
        }
        if (FAILED(hr)) SignalError(hr);
        // Repeated immediate failures consume the fast retry budget, even when
        // engine creation succeeds. Rearm only after sustained healthy output.
        if (attempts && SUCCEEDED(hr) && SUCCEEDED(g_error.load()) &&
            GetTickCount64() - healthySince >= 5000) {
            Log("audio: recovery stable");
            attempts = 0;
        }
    }
    ReleaseEngine();
    g_run.store(false);
    Log("audio: worker stopped");
}

// Private factory override also lets the standalone check exercise startup failure.
static bool InitAudio(CreateFn create) {
    HMODULE xa = LoadLibraryExW(L"xaudio2_9.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!xa) { Log("audio: xaudio2_9.dll not available"); return false; }
    g_create = create ? create : (CreateFn)GetProcAddress(xa, "XAudio2Create");
    if (!g_create) { Log("audio: XAudio2Create missing"); return false; }
    g_bufferEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_bufferEvent) { Log("audio: event creation failed"); return false; }
    HRESULT hr = CreateEngine();
    if (FAILED(hr)) {
        Log("audio: output unavailable at startup; recovery active (0x%08lx)", hr);
        ReleaseEngine();
    }
    g_synth = new wxa::WeatherSynth((float)kRate);
    FootstepsInit((float)kRate);
    if (FAILED(hr)) SignalError(hr);
    g_run = true;
    std::thread(AudioThread).detach(); // process-lifetime worker, never joined under loader lock
    if (SUCCEEDED(hr)) Log("audio: XAudio2 started (48 kHz stereo)");
    return true;
}

bool AudioInit() { return InitAudio(nullptr); }

void AudioShutdown() {
    g_run.store(false);
    if (g_bufferEvent) SetEvent(g_bufferEvent);
    // Async only: the worker releases its own resources. Process termination
    // can kill other threads before DllMain runs, so never join/wait here.
}

void AudioInjectOutputFault() {
    if (g_run.load()) SignalError(XAUDIO2_E_DEVICE_INVALIDATED);
}

void AudioLogStatus() {
    Log("cmd: audio running=%d ready=%d generation=%u recoveries=%u error=0x%08lx discards=%u",
        (int)g_run.load(), (int)g_outputReady.load(), g_outputGeneration.load(), g_recoveryCount.load(), g_error.load(), g_transientDiscardCount.load());
}

wxa::WeatherSynth* Synth() { return g_synth; }

void AudioScheduleThunder(float delaySec, float distance01, float strikeX, float strikeZ) {
    if (g_thunderAt < 0.f) { g_thunderAt = delaySec; g_thunderDist = distance01; g_thunderX = strikeX; g_thunderZ = strikeZ; }
}

void AudioTick(float dt, float camX, float camZ, float camRightX, float camRightZ) {
    if (!g_outputReady.load()) { g_thunderAt = -1.f; return; }
    if (g_thunderAt >= 0.f) {
        g_thunderAt -= dt;
        if (g_thunderAt < 0.f && g_synth) {
            float dx = g_thunderX - camX, dz = g_thunderZ - camZ;
            float len = sqrtf(dx * dx + dz * dz), rl = sqrtf(camRightX * camRightX + camRightZ * camRightZ);
            float pan = (len > 1.f && rl > 1e-3f) ? (dx * camRightX + dz * camRightZ) / (len * rl) : NAN;
            g_synth->triggerThunder(g_thunderDist, pan);
        }
    }
}

}  // namespace nw
