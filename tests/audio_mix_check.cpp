#include "../src/plugin/audio_out.cpp"
#include <limits>
#include <cstdlib>
namespace nw { void Log(const char*, ...) {} }
static void check(bool ok, const char* why) { if (!ok) { fprintf(stderr, "FAIL: %s\n", why); exit(1); } }
int main() {
    float samples[] = {0.f, .1f, -.8f, 2.f, -9.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()};
    nw::ProtectMix(samples, 7);
    check(samples[0] == 0 && samples[1] == .1f && samples[2] == -.8f, "normal mix remains unchanged");
    for (float x : samples) check(std::isfinite(x) && fabsf(x) <= .98f, "extreme/nonfinite samples contained");
    float rawPeak = 0, safePeak = 0;
    for (int kind = 0; kind < 3; ++kind) {
        wxa::WeatherSynth weather; weather.setWeather(wxa::Weather::HeavyStorm, 1.f, 0.f); weather.setMasterGain(2.f);
        nw::FootstepSynth feet;
        float buf[960];
        for (int block = 0; block < 100; ++block) {
            if (block % 10 == 0) for (int j = 0; j < 8; ++j) feet.Trigger((nw::StepKind)kind, 1.35f, 0.f, true);
            weather.render(buf, 480); feet.Mix(buf, 480, 4.f); // maximum configured combined gain
            for (float x : buf) rawPeak = fmaxf(rawPeak, fabsf(x));
            nw::ProtectMix(buf, 960);
            for (float x : buf) { check(std::isfinite(x) && fabsf(x) <= .98f, "mixed weather and footsteps safe"); safePeak = fmaxf(safePeak, fabsf(x)); }
        }
    }
    check(rawPeak > 1.f, "stress fixture actually exceeds full scale before protection");
    nw::FootstepsInit(48000.f); nw::AudioSetFootstepGain(4.f);
    float buf[960];
    for (int b = 0; b < 30; ++b) {
        memset(buf, 0, sizeof buf);
        nw::Footsteps()->Trigger(nw::StepKind::Puddle, 1.f, 0.f, true);
        nw::MixFootsteps(buf, 480);
    }
    nw::AudioSetFootstepGain(0.f); // pause menu or live disabling of WetFootsteps
    for (int b = 0; b < 70; ++b) {
        memset(buf, 0, sizeof buf);
        nw::Footsteps()->Trigger(nw::StepKind::Puddle, 1.f, 0.f, true);
        nw::MixFootsteps(buf, 480);
    }
    for (float x : buf) check(x == 0.f, "muted footsteps produce exact silence even with queued triggers");
    printf("PASS: final mix safety; stressed raw peak %.3f protected %.3f\n", rawPeak, safePeak);
}
