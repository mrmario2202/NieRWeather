// Offline check of the weather alert ring: renders it exactly as the game plays it (alert_ring.h), writes
// build/alert_preview.wav (listen to it) and verifies length, level, tone timing and a clean start/end.
#include "../src/plugin/alert_ring.h"
#include <cmath>
#include <cstdio>
#include <vector>

static int fails = 0;
static void check(bool ok, const char* what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }

// energy of one frequency in a window (Goertzel)
static float Tone(const std::vector<float>& x, int start, int len, float freq, float fs) {
    float k = 2.f * std::cos(6.2831853f * freq / fs), s1 = 0, s2 = 0;
    for (int i = start; i < start + len && i < (int)x.size(); ++i) { float s0 = x[i] + k * s1 - s2; s2 = s1; s1 = s0; }
    return std::sqrt(s1 * s1 + s2 * s2 - k * s1 * s2) / len;
}

int main(int argc, char** argv) {
    const float fs = 48000.f;
    nw::AlertRing ring;
    ring.Start(1.f);
    int total = (int)(nw::AlertRing::Length() * fs) + 4800;
    std::vector<float> st(total * 2, 0.f);
    for (int off = 0; off < total; off += 480) ring.Mix(&st[off * 2], (uint32_t)(total - off < 480 ? total - off : 480), fs);
    std::vector<float> m(total);
    float peak = 0;
    for (int i = 0; i < total; ++i) { m[i] = st[2 * i]; peak = std::fmax(peak, std::fabs(m[i])); }

    check(!ring.Active(), "ring finishes on its own");
    check(peak > 0.05f && peak < 0.3f, "peak level between 0.05 and 0.3 at full announcement volume");
    float tail = 0;
    for (int i = (int)(nw::AlertRing::Length() * fs) + 480; i < total; ++i) tail = std::fmax(tail, std::fabs(m[i]));
    check(tail < 1e-3f, "silent after the last ring (filters settle)");
    // tone timing: each ring has tone A then tone B, and nothing between rings
    for (int r = 0; r < nw::AlertRing::kRings; ++r) {
        float t0 = nw::AlertRing::kOpen + r * nw::AlertRing::kRing;
        int a = (int)((t0 + 0.015f) * fs), b = (int)((t0 + nw::AlertRing::kBeep + nw::AlertRing::kGap + 0.015f) * fs), w = (int)(0.035f * fs);
        int quiet = (int)((t0 + 0.25f) * fs);
        float aA = Tone(m, a, w, nw::AlertRing::kToneA, fs), aB = Tone(m, a, w, nw::AlertRing::kToneB, fs);
        float bA = Tone(m, b, w, nw::AlertRing::kToneA, fs), bB = Tone(m, b, w, nw::AlertRing::kToneB, fs);
        float qA = Tone(m, quiet, w, nw::AlertRing::kToneA, fs);
        char msg[96];
        snprintf(msg, sizeof msg, "ring %d: G6 then D6, pause after (A %.4f/%.4f, B %.4f/%.4f, pause %.5f)", r + 1, aA, aB, bB, bA, qA);
        check(aA > 8 * aB && bB > 8 * bA && qA < aA * 0.02f, msg);
    }
    // the first sample has no step (click-free start)
    check(std::fabs(m[0]) < 0.02f, "starts without a step");

    const char* path = argc > 1 ? argv[1] : "build/alert_preview.wav";
    if (FILE* f = fopen(path, "wb")) {   // 16-bit PCM stereo, ring at the level the game uses with Volume=0.8
        int n = total;
        unsigned data = n * 4, riff = 36 + data, fmtLen = 16, rate = 48000, byteRate = rate * 4;
        unsigned short pcm = 1, chn = 2, align = 4, bits = 16;
        fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmtLen, 4, 1, f);
        fwrite(&pcm, 2, 1, f); fwrite(&chn, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&byteRate, 4, 1, f);
        fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
        for (int i = 0; i < n * 2; ++i) { short v = (short)std::lrint(std::fmax(-1.f, std::fmin(1.f, st[i] * 0.8f)) * 32767); fwrite(&v, 2, 1, f); }
        fclose(f);
        printf("wrote %s (%.2f s)\n", path, n / fs);
    }
    printf(fails ? "FAILED\n" : "PASS: alert ring\n");
    return fails;
}
