// render_previews.cpp - offline test harness for weather_audio.
//   render_previews <outdir>            20 s loopable previews of every weather + demo files + stress/bench
//   render_previews <outdir> --calib    solo renders of each layer at linear gain 1 (for normalisation)
#include "weather_audio.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using wxa::Weather;
using wxa::WeatherSynth;

static const float kFs = 48000.0f;
static const int kBlock = 480;  // 10 ms, like an XAudio2 buffer

static bool writeWav16(const std::string& path, const std::vector<float>& st, uint32_t seed) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    uint32_t frames = (uint32_t)(st.size() / 2), dataBytes = frames * 4, sr = (uint32_t)kFs;
    auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); w32(36 + dataBytes); std::fwrite("WAVEfmt ", 1, 8, f);
    w32(16); w16(1); w16(2); w32(sr); w32(sr * 4); w16(4); w16(16);
    std::fwrite("data", 1, 4, f); w32(dataBytes);
    WeatherSynth::Rng r{seed | 1u};
    std::vector<int16_t> pcm(st.size());
    for (size_t i = 0; i < st.size(); ++i) {
        float d = (r.uni() - r.uni());  // TPDF dither, +-1 LSB
        float v = st[i] * 32767.0f + d;
        v = v > 32767.0f ? 32767.0f : (v < -32768.0f ? -32768.0f : v);
        pcm[i] = (int16_t)std::lrintf(v);
    }
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
    return true;
}

static void renderSeconds(WeatherSynth& s, std::vector<float>& out, float seconds) {
    size_t frames = (size_t)(seconds * kFs);
    size_t base = out.size();
    out.resize(base + frames * 2);
    size_t done = 0;
    while (done < frames) {
        uint32_t n = (uint32_t)((frames - done) < (size_t)kBlock ? (frames - done) : kBlock);
        s.render(out.data() + base + done * 2, n);
        done += n;
    }
}

// Make a seamless loop: take [0, N) and blend the continuation [N, N+X) into the head with an
// equal-power crossfade (uncorrelated noise -> constant power across the seam).
static std::vector<float> makeLoop(const std::vector<float>& x, size_t loopFrames, size_t xfFrames) {
    std::vector<float> y(x.begin(), x.begin() + loopFrames * 2);
    for (size_t i = 0; i < xfFrames; ++i) {
        float t = (float)(i + 0.5f) / (float)xfFrames;
        float a = std::sin(t * 1.5707963f), b = std::cos(t * 1.5707963f);
        for (int c = 0; c < 2; ++c) y[i * 2 + c] = a * x[i * 2 + c] + b * x[(loopFrames + i) * 2 + c];
    }
    return y;
}

static int calib(const std::string& dir) {
    struct Solo { const char* name; std::vector<std::pair<int, float>> set; };
    using P = WeatherSynth;
    std::vector<Solo> solos = {
        {"bed", {{P::BedGain, 1}, {P::BedHP, 600}, {P::BedLP, 7500}}},
        {"drops", {{P::DropGain, 1}, {P::DropRate, 150}, {P::DropFLo, 1800}, {P::DropFHi, 7500}, {P::DropRing, 0.0025f}, {P::DropBubble, 0.15f}}},
        {"leaves", {{P::LeafGain, 1}, {P::LeafRate, 110}, {P::LeafFLo, 650}, {P::LeafFHi, 2600}, {P::LeafRing, 0.006f}}},
        {"drips", {{P::DripGain, 1}, {P::DripRate, 2}}},
        {"wind", {{P::WindGain, 1}, {P::WindFreq, 450}, {P::WindQ, 1.2f}, {P::WindGust, 0.7f}, {P::WindGustRate, 0.12f}}},
        {"windlow", {{P::WindLow, 1}, {P::WindGust, 0.7f}, {P::WindGustRate, 0.12f}}},
        {"grit", {{P::GritGain, 1}, {P::GritRate, 2600}, {P::WindGustRate, 0.15f}}},
        {"surf", {{P::SurfGain, 1}}},
    };
    for (auto& so : solos) {
        WeatherSynth s(kFs, 777);
        float p[P::NumParams];
        s.presetParams(Weather::None, 0.0f, p);
        for (auto& kv : so.set) p[kv.first] = kv.second;
        s.debugSetParamsImmediate(p);
        std::vector<float> buf;
        renderSeconds(s, buf, 3.0f);
        buf.clear();
        renderSeconds(s, buf, 20.0f);
        writeWav16(dir + "/calib_" + so.name + ".wav", buf, 5);
    }
    {   // thunder solo: one distant + one mid-distance roll
        WeatherSynth s(kFs, 778);
        std::vector<float> buf;
        s.triggerThunder(0.9f);
        renderSeconds(s, buf, 10.0f);
        s.triggerThunder(0.5f);
        renderSeconds(s, buf, 10.0f);
        writeWav16(dir + "/calib_thunder.wav", buf, 6);
    }
    std::printf("calibration renders written\n");
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: render_previews <outdir> [--calib]\n"); return 2; }
    std::string dir = argv[1];
    if (argc > 2 && std::strcmp(argv[2], "--calib") == 0) return calib(dir);

    // ---- 20 s loopable previews ----
    for (int w = 1; w < (int)Weather::Count; ++w) {
        WeatherSynth s(kFs, 1000u + (uint32_t)w * 7919u);
        s.setFadeSeconds(0.0f);
        s.setWeather((Weather)w, 1.0f);
        std::vector<float> buf;
        renderSeconds(s, buf, 4.0f);  // warm-up: filters, gusts, voice pools settle
        buf.clear();
        const bool storm = (w == (int)Weather::HeavyStorm || w == (int)Weather::SeaStorm);
        if (storm) {
            renderSeconds(s, buf, 3.0f);
            s.triggerThunder(0.8f);    // make sure the 20 s preview contains thunder
            renderSeconds(s, buf, 10.0f);
            s.triggerThunder(0.95f);
            renderSeconds(s, buf, 9.0f);
        } else {
            renderSeconds(s, buf, 22.0f);
        }
        std::vector<float> loop = makeLoop(buf, (size_t)(20 * kFs), (size_t)(2 * kFs));
        std::string path = dir + "/" + wxa::weatherName((Weather)w) + ".wav";
        if (!writeWav16(path, loop, (uint32_t)w)) { std::fprintf(stderr, "write failed %s\n", path.c_str()); return 1; }
        std::printf("wrote %s\n", path.c_str());
    }

    // ---- demo: weather changes (shortened fades so it fits in 85 s) ----
    {
        WeatherSynth s(kFs, 4242);
        std::vector<float> buf;
        s.setFadeSeconds(10.0f); s.setWeather(Weather::LightRain, 0.8f);
        renderSeconds(s, buf, 20.0f);
        s.setFadeSeconds(15.0f); s.setWeather(Weather::HeavyStorm, 1.0f);
        renderSeconds(s, buf, 25.0f);
        s.setFadeSeconds(15.0f); s.setWeather(Weather::Snow, 1.0f);
        renderSeconds(s, buf, 25.0f);
        s.setFadeSeconds(10.0f); s.setWeather(Weather::None, 0.0f);
        renderSeconds(s, buf, 15.0f);
        writeWav16(dir + "/demo_transitions.wav", buf, 11);
        std::printf("wrote demo_transitions.wav\n");
    }
    // ---- demo: real 60 s fade in, then 60 s fade out ----
    {
        WeatherSynth s(kFs, 6060);
        std::vector<float> buf;
        s.setFadeSeconds(60.0f); s.setWeather(Weather::LightRain, 1.0f);
        renderSeconds(s, buf, 62.0f);
        s.setWeather(Weather::None, 0.0f);
        renderSeconds(s, buf, 62.0f);
        writeWav16(dir + "/demo_fade60.wav", buf, 12);
        std::printf("wrote demo_fade60.wav\n");
    }
    // ---- demo: pause-menu duck and cutscene duck ----
    {
        WeatherSynth s(kFs, 777);
        std::vector<float> buf;
        s.setFadeSeconds(0.0f); s.setWeather(Weather::VillageRain, 1.0f);
        renderSeconds(s, buf, 4.0f);
        s.setDuck(1.0f, 0.15f);              // pause menu opens
        renderSeconds(s, buf, 3.0f);
        s.setDuck(0.0f, 0.4f);               // closes
        renderSeconds(s, buf, 3.0f);
        s.setDuck(0.7f, 1.5f);               // cutscene: partial duck
        renderSeconds(s, buf, 5.0f);
        s.setDuck(0.0f, 1.5f);
        renderSeconds(s, buf, 5.0f);
        writeWav16(dir + "/demo_duck.wav", buf, 13);
        std::printf("wrote demo_duck.wav\n");
    }

    // ---- stress: control calls from another thread while rendering ----
    {
        WeatherSynth s(kFs, 99);
        std::atomic<bool> stop{false};
        std::thread ctl([&] {
            WeatherSynth::Rng r{12345};
            while (!stop.load()) {
                s.setFadeSeconds(r.uni() * 3.0f);
                s.setWeather((Weather)(r.u32() % (uint32_t)Weather::Count), r.uni());
                s.setDuck(r.uni() < 0.2f ? 1.0f : 0.0f, 0.05f + r.uni());
                s.setMasterGain(0.5f + r.uni());
                if (r.uni() < 0.05f) s.triggerThunder(r.uni());
                std::this_thread::sleep_for(std::chrono::microseconds(200 + (r.u32() % 3000)));
            }
        });
        std::vector<float> buf;
        renderSeconds(s, buf, 60.0f);
        stop = true;
        ctl.join();
        size_t bad = 0;
        float peak = 0.0f;
        for (float v : buf) { if (!std::isfinite(v)) ++bad; else if (std::fabs(v) > peak) peak = std::fabs(v); }
        std::printf("stress: 60 s with concurrent random control calls: non-finite=%zu peak=%.3f\n", bad, peak);
    }

    // ---- benchmark ----
    for (Weather w : {Weather::LightRain, Weather::HeavyStorm, Weather::SeaStorm, Weather::Sandstorm,
                      Weather::ForestDrizzle, Weather::Snow}) {
        WeatherSynth s(kFs, 5);
        s.setFadeSeconds(0.0f);
        s.setWeather(w, 1.0f);
        s.triggerThunder(0.7f);
        std::vector<float> buf;
        buf.reserve((size_t)(kFs * 60) * 2);
        auto t0 = std::chrono::steady_clock::now();
        renderSeconds(s, buf, 60.0f);
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::printf("bench %-15s 60 s audio in %7.1f ms  (%.0fx realtime, %.2f%% of one core)\n",
                    wxa::weatherName(w), ms, 60000.0 / ms, ms / 600.0);
    }
    return 0;
}
