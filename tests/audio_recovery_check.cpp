// Runs the real output worker in a standalone process, without touching the game.
// Include the implementation to inspect queue progress only after log synchronization.
#include "../src/plugin/audio_out.cpp"
#include <cstdarg>
#include <cstring>
#include <cstdlib>

static std::atomic<int> stable{0}, attempts{0}, exhausted{0};
namespace nw {
void Log(const char* fmt, ...) {
    char line[512]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    puts(line); fflush(stdout);
    if (strstr(line, "recovery attempt")) ++attempts;
    if (strstr(line, "recovery exhausted")) ++exhausted;
    if (strstr(line, "recovery stable")) ++stable;
}
// No game footsteps in this isolated output test.
void FootstepsInit(float) {}
FootstepSynth* Footsteps() { return nullptr; }
void FootstepSynth::Mix(float*, uint32_t, float) {}
}
static void require(bool ok, const char* message) {
    if (!ok) { fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static bool waitFor(std::atomic<int>& value, int minimum, DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) { if (value.load() >= minimum) return true; Sleep(20); }
    return false;
}
int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    require(nw::AudioInit(), "XAudio2 initial output device available");
    auto* synth = nw::Synth();
    synth->setMasterGain(0.f); // exercise real queue without playing test noise over the user's game
    synth->setWeather(wxa::Weather::LightRain, 1.f, 0.f);
    Sleep(100);
    nw::AudioInjectOutputFault();
    if (argc > 1 && strcmp(argv[1], "shutdown") == 0) {
        require(waitFor(attempts, 1, 1000), "entered recovery backoff");
        nw::AudioShutdown(); Sleep(400);
        require(attempts.load() == 1 && stable.load() == 0, "shutdown interrupts retries");
        puts("PASS: shutdown during recovery backoff");
        return 0;
    }
    require(waitFor(stable, 1, 9000), "single fault recovers and remains healthy");
    require(nw::Synth() == synth, "synth retained across engine replacement");
    // A healthy source has ongoing queued buffers, not just a successfully created engine.
    XAUDIO2_VOICE_STATE state = {};
    nw::g_src->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    require(state.BuffersQueued > 0, "replacement engine plays queued buffers");
    ULONGLONG end = GetTickCount64() + 12000;
    while (!exhausted.load() && GetTickCount64() < end) { nw::AudioInjectOutputFault(); Sleep(30); }
    require(exhausted.load() == 1, "persistent faults exhaust bounded retry budget");
    require(attempts.load() == 6, "one recovered attempt plus five bounded repeated-fault attempts");
    nw::AudioShutdown(); Sleep(200);
    puts("PASS: recover, retain synth, refill buffers, bound persistent failure");
    return 0;
}
