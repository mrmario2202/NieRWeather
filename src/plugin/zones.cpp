#include "zones.h"
#include <cstring>
#include <cwchar>
#include "config.h"
#include <vector>

namespace nw {

#include "../generated/zone_grid.inc"

static const char* kZoneNames[Zone_Count] = {"None", "CityRuins", "ResistanceCamp", "Factory", "AmusementPark",
                                             "PascalsVillage", "Desert", "Forest", "FloodedCity"};

const char* ZoneName(int z) { return (z >= 0 && z < Zone_Count) ? kZoneNames[z] : "?"; }

int ZoneFromName(const char* name) {
    for (int i = 0; i < Zone_Count; ++i)
        if (_stricmp(name, kZoneNames[i]) == 0) return i;
    return -1;
}

static std::vector<uint8_t>& Grid() {
    static std::vector<uint8_t> g = [] {
        std::vector<uint8_t> v;
        v.reserve(kZoneGridW * kZoneGridH);
        for (const auto& run : kZoneGridRLE) v.insert(v.end(), run[1], (uint8_t)run[0]);
        v.resize(kZoneGridW * kZoneGridH, 0);
        return v;
    }();
    return g;
}

int ZoneAt(float x, float z) {
    if (!std::isfinite(x) || !std::isfinite(z)) return Zone_None;
    float fi = floorf((x - kZoneGridX0) / kZoneGridCell);
    float fj = floorf((z - kZoneGridZ0) / kZoneGridCell);
    // Check in float space before conversion: extreme finite coordinates can
    // overflow an int during a bad/transitioning camera read.
    if (fi < 0 || fj < 0 || fi >= kZoneGridW || fj >= kZoneGridH) return Zone_None;
    int i = (int)fi, j = (int)fj;
    return Grid()[j * kZoneGridW + i];
}

Look LerpLook(const Look& a, const Look& b, float t) {
    Look r;
#define L(f) r.f = lerpf(a.f, b.f, t)
    L(rain); L(snow); L(sand); L(windX); L(windZ); L(streak);
    L(fogR); L(fogG); L(fogB); L(fogDensity); L(fogSky); L(fogFalloff); L(fogEven); L(clouds); L(desat);
    L(tintR); L(tintG); L(tintB); L(exposure); L(lightning); L(wet);
#undef L
    r.audio = t < 0.5f ? a.audio : b.audio;
    r.audioIntensity = lerpf(a.audioIntensity, b.audioIntensity, t);
    return r;
}

// ------------------------------------------------------------------ looks
// Clear look: identity grade, no fog, no particles. Fog colour kept neutral so blends start sensibly.
static Look Clear() { return Look{}; }

static Look CityRuinsRain() {
    Look l;
    l.rain = 0.75f; l.windX = 2.0f; l.windZ = 0.8f; l.streak = 1.0f;
    l.clouds = 0.6f;
    l.fogR = 0.58f; l.fogG = 0.61f; l.fogB = 0.64f; l.fogDensity = 0.0045f; l.fogSky = 0.75f;
    l.fogFalloff = 1.f / 40.f; l.fogEven = 0.5f;
    l.desat = 0.35f; l.tintR = 0.93f; l.tintG = 0.96f; l.tintB = 1.0f; l.exposure = 0.82f;
    l.wet = 0.7f; l.lightning = 0.0f;
    l.audio = wxa::Weather::LightRain; l.audioIntensity = 0.85f;
    return l;
}

static Look CityRuinsStorm() {  // thunderstorm: heavier, darker, gusty, with lightning
    Look l;
    l.rain = 0.95f; l.windX = 4.5f; l.windZ = 1.8f; l.streak = 1.2f;
    l.fogR = 0.46f; l.fogG = 0.49f; l.fogB = 0.55f; l.fogDensity = 0.0060f; l.fogSky = 0.9f;
    l.fogFalloff = 1.f / 50.f; l.fogEven = 0.5f; l.clouds = 0.95f;
    l.desat = 0.45f; l.tintR = 0.90f; l.tintG = 0.94f; l.tintB = 1.0f; l.exposure = 0.70f;
    l.lightning = 4.0f; l.wet = 0.85f;
    l.audio = wxa::Weather::HeavyStorm; l.audioIntensity = 0.95f;
    return l;
}

static Look CityRuinsSnow() {  // NieR Replicant callback: quiet, pale, cold
    Look l;
    l.snow = 0.8f; l.windX = 0.8f; l.windZ = 0.3f;
    l.fogR = 0.80f; l.fogG = 0.84f; l.fogB = 0.90f; l.fogDensity = 0.0055f; l.fogSky = 0.85f;
    l.fogFalloff = 1.f / 30.f; l.fogEven = 0.45f; l.clouds = 0.25f;
    l.desat = 0.45f; l.tintR = 0.94f; l.tintG = 0.98f; l.tintB = 1.06f; l.exposure = 1.04f;
    l.audio = wxa::Weather::Snow; l.audioIntensity = 0.9f;
    return l;
}

// The camp sits inside City Ruins and shares its sky: the same weather, a little sheltered by the walls and awnings
// (fewer particles, slightly quieter), so rain / snow cover doesn't stop at the gate.
static Look CityRuinsLook(EventKind kind);
static Look ResistanceCampLook(EventKind kind) {
    Look l = CityRuinsLook(kind);
    l.rain *= 0.75f; l.snow *= 0.75f;
    l.windX *= 0.6f; l.windZ *= 0.6f;
    l.audioIntensity *= 0.9f;
    return l;
}

static Look FactoryDust() {  // interiors mostly; very light, optional
    Look l;
    l.fogR = 0.55f; l.fogG = 0.52f; l.fogB = 0.48f; l.fogDensity = 0.0015f; l.fogSky = 0.2f;
    l.desat = 0.1f; l.exposure = 0.97f;
    l.audio = wxa::Weather::Dust; l.audioIntensity = 0.6f;
    return l;
}

static Look AmusementParkDrizzle() {  // night drizzle, lights glow through the haze
    Look l;
    l.rain = 0.35f; l.windX = 0.7f; l.streak = 0.7f;
    l.fogR = 0.42f; l.fogG = 0.36f; l.fogB = 0.50f; l.fogDensity = 0.0035f; l.fogSky = 0.45f;
    l.fogFalloff = 1.f / 20.f; l.fogEven = 0.4f; l.clouds = 0.4f;
    l.desat = 0.1f; l.tintR = 1.0f; l.tintG = 0.97f; l.tintB = 1.04f; l.exposure = 0.95f;
    l.wet = 0.6f;
    l.audio = wxa::Weather::NightDrizzle; l.audioIntensity = 0.8f;
    return l;
}

static Look PascalsVillageRain() {  // gentle, calm, slightly cool
    Look l;
    l.rain = 0.4f; l.windX = 0.4f; l.streak = 0.85f;
    l.fogR = 0.62f; l.fogG = 0.66f; l.fogB = 0.66f; l.fogDensity = 0.0030f; l.fogSky = 0.6f;
    l.fogFalloff = 1.f / 12.f; l.fogEven = 0.35f; l.clouds = 0.5f;
    l.desat = 0.2f; l.tintR = 0.95f; l.tintG = 0.99f; l.tintB = 1.0f; l.exposure = 0.9f;
    l.wet = 0.5f;
    l.audio = wxa::Weather::VillageRain; l.audioIntensity = 0.85f;
    return l;
}

static Look DesertSandstorm() {
    Look l;
    l.sand = 0.9f; l.windX = 14.0f; l.windZ = 4.0f;
    l.fogR = 0.78f; l.fogG = 0.58f; l.fogB = 0.36f; l.fogDensity = 0.0140f; l.fogSky = 0.95f;
    l.fogFalloff = 1.f / 18.f; l.fogEven = 0.35f;
    l.desat = 0.15f; l.tintR = 1.06f; l.tintG = 0.95f; l.tintB = 0.82f; l.exposure = 0.88f;
    l.audio = wxa::Weather::Sandstorm; l.audioIntensity = 0.95f;
    return l;
}

static Look ForestMist() {  // thick low mist + drizzle under the canopy
    Look l;
    l.rain = 0.25f; l.windX = 0.3f; l.streak = 0.6f;
    l.fogR = 0.66f; l.fogG = 0.72f; l.fogB = 0.70f; l.fogDensity = 0.0080f; l.fogSky = 0.7f;
    l.fogFalloff = 1.f / 8.f; l.fogEven = 0.3f; l.clouds = 0.4f;
    l.desat = 0.2f; l.tintR = 0.96f; l.tintG = 1.0f; l.tintB = 0.98f; l.exposure = 0.92f;
    l.wet = 0.4f;
    l.audio = wxa::Weather::ForestDrizzle; l.audioIntensity = 0.85f;
    return l;
}

static Look FloodedCityStorm() {
    Look l;
    l.rain = 1.0f; l.windX = 7.0f; l.windZ = 3.0f; l.streak = 1.3f;
    l.clouds = 0.9f;
    l.fogR = 0.40f; l.fogG = 0.44f; l.fogB = 0.50f; l.fogDensity = 0.0070f; l.fogSky = 0.9f;
    l.fogFalloff = 1.f / 40.f; l.fogEven = 0.5f;
    l.desat = 0.45f; l.tintR = 0.88f; l.tintG = 0.93f; l.tintB = 1.0f; l.exposure = 0.72f;
    l.lightning = 3.0f; l.wet = 0.9f;
    l.audio = wxa::Weather::SeaStorm; l.audioIntensity = 1.0f;
    return l;
}

static bool g_noteManual = false;
static int g_notePreviewZone = -1;
void AlertSetStatusNote(bool manualPreview, int previewZone) { g_noteManual = manualPreview; g_notePreviewZone = previewZone; }

void AlertText(int zone, EventKind kind, const wchar_t** place, const wchar_t** body, AlertPhase phase,
               const Look* visibleLook, float groundWet, float snowCover) {
    static const wchar_t* kPlace[Zone_Count] = {L"UNKNOWN AREA", L"CITY RUINS", L"RESISTANCE CAMP", L"FACTORY",
                                                L"AMUSEMENT PARK", L"PASCAL'S VILLAGE", L"DESERT ZONE", L"FOREST ZONE",
                                                L"FLOODED CITY"};
    *place = (zone >= 0 && zone < Zone_Count) ? kPlace[zone] : kPlace[0];
    const bool overridden = zone > 0 && zone < Zone_Count && g_cfg.regional[zone].look != RegionalLook::Auto;
    if (phase == AlertPhase::Status) {
        const Look look = visibleLook ? *visibleLook : ZoneLook(zone, kind);
        const wchar_t* current = L"Clear";
        if (look.snow > .05f && look.rain > .05f) current = L"Rain and snow";
        else if (look.snow > .01f && look.snow >= look.rain && look.snow >= look.sand) current = L"Snow";
        else if (look.sand > .01f && look.sand >= look.rain) current = L"Sandstorm";
        else if (look.rain > .01f) current = look.lightning > .01f ? L"Thunderstorm" :
            look.audio == wxa::Weather::ForestDrizzle ? L"Mist and drizzle" :
            look.audio == wxa::Weather::NightDrizzle ? L"Drizzle" : L"Rain";
        else if (kind != EventKind::None) {
            if (look.audio == wxa::Weather::Dust) current = L"Dust";
            else if (look.fogSky > .01f || look.fogDensity > .0001f || look.clouds > .01f) current = L"Overcast";
        }
        const wchar_t* surface = snowCover > .01f ?
            (groundWet > .01f ? L" Snow cover and wet ground remain." : L" Snow cover remains.") :
            groundWet > .01f ? L" Wet ground remains." : L"";
        static thread_local wchar_t status[160];
        const wchar_t* note = g_noteManual ? L" (F9 preview active)" : g_notePreviewZone > 0 ? L" (F8 zone preview active)" : L"";
        std::swprintf(status, 160, L"Current: %ls.%ls%ls", current, surface, note);
        g_noteManual = false; g_notePreviewZone = -1;   // one-shot: belongs to the card just emitted
        *body = status;
        return;
    }
    if (phase == AlertPhase::Auto) {
        *body = L"Preview off: automatic weather schedule.";
        return;
    }
    if (phase == AlertPhase::ZonePreview) {
        *body = kind == EventKind::None ? L"Zone preview off: actual zone look." : L"Zone preview: showing this zone's look.";
        return;
    }
    if (phase == AlertPhase::Selected) {
        const wchar_t* selected = kind == EventKind::None ? L"Clear" : kind == EventKind::Snow ? L"Snow" :
                                  kind == EventKind::Storm ? L"Storm" : L"Rain";
        const Look look = ZoneLook(zone, kind);
        const wchar_t* local = look.snow > 0 ? L"Snow" : look.lightning > 0 ? L"Storm" :
                               look.sand > 0 ? L"Sandstorm" : look.audio == wxa::Weather::Dust ? L"Dust" :
                               look.audio == wxa::Weather::ForestDrizzle ? L"Mist/drizzle" :
                               look.audio == wxa::Weather::NightDrizzle ? L"Drizzle" :
                               look.rain > 0 ? L"Rain" : L"Clear";
        // HudShow copies the message on the render thread before the next alert is formatted.
        static thread_local wchar_t selection[128];
        if (std::wcscmp(selected, local) == 0)
            std::swprintf(selection, 128, L"Selected: %ls.", selected);
        else std::swprintf(selection, 128, L"Selected: %ls (local: %ls).", selected, local);
        *body = selection;
        return;
    }
    if (phase != AlertPhase::Approaching || overridden) {
        Look look = ZoneLook(zone, kind);
        const bool easing = phase == AlertPhase::Easing, cleared = phase == AlertPhase::Cleared;
        if (look.snow > 0) *body = cleared ? L"Snowfall has ended. Snow cover may remain." : easing ? L"Snowfall easing." : L"Snowfall approaching.";
        else if (look.lightning > 0) *body = cleared ? L"Storm has cleared. Wet ground may remain." : easing ? L"Storm easing. Lightning may continue." : L"Thunderstorm approaching. Lightning activity confirmed.";
        else if (zone == Zone_Factory && !overridden) *body = cleared ? L"Dust levels returning to normal." : L"Airborne dust levels falling.";
        else if (look.sand > 0) *body = cleared ? L"Sandstorm has cleared." : easing ? L"Sandstorm easing." : L"Sandstorm approaching. Visibility will drop.";
        else if ((zone == Zone_Forest && !overridden) || (overridden && g_cfg.regional[zone].look == RegionalLook::Mist))
            *body = cleared ? L"Mist and drizzle have cleared." : easing ? L"Mist and drizzle easing." : L"Mist and drizzle approaching.";
        else *body = cleared ? L"Rain has ended. Wet ground may remain." : easing ? L"Rain easing." : L"Rain approaching.";
        return;
    }
    bool city = zone == Zone_CityRuins || zone == Zone_ResistanceCamp;
    if (city && kind == EventKind::Snow) *body = L"Snowfall detected. Origin unknown.";
    else if (city && kind == EventKind::Storm) *body = L"Thunderstorm approaching. Lightning activity confirmed.";
    else switch (zone) {
        case Zone_CityRuins: case Zone_ResistanceCamp: *body = L"Rain approaching."; break;
        case Zone_AmusementPark: *body = L"Light rain approaching."; break;
        case Zone_PascalsVillage: *body = L"Gentle rain approaching."; break;
        case Zone_Desert: *body = L"Sandstorm approaching. Visibility will drop."; break;
        case Zone_Forest: *body = L"Mist and drizzle approaching."; break;
        case Zone_FloodedCity: *body = L"Storm front approaching from the sea."; break;
        case Zone_Factory: *body = L"Airborne dust levels rising."; break;
        default: *body = L"Weather change detected."; break;
    }
}

const char* EventKindName(EventKind k) {
    switch (k) { case EventKind::Normal: return "normal"; case EventKind::Snow: return "snow"; case EventKind::Storm: return "storm"; default: return "none"; }
}

static Look CityRuinsLook(EventKind kind) {
    return kind == EventKind::Snow ? CityRuinsSnow() : kind == EventKind::Storm ? CityRuinsStorm() : CityRuinsRain();
}

Look ZoneLook(int zone, EventKind kind) {
    if (kind == EventKind::None) return Clear();
    if (zone > 0 && zone < Zone_Count) switch (g_cfg.regional[zone].look) {
        case RegionalLook::Rain: return CityRuinsRain();
        case RegionalLook::Snow: return CityRuinsSnow();
        case RegionalLook::Storm: return CityRuinsStorm();
        case RegionalLook::Sandstorm: return DesertSandstorm();
        case RegionalLook::Drizzle: return AmusementParkDrizzle();
        case RegionalLook::Mist: return ForestMist();
        default: break;
    }
    switch (zone) {
        case Zone_CityRuins: return CityRuinsLook(kind);
        case Zone_ResistanceCamp: return ResistanceCampLook(kind);
        case Zone_Factory: return FactoryDust();
        case Zone_AmusementPark: return AmusementParkDrizzle();
        case Zone_PascalsVillage: return PascalsVillageRain();
        case Zone_Desert: return DesertSandstorm();
        case Zone_Forest: return ForestMist();
        case Zone_FloodedCity: return FloodedCityStorm();
        default: return Clear();
    }
}

}  // namespace nw
