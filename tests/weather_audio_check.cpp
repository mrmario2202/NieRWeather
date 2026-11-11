#include "../src/third_party/weather_audio.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <vector>

static void require(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static double render(wxa::WeatherSynth& s, float seconds, std::vector<float>* capture = nullptr) {
    double sum = 0; float buf[960];
    const int blocks = (int)(seconds * 100);
    for (int b = 0; b < blocks; ++b) {
        s.render(buf, 480);
        for (float x : buf) {
            require(std::isfinite(x) && std::fabs(x) < 0.98f, "finite bounded output");
            sum += x * x;
        }
        if (capture) capture->insert(capture->end(), buf, buf + 960);
    }
    return std::sqrt(sum / (blocks * 960));
}
static void wav(const char* path, const std::vector<float>& samples) {
    FILE* f = std::fopen(path, "wb"); require(f != nullptr, "open preview");
    uint32_t bytes = (uint32_t)samples.size() * 2, n = bytes + 36, rate = 48000, byteRate = rate * 4;
    uint16_t pcm = 1, channels = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&n, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    n = 16; fwrite(&n, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&channels, 2, 1, f);
    fwrite(&rate, 4, 1, f); fwrite(&byteRate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    for (float x : samples) { int16_t q = (int16_t)std::lrint(x * 32767.f); fwrite(&q, 2, 1, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    {
        wxa::WeatherSynth silent;
        silent.setDuck(1.f); render(silent, 6.f);
        silent.triggerThunder(0.f); render(silent, 1.f);
        silent.setDuck(0.f, 0.05f);
        require(render(silent, 3.f) == 0 && silent.idle(), "muted thunder is discarded rather than replayed after a menu/cutscene");
    }
    for (int w = 1; w < (int)wxa::Weather::Count; ++w) {
        wxa::WeatherSynth s;
        s.setWeather((wxa::Weather)w, 1.f, 0.f);
        render(s, 2.f);
        double open = render(s, 4.f);
        s.setMuffle(1.f, 0.1f); render(s, 2.f);
        double cover = render(s, 4.f);
        require(open > 1e-6 && cover > 1e-6, "weather audible outside and under cover");
        s.setDuck(1.f); render(s, 6.f); // exercise the actual default 0.35 s smoothing
        require(render(s, 1.f) < 1e-6, "shelter obeys menu duck");
        s.setDuck(0.f, 0.05f); s.setMasterGain(0.f); render(s, 3.f);
        require(render(s, 1.f) < 1e-6, "shelter obeys master mute");
        s.setMasterGain(1.f); s.setWeather(wxa::Weather::None, 0.f, 0.5f);
        render(s, 25.f);
        require(s.idle() && render(s, 1.f) == 0, "clear weather drains tails and becomes silent");
        std::printf("%-16s open %.6f cover %.6f; mute/clear OK\n", wxa::weatherName((wxa::Weather)w), open, cover);
    }
    if (argc > 1) {
        wxa::WeatherSynth s; s.setWeather(wxa::Weather::HeavyStorm, 1.f, 0.f);
        std::vector<float> samples;
        render(s, 6.f, &samples); s.setMuffle(1.f); render(s, 8.f, &samples);
        s.setMuffle(0.f); render(s, 6.f, &samples); s.setWeather(wxa::Weather::None, 0.f, 3.f);
        render(s, 8.f, &samples); wav(argv[1], samples);
    }
    std::puts("PASS: all weather audio checks");
}
