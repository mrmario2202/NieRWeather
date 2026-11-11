// Standalone integration checks: link the real config loader, without the DLL/game.
#include "../src/plugin/config.h"
#include "../src/plugin/zones.h"
#include <clocale>
#include <locale>
#include <stdexcept>
#include <string>

static std::wstring directory;
namespace nw {
const wchar_t* PluginDir() { return directory.c_str(); }
void Log(const char*, ...) {}
const char* ZoneName(int z) {
    static const char* names[] = {"None", "CityRuins", "ResistanceCamp", "Factory",
        "AmusementPark", "PascalsVillage", "Desert", "Forest", "FloodedCity"};
    return names[z];
}
}

static void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static std::wstring IniPath() { return directory + L"NieRWeather.ini"; }
static void Load(const std::string& ini) {
    FILE* f = _wfopen(IniPath().c_str(), L"wb");
    Check(f != nullptr, "open temporary INI");
    const bool written = fwrite(ini.data(), 1, ini.size(), f) == ini.size();
    const bool closed = fclose(f) == 0;
    Check(written && closed, "write temporary INI");
    // Flush the Windows profile API cache between replacements of the same file.
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, IniPath().c_str());
    nw::LoadConfig();
}
struct CommaDecimal : std::numpunct<char> {
    char do_decimal_point() const override { return ','; }
};

static void Run() {
    using nw::g_cfg;
    nw::WriteDefaultConfigIfMissing();
    nw::LoadConfig();
    Check(g_cfg.lightningFlashes && g_cfg.lightningBolts && g_cfg.firstCheckSooner,
          "generated defaults enable lightning and earlier first check");
    FILE* f = _wfopen(IniPath().c_str(), L"rb");
    Check(f != nullptr, "read generated defaults");
    char text[8192] = {};
    const size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    const std::string generated(text, n);
    for (const char* key : {"FirstCheckSooner=1", "LightningFlashes=1", "LightningBolts=1",
                            "PersistWeather=1", "AnnouncementScale=1.0", "AnnouncementX=0.035",
                            "AnnouncementY=0.19", "AnnouncementDuration=5.5", "AnnouncementVolume=1.0", "QualityPreset=Custom"})
        Check(generated.find(key) != std::string::npos, "generated INI contains new keys");

    Load("");
    Check(g_cfg.volume == .8f && g_cfg.maxDurationMin == 15.f &&
          g_cfg.lightningFlashes && g_cfg.lightningBolts && g_cfg.firstCheckSooner,
          "missing keys use defaults");
    for (const char* value : {"0.5junk", "0.5 junk", "1,5", "nan", "NaN", "inf",
                              "-inf", "1e999", "1e", "+", "garbage"}) {
        Load(std::string("[General]\nVolume=") + value + "\n");
        Check(g_cfg.volume == .8f && std::isfinite(g_cfg.volume), value);
    }
    Load("[General]\nVolume= 1.25 \t ; comment\nFootstepVolume=5e-1 # comment\n"
         "[Schedule]\nChance=-1\nFadeSeconds=999\n"
         "[Visual]\nParticleDensity=0\nAtmosphereStrength=2\n");
    Check(g_cfg.volume == 1.25f && g_cfg.footstepVolume == .5f, "comments and exponent");
    Check(g_cfg.chance == 0.f && g_cfg.fadeSeconds == 600.f &&
          g_cfg.particleDensity == 0.f && g_cfg.atmosphereStrength == 2.f,
          "finite values clamp and endpoints survive");
    for (const char* value : {"", " ; empty", "nan", "15junk", "1e999", "2"}) {
        Load(std::string("[Schedule]\nMinDurationMinutes=120\nMaxDurationMinutes=") + value + "\n");
        Check(g_cfg.maxDurationMin == 120.f, "max fallback/clamp respects raised minimum");
    }
    Load("[Visual]\nLightningFlashes=off ; comment\nLightningBolts=YES # comment\n"
         "[Schedule]\nFirstCheckSooner=false\n");
    Check(!g_cfg.lightningFlashes && g_cfg.lightningBolts && !g_cfg.firstCheckSooner,
          "independent flags and earlier first check parsed");
    Load("[Visual]\nLightningFlashes=true\nLightningBolts=0\n"
         "[Schedule]\nFirstCheckSooner=invalid\n");
    Check(g_cfg.lightningFlashes && !g_cfg.lightningBolts && g_cfg.firstCheckSooner,
          "opposite flags and invalid bool default");
    nw::WriteDefaultConfigIfMissing();
    nw::LoadConfig();
    Check(!g_cfg.lightningBolts, "default generation preserves existing INI");

    Load("");
    Check(g_cfg.persistWeather && g_cfg.announcements && g_cfg.announcementScale == 1.f &&
          g_cfg.announcementX == .035f && g_cfg.announcementY == .19f &&
          g_cfg.announcementDuration == 5.5f && g_cfg.announcementVolume == 1.f,
          "announcement and persistence defaults");
    for (const char* value : {"", " ; empty", "garbage", "1junk", "nan", "NaN", "inf", "-inf", "1e999", "1,5"}) {
        const std::string v(value);
        Load("[General]\nAnnouncementScale=" + v + "\nAnnouncementX=" + v +
             "\nAnnouncementY=" + v + "\nAnnouncementDuration=" + v + "\nAnnouncementVolume=" + v + "\n");
        Check(g_cfg.announcementScale == 1.f && g_cfg.announcementX == .035f &&
              g_cfg.announcementY == .19f && g_cfg.announcementDuration == 5.5f &&
              g_cfg.announcementVolume == 1.f, "invalid announcement values use finite defaults");
    }
    Load("[General]\nAnnouncements=off\nPersistWeather=off\nAnnouncementVolume=-1\n"
         "AnnouncementScale=-2\nAnnouncementX=-1\nAnnouncementY=2\nAnnouncementDuration=0\n");
    Check(!g_cfg.announcements && !g_cfg.persistWeather && g_cfg.announcementVolume == 0.f &&
          g_cfg.announcementScale == .65f && g_cfg.announcementX == 0.f &&
          g_cfg.announcementY == 1.f && g_cfg.announcementDuration == 1.f, "announcement lower/clamped bounds");
    Load("[General]\nAnnouncementVolume=3\nAnnouncementScale=2\nAnnouncementX=2\n"
         "AnnouncementY=-1\nAnnouncementDuration=21\n");
    Check(g_cfg.announcements && g_cfg.announcementVolume == 2.f && g_cfg.announcementScale == 1.5f &&
          g_cfg.announcementX == 1.f && g_cfg.announcementY == 0.f &&
          g_cfg.announcementDuration == 20.f, "announcement upper/clamped bounds");
    Load("[General]\nAnnouncementVolume=0\nAnnouncementScale=0.65\nAnnouncementX=0.25 ; x\n"
         "AnnouncementY=0.75 # y\nAnnouncementDuration=1\n");
    Check(g_cfg.announcements && g_cfg.announcementVolume == 0.f && g_cfg.announcementScale == .65f &&
          g_cfg.announcementX == .25f && g_cfg.announcementY == .75f &&
          g_cfg.announcementDuration == 1.f, "ring mute independent; exact lower endpoints and position");
    Load("[General]\nAnnouncementVolume=2\nAnnouncementScale=1.5\nAnnouncementX=1\nAnnouncementY=0\nAnnouncementDuration=20\n");
    Check(g_cfg.announcementVolume == 2.f && g_cfg.announcementScale == 1.5f &&
          g_cfg.announcementX == 1.f && g_cfg.announcementY == 0.f &&
          g_cfg.announcementDuration == 20.f, "exact upper endpoints");

    // Always exercise a comma C++ locale; also try installed comma C locales.
    const std::locale original = std::locale();
    std::locale::global(std::locale(original, new CommaDecimal));
    Load("[General]\nVolume=1.25\nFootstepVolume=1,25\n");
    Check(g_cfg.volume == 1.25f && g_cfg.footstepVolume == 1.f, "C++ locale independent decimals");
    std::locale::global(original);
    const std::string oldC = std::setlocale(LC_NUMERIC, nullptr);
    for (const char* name : {"German_Germany.1252", "de-DE", "French_France.1252"}) {
        if (!std::setlocale(LC_NUMERIC, name)) continue;
        Load("[General]\nVolume=1.25\nFootstepVolume=1,25\n");
        Check(g_cfg.volume == 1.25f && g_cfg.footstepVolume == 1.f, "C locale independent decimals");
    }
    std::setlocale(LC_NUMERIC, oldC.c_str());
    Load("[Visual]\nPuddleReflections=off\nSurfaceOcclusion=yes\nReflectionMemory=off\n");
    Check(!g_cfg.puddleReflections && g_cfg.surfaceOcclusion && !g_cfg.reflectionMemory, "optional rendering quality switches load");
    Load("");
    Check(g_cfg.puddleReflections && !g_cfg.surfaceOcclusion && g_cfg.reflectionMemory, "default rendering quality switches");
    Check(g_cfg.qualityPreset==nw::QualityPreset::Custom && g_cfg.particleDensity==1.f, "absent preset preserves current appearance");
    Load("[Visual]\nQualityPreset=LoW ; laptop\nParticleDensity=2\nPuddleReflections=1\nReflectionMemory=1\nSurfaceOcclusion=1\nAtmosphereStrength=1.3\n[General]\nVolume=1.1\n");
    Check(g_cfg.qualityPreset==nw::QualityPreset::Low && g_cfg.particleDensity==.5f && !g_cfg.puddleReflections && !g_cfg.reflectionMemory && !g_cfg.surfaceOcclusion,
          "Low overrides pre-existing individual quality keys");
    Check(g_cfg.atmosphereStrength==1.3f && g_cfg.volume==1.1f && g_cfg.chance==.25f,
          "presets preserve atmospheric style, sound and scheduling");
    Load("[Visual]\nQualityPreset=Medium\nParticleDensity=2\nPuddleReflections=0\nReflectionMemory=1\nSurfaceOcclusion=1\n");
    Check(g_cfg.qualityPreset==nw::QualityPreset::Medium && g_cfg.particleDensity==.75f && g_cfg.puddleReflections && !g_cfg.reflectionMemory && !g_cfg.surfaceOcclusion,
          "Medium keeps SSR and avoids memory/roof passes");
    Load("[Visual]\nQualityPreset=HIGH\nParticleDensity=0\nPuddleReflections=0\nReflectionMemory=0\nSurfaceOcclusion=0\n");
    Check(g_cfg.qualityPreset==nw::QualityPreset::High && g_cfg.particleDensity==1.f && g_cfg.puddleReflections && g_cfg.reflectionMemory && g_cfg.surfaceOcclusion,
          "High enables full density, memory and precise roof checks");
    Load("[Visual]\nQualityPreset=Custom\nParticleDensity=1.6\nPuddleReflections=0\nReflectionMemory=0\nSurfaceOcclusion=1\n");
    Check(g_cfg.qualityPreset==nw::QualityPreset::Custom && g_cfg.particleDensity==1.6f && !g_cfg.puddleReflections && !g_cfg.reflectionMemory && g_cfg.surfaceOcclusion,
          "switching back to Custom restores individual controls");
    for(const char* preset:{"", "unknown", "2", "nan"}) {
        Load(std::string("[Visual]\nQualityPreset=")+preset+"\nParticleDensity=1.2\nPuddleReflections=0\nSurfaceOcclusion=1\n");
        Check(g_cfg.qualityPreset==nw::QualityPreset::Custom && g_cfg.particleDensity==1.2f && !g_cfg.puddleReflections && g_cfg.surfaceOcclusion,
              "empty/invalid preset safely falls back to Custom values");
    }
    Check(std::string(nw::QualityPresetName(nw::QualityPreset::Low))=="Low" &&
          std::string(nw::QualityPresetName(nw::QualityPreset::Medium))=="Medium" &&
          std::string(nw::QualityPresetName(nw::QualityPreset::High))=="High", "status preset names");
    Load("[Schedule]\nChance=0.4\nMinDurationMinutes=3\nMaxDurationMinutes=6\n");
    Check(g_cfg.regional[6].chance==.4f && g_cfg.regional[6].minDurationMin==3 && g_cfg.regional[6].maxDurationMin==6 &&
          g_cfg.regional[6].look==nw::RegionalLook::Auto && !g_cfg.lifecycleAnnouncements && !g_cfg.lifecycleAnnouncementSound,
          "regional settings inherit global schedule; lifecycle is opt-in");
    Load("[Schedule]\nChance=0.4\nMinDurationMinutes=3\nMaxDurationMinutes=6\n[Weather.Desert]\nWeather=sNoW ; unusual climate\nChance=1\nMinDurationMinutes=20\n");
    Check(g_cfg.regional[6].look==nw::RegionalLook::Snow && g_cfg.regional[6].chance==1 &&
          g_cfg.regional[6].minDurationMin==20 && g_cfg.regional[6].maxDurationMin==20,
          "desert snow selection and raised regional duration default");
    Check(g_cfg.regional[1].look==nw::RegionalLook::Auto && g_cfg.regional[1].chance==.4f,
          "regional override does not change other regions");
    Load("[Weather.Desert]\nWeather=unknown\nChance=nan\nMinDurationMinutes=inf\nMaxDurationMinutes=bad\n[General]\nLifecycleAnnouncements=yes\nLifecycleAnnouncementSound=yes\nAnnouncementCooldownSeconds=0\n");
    Check(g_cfg.regional[6].look==nw::RegionalLook::Auto && g_cfg.regional[6].chance==.25f &&
          g_cfg.regional[6].minDurationMin==5 && g_cfg.regional[6].maxDurationMin==15,
          "invalid regional fields safely inherit bounded defaults");
    Check(g_cfg.lifecycleAnnouncements && g_cfg.lifecycleAnnouncementSound && g_cfg.announcementCooldownSeconds==10,
          "lifecycle switches and minimum cooldown");
    Load("[General]\nAnnouncementCooldownSeconds=99999\n");
    Check(g_cfg.announcementCooldownSeconds==3600,"maximum lifecycle cooldown bounded");
}

int main() {
    wchar_t temp[MAX_PATH], unique[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, temp) || !GetTempFileNameW(temp, L"nwc", 0, unique)) return 1;
    DeleteFileW(unique);
    if (!CreateDirectoryW(unique, nullptr)) return 1;
    directory = std::wstring(unique) + L"\\";
    int result = 0;
    try { Run(); puts("config checks passed"); }
    catch (const std::exception& e) { fprintf(stderr, "config check failed: %s\n", e.what()); result = 1; }
    DeleteFileW(IniPath().c_str());
    RemoveDirectoryW(unique);
    return result;
}
