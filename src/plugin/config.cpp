#include "config.h"
#include "zones.h"
#include <cstring>
#include <cstdlib>
#include <string>
#include <sstream>
#include <locale>

namespace nw {

Config g_cfg;
static bool g_densityOverrideOn = false;
static float g_densityOverride = 1.f, g_configuredDensity = 1.f;

const char* QualityPresetName(QualityPreset preset) {
    switch (preset) {
    case QualityPreset::Low: return "Low";
    case QualityPreset::Medium: return "Medium";
    case QualityPreset::High: return "High";
    default: return "Custom";
    }
}

static std::wstring IniPath() { return std::wstring(PluginDir()) + L"NieRWeather.ini"; }

static const char* kDefaultIni =
    "; NieRWeather - occasional, zone-specific weather for NieR:Automata\n"
    "; Most changes apply while the game runs (a few seconds after saving this file).\n"
    "; Enabled and DrawMode need a game restart.\n"
    "; Numbers use a decimal point (0.25); inline ; and # comments are allowed.\n"
    "\n"
    "[General]\n"
    "Enabled=1\n"
    "; Keep natural weather in a separate state file, paused across restarts (never game saves).\n"
    "; Debug-forced weather, preview and freeze are not saved.\n"
    "PersistWeather=1\n"
    "; Weather sound volume (0.0 - 2.0)\n"
    "Volume=0.8\n"
    "; Nearby roof taps/eaves drips only (0.0 - 2.0); 0 retains distant muffled weather.\n"
    "ShelterDetailVolume=1.0\n"
    "; Built-in per-zone weather boost (Amusement Park +3 dB so rain is not lost under the music): 0 = off, 1 = default, 2 = double the dB.\n"
    "ZoneWeatherGain=1.0\n"
    "; Also follow the game's own sliders: Master x Environment for weather, Master x Sound Effects for footsteps / alerts\n"
    "FollowGameVolume=1\n"
    "; Splashy / crunchy footsteps on wet ground, puddles and snow (volume relative to Volume)\n"
    "WetFootsteps=0\n"
    "FootstepVolume=1.0\n"
    "; Announce new weather with an incoming-call ring and a HUD message (volume relative to Volume)\n"
    "Announcements=1\n"
    "; Optional easing/cleared panels for natural events; follow-up rings are separately opt-in.\n"
    "LifecycleAnnouncements=0\n"
    "LifecycleAnnouncementSound=0\n"
    "AnnouncementCooldownSeconds=60\n"
    "; Ring volume only (0 mutes the ring; 0.0 - 2.0).\n"
    "AnnouncementVolume=1.0\n"
    "; Card and font scale (0.65 - 1.5); position as screen fractions (0 - 1), clamped to fit.\n"
    "AnnouncementScale=1.0\n"
    "AnnouncementX=0.035\n"
    "AnnouncementY=0.19\n"
    "; Hold time in seconds (1 - 20), plus the short reveal and fade.\n"
    "AnnouncementDuration=5.5\n"
    "; Where weather is drawn: Auto (before the HUD if possible), BeforeUI, Present (on top of everything)\n"
    "DrawMode=Auto\n"
    "; F9 = start the next weather type now (rain -> storm -> snow -> clear -> auto = preview off), F10 = clear weather\n"
    "; Debug keys: F11 = cycle debug views, F8 = preview another zone's look here, F7 = lightning strike\n"
    "; F6 = show current local weather without changing it (silent HUD card)\n"
    "Hotkeys=1\n"
    "; Write the game's render pass structure to the log (helps diagnose drawing problems)\n"
    "LogFrameStructure=1\n"
    "\n"
    "[Schedule]\n"
    "; Minutes of outdoor play between weather rolls\n"
    "CheckIntervalMinutes=20\n"
    "; Make the first weather roll after about one third of the interval\n"
    "FirstCheckSooner=1\n"
    "; Chance (0-1) that a roll starts weather\n"
    "Chance=0.25\n"
    "MinDurationMinutes=5\n"
    "MaxDurationMinutes=15\n"
    "; Fade in / fade out time\n"
    "FadeSeconds=60\n"
    "; Share of City Ruins weather that is snow instead of rain (the rare NieR Replicant callback)\n"
    "SnowChance=0.10\n"
    "; Share of City Ruins rain that turns into a thunderstorm with lightning\n"
    "StormChance=0.30\n"
    "\n"
    "[Zones]\n"
    "CityRuins=1\n"
    "ResistanceCamp=1\n"
    "Factory=0\n"
    "AmusementPark=1\n"
    "PascalsVillage=1\n"
    "Desert=1\n"
    "Forest=1\n"
    "FloodedCity=1\n"
    "\n"
    "[Visual]\n"
    "; Custom keeps the individual quality settings below (the existing/default appearance).\n"
    "; Low / Medium / High override ParticleDensity, PuddleReflections, ReflectionMemory and SurfaceOcclusion.\n"
    "QualityPreset=Custom\n"
    "; Multiplies the number of raindrops / snowflakes / sand streaks (0.0 - 2.0)\n"
    "ParticleDensity=1.0\n"
    "; Multiplies fog / colour changes (0.0 - 2.0)\n"
    "AtmosphereStrength=1.0\n"
    "; Storm sky flashes and visible lightning bolts can be disabled independently\n"
    "LightningFlashes=1\n"
    "LightningBolts=1\n"
    "; Screen-space puddle reflections; 0 keeps cheaper sky-colour reflections\n"
    "PuddleReflections=1\n"
    "; Puddles keep reflecting lights and sky you looked at a moment ago, even once they are off screen\n"
    "ReflectionMemory=1\n"
    "; More precise roof checks for wet/snow ground (extra GPU cost; off-screen roofs cannot be detected)\n"
    "SurfaceOcclusion=0\n"
    "; 2B (and a partner) get soaked in the rain using the game's own wetness effect, and dry off afterwards\n"
    "CharacterWetness=1\n"
    "\n"
    "[Debug]\n"
    "; Per-region overrides use sections such as [Weather.Desert] (see README).\n"
    "; Chance and Min/MaxDurationMinutes inherit Schedule values when absent.\n"
    "; Weather=Auto/Rain/Snow/Storm/Sandstorm/Drizzle/Mist; Snow allows desert snow.\n"
    "; Force an event at startup for testing: rain, storm or snow (storm / snow are City Ruins looks), or leave empty\n"
    "ForceWeather=\n"
    "; 0 = off, 1 = show depth, 2 = show sky-openness / zone colour\n"
    "DebugView=0\n";

void WriteDefaultConfigIfMissing() {
    std::wstring p = IniPath();
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (!f) return;
    fputs(kDefaultIni, f);
    fclose(f);
}

// Value of a key with inline comments (; or #) and surrounding spaces removed; `def` if missing or empty.
// Wide API so install paths outside the ANSI code page work.
static std::string GetStr(const char* sec, const char* key, const char* def) {
    wchar_t wsec[64], wkey[64], wbuf[256];
    MultiByteToWideChar(CP_UTF8, 0, sec, -1, wsec, 64);
    MultiByteToWideChar(CP_UTF8, 0, key, -1, wkey, 64);
    GetPrivateProfileStringW(wsec, wkey, L"", wbuf, 256, IniPath().c_str());
    char buf[768];
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, sizeof(buf), nullptr, nullptr);
    std::string s = buf;
    size_t c = s.find_first_of(";#");
    if (c != std::string::npos) s.resize(c);
    size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    s = b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
    return s.empty() ? std::string(def) : s;
}
static float GetF(const char* sec, const char* key, float def, float lo, float hi) {
    // Fallbacks obey the same bounds, including a raised minimum duration.
    def = std::isfinite(def) ? (def < lo ? lo : (def > hi ? hi : def)) : lo;
    std::string s = GetStr(sec, key, "");
    if (s.empty()) return def;
    // INI decimals always use '.', regardless of the process/user locale.
    std::istringstream input(s);
    input.imbue(std::locale::classic());
    float v = 0.f;
    const bool parsed = bool(input >> v);
    if (!parsed || !std::isfinite(v) || (input >> std::ws, !input.eof())) {
        Log("config: [%s] %s=%s is not a number - using %g", sec, key, s.c_str(), def);
        return def;
    }
    float r = v < lo ? lo : (v > hi ? hi : v);
    if (r != v) Log("config: [%s] %s=%g out of range - using %g", sec, key, v, r);
    return r;
}
static bool GetB(const char* sec, const char* key, bool def) {
    std::string s = GetStr(sec, key, "");
    const char* v = s.c_str();
    if (!_stricmp(v, "1") || !_stricmp(v, "true") || !_stricmp(v, "yes") || !_stricmp(v, "on")) return true;
    if (!_stricmp(v, "0") || !_stricmp(v, "false") || !_stricmp(v, "no") || !_stricmp(v, "off")) return false;
    if (!s.empty()) Log("config: [%s] %s=%s should be 1 or 0 - using %d", sec, key, v, (int)def);
    return def;
}

struct IniSignature {
    FILETIME written = {};
    DWORD sizeHigh = 0, sizeLow = 0;
};
static IniSignature g_loadedSignature, g_pendingSignature;
static bool g_haveLoadedSignature = false, g_havePendingSignature = false;
static bool SameSignature(const IniSignature& a, const IniSignature& b) {
    return CompareFileTime(&a.written, &b.written) == 0 && a.sizeHigh == b.sizeHigh && a.sizeLow == b.sizeLow;
}
static bool SignatureFromHandle(HANDLE file, IniSignature* out) {
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!GetFileInformationByHandle(file, &info)) return false;
    *out = {info.ftLastWriteTime, info.nFileSizeHigh, info.nFileSizeLow};
    return true;
}
struct IniReadGuard {
    HANDLE file = INVALID_HANDLE_VALUE;
    explicit IniReadGuard(const wchar_t* path) {
        // Deny concurrent writers and atomic replacement while all profile reads run.
        file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    ~IniReadGuard() { if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
};
static bool TryLoadConfig(const IniSignature* expected = nullptr) {
    const std::wstring path = IniPath();
    // Drop cached profile data before taking the guard; cache flushing may need write access.
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
    IniReadGuard read(path.c_str());
    IniSignature before;
    if (read.file == INVALID_HANDLE_VALUE || !SignatureFromHandle(read.file, &before) ||
        (expected && !SameSignature(before, *expected))) return false;
    Config c;
    c.enabled = GetB("General", "Enabled", true);
    c.persistWeather = GetB("General", "PersistWeather", true);
    c.volume = GetF("General", "Volume", 0.8f, 0.f, 2.f);
    c.shelterDetailVolume = GetF("General", "ShelterDetailVolume", 1.f, 0.f, 2.f);
    c.zoneWeatherGain = GetF("General", "ZoneWeatherGain", 1.f, 0.f, 2.f);
    c.wetFootsteps = GetB("General", "WetFootsteps", false);
    c.footstepVolume = GetF("General", "FootstepVolume", 1.0f, 0.f, 2.f);
    c.announcements = GetB("General", "Announcements", true);
    c.lifecycleAnnouncements = GetB("General", "LifecycleAnnouncements", false);
    c.lifecycleAnnouncementSound = GetB("General", "LifecycleAnnouncementSound", false);
    c.announcementCooldownSeconds = GetF("General", "AnnouncementCooldownSeconds", 60.f, 10.f, 3600.f);
    c.followGameVolume = GetB("General", "FollowGameVolume", true);
    c.reflectionMemory = GetB("Visual", "ReflectionMemory", true);
    c.announcementVolume = GetF("General", "AnnouncementVolume", 1.0f, 0.f, 2.f);
    c.announcementScale = GetF("General", "AnnouncementScale", 1.f, .65f, 1.5f);
    c.announcementX = GetF("General", "AnnouncementX", .035f, 0.f, 1.f);
    c.announcementY = GetF("General", "AnnouncementY", .19f, 0.f, 1.f);
    c.announcementDuration = GetF("General", "AnnouncementDuration", 5.5f, 1.f, 20.f);
    std::string dm = GetStr("General", "DrawMode", "Auto");
    c.drawMode = _stricmp(dm.c_str(), "BeforeUI") == 0 ? DrawMode::BeforeUI
               : _stricmp(dm.c_str(), "Present") == 0 ? DrawMode::Present : DrawMode::Auto;
    c.hotkeys = GetB("General", "Hotkeys", true);
    c.logFrameStructure = GetB("General", "LogFrameStructure", true);

    c.checkIntervalMin = GetF("Schedule", "CheckIntervalMinutes", 20.f, 0.5f, 600.f);
    c.firstCheckSooner = GetB("Schedule", "FirstCheckSooner", true);
    c.chance = GetF("Schedule", "Chance", 0.25f, 0.f, 1.f);
    c.minDurationMin = GetF("Schedule", "MinDurationMinutes", 5.f, 0.25f, 600.f);
    c.maxDurationMin = GetF("Schedule", "MaxDurationMinutes", 15.f, c.minDurationMin, 600.f);
    c.fadeSeconds = GetF("Schedule", "FadeSeconds", 60.f, 1.f, 600.f);
    c.snowChance = GetF("Schedule", "SnowChance", 0.10f, 0.f, 1.f);
    c.stormChance = GetF("Schedule", "StormChance", 0.30f, 0.f, 1.f);

    for (int z = 1; z < Zone_Count; ++z) c.zoneEnabled[z] = GetB("Zones", ZoneName(z), z != Zone_Factory);
    static_assert(Zone_Count <= 16, "Increase regional configuration capacity for new zones");
    for (int z = 1; z < Zone_Count; ++z) {
        const std::string section = std::string("Weather.") + ZoneName(z);
        auto& region = c.regional[z];
        region.chance = GetF(section.c_str(), "Chance", c.chance, 0.f, 1.f);
        region.minDurationMin = GetF(section.c_str(), "MinDurationMinutes", c.minDurationMin, .25f, 600.f);
        region.maxDurationMin = GetF(section.c_str(), "MaxDurationMinutes", c.maxDurationMin, region.minDurationMin, 600.f);
        const std::string weather = GetStr(section.c_str(), "Weather", "Auto");
        const char* names[] = {"Auto","Rain","Snow","Storm","Sandstorm","Drizzle","Mist"};
        bool found = false;
        for (int i = 0; i < 7; ++i) if (!_stricmp(weather.c_str(), names[i])) { region.look = (RegionalLook)i; found = true; break; }
        if (!found) Log("config: [%s] Weather=%s unknown - using Auto", section.c_str(), weather.c_str());
    }

    c.particleDensity = GetF("Visual", "ParticleDensity", 1.f, 0.f, 2.f);
    c.atmosphereStrength = GetF("Visual", "AtmosphereStrength", 1.f, 0.f, 2.f);
    c.lightningFlashes = GetB("Visual", "LightningFlashes", true);
    c.lightningBolts = GetB("Visual", "LightningBolts", true);
    c.puddleReflections = GetB("Visual", "PuddleReflections", true);
    c.surfaceOcclusion = GetB("Visual", "SurfaceOcclusion", false);
    c.characterWetness = GetB("Visual", "CharacterWetness", true);

    std::string quality = GetStr("Visual", "QualityPreset", "Custom");
    if (!_stricmp(quality.c_str(), "Low")) c.qualityPreset = QualityPreset::Low;
    else if (!_stricmp(quality.c_str(), "Medium")) c.qualityPreset = QualityPreset::Medium;
    else if (!_stricmp(quality.c_str(), "High")) c.qualityPreset = QualityPreset::High;
    else if (_stricmp(quality.c_str(), "Custom")) Log("config: unknown QualityPreset=%s - using Custom", quality.c_str());
    switch (c.qualityPreset) {
    case QualityPreset::Low:
        c.particleDensity = .5f; c.puddleReflections = c.reflectionMemory = c.surfaceOcclusion = false; break;
    case QualityPreset::Medium:
        c.particleDensity = .75f; c.puddleReflections = true; c.reflectionMemory = c.surfaceOcclusion = false; break;
    case QualityPreset::High:
        c.particleDensity = 1.f; c.puddleReflections = c.reflectionMemory = c.surfaceOcclusion = true; break;
    default: break;
    }

    std::string fw = GetStr("Debug", "ForceWeather", "");
    strncpy(c.forceWeather, fw.c_str(), sizeof(c.forceWeather) - 1);
    c.debugView = (int)GetF("Debug", "DebugView", 0.f, 0.f, 2.f);
    c.countContextCalls = GetB("Debug", "CountContextCalls", false);
    IniSignature after;
    if (!SignatureFromHandle(read.file, &after) || !SameSignature(before, after)) return false;
    g_configuredDensity = c.particleDensity;
    c.particleDensity = EffectiveParticleDensity(g_densityOverrideOn, g_densityOverride, c.particleDensity);
    g_cfg = c;
    g_loadedSignature = after;
    g_haveLoadedSignature = true;
    g_havePendingSignature = false;
    return true;
}

bool DensityOverrideActive() { return g_densityOverrideOn; }
float ConfiguredParticleDensity() { return g_configuredDensity; }
void SetDensityOverride(bool on, float value) {
    g_densityOverrideOn = on; g_densityOverride = value;
    g_cfg.particleDensity = EffectiveParticleDensity(on, value, g_configuredDensity);
}

void LoadConfig() {
    if (!TryLoadConfig()) Log("config: INI busy or unreadable - keeping current settings");
}

bool ReloadConfigIfChanged() {
    WIN32_FILE_ATTRIBUTE_DATA fa = {};
    if (!GetFileAttributesExW(IniPath().c_str(), GetFileExInfoStandard, &fa)) {
        g_havePendingSignature = false;
        return false;
    }
    const IniSignature observed = {fa.ftLastWriteTime, fa.nFileSizeHigh, fa.nFileSizeLow};
    if (g_haveLoadedSignature && SameSignature(observed, g_loadedSignature)) {
        g_havePendingSignature = false;
        return false;
    }
    // Debounce using consecutive poll observations, never by sleeping on the render thread.
    if (!g_havePendingSignature || !SameSignature(observed, g_pendingSignature)) {
        g_pendingSignature = observed;
        g_havePendingSignature = true;
        return false;
    }
    if (!TryLoadConfig(&observed)) return false; // busy/changed: retain last good settings and retry
    Log("config: NieRWeather.ini changed - reloaded (Enabled and DrawMode still need a restart)");
    return true;
}

}  // namespace nw

