// Real output in an isolated muted process. Private implementation access keeps
// the factory seam and lifecycle observations out of the public plugin API.
#include "../src/plugin/audio_out.cpp"
#include <cstdarg>
#include <cstring>
#include <cstdlib>

static std::atomic<int> stable{0}, attempts{0}, slow{0}, stopped{0}, recovered{0};
static std::atomic<int> creations{0};
static std::atomic<bool> failCreation{false};
static nw::CreateFn realCreate = nullptr;
static HRESULT WINAPI testCreate(IXAudio2** engine, UINT32 flags, XAUDIO2_PROCESSOR processor) {
    ++creations;
    if (failCreation.load()) return XAUDIO2_E_DEVICE_INVALIDATED;
    return realCreate(engine, flags, processor);
}
namespace nw {
void Log(const char* fmt, ...) {
    char line[512]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    puts(line); fflush(stdout);
    if (strstr(line, "recovery attempt")) ++attempts;
    if (strstr(line, "continuing recovery every")) ++slow;
    if (strstr(line, "recovery stable")) ++stable;
    if (strstr(line, "output recovered")) ++recovered;
    if (strstr(line, "worker stopped")) ++stopped;
}
void FootstepsInit(float) {}
FootstepSynth* Footsteps() { return nullptr; }
void FootstepSynth::Mix(float*, uint32_t, float) {}
void FootstepSynth::DiscardTransientEvents() {}
}
static void require(bool ok, const char* message) {
    if (!ok) { fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static bool waitFor(std::atomic<int>& value, int minimum, DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) { if (value.load() >= minimum) return true; Sleep(20); }
    return false;
}
static void shutdownWorker() {
    ULONGLONG start = GetTickCount64();
    nw::AudioShutdown();
    require(waitFor(stopped, 1, 1500), "shutdown interrupts backoff and finishes teardown");
    require(GetTickCount64() - start < 1500, "shutdown is prompt");
    // The stopped log synchronizes these reads with worker-owned teardown.
    require(!nw::g_xa && !nw::g_src && !nw::g_master, "worker released engine and voices");
}
int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto dll = LoadLibraryExW(L"xaudio2_9.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    require(dll != nullptr, "XAudio2 DLL available");
    realCreate = (nw::CreateFn)GetProcAddress(dll, "XAudio2Create");
    require(realCreate != nullptr, "XAudio2 factory available");
    bool initial = argc > 1 && strcmp(argv[1], "initial") == 0;
    bool shutdown = argc > 1 && strcmp(argv[1], "shutdown") == 0;
    failCreation.store(initial);
    require(nw::InitAudio(testCreate), "output or recovery starts");
    auto* synth = nw::Synth();
    require(synth != nullptr, "synth allocated even with initial engine failure");
    synth->setMasterGain(0.f);
    synth->setWeather(wxa::Weather::LightRain, 1.f, 0.f);
    if (initial) {
        require(waitFor(attempts, 1, 1000), "initial failure enters recovery");
        failCreation.store(false);
    } else {
        require(creations.load() == 1, "initial real engine creation attempted");
        nw::AudioInjectOutputFault();
    }
    if (shutdown) {
        require(waitFor(attempts, 1, 1000), "entered fast backoff");
        shutdownWorker();
        require(creations.load() == 1, "shutdown prevents engine recreation");
        puts("PASS: shutdown during fast backoff");
        return 0;
    }
    require(waitFor(stable, 1, 10000), "recovery remains healthy for five seconds");
    require(nw::g_transientDiscardCount.load() >= 1, "real recovery path discarded stale one-shots before priming");
    require(recovered.load() >= 1, "replacement submitted buffers and started output");
    require(nw::Synth() == synth && !synth->idle(), "synth and active weather retained");
    if (initial) {
        shutdownWorker();
        puts("PASS: initial engine failure recovers with retained synth/weather");
        return 0;
    }
    // Persistent factory failures make the outage deterministic, independent of
    // whether injected notifications arrive during the old engine teardown.
    failCreation.store(true);
    nw::AudioInjectOutputFault();
    require(waitFor(slow, 1, 9000), "five failed fast retries enter slow recovery");
    require(attempts.load() == 6, "one recovered attempt plus five outage fast retries");
    int count = creations.load();
    for (int i = 0; i < 20; ++i) {
        nw::AudioInjectOutputFault();
        Sleep(10);
    }
    require(nw::g_run.load() && stopped.load() == 0, "worker remains alive in slow retry wait");
    require(creations.load() == count && slow.load() == 1, "wakeups preserve slow deadline and quiet logging");
    require(nw::Synth() == synth && !synth->idle(), "long outage retains synth/weather");
    shutdownWorker();
    require(creations.load() == count, "shutdown interrupts thirty-second retry");
    puts("PASS: recover, retain synth/weather, enter quiet slow retry, interrupt shutdown");
    return 0;
}
