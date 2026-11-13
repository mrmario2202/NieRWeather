#include "../src/third_party/weather_audio.h"
#include "../src/plugin/zones.h"
#include <chrono>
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
    // (a) snow vs 0.7.7: louder and airier. 0.8.1 then lifts it so it is audible in game, but under the city-rain bed; the 0.8.1 sound pass below locks in its level against 0.8.0 and the heavy kinds.
    double d = now[0].rmsDb - base[0].m.rmsDb;
    require(d >= 1.5 && d <= 3.0, "snow RMS 1.5-3 dB above 0.7.7 (0.8.0 +2.7, 0.8.1 +~2.2 after the level trim)");
    require(now[0].hfShare > base[0].m.hfShare * 1.1, "snow share above 4 kHz increased");
    // (b) rain: mid band up, broadband within +1 dB
    for (int i : {1, 2}) {
        double dr = now[i].rmsDb - base[i].m.rmsDb, db = now[i].bandDb - base[i].m.bandDb;
        require(dr <= 1.0 && dr >= -0.5, "rain broadband RMS within +1 dB");
        require(db >= 2.0, "rain 800-2500 Hz band energy up by at least 2 dB");
    }
    // (d) kinds that must not change (sandstorm's 3.2 kHz cut is checked in soundPassChecks)
    for (int i = 3; i < 10; ++i) {
        if (i == 5) continue;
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

// ---------------------------------------------------------------- 0.8.1 sound pass (snow / thunder crack / sand)
// Band power (dBFS, mono mid) over frames [from, to) of an interleaved stereo capture.
static const double kEdges[6] = {0, 200, 800, 2500, 5000, 24000};
struct Bands { double rmsDb, peakDb, b[5]; };
static Bands bands(const std::vector<float>& st, size_t from = 0, size_t to = 0) {
    const size_t N = 2048, frames = st.size() / 2;
    if (!to || to > frames) to = frames;
    Bands out{}; double sq = 0, pk = 0, p[5] = {}, tot = 0;
    for (size_t i = 2 * from; i < 2 * to; ++i) { sq += (double)st[i] * st[i]; pk = std::fmax(pk, std::fabs(st[i])); }
    std::vector<std::complex<double>> a(N);
    for (size_t at = from; at + N <= to; at += N / 4) {
        for (size_t i = 0; i < N; ++i)
            a[i] = 0.5 * (st[2 * (at + i)] + st[2 * (at + i) + 1]) * (0.5 - 0.5 * std::cos(2 * kPiD * i / N));
        fft(a);
        for (size_t k = 1; k < N / 2; ++k) {
            const double f = k * 48000.0 / N, pw = std::norm(a[k]);
            tot += pw;
            for (int j = 0; j < 5; ++j) if (f >= kEdges[j] && f < kEdges[j + 1]) p[j] += pw;
        }
    }
    const double ms = sq / (2.0 * (to - from));
    out.rmsDb = 10 * std::log10(ms + 1e-20); out.peakDb = 20 * std::log10(pk + 1e-20);
    for (int j = 0; j < 5; ++j) out.b[j] = 10 * std::log10(p[j] / (tot + 1e-30) * ms + 1e-20);
    return out;
}
// Ungated BS.1770 loudness (K-weighting at 48 kHz), for "how loud does it sound" comparisons between kinds.
static double lufs(const std::vector<float>& st) {
    const double b1[3] = {1.53512485958697, -2.69169618940638, 1.19839281085285}, a1[2] = {-1.69065929318241, 0.73248077421585};
    const double a2[2] = {-1.99004745483398, 0.99007225036621};
    double sum = 0;
    for (int c = 0; c < 2; ++c) {
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0, u1 = 0, u2 = 0, z1 = 0, z2 = 0;
        for (size_t i = c; i < st.size(); i += 2) {
            const double x = st[i], y = b1[0] * x + b1[1] * x1 + b1[2] * x2 - a1[0] * y1 - a1[1] * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            const double z = y - 2 * u1 + u2 - a2[0] * z1 - a2[1] * z2;
            u2 = u1; u1 = y; z2 = z1; z1 = z;
            sum += z * z;
        }
    }
    return -0.691 + 10 * std::log10(sum / (st.size() / 2) + 1e-20);
}
// Strike onset: crest factor over the first 300 ms, 10-90% rise time of the 1 ms peak envelope,
// and the jump of >2.5 kHz power in the first 150 ms over the second before the strike.
struct Onset { double crestDb, riseMs, hiJumpDb, peakDb, hiDb, midDb; };   // midDb: 800-2500 Hz, first 150 ms
static Onset onset(const std::vector<float>& st, double t) {
    const size_t s0 = (size_t)(t * 48000), w = 48;
    std::vector<double> env;
    for (size_t at = s0; at < s0 + 48000; at += w) {
        double m = 0;
        for (size_t i = 2 * at; i < 2 * (at + w); ++i) m = std::fmax(m, std::fabs(st[i]));
        env.push_back(m);
    }
    double mx = 0; for (double e : env) mx = std::fmax(mx, e);
    size_t i10 = 0, i90 = 0;
    while (env[i10] < 0.1 * mx) ++i10;
    while (env[i90] < 0.9 * mx) ++i90;
    Bands on = bands(st, s0, s0 + 14400), pre = bands(st, s0 - 48000, s0), hi = bands(st, s0, s0 + 7200);
    auto hiDb = [](const Bands& b) { return 10 * std::log10(std::pow(10, b.b[3] / 10) + std::pow(10, b.b[4] / 10)); };
    return {on.peakDb - on.rmsDb, (double)(i90 - i10), hiDb(hi) - hiDb(pre), on.peakDb, hiDb(hi), hi.b[2]};
}
static const float kNearStrike = 4.f, kFarStrike = 12.f;
// 20 s storm at intensity 1 with a near strike at 4 s and a far one at 12 s (after 3 s settle;
// the automatic-thunder cooldown cannot fire inside this window). base = None: thunder alone.
static std::vector<float> stormWithStrikes(wxa::Weather base) {
    wxa::WeatherSynth s(48000.f, 4242);
    s.setWeather(base, 1.f, 0.f);
    render(s, 3.f);
    std::vector<float> out;
    render(s, kNearStrike, &out); s.triggerThunder(0.15f, -0.3f);
    render(s, kFarStrike - kNearStrike, &out); s.triggerThunder(0.85f, 0.4f);
    render(s, 20.f - kFarStrike, &out);
    return out;
}
static void printBands(const char* name, const Bands& b) {
    std::printf("%-14s rms %7.2f peak %7.2f | <200 %7.2f 200-800 %7.2f 800-2.5k %7.2f 2.5-5k %7.2f >5k %7.2f\n",
                name, b.rmsDb, b.peakDb, b.b[0], b.b[1], b.b[2], b.b[3], b.b[4]);
}
static void printOnset(const char* name, const Onset& o) {
    std::printf("%-14s onset peak %7.2f crest %6.2f dB rise %5.1f ms 0.8-2.5k %7.2f >2.5k %7.2f dB (jump %+6.2f)\n",
                name, o.peakDb, o.crestDb, o.riseMs, o.midDb, o.hiDb, o.hiJumpDb);
}
// Short-term level spread (max - min of 400 ms RMS, dB): pumping / audible looping shows up here.
static double spreadDb(const std::vector<float>& st) {
    double lo = 1e9, hi = -1e9;
    for (size_t at = 0; at + 2 * 19200 <= st.size(); at += 2 * 19200) {
        double s = 0; for (size_t i = at; i < at + 2 * 19200; ++i) s += (double)st[i] * st[i];
        const double d = 10 * std::log10(s / (2 * 19200) + 1e-20);
        lo = std::fmin(lo, d); hi = std::fmax(hi, d);
    }
    return hi - lo;
}
static Onset soloStrike(float d) {
    wxa::WeatherSynth s(48000.f, 4242);
    std::vector<float> out;
    render(s, 1.f, &out); s.triggerThunder(d, 0.f); render(s, 2.f, &out);
    return onset(out, 1.0);
}
// Two near strikes of the same distance a few seconds apart on one synth (strikes at 1 s and 9 s).
static std::vector<float> twoNearStrikes(float d) {
    wxa::WeatherSynth s(48000.f, 4242);
    std::vector<float> out;
    render(s, 1.f, &out); s.triggerThunder(d, 0.f); render(s, 8.f, &out); s.triggerThunder(d, 0.f); render(s, 2.f, &out);
    return out;
}
// Normalised correlation of the 1 ms peak envelopes of the first 150 ms after t0 and t1.
static double crackEnvCorr(const std::vector<float>& st, double t0, double t1) {
    double a[150], b[150], ma = 0, mb = 0;
    for (int k = 0; k < 150; ++k) {
        a[k] = b[k] = 0;
        for (int i = 0; i < 48; ++i) {
            const size_t ia = 2 * ((size_t)(t0 * 48000) + k * 48 + i), ib = 2 * ((size_t)(t1 * 48000) + k * 48 + i);
            a[k] = std::fmax(a[k], std::fabs(st[ia])); b[k] = std::fmax(b[k], std::fabs(st[ib]));
        }
        ma += a[k] / 150; mb += b[k] / 150;
    }
    double sab = 0, saa = 0, sbb = 0;
    for (int k = 0; k < 150; ++k) { sab += (a[k] - ma) * (b[k] - mb); saa += (a[k] - ma) * (a[k] - ma); sbb += (b[k] - mb) * (b[k] - mb); }
    return sab / std::sqrt(saa * sbb + 1e-30);
}
// `--render dir prefix`: write prefix_{snow,storm,sandstorm}.wav and print the measurements (no checks).
static void renderSet(const char* dir, const char* prefix) {
    char path[512];
    struct Item { const char* name; std::vector<float> s; } items[] = {
        {"snow", bed(wxa::Weather::Snow)}, {"storm", stormWithStrikes(wxa::Weather::HeavyStorm)},
        {"sandstorm", bed(wxa::Weather::Sandstorm)}, {"thunder_solo", stormWithStrikes(wxa::Weather::None)}};
    for (auto& it : items) {
        std::snprintf(path, sizeof path, "%s/%s_%s.wav", dir, prefix, it.name);
        wav(path, it.s);
        float full = 0; for (float x : it.s) full = std::fmax(full, std::fabs(x));
        printBands(it.name, bands(it.s));
        std::printf("%-14s loudness %.2f LUFS (ungated), 400 ms level spread %.2f dB\n", it.name, lufs(it.s), spreadDb(it.s));
        if (full >= 1.f) std::printf("%s: SAMPLE AT/ABOVE FULL SCALE\n", it.name);
    }
    for (int w = 1; w < (int)wxa::Weather::Count; ++w)
        std::printf("bed loudness %-15s %.2f LUFS\n", wxa::weatherName((wxa::Weather)w), lufs(bed((wxa::Weather)w)));
    for (int k : {1, 3}) {
        char n[32];
        std::snprintf(n, sizeof n, "%s near", items[k].name); printOnset(n, onset(items[k].s, kNearStrike));
        std::snprintf(n, sizeof n, "%s far", items[k].name); printOnset(n, onset(items[k].s, kFarStrike));
    }
    for (float d : {0.05f, 0.15f, 0.3f, 0.45f, 0.6f}) {
        char n[32]; std::snprintf(n, sizeof n, "solo d=%.2f", d); printOnset(n, soloStrike(d));
    }
    // CPU: wall time to synthesise 120 s (single thread, -O2)
    for (wxa::Weather w : {wxa::Weather::Snow, wxa::Weather::Sandstorm, wxa::Weather::HeavyStorm}) {
        wxa::WeatherSynth s(48000.f, 4242); s.setWeather(w, 1.f, 0.f); render(s, 1.f);
        if (w == wxa::Weather::HeavyStorm) s.triggerThunder(0.1f, 0.f);
        const auto t0 = std::chrono::steady_clock::now();
        render(s, 120.f);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("cpu %-12s %.1f ms per 120 s\n", wxa::weatherName(w), ms);
    }
}

// Locks in the 0.8.1 sound pass. Baselines: the 0.8.0 synth measured with this harness and seed
// (`--render` against the 0.8.0 sources; see build/audio_next/before_metrics.txt).
static void soundPassChecks() {
    const Bands snow080 = {-29.45, -16.23, {-34.38, -32.22, -38.83, -46.37, -47.74}};
    const Bands sand080 = {-25.18, -8.18, {-29.22, -29.29, -34.67, -38.72, -37.31}};
    const double snowLufs080 = -27.43, snowSpread080 = 1.60;
    // 1. snow: 0.8.1 kept the new character (hollow mid wind + airy hiss) but trimmed the level so it sits just
    // under the city rain: about 0.5 dB / 0.2 LU under 0.8.0 overall, still a little above it at 200-800 Hz
    const auto snowS = bed(wxa::Weather::Snow);
    const Bands sn = bands(snowS);
    const double dr = sn.rmsDb - snow080.rmsDb, dl = lufs(snowS) - snowLufs080;
    const double rainLufs = lufs(bed(wxa::Weather::LightRain)), belowRain = rainLufs - lufs(snowS);
    std::printf("sound pass snow: rms %+.2f dB, loudness %+.2f LU, 200-800 %+.2f, 800-2.5k %+.2f, >5k %+.2f, spread %.2f dB, below rain bed %.2f LU\n",
                dr, dl, sn.b[1] - snow080.b[1], sn.b[2] - snow080.b[2], sn.b[4] - snow080.b[4], spreadDb(snowS), belowRain);
    require(dr >= -1.0 && dr <= 0.3, "snow RMS within -1.0..+0.3 dB of 0.8.0");
    require(dl >= -0.7 && dl <= 0.4, "snow loudness within -0.7..+0.4 LU of 0.8.0");
    require(sn.b[1] - snow080.b[1] >= 0.0, "snow 200-800 Hz stays louder than 0.8.0 (hollow mid wind)");
    require(sn.b[2] - snow080.b[2] >= 0.0, "snow 800-2500 Hz stays louder than 0.8.0");
    require(sn.b[4] - snow080.b[4] >= -1.0, "snow keeps its airy layer (>5 kHz within 1 dB of 0.8.0)");
    require(sn.b[0] - snow080.b[0] <= dr, "snow lift is not bass (<200 Hz rises less than broadband)");
    require(spreadDb(snowS) <= snowSpread080 + 0.5, "snow 400 ms level spread stays smooth (no pumping)");
    require(belowRain >= 0.5 && belowRain <= 2.5, "snow loudness below rain bed by 0.5-2.5 LU");
    {
        const double ls = lufs(snowS);
        for (wxa::Weather w : {wxa::Weather::HeavyStorm, wxa::Weather::SeaStorm})
            require(ls < lufs(bed(w)) - 3.0, "snow stays at least 3 LU below storm / sea storm");
        require(ls < lufs(bed(wxa::Weather::Sandstorm)), "snow stays below sandstorm loudness");
    }
    // 2. thunder: near strikes open with a sharp broadband crack (body up to a few kHz), far ones only rumble
    const auto storm = stormWithStrikes(wxa::Weather::HeavyStorm);
    const Onset sNear = onset(storm, kNearStrike), sFar = onset(storm, kFarStrike);
    const Onset n05 = soloStrike(0.05f), n15 = soloStrike(0.15f), m30 = soloStrike(0.3f), f60 = soloStrike(0.6f);
    printOnset("storm near", sNear); printOnset("storm far", sFar);
    printOnset("solo d=0.05", n05); printOnset("solo d=0.15", n15); printOnset("solo d=0.30", m30); printOnset("solo d=0.60", f60);
    require(sNear.riseMs <= 5 && sFar.riseMs >= 200, "near strike rises within 5 ms; far strike swells (>= 200 ms)");
    require(sNear.hiJumpDb >= 6 && sFar.hiJumpDb <= 2, "near strike bursts >2.5 kHz over the rain; far does not");
    require(sNear.midDb >= -27, "near strike crack carries 800-2500 Hz body in the storm (0.8.0: -30.1 dB)");
    for (const Onset* o : {&n05, &n15}) {
        require(o->midDb >= -28 && o->hiDb >= -28, "near solo crack: 800-2500 Hz and >2.5 kHz within the first 150 ms (0.8.0 mid -38.6)");
        require(o->peakDb <= -5.9, "near crack respects the -6 dBFS limiter at master 1");
    }
    require(m30.midDb < n15.midDb - 3 && m30.hiDb < n15.hiDb - 3, "crack strength falls with distance");
    require(f60.hiDb < -70 && f60.riseMs >= 300, "far strike (d >= 0.5) has no crack: rumble only");
    // per-strike variation: two near strikes at the same distance must not sound the same, yet both stay sharp
    for (float d : {0.05f, 0.15f}) {
        const auto two = twoNearStrikes(d);
        const Onset a = onset(two, 1.0), b = onset(two, 9.0);
        const double corr = crackEnvCorr(two, 1.0, 9.0), spec = std::fabs(a.midDb - b.midDb) + std::fabs(a.hiDb - b.hiDb);
        std::printf("two near strikes d=%.2f: env corr %.3f, mid/hi onset difference %.2f dB, rise %.1f / %.1f ms, peak %.2f / %.2f\n",
                    d, corr, spec, a.riseMs, b.riseMs, a.peakDb, b.peakDb);
        require(corr < 0.9 || spec >= 0.5, "two near strikes at the same distance differ in their crack onset");
        for (const Onset* o : {&a, &b}) {
            require(o->riseMs <= 5 && o->peakDb <= -5.9, "varied near strikes keep the 5 ms rise and -6 dBFS peak");
            require(o->midDb >= -29 && o->hiDb >= -29, "varied near strikes keep their crack body");
        }
    }
    // no clipping at the maximum user volume and zone gain with a near strike in a storm
    {
        wxa::WeatherSynth s(48000.f, 99); s.setMasterGain(4.f); s.setZoneGain(4.f, 0.01f);
        s.setWeather(wxa::Weather::HeavyStorm, 1.f, 0.f); render(s, 2.f);
        s.triggerThunder(0.f, 0.f);
        std::vector<float> o; render(s, 3.f, &o);   // render() requires finite and |x| < 0.98
        float pk = 0; for (float x : o) pk = std::fmax(pk, std::fabs(x));
        std::printf("near strike at master 4 / zone 4: peak %.3f\n", pk);
        require(pk < 0.97f, "near crack stays below full scale at maximum gain");
    }
    // 3. sandstorm: broad ~2 dB cut around 3.2 kHz, weight (<800 Hz) untouched
    const Bands sa = bands(bed(wxa::Weather::Sandstorm));
    const double cut = sa.b[3] - sand080.b[3];
    std::printf("sound pass sandstorm: 2.5-5k %+.2f dB, <200 %+.2f, 200-800 %+.2f, 800-2.5k %+.2f, rms %+.2f\n", cut,
                sa.b[0] - sand080.b[0], sa.b[1] - sand080.b[1], sa.b[2] - sand080.b[2], sa.rmsDb - sand080.rmsDb);
    require(cut <= -1.0 && cut >= -2.5, "sandstorm 2.5-5 kHz band reduced by 1-2.5 dB");
    require(std::fabs(sa.b[0] - sand080.b[0]) <= 0.1 && std::fabs(sa.b[1] - sand080.b[1]) <= 0.1,
            "sandstorm weight below 800 Hz unchanged");
    require(sa.b[2] - sand080.b[2] <= 0.05 &&sa.b[2] - sand080.b[2] >= -0.6, "sandstorm 800-2500 Hz only grazed by the cut");
    require(sa.rmsDb - sand080.rmsDb >= -0.3, "sandstorm keeps its level");
}

int main(int argc, char** argv) {
    if (argc > 3 && !std::strcmp(argv[1], "--render")) { renderSet(argv[2], argv[3]); return 0; }
    shelterDetailChecks();
    mixChecks(argc > 2);
    soundPassChecks();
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
