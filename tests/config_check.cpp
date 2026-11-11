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
    for (const char* key : {"FirstCheckSooner=1", "LightningFlashes=1", "LightningBolts=1"})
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
