// Standalone integration checks: link the real config loader, without the DLL/game.
#include "../src/plugin/config.h"
#include "../src/plugin/zones.h"
#include <clocale>
#include <locale>
#include <cstdarg>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

static std::wstring directory;
namespace nw {
const wchar_t* PluginDir() { return directory.c_str(); }
std::vector<std::string> g_logLines;
void Log(const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    g_logLines.push_back(buf);
}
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
static FILETIME Stamp(unsigned step) {
    const ULONGLONG value = 132000000000000000ull + (ULONGLONG)step * 10000000ull;
    return {(DWORD)value, (DWORD)(value >> 32)};
}
static void WriteAt(const std::wstring& path, const std::string& ini, unsigned step) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(file != INVALID_HANDLE_VALUE, "open controlled INI write");
    DWORD written = 0;
    const FILETIME time = Stamp(step);
    const bool ok = WriteFile(file, ini.data(), (DWORD)ini.size(), &written, nullptr) && written == ini.size() &&
                    FlushFileBuffers(file) && SetFileTime(file, nullptr, nullptr, &time);
    CloseHandle(file);
    Check(ok, "write controlled INI timestamp");
}
static void ReloadChecks() {
    using nw::g_cfg;
    // No call to ReloadConfigIfChanged before this test: the startup load must establish its own baseline.
    WriteAt(IniPath(), "[General]\nVolume=1.25\nHotkeys=0\n", 1);
    nw::LoadConfig();
    Check(g_cfg.volume == 1.25f && !g_cfg.hotkeys, "startup config loaded");
    WriteAt(IniPath(), "[General]\nVolume=0.25\n", 2);
    Check(!nw::ReloadConfigIfChanged() && g_cfg.volume == 1.25f, "first changed observation debounced");
    Check(nw::ReloadConfigIfChanged() && g_cfg.volume == .25f && g_cfg.hotkeys,
          "edit before first poll is applied rather than marked already loaded");
    Check(!nw::ReloadConfigIfChanged(), "unchanged config applies only once");

    HANDLE writer = CreateFileW(IniPath().c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(writer != INVALID_HANDLE_VALUE, "hold editor write handle");
    const std::string partial = "[General]\n";
    DWORD written = 0; FILETIME time = Stamp(3);
    Check(WriteFile(writer, partial.data(), (DWORD)partial.size(), &written, nullptr) &&
          written == partial.size() && FlushFileBuffers(writer) && SetFileTime(writer, nullptr, nullptr, &time),
          "publish partial save while writer remains open");
    for (int i=0; i<3; ++i)
        Check(!nw::ReloadConfigIfChanged() && g_cfg.volume == .25f, "busy partial save retains last good config");
    nw::LoadConfig();
    Check(g_cfg.volume == .25f, "explicit load also retains settings while file is busy");
    const std::string complete = "[General]\nVolume=0.75\nHotkeys=0\n";
    Check(SetFilePointer(writer, 0, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER && SetEndOfFile(writer),
          "replace editor partial contents");
    time = Stamp(4);
    Check(WriteFile(writer, complete.data(), (DWORD)complete.size(), &written, nullptr) &&
          written == complete.size() && FlushFileBuffers(writer) && SetFileTime(writer, nullptr, nullptr, &time),
          "finish complete editor save");
    CloseHandle(writer);
    Check(!nw::ReloadConfigIfChanged(), "completed save observes debounce");
    Check(nw::ReloadConfigIfChanged() && g_cfg.volume == .75f && !g_cfg.hotkeys,
          "busy file retried successfully after editor closes");
    Check(!nw::ReloadConfigIfChanged(), "retried save applies only once");

    const std::wstring replacement = IniPath() + L".replacement";
    WriteAt(replacement, "[General]\nVolume=1.5\nHotkeys=1\n", 5);
    Check(MoveFileExW(replacement.c_str(), IniPath().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
          "atomic editor replacement");
    // Deliberately omit the old fixture's profile-cache flush: production must refresh it itself.
    Check(!nw::ReloadConfigIfChanged(), "atomic replacement debounced");
    Check(nw::ReloadConfigIfChanged() && g_cfg.volume == 1.5f && g_cfg.hotkeys,
          "atomic replacement loads without external cache flushing");
    Check(!nw::ReloadConfigIfChanged(), "atomic replacement applies only once");
    WriteAt(IniPath(), "[General]\nVolume=1.0\n; changed length, preserved timestamp\n", 5);
    Check(!nw::ReloadConfigIfChanged(), "size-only change debounced");
    Check(nw::ReloadConfigIfChanged() && g_cfg.volume == 1.f, "file size participates in change signature");

    WriteAt(IniPath(), "", 6);
    Check(!nw::ReloadConfigIfChanged(), "empty file debounced");
    Check(nw::ReloadConfigIfChanged() && g_cfg.volume == .8f && g_cfg.hotkeys,
          "deliberate stable empty INI retains defaults semantics");
    WriteAt(IniPath(), "[General]\nHotkeys=0\n", 7);
    Check(!nw::ReloadConfigIfChanged() && nw::ReloadConfigIfChanged() && !g_cfg.hotkeys && g_cfg.volume == .8f,
          "deliberate sparse INI retains missing-key defaults");
    WriteAt(IniPath(), "[General]\nVolume=1.25\n", 8);
    Check(!nw::ReloadConfigIfChanged(), "first candidate observation");
    WriteAt(IniPath(), "[General]\nVolume=1.75\n", 9);
    Check(!nw::ReloadConfigIfChanged() && g_cfg.volume == .8f, "changing candidate restarts debounce");
    Check(nw::ReloadConfigIfChanged() && g_cfg.volume == 1.75f, "only stable newest candidate applies");
    Check(DeleteFileW(IniPath().c_str()), "remove INI during atomic-save gap");
    Check(!nw::ReloadConfigIfChanged() && g_cfg.volume == 1.75f, "missing-file gap retains current config");
    WriteAt(IniPath(), "[General]\nVolume=0.5\n", 10);
    Check(!nw::ReloadConfigIfChanged() && nw::ReloadConfigIfChanged() && g_cfg.volume == .5f,
          "recreated INI applies after a fresh debounce");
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

    Load("");
    Check(g_cfg.shelterDetailVolume==1.f,"shelter detail defaults preserve existing mix");
    for(const char* value : {"", " ; missing", "garbage", "0.5junk", "nan", "inf", "1e999", "1,5"}) {
        Load(std::string("[General]\nShelterDetailVolume=")+value+"\n");
        Check(g_cfg.shelterDetailVolume==1.f,"invalid shelter detail uses bounded finite default");
    }
    Load("[General]\nShelterDetailVolume=-3\n");
    Check(g_cfg.shelterDetailVolume==0.f,"shelter detail lower bound");
    Load("[General]\nShelterDetailVolume=3\n");
    Check(g_cfg.shelterDetailVolume==2.f,"shelter detail upper bound");
    Load("[General]\nShelterDetailVolume=0.25 ; quiet cover\n");
    Check(g_cfg.shelterDetailVolume==.25f,"shelter detail decimal and inline comment");

    Load("");
    Check(g_cfg.zoneWeatherGain==1.f,"existing INI without ZoneWeatherGain keeps the built-in zone gain");
    for(const char* value : {"", " ; missing", "garbage", "nan", "inf", "1,5"}) {
        Load(std::string("[General]\nZoneWeatherGain=")+value+"\n");
        Check(g_cfg.zoneWeatherGain==1.f,"invalid ZoneWeatherGain uses default");
    }
    Load("[General]\nZoneWeatherGain=-1\n");
    Check(g_cfg.zoneWeatherGain==0.f,"ZoneWeatherGain lower bound disables");
    Load("[General]\nZoneWeatherGain=5\n");
    Check(g_cfg.zoneWeatherGain==2.f,"ZoneWeatherGain upper bound");
    Load("[General]\nZoneWeatherGain=0.5 ; half\n");
    Check(g_cfg.zoneWeatherGain==.5f,"ZoneWeatherGain decimal and inline comment");

    // Always exercise a comma C++ locale; also try installed comma C locales.
    const std::locale original = std::locale();
    std::locale::global(std::locale(original, new CommaDecimal));
    Load("[General]\nVolume=1.25\nFootstepVolume=1,25\nShelterDetailVolume=0.5\n");
    Check(g_cfg.volume == 1.25f && g_cfg.footstepVolume == 1.f && g_cfg.shelterDetailVolume == .5f, "C++ locale independent decimals");
    std::locale::global(original);
    const std::string oldC = std::setlocale(LC_NUMERIC, nullptr);
    for (const char* name : {"German_Germany.1252", "de-DE", "French_France.1252"}) {
        if (!std::setlocale(LC_NUMERIC, name)) continue;
        Load("[General]\nVolume=1.25\nFootstepVolume=1,25\nShelterDetailVolume=0.5\n");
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
    ReloadChecks();
}

// Every shipped example must load through the real parser without a single config warning.
static void ExampleChecks() {
    wchar_t exe[MAX_PATH];
    Check(GetModuleFileNameW(nullptr, exe, MAX_PATH) > 0, "locate test executable");
    std::wstring dir = exe;  // <repo>/build/config_check.exe -> <repo>
    for (int up = 0; up < 2; ++up) dir = dir.substr(0, dir.find_last_of(L"\\/"));
    const std::wstring examples = dir + L"\\examples\\";
    WIN32_FIND_DATAW found;
    HANDLE h = FindFirstFileW((examples + L"*.ini").c_str(), &found);
    Check(h != INVALID_HANDLE_VALUE, "examples directory not found next to build directory");
    int count = 0; bool seen[4] = {};
    const wchar_t* expected[4] = {L"RegionalWeather.ini", L"Quiet.ini", L"Performance.ini", L"Frequent.ini"};
    do {
        FILE* f = _wfopen((examples + found.cFileName).c_str(), L"rb");
        Check(f != nullptr, "open example INI");
        std::string text; char chunk[4096]; size_t n;
        while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) text.append(chunk, n);
        fclose(f);
        nw::g_logLines.clear();
        Load(text);
        if (!nw::g_logLines.empty()) {
            fprintf(stderr, "example %ls produced: %s\n", found.cFileName, nw::g_logLines[0].c_str());
            Check(false, "example INI produced a config warning");
        }
        ++count;
        for (int i = 0; i < 4; ++i) if (!_wcsicmp(found.cFileName, expected[i])) seen[i] = true;
    } while (FindNextFileW(h, &found));
    FindClose(h);
    Check(count >= 4 && seen[0] && seen[1] && seen[2] && seen[3], "all four expected example INIs found");
}

int main() {
    wchar_t temp[MAX_PATH], unique[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, temp) || !GetTempFileNameW(temp, L"nwc", 0, unique)) return 1;
    DeleteFileW(unique);
    if (!CreateDirectoryW(unique, nullptr)) return 1;
    directory = std::wstring(unique) + L"\\";
    int result = 0;
    try { Run(); ExampleChecks(); puts("config checks passed"); }
    catch (const std::exception& e) { fprintf(stderr, "config check failed: %s\n", e.what()); result = 1; }
    DeleteFileW(IniPath().c_str());
    RemoveDirectoryW(unique);
    return result;
}
