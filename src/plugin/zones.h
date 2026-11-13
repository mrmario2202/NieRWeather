// NieRWeather - zones, per-zone weather looks.
#pragma once
#include "common.h"
#include "../third_party/weather_audio.h"

namespace nw {

enum ZoneId : int {
    Zone_None = 0,
    Zone_CityRuins,
    Zone_ResistanceCamp,
    Zone_Factory,
    Zone_AmusementPark,
    Zone_PascalsVillage,
    Zone_Desert,
    Zone_Forest,
    Zone_FloodedCity,
    Zone_Count
};
const char* ZoneName(int z);
int ZoneFromName(const char* name);  // case-insensitive, -1 if unknown

// Zone from world XZ position (grid built from the game's own area-script volumes).
int ZoneAt(float x, float z);

// Built-in weather-bed gain per zone in dB (the zone's music/ambience masks quiet rain): Amusement Park +3, others 0.
inline float ZoneWeatherGainDb(int zone) { return zone == Zone_AmusementPark ? 3.0f : 0.0f; }
// Linear gain for WeatherSynth::setZoneGain. scale 0 disables (1.0), 1 = built-in table, up to 2 doubles the dB.
inline float ZoneWeatherGain(int zone, float scale) {
    if (!(scale > 0.f)) return 1.0f;
    if (scale > 2.f) scale = 2.f;
    return std::pow(10.0f, ZoneWeatherGainDb(zone) * scale / 20.0f);
}

enum class Precip : int { None = 0, Rain = 1, Snow = 2, Sand = 3 };

// A complete weather look. Everything blends linearly between looks.
struct Look {
    // precipitation
    float rain = 0, snow = 0, sand = 0;   // particle amounts 0..1
    float windX = 0, windZ = 0;           // horizontal wind (m/s) - tilts rain, drives sand/snow drift
    float streak = 1;                     // rain streak length multiplier
    // atmosphere (applied before UI, after the game's tonemap)
    float fogR = 0.6f, fogG = 0.62f, fogB = 0.65f;
    float fogDensity = 0;                 // 1/m - exponential distance fog
    float fogSky = 0;                     // 0..1 how much the sky turns into fog colour (overcast)
    float fogFalloff = 0;                 // 1/m - fog thins out with height above the ground (0 = even everywhere)
    float fogEven = 1;                    // 0..1 share of the fog that does not thin out with height
    float clouds = 0;                     // 0..1 contrast of the cloud deck in the overcast sky (0 = flat grey)
    float desat = 0;                      // 0..1
    float tintR = 1, tintG = 1, tintB = 1;
    float exposure = 1;                   // multiplier
    float lightning = 0;                  // flashes per minute
    float wet = 0;                        // 0..1 "wet look" (darker, contrastier ground)
    // audio
    wxa::Weather audio = wxa::Weather::None;
    float audioIntensity = 0;
};

enum class EventKind : int { None = 0, Normal = 1, Snow = 2, Storm = 3 }; // Auto snow/storm rolls are City-only; presets can override
enum class AlertPhase { Approaching = 0, Easing, Cleared, Selected, Status, Auto, ZonePreview };
const char* EventKindName(EventKind k);
// Weather alert wording: header like "WEATHER ALERT  /  CITY RUINS", body like "Thunderstorm approaching."
// Status callers pass the final visible look and surface outputs; defaults preserve existing alert callers.
void AlertText(int zone, EventKind kind, const wchar_t** place, const wchar_t** body, AlertPhase phase = AlertPhase::Approaching,
               const Look* visibleLook = nullptr, float groundWet = 0, float snowCover = 0);

// Context for Status cards, set by WeatherSystem when it emits one (same thread as the HUD formatter):
// whether an F9 preview is active and which zone look (F8) is being previewed (-1 = none).
void AlertSetStatusNote(bool manualPreview, int previewZone);

// The look a zone gets for a given event kind (EventKind::None -> clear look).
Look ZoneLook(int zone, EventKind kind);
Look LerpLook(const Look& a, const Look& b, float t);

}  // namespace nw
