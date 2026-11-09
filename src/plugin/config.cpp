#include "config.h"
#include "zones.h"
#include <cstring>
#include <cstdlib>
#include <string>

namespace nw {

Config g_cfg;

static std::wstring IniPath() { return std::wstring(PluginDir()) + L"NieRWeather.ini"; }

static const char* kDefaultIni =
    "; NieRWeather - occasional, zone-specific weather for NieR:Automata\n"
    "; Changes take effect the next time the game starts.\n"
    "\n"
    "[General]\n"
    "Enabled=1\n"
    "; Weather sound volume (0.0 - 2.0)\n"
    "Volume=0.8\n"
    "; Splashy / crunchy footsteps on wet ground, puddles and snow (volume relative to Volume)\n"
    "WetFootsteps=0\n"
    "FootstepVolume=1.0\n"
    "; Where weather is drawn: Auto (before the HUD if possible), BeforeUI, Present (on top of everything)\n"
    "DrawMode=Auto\n"
    "; F9 = start the next weather type now, F10 = clear weather, F11 = cycle debug views\n"
    "Hotkeys=1\n"
    "; Write the game's render pass structure to the log (helps diagnose drawing problems)\n"
    "LogFrameStructure=1\n"
    "\n"
    "[Schedule]\n"
    "; Minutes of outdoor play between weather rolls\n"
    "CheckIntervalMinutes=20\n"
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
    "; Multiplies the number of raindrops / snowflakes / sand streaks (0.0 - 2.0)\n"
    "ParticleDensity=1.0\n"
    "; Multiplies fog / colour changes (0.0 - 2.0)\n"
    "AtmosphereStrength=1.0\n"
    "; 2B (and a partner) get soaked in the rain using the game's own wetness effect, and dry off afterwards\n"
    "CharacterWetness=1\n"
    "\n"
    "[Debug]\n"
    "; Force an event at startup for testing: rain, snow (City Ruins look), or leave empty\n"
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

static std::string GetStr(const char* sec, const char* key, const char* def) {
    std::wstring p = IniPath();
    char path[MAX_PATH * 3];
    WideCharToMultiByte(CP_ACP, 0, p.c_str(), -1, path, sizeof(path), nullptr, nullptr);
    char buf[256];
    GetPrivateProfileStringA(sec, key, def, buf, sizeof(buf), path);
    return buf;
}
static float GetF(const char* sec, const char* key, float def, float lo, float hi) {
    char d[32];
    snprintf(d, sizeof(d), "%g", def);
    float v = (float)atof(GetStr(sec, key, d).c_str());
    if (!std::isfinite(v)) v = def;
    return v < lo ? lo : (v > hi ? hi : v);
}
static bool GetB(const char* sec, const char* key, bool def) {
    std::string s = GetStr(sec, key, def ? "1" : "0");
    return !(s == "0" || _stricmp(s.c_str(), "false") == 0 || _stricmp(s.c_str(), "no") == 0 || _stricmp(s.c_str(), "off") == 0);
}

void LoadConfig() {
    Config c;
    c.enabled = GetB("General", "Enabled", true);
    c.volume = GetF("General", "Volume", 0.8f, 0.f, 2.f);
    c.wetFootsteps = GetB("General", "WetFootsteps", false);
    c.footstepVolume = GetF("General", "FootstepVolume", 1.0f, 0.f, 2.f);
    std::string dm = GetStr("General", "DrawMode", "Auto");
    c.drawMode = _stricmp(dm.c_str(), "BeforeUI") == 0 ? DrawMode::BeforeUI
               : _stricmp(dm.c_str(), "Present") == 0 ? DrawMode::Present : DrawMode::Auto;
    c.hotkeys = GetB("General", "Hotkeys", true);
    c.logFrameStructure = GetB("General", "LogFrameStructure", true);

    c.checkIntervalMin = GetF("Schedule", "CheckIntervalMinutes", 20.f, 0.5f, 600.f);
    c.chance = GetF("Schedule", "Chance", 0.25f, 0.f, 1.f);
    c.minDurationMin = GetF("Schedule", "MinDurationMinutes", 5.f, 0.25f, 600.f);
    c.maxDurationMin = GetF("Schedule", "MaxDurationMinutes", 15.f, c.minDurationMin, 600.f);
    c.fadeSeconds = GetF("Schedule", "FadeSeconds", 60.f, 1.f, 600.f);
    c.snowChance = GetF("Schedule", "SnowChance", 0.10f, 0.f, 1.f);
    c.stormChance = GetF("Schedule", "StormChance", 0.30f, 0.f, 1.f);

    for (int z = 1; z < Zone_Count; ++z) c.zoneEnabled[z] = GetB("Zones", ZoneName(z), z != Zone_Factory);

    c.particleDensity = GetF("Visual", "ParticleDensity", 1.f, 0.f, 2.f);
    c.atmosphereStrength = GetF("Visual", "AtmosphereStrength", 1.f, 0.f, 2.f);
    c.characterWetness = GetB("Visual", "CharacterWetness", true);

    std::string fw = GetStr("Debug", "ForceWeather", "");
    strncpy(c.forceWeather, fw.c_str(), sizeof(c.forceWeather) - 1);
    c.debugView = (int)GetF("Debug", "DebugView", 0.f, 0.f, 2.f);
    c.countContextCalls = GetB("Debug", "CountContextCalls", false);
    g_cfg = c;
}

}  // namespace nw

