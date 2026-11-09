#include "../src/plugin/footsteps.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <cstdint>
using namespace nw;
static void wav(const char* path, const std::vector<float>& s) {
    FILE* f = fopen(path, "wb"); uint32_t n = (uint32_t)s.size(), rate = 48000, bytes = n * 2;
    fwrite("RIFF", 1, 4, f); uint32_t v = 36 + bytes; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); uint16_t fmt = 1, ch = 2; fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f);
    v = rate * 4; fwrite(&v, 4, 1, f); uint16_t ba = 4, bps = 16; fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    for (float x : s) { int16_t q = (int16_t)lrintf(fmaxf(-1.f, fminf(1.f, x)) * 32767.f); fwrite(&q, 2, 1, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    const char* names[3] = {"damp", "puddle", "snow"};
    for (int k = 0; k < 3; ++k) {
        FootstepSynth fs(48000.f);
        std::vector<float> buf(48000 * 2 * 6, 0.f);
        double peak = 0, sum = 0;
        for (int blk = 0; blk < 48000 * 6 / 480; ++blk) {
            double t = blk * 0.01;
            // walking for 3 s (2 steps/s), running for 2.5 s (3 steps/s), then a landing
            static double next = 0.0; if (blk == 0) next = 0.1;
            if (t >= next && t < 5.4) { bool run = t > 3.0; fs.Trigger((StepKind)k, run ? 1.1f : 0.9f, (int)(t * 10) % 2 ? 0.15f : -0.15f, false); next += run ? 0.33 : 0.5; }
            if (blk == 560) fs.Trigger((StepKind)k, 1.4f, 0.f, true);
            fs.Mix(&buf[blk * 480 * 2], 480, 0.8f);
        }
        for (float x : buf) { peak = fmax(peak, fabs(x)); sum += x * x; }
        printf("%-7s peak %.3f  rms %.4f (%.1f dBFS)\n", names[k], peak, sqrt(sum / buf.size()), 20 * log10(sqrt(sum / buf.size())));
        char p[512]; snprintf(p, sizeof(p), "%s\\steps_%s.wav", argv[1], names[k]); wav(p, buf);
    }
}
