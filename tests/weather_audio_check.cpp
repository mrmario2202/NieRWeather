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
static void shelterDetailChecks() {
    // Low master gain deliberately keeps all versions below the limiter, so the local contribution
    // can be isolated from identical distant weather without nonlinear limiter-history differences.
    wxa::WeatherSynth normal(48000.f,2468), explicitDefault(48000.f,2468),
                      noDetail(48000.f,2468), boosted(48000.f,2468);
    wxa::WeatherSynth* versions[]={&normal,&explicitDefault,&noDetail,&boosted};
    explicitDefault.setShelterDetailGain(1.f);
    noDetail.setShelterDetailGain(-1.f); // API lower clamp = 0
    boosted.setShelterDetailGain(3.f);  // API upper clamp = 2
    std::vector<float> outside[4], covered[4];
    for(int j=0;j<4;++j) {
        versions[j]->setMasterGain(.1f);
        versions[j]->setWeather(wxa::Weather::LightRain,.4f,0.f);
        render(*versions[j],2.f);render(*versions[j],.2f,&outside[j]);
    }
    require(outside[0]==outside[1] && outside[0]==outside[2] && outside[0]==outside[3],
            "shelter detail setting leaves outdoor output bit-identical");
    double zeroRms=0;
    for(int j=0;j<4;++j) {
        versions[j]->setMuffle(1.f,.05f);render(*versions[j],2.f);
        const double rms=render(*versions[j],.5f,&covered[j]);
        if(j==2)zeroRms=rms;
    }
    require(covered[0]==covered[1],"explicit/default shelter gain one has exact original mix");
    require(zeroRms>1e-6,"zero shelter detail retains distant muffled rain");
    double detail=0,twice=0;
    for(size_t i=0;i<covered[0].size();++i) {
        detail+=std::fabs(covered[0][i]-covered[2][i]);
        twice+=std::fabs(covered[3][i]-covered[2][i]);
    }
    require(detail>1e-4 && twice>1.9*detail && twice<2.1*detail,
            "shelter gain scales local taps/drips independently of the distant bed");

    normal.setShelterDetailGain(0.f);
    std::vector<float> ramp,baseline,zero;
    render(normal,.1f,&ramp);render(explicitDefault,.1f,&baseline);render(noDetail,.1f,&zero);
    int exercised=0;
    for(size_t i=0;i<ramp.size();++i) {
        const double local=baseline[i]-zero[i];
        const double envelope=std::exp(-((double)(i/2)+1.0)/(48000.0*.08));
        require(std::fabs((ramp[i]-zero[i])-local*envelope)<1e-6,
                "live shelter gain follows sample-wise smooth ramp instead of a step");
        if(std::fabs(local)>1e-7)++exercised;
    }
    require(exercised>20,"ramp fixture contains actual local shelter transients");
    render(normal,1.5f);render(explicitDefault,1.5f);render(noDetail,1.5f);
    ramp.clear();zero.clear();render(normal,.1f,&ramp);render(noDetail,.1f,&zero);
    // Match the reference's elapsed time before returning outdoors.
    render(explicitDefault,.1f);
    require(ramp==zero,"settled zero removes only shelter detail exactly");
    for(auto* s : {&normal,&explicitDefault,&noDetail}) {s->setMuffle(0.f,.05f);render(*s,3.f);}
    ramp.clear();baseline.clear();zero.clear();
    render(normal,.2f,&ramp);render(explicitDefault,.2f,&baseline);render(noDetail,.2f,&zero);
    require(ramp==baseline && ramp==zero,
            "changing shelter detail never changes the outdoor weather RNG sequence on return");
    boosted.setDuck(1.f);render(boosted,6.f);
    require(render(boosted,1.f)==0,"boosted shelter detail obeys menu duck");
    boosted.setDuck(0.f,.05f);boosted.setMasterGain(0.f);render(boosted,3.f);
    require(render(boosted,1.f)==0,"boosted shelter detail obeys master mute");
    boosted.setMasterGain(1.f);boosted.setWeather(wxa::Weather::None,0.f,.5f);render(boosted,25.f);
    require(boosted.idle() && render(boosted,1.f)==0,"boosted shelter detail clears and drains normally");
}

int main(int argc, char** argv) {
    shelterDetailChecks();
    {
        wxa::WeatherSynth silent;
        silent.setDuck(1.f); render(silent, 6.f);
        silent.triggerThunder(0.f); render(silent, 1.f);
        silent.setDuck(0.f, 0.05f);
        require(render(silent, 3.f) == 0 && silent.idle(), "muted thunder is discarded rather than replayed after a menu/cutscene");
    }
    {
        wxa::WeatherSynth discarded;
        discarded.triggerThunder(0.f); render(discarded,.1f);
        discarded.triggerThunder(0.f); discarded.discardTransientEvents();
        require(render(discarded,.5f)==0,"discard removes active and pending thunder");
        discarded.triggerThunder(0.f);
        require(render(discarded,.2f)>0,"fresh thunder remains functional after discard");
        discarded.setWeather(wxa::Weather::LightRain,1.f,0.f);render(discarded,1.f);
        discarded.setWeather(wxa::Weather::None,0.f,0.f); discarded.discardTransientEvents();
        require(render(discarded,.2f)==0,"discard removes old impact tails without creating new weather");
        wxa::WeatherSynth kept(48000.f,1234), reference(48000.f,1234);
        kept.setWeather(wxa::Weather::Snow,1.f,2.f);reference.setWeather(wxa::Weather::Snow,1.f,2.f);
        render(kept,1.f);render(reference,1.f);kept.discardTransientEvents();
        float left[960],right[960];
        for(int b=0;b<150;++b){
            kept.render(left,480);reference.render(right,480);
            for(int i=0;i<960;++i)require(left[i]==right[i],"discard preserves ambient RNG, current morph and control targets");
        }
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
