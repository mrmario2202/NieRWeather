#include "audio_out.h"
#include "footsteps.h"
#include <xaudio2.h>
#include <atomic>
#include <thread>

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
// The event and synths live for the process, including after async shutdown.
// The detached worker alone touches engine/voice pointers after AudioInit.
static void SignalError(HRESULT hr) {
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
void AudioSetFootstepGain(float g) { g_stepGain.store(g); }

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

static HRESULT Submit(int i) {
    g_synth->render(g_buf[i], kFrames);
    if (FootstepSynth* fs = Footsteps()) fs->Mix(g_buf[i], kFrames, g_stepGain.load(std::memory_order_relaxed));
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
            for (int i = 0; i < kBuffers && g_run.load() && SUCCEEDED(hr); ++i) {
                hr = Submit(next);
                next = (next + 1) % kBuffers;
            }
            if (SUCCEEDED(hr) && g_run.load()) hr = g_src->Start(0);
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

wxa::WeatherSynth* Synth() { return g_synth; }

void AudioScheduleThunder(float delaySec, float distance01, float strikeX, float strikeZ) {
    if (g_thunderAt < 0.f) { g_thunderAt = delaySec; g_thunderDist = distance01; g_thunderX = strikeX; g_thunderZ = strikeZ; }
}

void AudioTick(float dt, float camX, float camZ, float camRightX, float camRightZ) {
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
