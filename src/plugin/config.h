// NieRWeather - user configuration (NieRWeather.ini next to the DLL).
#pragma once
#include "common.h"

namespace nw {

enum class DrawMode { Auto = 0, BeforeUI = 1, Present = 2 };
enum class QualityPreset { Custom = 0, Low, Medium, High };
const char* QualityPresetName(QualityPreset preset);
enum class RegionalLook { Auto = 0, Rain, Snow, Storm, Sandstorm, Drizzle, Mist };
struct RegionalWeather {
    float chance = -1, minDurationMin = -1, maxDurationMin = -1; // inherit global values
    RegionalLook look = RegionalLook::Auto;
};

struct Config {
    // [General]
    bool enabled = true;
    bool persistWeather = true;  // separate mod checkpoint; never writes game saves
    float volume = 0.8f;          // 0..2
    float zoneWeatherGain = 1.f;     // 0..2 scale of the built-in per-zone weather gain table (0 off); missing key = 1
    float shelterDetailVolume = 1.f; // 0..2, nearby roof taps/eaves only; distant weather remains
    DrawMode drawMode = DrawMode::Auto;
    bool hotkeys = true;          // F9 cycle forced weather, F10 clear, F11 debug view
    int debugView = 0;            // 0 off, 1 depth, 2 openness/zone tint
    bool logFrameStructure = true;
    bool countContextCalls = false; // [Debug] diagnostic

    // [Schedule]
    float checkIntervalMin = 20.f;
    float chance = 0.25f;
    float minDurationMin = 5.f;
    float maxDurationMin = 15.f;
    float fadeSeconds = 60.f;
    float snowChance = 0.10f;     // share of City Ruins weather events that are snow
    float stormChance = 0.30f;    // share of (non-snow) City Ruins rain events that are thunderstorms
    bool firstCheckSooner = true; // first roll happens after ~1/3 of the interval

    // [Zones] per-zone enable (index = ZoneId)
    bool zoneEnabled[16] = {true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true};
    RegionalWeather regional[16] = {}; // [Weather.<zone name>], independent from zone enable flags

    // [Visual]
    QualityPreset qualityPreset = QualityPreset::Custom; // presets override the four quality controls below
    float particleDensity = 1.0f; // 0..2
    float atmosphereStrength = 1.0f;
    bool lightningFlashes = true; // storm sky illumination
    bool lightningBolts = true;   // visible lightning geometry
    bool puddleReflections = true; // screen-space reflections; off keeps inexpensive sky reflections
    bool reflectionMemory = true;  // remember what the camera saw so off-screen lights still reflect in puddles
    bool surfaceOcclusion = false; // optional per-pixel roof checks for wet/snow ground (extra GPU cost)
    bool wetFootsteps = false;     // splashy/crunchy footstep sounds on wet ground or snow
    float footstepVolume = 1.0f;
    bool announcements = true;     // ring + HUD message when weather starts
    bool lifecycleAnnouncements = false; // opt-in easing and cleared panels, natural events only
    bool lifecycleAnnouncementSound = false; // follow-up rings are separately opt-in
    float announcementCooldownSeconds = 60.f; // lifecycle panels; new-event alerts have priority
    bool followGameVolume = true;  // scale by the game's Master x Environment (weather) / Sound Effects (steps, ring)
    float announcementVolume = 1.0f; // independent ring volume; 0 mutes only the ring
    float announcementScale = 1.0f; // 0.65..1.5, relative to resolution scaling
    float announcementX = 0.035f, announcementY = 0.19f; // screen fractions, 0..1
    float announcementDuration = 5.5f; // hold seconds, 1..20 (plus reveal/fade)
    bool characterWetness = true; // soak 2B/partner in rain via the game's wet system

    // [Debug]
    char forceWeather[32] = "";   // e.g. "rain", "snow", "sandstorm" - forces an event immediately
};

extern Config g_cfg;
void LoadConfig(); // stable readable load; busy/unreadable files retain the current settings
bool ReloadConfigIfChanged(); // changed timestamp/size must survive two polls; busy saves are retried
void WriteDefaultConfigIfMissing();

// Runtime ParticleDensity override for the test channel: memory only (the INI is never written), applied on top of
// every (re)load so an INI edit cannot cancel it, gone at exit. render.cpp keeps reading g_cfg.particleDensity.
inline float EffectiveParticleDensity(bool overrideOn, float overrideValue, float configured) {
    return overrideOn ? overrideValue : configured;
}
bool DensityOverrideActive();
float ConfiguredParticleDensity();                 // what the INI / preset says, ignoring the override
void SetDensityOverride(bool on, float value);     // takes effect immediately

}  // namespace nw

