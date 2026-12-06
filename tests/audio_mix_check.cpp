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
    // Recovery drops active voices as well as pending producer events, without resetting gain controls.
    wxa::WeatherSynth recovered;
    nw::g_synth=&recovered;
    nw::AudioSetFootstepGain(4.f);
    nw::Footsteps()->Trigger(nw::StepKind::Puddle,1.f,0.f,true);
    memset(buf,0,sizeof buf); nw::MixFootsteps(buf,480);
    nw::Footsteps()->Trigger(nw::StepKind::Snow,1.f,0.f,true);
    recovered.triggerThunder(0.f); recovered.render(buf,480); recovered.triggerThunder(0.f);
    nw::AudioSetAlertGain(1.f,true); nw::AudioPlayAlert(1.f);
    memset(buf,0,sizeof buf); nw::MixAlert(buf,480); nw::AudioPlayAlert(1.f);
    nw::DiscardTransientAudio();
    recovered.render(buf,480); nw::MixFootsteps(buf,480); nw::MixAlert(buf,480);
    for(float x:buf) check(x==0.f,"recovery discards queued and playing footsteps/ring/thunder");
    nw::Footsteps()->Trigger(nw::StepKind::Puddle,1.f,0.f,true);
    memset(buf,0,sizeof buf); nw::MixFootsteps(buf,480);
    float fresh=0;for(float x:buf)fresh+=fabsf(x);
    check(fresh>0,"fresh footsteps still work after discard");
    recovered.triggerThunder(0.f); recovered.render(buf,480);
    fresh=0;for(float x:buf)fresh+=fabsf(x);
    check(fresh>0,"fresh thunder works after discard");
    nw::g_synth=nullptr;

    // Live gain is independent from the trigger and ramps rather than stepping.
    nw::g_ring=nw::AlertRing{}; nw::g_alertGainCurrent=0.f;
    nw::g_alertReq.store(0);nw::g_alertSeen=0;nw::g_alertStopping=false;
    nw::AudioSetAlertGain(1.f,true);nw::AudioPlayAlert(1.f);
    memset(buf,0,sizeof buf);nw::MixAlert(buf,1);
    check(nw::g_alertGainCurrent>0 && nw::g_alertGainCurrent<.01f,"ring gain has a smooth attack");
    for(int b=0;b<12;++b){memset(buf,0,sizeof buf);nw::MixAlert(buf,480);}
    nw::AudioSetAlertGain(0.f,true);
    for(int b=0;b<73;++b){memset(buf,0,sizeof buf);nw::MixAlert(buf,480);}
    check(nw::g_ring.Active(),"mute fixture still inside third ring, not naturally finished");
    for(float x:buf)check(x==0.f,"live ring gain zero mutes an already playing tone");
    nw::AudioSetAlertGain(1.f,true);
    for(int b=0;b<10;++b){memset(buf,0,sizeof buf);nw::MixAlert(buf,480);}
    fresh=0;for(float x:buf)fresh+=fabsf(x);
    check(fresh>0,"live unmute resumes current ring time without another trigger");
    nw::AudioPlayAlert(1.f);memset(buf,0,sizeof buf);nw::MixAlert(buf,480);
    nw::AudioSetAlertGain(1.f,false);nw::AudioPlayAlert(1.f);
    for(int b=0;b<35;++b){memset(buf,0,sizeof buf);nw::MixAlert(buf,480);}
    check(!nw::g_ring.Active(),"disabling announcements cancels active ring after short ramp");
    nw::AudioSetAlertGain(1.f,true);memset(buf,0,sizeof buf);nw::MixAlert(buf,480);
    for(float x:buf)check(x==0.f,"reenabling never replays active or pending disabled alerts");
    nw::AudioPlayAlert(1.f);
    for(int b=0;b<5;++b){memset(buf,0,sizeof buf);nw::MixAlert(buf,480);}
    fresh=0;for(float x:buf)fresh+=fabsf(x);
    check(fresh>0,"fresh ring request works after reenable");
    nw::g_thunderAt=1.f;nw::g_outputReady.store(false);
    nw::AudioTick(.01f,0,0,1,0);
    check(nw::g_thunderAt<0,"unavailable output drops delayed render-thread thunder");

    // Focus mute: losing the foreground ramps the device mix to exact silence in 120 ms without steps; regaining it
    // ramps back. The real probe is swapped for a fake so the result does not depend on this console's focus.
    static bool fakeFocus = true;
    nw::g_focusProbe = [] { return fakeFocus; };
    nw::g_focusGainCur = 1.f; nw::g_focusLast = true;
    const float maxStep = 1.f / (0.12f * 48000.f) + 1e-6f;
    auto focusBlocks = [&](int blocks, float* last) {
        float prev = *last;
        for (int b = 0; b < blocks; ++b) {
            for (float& x : buf) x = 0.5f;
            nw::ApplyFocusGain(buf, 480);
            for (int f = 0; f < 480; ++f) {
                const float g = buf[2 * f] / 0.5f;
                check(buf[2 * f] == buf[2 * f + 1], "focus gain is the same on both channels");
                check(fabsf(g - prev) <= maxStep, "focus gain ramps without steps (no clicks)");
                prev = g;
            }
        }
        *last = prev;
    };
    float g = 1.f;
    focusBlocks(3, &g);
    check(g == 1.f && nw::g_focused.load(), "focused: mix passes unchanged");
    fakeFocus = false;
    focusBlocks(11, &g);
    check(g > 0.f, "120 ms ramp: still fading after 110 ms");
    focusBlocks(3, &g);   // 140 ms: the ramp (12 blocks, +-1 sample of float rounding) is over
    for (float x : buf) check(x == 0.f, "unfocused: device mix is exact silence after the ramp");
    check(!nw::g_focused.load() && nw::g_focusGain.load() == 0.f, "focus state reported for diagnostics");
    fakeFocus = true;
    focusBlocks(14, &g);
    for (float x : buf) check(x == 0.5f, "refocused: mix restored after the ramp");
    nw::g_focusProbe = nw::ProcessHasForeground;
    printf("PASS: final mix safety; stressed raw peak %.3f protected %.3f; focus mute ramp\n", rawPeak, safePeak);
}
