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
static std::thread g_thread;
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
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT) override {}
};
static VoiceCb g_cb;

static void Submit(int i) {
    g_synth->render(g_buf[i], kFrames);
    if (FootstepSynth* fs = Footsteps()) fs->Mix(g_buf[i], kFrames, g_stepGain.load(std::memory_order_relaxed));
    XAUDIO2_BUFFER b = {};
    b.AudioBytes = kFrames * 2 * sizeof(float);
    b.pAudioData = (const BYTE*)g_buf[i];
    g_src->SubmitSourceBuffer(&b);
}

static void AudioThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    int next = 0;
    for (int i = 0; i < kBuffers; ++i) { Submit(next); next = (next + 1) % kBuffers; }
    g_src->Start(0);
    while (g_run.load()) {
        if (WaitForSingleObject(g_bufferEvent, 100) != WAIT_OBJECT_0) continue;
        XAUDIO2_VOICE_STATE st;
        g_src->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        while (st.BuffersQueued < (UINT32)kBuffers && g_run.load()) {
            Submit(next);
            next = (next + 1) % kBuffers;
            ++st.BuffersQueued;
        }
    }
}

static void ReleaseEngine() {
    if (g_src) { g_src->DestroyVoice(); g_src = nullptr; }
    if (g_master) { g_master->DestroyVoice(); g_master = nullptr; }
    if (g_xa) { g_xa->Release(); g_xa = nullptr; }
}

bool AudioInit() {
    HMODULE xa = LoadLibraryExW(L"xaudio2_9.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!xa) { Log("audio: xaudio2_9.dll not available"); return false; }
    using CreateFn = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
    auto create = (CreateFn)GetProcAddress(xa, "XAudio2Create");
    if (!create) { Log("audio: XAudio2Create missing"); return false; }
    HRESULT hr = create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr)) { Log("audio: XAudio2Create failed 0x%08lx", hr); return false; }
    hr = g_xa->CreateMasteringVoice(&g_master, 2, kRate);
    if (FAILED(hr)) { Log("audio: mastering voice failed 0x%08lx (no output device?)", hr); ReleaseEngine(); return false; }
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wf.nChannels = 2;
    wf.nSamplesPerSec = kRate;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = wf.nChannels * wf.wBitsPerSample / 8;
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
    hr = g_xa->CreateSourceVoice(&g_src, &wf, 0, 2.0f, &g_cb);
    if (FAILED(hr)) { Log("audio: source voice failed 0x%08lx", hr); ReleaseEngine(); return false; }
    g_synth = new wxa::WeatherSynth((float)kRate);
    FootstepsInit((float)kRate);
    g_bufferEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_run = true;
    g_thread = std::thread(AudioThread);
    g_thread.detach();   // never joined: a joinable std::thread destroyed at DLL unload calls std::terminate
    Log("audio: XAudio2 started (48 kHz stereo)");
    return true;
}

void AudioShutdown() {
    if (!g_run.exchange(false)) return;
    Sleep(150);   // the detached thread wakes at least every 100 ms and sees g_run == false
    if (g_src) g_src->DestroyVoice();
    if (g_master) g_master->DestroyVoice();
    if (g_xa) g_xa->Release();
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
