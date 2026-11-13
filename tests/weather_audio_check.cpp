#include "../src/third_party/weather_audio.h"
#include "../src/plugin/zones.h"
#include <complex>
#include <cstring>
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

// ---------------------------------------------------------------- mix evidence (ticket A)
static const double kPiD = 3.14159265358979323846;
struct Metrics { double rmsDb, bandDb, hfShare, above300Db; };  // broadband RMS dBFS, 800-2500 Hz band dBFS, share of power above 4 kHz
static void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> w(std::cos(-2 * kPiD / len), std::sin(-2 * kPiD / len));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> c(1);
            for (size_t k = 0; k < len / 2; ++k, c *= w) {
                auto u = a[i + k], v = a[i + k + len / 2] * c;
                a[i + k] = u + v; a[i + k + len / 2] = u - v;
            }
        }
    }
}
static Metrics analyse(const std::vector<float>& st) {
    const size_t N = 4096, frames = st.size() / 2;
    double tot = 0, band = 0, hf = 0, sq = 0, a300 = 0;
    for (float x : st) sq += (double)x * x;
    std::vector<std::complex<double>> a(N);
    for (size_t at = 0; at + N <= frames; at += N / 2) {
        for (size_t i = 0; i < N; ++i) {
            double w = 0.5 - 0.5 * std::cos(2 * kPiD * i / N);
            a[i] = 0.5 * (st[2 * (at + i)] + st[2 * (at + i) + 1]) * w;
        }
        fft(a);
        for (size_t k = 1; k < N / 2; ++k) {
            const double f = k * 48000.0 / N, p = std::norm(a[k]);
            tot += p;
            if (f >= 800 && f <= 2500) band += p;
            if (f >= 4000) hf += p;
            if (f >= 300) a300 += p;
        }
    }
    const double ms = sq / st.size();
    return {10 * std::log10(ms + 1e-20), 10 * std::log10(band / tot * ms + 1e-20), hf / tot, 10 * std::log10(a300 / tot * ms + 1e-20)};
}
// Open-air weather bed at intensity 1, master 1, fixed seed: 3 s settle, then `seconds` measured.
static std::vector<float> bed(wxa::Weather w, float zoneGain = 1.f, float seconds = 20.f) {
    wxa::WeatherSynth s(48000.f, 4242);
    s.setZoneGain(zoneGain, 0.01f);
    s.setWeather(w, 1.f, 0.f);
    render(s, 3.f);
    std::vector<float> out;
    render(s, seconds, &out);
    return out;
}
static void mixChecks(bool write) {
    struct Base { wxa::Weather w; const char* name; Metrics m; };
    // Measured with the 0.7.7 presets (before ticket A) using this same harness and seed.
    const Base base[] = {
        {wxa::Weather::Snow, "snow", {-32.088, -41.395, 0.009779, 0}},
        {wxa::Weather::LightRain, "light_rain", {-31.590, -36.830, 0.232733, 0}},
        {wxa::Weather::NightDrizzle, "night_drizzle", {-39.375, -45.608, 0.305344, 0}},
        {wxa::Weather::HeavyStorm, "heavy_storm", {-23.129, -29.871, 0.105065, 0}},
        {wxa::Weather::SeaStorm, "sea_storm", {-20.009, -30.808, 0.027872, 0}},
        {wxa::Weather::Sandstorm, "sandstorm", {-25.178, -34.866, 0.071463, 0}},
        {wxa::Weather::VillageRain, "village_rain", {-36.040, -39.640, 0.141970, 0}},
        {wxa::Weather::ForestDrizzle, "forest_drizzle", {-37.528, -39.734, 0.073758, 0}},
        {wxa::Weather::Overcast, "overcast", {-35.094, -47.386, 0.002500, 0}},
        {wxa::Weather::Dust, "dust", {-40.952, -45.532, 0.055829, 0}},
    };
    const bool measureOnly = base[0].m.rmsDb == 0;
    std::puts("mix evidence: broadband RMS dB / 800-2500 Hz band dB / share of power above 4 kHz");
    Metrics now[10];
    for (int i = 0; i < 10; ++i) {
        now[i] = analyse(bed(base[i].w));
        std::printf("%-15s >300Hz %7.2f | now %8.3f %8.3f %.6f | before %8.3f %8.3f %.6f | d rms %+.2f band %+.2f hf x%.2f\n",
                    base[i].name, now[i].above300Db, now[i].rmsDb, now[i].bandDb, now[i].hfShare, base[i].m.rmsDb, base[i].m.bandDb,
                    base[i].m.hfShare, now[i].rmsDb - base[i].m.rmsDb, now[i].bandDb - base[i].m.bandDb,
                    now[i].hfShare / base[i].m.hfShare);
    }
    if (measureOnly) {
        if (write) {
            wav("build/audio_mix_ab/before_rain_city.wav", bed(wxa::Weather::LightRain, 1.f, 10.f));
            wav("build/audio_mix_ab/before_snow.wav", bed(wxa::Weather::Snow, 1.f, 10.f));
            wav("build/audio_mix_ab/before_rain_park.wav", bed(wxa::Weather::NightDrizzle, 1.f, 10.f));
        }
        return;
    }
    // (a) snow: +2..3.5 dB, more power above 4 kHz, still the quietest weather
    double d = now[0].rmsDb - base[0].m.rmsDb;
    require(d >= 2.0 && d <= 3.5, "snow RMS rises 2-3.5 dB");
    require(now[0].hfShare > base[0].m.hfShare * 1.1, "snow share above 4 kHz increased");
    require(now[0].above300Db < now[1].above300Db, "snow stays below city rain (power above 300 Hz)");
    for (int i : {3, 4, 5}) require(now[0].above300Db < now[i].above300Db - 3.0, "snow stays well below storm/sea storm/sandstorm (power above 300 Hz)");
    // (b) rain: mid band up, broadband within +1 dB
    for (int i : {1, 2}) {
        double dr = now[i].rmsDb - base[i].m.rmsDb, db = now[i].bandDb - base[i].m.bandDb;
        require(dr <= 1.0 && dr >= -0.5, "rain broadband RMS within +1 dB");
        require(db >= 2.0, "rain 800-2500 Hz band energy up by at least 2 dB");
    }
    // (d) kinds that must not change
    for (int i = 3; i < 10; ++i) {
        require(std::fabs(now[i].rmsDb - base[i].m.rmsDb) <= 0.2, "other weather unchanged within 0.2 dB");
        require(std::fabs(now[i].bandDb - base[i].m.bandDb) <= 0.2, "other weather mid band unchanged within 0.2 dB");
    }
    require(bed(wxa::Weather::Snow, 1.f, 2.f) == bed(wxa::Weather::Snow, 1.f, 2.f), "fixed seed output is deterministic");
    // (c) zone gain
    const float park = nw::ZoneWeatherGain(nw::Zone_AmusementPark, 1.f);
    require(std::fabs(20 * std::log10(park) - 3.0) < 1e-3, "Park zone gain is +3 dB");
    for (int z = 0; z < nw::Zone_Count; ++z)
        if (z != nw::Zone_AmusementPark) require(nw::ZoneWeatherGain(z, 1.f) == 1.f, "other zones 0 dB");
    require(nw::ZoneWeatherGain(nw::Zone_AmusementPark, 0.f) == 1.f, "zone gain scale 0 disables");
    require(nw::ZoneWeatherGain(-5, 1.f) == 1.f && nw::ZoneWeatherGain(99, 1.f) == 1.f, "unknown zone 0 dB");
    {
        auto flat = bed(wxa::Weather::NightDrizzle, 1.f, 10.f), boosted = bed(wxa::Weather::NightDrizzle, park, 10.f);
        double dz = analyse(boosted).rmsDb - analyse(flat).rmsDb;
        std::printf("Park zone gain on the drizzle bed: %+.3f dB\n", dz);
        require(std::fabs(dz - 3.0) < 0.05, "Park gain measures +3 dB on the weather bed");
        // ramp: same seed, gain moves 1 -> Park (default 1.5 s glide); master low keeps the limiter out so out_a = out_b * g
        wxa::WeatherSynth a(48000.f, 77), b(48000.f, 77);
        a.setMasterGain(.1f); b.setMasterGain(.1f);
        a.setWeather(wxa::Weather::NightDrizzle, 1.f, 0.f); b.setWeather(wxa::Weather::NightDrizzle, 1.f, 0.f);
        render(a, 3.f); render(b, 3.f);
        a.setZoneGain(park);
        std::vector<float> ya, yb; render(a, 8.f, &ya); render(b, 8.f, &yb);
        double prev = 1, maxStep = 0, last = 1; int used = 0;
        for (size_t i = 0; i < ya.size(); ++i) {
            if (std::fabs(yb[i]) < 2e-3f) continue;
            double g = ya[i] / yb[i];
            if (used++) maxStep = std::fmax(maxStep, std::fabs(g - prev));
            prev = last = g;
        }
        std::printf("zone ramp: max gain change between audible samples %.6f, final %.4f (target %.4f)\n", maxStep, last, park);
        require(used > 1000 && maxStep < 0.02, "zone gain ramps without steps");
        require(std::fabs(last - park) < 0.01, "zone gain reaches target");
    }
    // no clipping at the maximum user volume (2.0) with Park gain: render() requires finite and |x| < 0.98
    float peak = 0;
    for (int i = 1; i < (int)wxa::Weather::Count; ++i) {
        wxa::WeatherSynth s(48000.f, 99); s.setMasterGain(2.f); s.setZoneGain(park, 0.01f);
        s.setWeather((wxa::Weather)i, 1.f, 0.f);
        std::vector<float> o; render(s, 8.f, &o);
        for (float x : o) peak = std::fmax(peak, std::fabs(x));
    }
    std::printf("max-volume peak with Park gain across all kinds: %.3f\n", peak);
    if (write) {
        wav("build/audio_mix_ab/after_rain_city.wav", bed(wxa::Weather::LightRain, 1.f, 10.f));
        wav("build/audio_mix_ab/after_snow.wav", bed(wxa::Weather::Snow, 1.f, 10.f));
        wav("build/audio_mix_ab/after_rain_park.wav", bed(wxa::Weather::NightDrizzle, 1.f, 10.f));
        wav("build/audio_mix_ab/after_rain_park_zonegain.wav", bed(wxa::Weather::NightDrizzle, park, 10.f));
    }
}

int main(int argc, char** argv) {
    shelterDetailChecks();
    mixChecks(argc > 2);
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
