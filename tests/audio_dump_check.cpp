// Offline check of the mod-only audio dump (final-mix WAV tap). Tap is driven directly with known
// samples; a muted real-output pass at the end checks a dump across an injected device recovery.
#include "../src/plugin/audio_out.cpp"
#include <cstdarg>
#include <atomic>
#include <cstdlib>
#include <thread>
#include <string>
#include <vector>

static std::wstring g_dir;
namespace nw {
void Log(const char* fmt, ...) {
    char line[512]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    puts(line); fflush(stdout);
}
void FootstepsInit(float) {}
FootstepSynth* Footsteps() { return nullptr; }
void FootstepSynth::Mix(float*, uint32_t, float) {}
void FootstepSynth::DiscardTransientEvents() {}
}
static void require(bool ok, const char* m) {
    if (!ok) { fprintf(stderr, "FAIL: %s\n", m); std::exit(1); }
}
static std::wstring FilePath(const wchar_t* n) { return g_dir + L"audiodump\\" + n; }
static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Returns false when the header is not a consistent float32 stereo 48k WAV.
static bool ReadWav(const std::wstring& p, std::vector<float>& s) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return false;
    std::vector<unsigned char> b;
    unsigned char tmp[65536]; size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) b.insert(b.end(), tmp, tmp + n);
    fclose(f);
    if (b.size() < 56) return false;
    auto u32 = [&](size_t o) { uint32_t v; memcpy(&v, &b[o], 4); return v; };
    auto u16 = [&](size_t o) { uint16_t v; memcpy(&v, &b[o], 2); return v; };
    if (memcmp(&b[0], "RIFF", 4) || memcmp(&b[8], "WAVE", 4) || memcmp(&b[12], "fmt ", 4) || u32(16) != 16) return false;
    if (u16(20) != 3 || u16(22) != 2 || u32(24) != 48000 || u32(28) != 48000 * 8 || u16(32) != 8 || u16(34) != 32) return false;
    if (memcmp(&b[36], "fact", 4) || memcmp(&b[48], "data", 4)) return false;
    uint32_t dataBytes = u32(52);
    if (u32(4) != 48 + dataBytes || b.size() != 56 + (size_t)dataBytes || u32(44) != dataBytes / 8) return false;
    s.resize(dataBytes / 4);
    memcpy(s.data(), &b[56], dataBytes);
    return true;
}
static float Sample(uint64_t i) { return 0.5f * sinf((float)i * 0.01f); }
static void Feed(uint64_t& pos, uint32_t blocks) {
    for (uint32_t k = 0; k < blocks; ++k) {
        float buf[nw::kFrames * 2];
        for (uint32_t i = 0; i < nw::kFrames * 2; ++i) buf[i] = Sample(pos++);
        nw::DumpTap(buf, nw::kFrames);
        Sleep(1);
    }
}
static bool WaitIdle(DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) { if (!nw::AudioDumpActive()) return true; Sleep(10); }
    return false;
}

int main() {
    wchar_t tmp[MAX_PATH + 1]; GetTempPathW(MAX_PATH, tmp);
    g_dir = std::wstring(tmp) + L"nw_audio_dump_check\\";
    CreateDirectoryW(g_dir.c_str(), nullptr);
    nw::g_dumpDirOverride = g_dir;
    DeleteFileW(FilePath(L"a.wav").c_str()); DeleteFileW(FilePath(L"auto.wav").c_str()); DeleteFileW(FilePath(L"rec.wav").c_str());
    std::vector<float> s;

    // no dump = no file, tap is inert
    { float z[nw::kFrames * 2] = {}; nw::DumpTap(z, nw::kFrames); }
    require(!nw::AudioDumpActive() && !Exists(FilePath(L"a.wav")), "no dump, no file");

    // bad names / limits
    const wchar_t* bad[] = { L"", L"..", L"..\\x", L"a\\b", L"a/b", L"C:x", L"x..y", L"a b", L".hidden", L"a*b",
        L"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" };
    for (auto* n : bad) require(!nw::AudioDumpStart(n, 1.f), "bad name rejected");
    require(!nw::AudioDumpStart(nullptr, 1.f), "null rejected");
    require(!nw::AudioDumpStart(L"a", 0.f) && !nw::AudioDumpStart(L"a", NAN), "bad duration rejected");
    require(!nw::AudioDumpActive() && !Exists(FilePath(L"a.wav")), "rejected starts leave nothing");

    // exact content, second start refused, stop finalises
    uint64_t pos = 0;
    require(nw::AudioDumpStart(L"a", 10.f), "start");
    require(nw::AudioDumpActive(), "active");
    require(!nw::AudioDumpStart(L"b", 10.f), "second start while active refused");
    require(!Exists(FilePath(L"b.wav")), "refused start created no file");
    Feed(pos, 50);
    nw::AudioDumpStop();
    require(!nw::AudioDumpActive(), "stopped");
    require(ReadWav(FilePath(L"a.wav"), s), "valid WAV header");
    require(s.size() == pos, "sample count matches");
    for (uint64_t i = 0; i < pos; ++i) require(s[i] == Sample(i), "content bit-exact");
    float more[nw::kFrames * 2] = {}; nw::DumpTap(more, nw::kFrames); // after stop: ignored
    require(ReadWav(FilePath(L"a.wav"), s) && s.size() == pos, "no samples after stop");

    // auto-stop at the time limit (0.5 s = 24000 frames, not a multiple of the block size)
    pos = 0;
    require(nw::AudioDumpStart(L"auto.wav", 0.5f), "start auto");
    Feed(pos, 60);
    require(WaitIdle(2000), "auto-stopped and finalised");
    require(ReadWav(FilePath(L"auto.wav"), s) && s.size() == 24000 * 2, "exactly 0.5 s kept");
    for (uint64_t i = 0; i < s.size(); ++i) require(s[i] == Sample(i), "auto-stop content");
    nw::AudioDumpStop(); // harmless when idle

    // overflow drops rather than stalls
    require(nw::AudioDumpStart(L"a", 100.f), "restart overwrites");
    pos = 0;
    { float buf[nw::kFrames * 2] = {};
      for (int k = 0; k < 2000; ++k) nw::DumpTap(buf, nw::kFrames); } // no pause: ring must overflow
    nw::AudioDumpStop();
    require(nw::g_dumpDropped.load() > 0, "overflow counted");
    require(ReadWav(FilePath(L"a.wav"), s), "valid WAV after overflow");

    // stop/restart race: producer taps continuously while another thread cycles start/stop
    {
        std::atomic<bool> run{true};
        std::thread prod([&] {
            float buf[nw::kFrames * 2];
            for (uint32_t i = 0; i < nw::kFrames * 2; ++i) buf[i] = 0.25f;
            while (run.load()) nw::DumpTap(buf, nw::kFrames);
        });
        for (int cycle = 0; cycle < 60; ++cycle) {
            const float secs = 0.02f + 0.01f * (cycle % 5);   // short limits also exercise auto-stop
            require(nw::AudioDumpStart(L"race.wav", secs), "race: start");
            if (cycle % 3) Sleep(cycle % 7);
            if (cycle % 4 != 3) nw::AudioDumpStop();          // else let the limit stop it
            else require(WaitIdle(3000), "race: auto-stop finished");
            require(!nw::AudioDumpActive(), "race: idle after stop");
            require(ReadWav(FilePath(L"race.wav"), s), "race: well-formed WAV");
            require(s.size() / 2 <= (uint64_t)(secs * 48000.f) + 1, "race: frame count within limit");
            require(nw::AudioDumpError() == 0, "race: no write error");
            for (float v : s) require(v == 0.25f, "race: content intact");
        }
        run.store(false); prod.join();
    }

    // The dump taps the mix before the focus mute: while the game is not the foreground app the device buffers go
    // silent, but the mod-only capture still records the weather (automation drives the game unfocused).
    {
        static wxa::WeatherSynth synth(48000.f);
        synth.setWeather(wxa::Weather::HeavyStorm, 0.9f, 0.f); synth.setMasterGain(1.f);
        nw::g_synth = &synth;
        nw::g_focusProbe = [] { return false; };
        nw::g_focusGainCur = 1.f; nw::g_focusLast = true;
        DeleteFileW(FilePath(L"focus.wav").c_str());
        require(nw::AudioDumpStart(L"focus.wav", 10.f), "start focus dump");
        float out[nw::kFrames * 2];
        double device = 0;
        for (int b = 0; b < 40; ++b) {
            nw::RenderMix(out, nw::kFrames);
            if (b >= 14) for (float v : out) device += fabsf(v);   // the 120 ms ramp is over
            Sleep(1);
        }
        nw::AudioDumpStop();
        require(device == 0, "unfocused: device buffers are exact silence after the ramp");
        require(ReadWav(FilePath(L"focus.wav"), s) && s.size() == 40 * nw::kFrames * 2, "focus dump kept every frame");
        double sq = 0; size_t n = 0;
        for (size_t i = 14 * nw::kFrames * 2; i < s.size(); ++i) { sq += (double)s[i] * s[i]; ++n; }
        const double rms = sqrt(sq / n);
        printf("focus mute: device silent, dump RMS %.4f\n", rms);
        require(rms > 1e-3, "dump records the mod mix while the device output is muted");
        nw::g_focusProbe = nw::ProcessHasForeground;
        nw::g_focusGainCur = 1.f; nw::g_focusLast = true;
        nw::g_synth = nullptr;
    }

    // across a real muted device recovery (needs a real output device; CI runners only have a virtual one)
    nw::g_dumpRec.store(false);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (getenv("NIERWEATHER_CI")) puts("note: CI run; device recovery pass skipped");
    else if (nw::InitAudio(nullptr)) {
        nw::Synth()->setMasterGain(0.f);
        require(nw::AudioDumpStart(L"rec.wav", 60.f), "start across recovery");
        Sleep(400);
        nw::AudioInjectOutputFault();
        ULONGLONG end = GetTickCount64() + 5000;
        while (GetTickCount64() < end && nw::g_recoveryCount.load() < 1) Sleep(20);
        const bool had = nw::g_recoveryCount.load() >= 1;
        Sleep(300);
        nw::AudioShutdown(); // dump must finalise itself on shutdown
        require(WaitIdle(2000), "dump finalised by shutdown");
        require(ReadWav(FilePath(L"rec.wav"), s), "valid WAV across recovery");
        require(had && s.size() >= 2 * 480 * 10, "recovered and kept recording");
        for (float v : s) require(v == 0.f || std::isfinite(v), "finite samples");
    } else puts("note: no output device; recovery pass skipped");
    puts("PASS: audio dump (format, stop/restart race, exact content, limit, overflow, names, exclusivity, recovery, shutdown)");
    return 0;
}
