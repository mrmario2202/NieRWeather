#include "weather.h"
#include "config.h"
#include <cstring>

namespace nw {

WeatherSystem g_weather;

bool IsPausedUI(const GameState& gs) {
    return (gs.sta0 & (sta::PAUSE | sta::DIALOG_PAUSE | sta::PAUSE_IMAGE_VIEW | sta::PAUSE_CAPTURE)) ||
           (gs.sta1 & sta::PAUSE_TUTORIAL);
}

bool IsSuppressed(const GameState& gs) {
    if (!gs.valid || !gs.worldLoaded || !gs.cameraValid) return true;
    if (!gs.onlyOpenWorldRooms) return true;  // Bunker, Tower, Copied City, underground, space...
    const uint32_t story0 = sta::EVENT | sta::SUSPEND | sta::CREDIT_NO_PLAYABLE | sta::BUNKER | sta::QTE |
                            sta::SCRIPT_EVENT_MODE | sta::EVENT_CAMERA_LINK | sta::HACKING_TRANSITION | sta::GALLERY |
                            sta::SHOOTING | sta::FAST_TRAVEL | sta::NOVEL | sta::ENDROLL_SHOOTING | sta::MOVIE;
    const uint32_t story1 = sta::NOVEL_PLAY | sta::KAIJU_STG;
    return (gs.sta0 & story0) || (gs.sta1 & story1);
}

void WeatherSystem::Init() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    rng_ = (uint32_t)(t.QuadPart ^ (t.QuadPart >> 32)) | 1u;
    float interval = g_cfg.checkIntervalMin * 60.f;
    nextCheck_ = g_cfg.firstCheckSooner ? interval * (0.25f + 0.2f * Rand01()) : interval;
    fadeSec_ = g_cfg.fadeSeconds;
    if (g_cfg.forceWeather[0]) {
        pendingForce_ = true;
        pendingForceKind_ = _stricmp(g_cfg.forceWeather, "snow") == 0 ? EventKind::Snow : EventKind::Normal;
    }
    Log("weather: first roll in %.1f min, chance %.2f, snow share %.2f", nextCheck_ / 60.f, g_cfg.chance, g_cfg.snowChance);
}

float WeatherSystem::Rand01() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return (rng_ >> 8) * (1.0f / 16777216.0f);
}

EventKind WeatherSystem::RollKind(int zone) {
    if (zone == Zone_CityRuins && Rand01() < g_cfg.snowChance) return EventKind::Snow;
    if (zone == Zone_CityRuins && Rand01() < g_cfg.stormChance) return EventKind::Storm;
    return EventKind::Normal;
}

void WeatherSystem::StartEvent(EventKind kind, float durationSec) {
    kind_ = kind;
    shownKind_ = kind;
    eventLeft_ = durationSec;
    Log("weather: event START kind=%s duration=%.1f min zone=%s", EventKindName(kind),
        durationSec / 60.f, ZoneName(zone_));
}

void WeatherSystem::ForceNext() {
    // cycle: rain -> thunderstorm -> snow -> clear (storm and snow are City Ruins looks)
    if (kind_ == EventKind::None) { fadeSec_ = 4.f; StartEvent(EventKind::Normal, 30 * 60.f); }
    else if (kind_ == EventKind::Normal) { fadeSec_ = 4.f; StartEvent(EventKind::Storm, 30 * 60.f); }
    else if (kind_ == EventKind::Storm) { fadeSec_ = 4.f; StartEvent(EventKind::Snow, 30 * 60.f); }
    else ForceClear();
}

void WeatherSystem::ForceClear() {
    if (kind_ != EventKind::None) Log("weather: event cleared (hotkey)");
    fadeSec_ = 4.f;
    kind_ = EventKind::None;
    eventLeft_ = 0;
}

void WeatherSystem::CyclePreviewZone() {
    previewZone_ = previewZone_ + 1 >= Zone_Count ? -1 : (previewZone_ < 1 ? 1 : previewZone_ + 1);
    Log("preview zone -> %s", previewZone_ < 0 ? "(off)" : ZoneName(previewZone_));
}

const char* WeatherSystem::DescribeState(char* buf, size_t n) const {
    snprintf(buf, n, "kind=%d shown=%d level=%.2f left=%.0fs nextRoll=%.0fs zone=%s suppress=%.2f pause=%.2f",
             (int)kind_, (int)shownKind_, eventLevel_, eventLeft_, nextCheck_, ZoneName(zone_), suppress_, pauseVis_);
    return buf;
}

WeatherOutput WeatherSystem::Update(const GameState& gs, float dt, float openness) {
    WeatherOutput out;
    if (dt > 0.1f) dt = 0.1f;
    if (dt < 0.f) dt = 0.f;

    int zone = gs.cameraValid ? ZoneAt(gs.camPos.x, gs.camPos.z) : Zone_None;
    if (previewZone_ > 0 && zone != Zone_None) zone = previewZone_;
    bool zoneOn = zone != Zone_None && g_cfg.zoneEnabled[zone];
    bool suppressed = IsSuppressed(gs) || !zoneOn;
    bool paused = IsPausedUI(gs);

    if (gs.sta0 != lastSta0_ || gs.sta1 != lastSta1_) {
        Log("status flags %08x %08x  suppressed=%d paused=%d", gs.sta0, gs.sta1, (int)IsSuppressed(gs), (int)paused);
        lastSta0_ = gs.sta0; lastSta1_ = gs.sta1;
    }
    if (zone != lastLoggedZone_) {
        Log("zone -> %s  (cam %.1f %.1f %.1f)", ZoneName(zone), gs.camPos.x, gs.camPos.y, gs.camPos.z);
        lastLoggedZone_ = zone;
    }

    // suppression / pause smoothing
    suppress_ = approach(suppress_, suppressed ? 0.f : 1.f, dt, suppressed ? 0.8f : 3.0f);
    pauseVis_ = approach(pauseVis_, paused ? 0.f : 1.f, dt, 0.08f);

    // zone look crossfade
    if (zone != zone_) {
        Look curZoneLook = LerpLook(zoneFrom_, ZoneLook(zone_, shownKind_), smooth01(zoneBlend_));
        zoneFrom_ = curZoneLook;
        prevZone_ = zone_;
        zone_ = zone;
        zoneBlend_ = 0.f;
    }
    zoneBlend_ = fminf(1.f, zoneBlend_ + dt / 12.f);

    // scheduling (game time only - frozen while paused)
    if (!paused) {
        if (pendingForce_ && !suppressed) {
            pendingForce_ = false;
            fadeSec_ = 4.f;
            StartEvent(pendingForceKind_, 30 * 60.f);
        }
        if (kind_ != EventKind::None) {
            eventLeft_ -= dt;
            if (eventLeft_ <= 0.f) {
                Log("weather: event END (fading out over %.0f s)", fadeSec_);
                kind_ = EventKind::None;
            }
        } else if (!suppressed && eventLevel_ < 0.01f) {
            nextCheck_ -= dt;
            if (nextCheck_ <= 0.f) {
                float interval = g_cfg.checkIntervalMin * 60.f;
                nextCheck_ = interval * (0.75f + 0.5f * Rand01());
                float r = Rand01();
                Log("weather: roll %.3f vs chance %.3f in %s", r, g_cfg.chance, ZoneName(zone));
                if (r < g_cfg.chance) {
                    fadeSec_ = g_cfg.fadeSeconds;
                    float mn = g_cfg.minDurationMin * 60.f, mx = g_cfg.maxDurationMin * 60.f;
                    StartEvent(RollKind(zone), mn + (mx - mn) * Rand01());
                }
            }
        }
        float target = kind_ != EventKind::None ? 1.f : 0.f;
        float step = dt / fmaxf(fadeSec_, 0.1f);
        eventLevel_ = eventLevel_ < target ? fminf(target, eventLevel_ + step) : fmaxf(target, eventLevel_ - step);
        if (eventLevel_ <= 0.f && kind_ == EventKind::None) {
            shownKind_ = EventKind::None;
            fadeSec_ = g_cfg.fadeSeconds;
        }
    }

    // look
    int lookZone = zoneOn ? zone_ : Zone_None;
    Look zoneLook = LerpLook(zoneFrom_, ZoneLook(lookZone, shownKind_), smooth01(zoneBlend_));
    float level = smooth01(eventLevel_) * suppress_;
    out.look = LerpLook(Look{}, zoneLook, level);
    // ground wetness accumulates while it rains and dries slowly afterwards (frozen while paused)
    if (!paused) {
        float wetTarget = smooth01(eventLevel_) * ZoneLook(lookZone, shownKind_).wet;
        float quick = fadeSec_ < 10.f ? 0.15f : 1.f;   // hotkey-forced events build/dry fast for testing
        wetAccum_ = approach(wetAccum_, wetTarget, dt, (wetTarget > wetAccum_ ? 50.f : 150.f) * quick);
    }
    out.groundWet = wetAccum_ * suppress_;
    out.particleVis = pauseVis_;
    out.zone = zone;
    out.active = level > 0.001f || out.groundWet > 0.01f;
    out.audioDuck = fmaxf(1.f - suppress_, paused ? 1.f : 0.f);

    // lightning (only during storms, only while unpaused). A strike = a sky flash with re-strikes; most strikes
    // also show a visible bolt somewhere in the distance, biased towards where the camera is looking.
    bool forced = forceStrike_;
    forceStrike_ = false;
    if (!paused && ((zoneLook.lightning > 0.01f && level > 0.3f) || forced)) {
        nextFlash_ -= dt;
        if (nextFlash_ <= 0.f || forced) {
            nextFlash_ = 60.f / zoneLook.lightning * (0.5f + Rand01());
            strikeT_ = 0.f;
            strikeHold_ = forced ? 1.5f : 0.f;
            lastStrikeForced_ = forced;   // debug strikes stay lit so they can be inspected
            strikePeak_ = 0.6f + 0.4f * Rand01();
            float dist = forced ? 600.f : 450.f + 1500.f * Rand01() * Rand01();   // mostly closer, sometimes far
            boltVisible_ = forced || Rand01() < 0.7f;
            float yaw = 6.2831853f * Rand01();
            float4x4 inv;
            if (gs.cameraValid && Invert(gs.view, &inv) && (forced || Rand01() < 0.75f)) {
                // within ~50 degrees of the view direction (camera looks down -z in view space)
                float fx = -inv.m[2][0], fz = -inv.m[2][2];
                yaw = atan2f(fz, fx) + (forced ? 0.f : (Rand01() * 2.f - 1.f) * 0.87f);
            }
            boltX_ = gs.camPos.x + cosf(yaw) * dist;
            boltZ_ = gs.camPos.z + sinf(yaw) * dist;
            boltY_ = gs.camPos.y;
            boltSeed_ = Rand01() * 1000.f;
            boltDist_ = dist;
            out.thunderDistance = clamp01((dist - 300.f) / 1700.f);
            out.thunderDelay = fminf(dist / 343.f, 6.f);               // speed of sound
            {
                // debug: where does the bolt's middle land on screen?
                float wx = boltX_, wy = boltY_ + 0.35f * dist * 0.5f, wz = boltZ_;
                const float4x4& m = gs.viewProj;
                float cx = wx * m.m[0][0] + wy * m.m[1][0] + wz * m.m[2][0] + m.m[3][0];
                float cy = wx * m.m[0][1] + wy * m.m[1][1] + wz * m.m[2][1] + m.m[3][1];
                float cw = wx * m.m[0][3] + wy * m.m[1][3] + wz * m.m[2][3] + m.m[3][3];
                Log("lightning: strike at %.0f m%s  cam(%.0f %.0f %.0f) bolt(%.0f %.0f) ndc(%.2f %.2f) w=%.0f", dist,
                    boltVisible_ ? " (bolt)" : "", gs.camPos.x, gs.camPos.y, gs.camPos.z, boltX_, boltZ_, cx / cw, cy / cw, cw);
            }
        }
    }
    // flash curve: main stroke + two re-strikes, then decay
    float strike = 0.f;
    if (strikeT_ >= 0.f) {
        float t = strikeT_;
        strike = expf(-t * 14.f) + (t > 0.08f ? 0.7f * expf(-(t - 0.08f) * 16.f) : 0.f) +
                 (t > 0.19f ? 0.45f * expf(-(t - 0.19f) * 18.f) : 0.f);
        strike *= strikePeak_;
        if (strikeHold_ > 0.f) { strike = 1.f; strikeHold_ -= dt; }
        else if (!paused) strikeT_ += dt;
        if (strikeT_ > 1.5f) strikeT_ = -1.f;
    }
    flash_ = strike;
    float strikeVis = fmaxf(level, 0.6f * (strikeT_ >= 0.f ? 1.f : 0.f));
    out.flash = flash_ * strikeVis * pauseVis_;
    out.boltIntensity = boltVisible_ ? strike * strikeVis * pauseVis_ : 0.f;
    if (out.boltIntensity > 0.001f) out.active = true;
    out.boltX = boltX_; out.boltY = boltY_; out.boltZ = boltZ_; out.boltSeed = boltSeed_; out.boltDist = boltDist_; out.boltDebug = lastStrikeForced_;

    // snow cover: builds up slowly while it snows, melts afterwards (leaving the ground wet)
    if (!paused) {
        float snowTarget = smooth01(eventLevel_) * (ZoneLook(lookZone, shownKind_).snow > 0.f ? 1.f : 0.f);
        float quickS = fadeSec_ < 10.f ? 0.12f : 1.f;   // hotkey-forced events: fast, for testing
        snowMelting_ = snowTarget < snowAccum_;
        snowAccum_ = approach(snowAccum_, snowTarget, dt, (snowMelting_ ? 200.f : 150.f) * quickS);
    }
    out.snowCover = snowAccum_ * suppress_;
    out.snowMelting = snowMelting_;
    if (out.snowCover > 0.01f) out.active = true;
    // audio: discrete commands, the synth does the smooth morphing
    wxa::Weather wantType = (shownKind_ != EventKind::None && kind_ != EventKind::None && zoneOn)
                                ? ZoneLook(zone_, shownKind_).audio : wxa::Weather::None;
    bool wantOn = wantType != wxa::Weather::None;
    if (wantType != audioType_ || wantOn != audioOn_) {
        out.audioChanged = true;
        out.audioType = wantType;
        out.audioIntensity = wantOn ? ZoneLook(zone_, shownKind_).audioIntensity : 0.f;
        // event start/end use the event fade; zone changes use a shorter crossfade
        out.audioFade = (wantOn != audioOn_) ? fadeSec_ : 12.f;
        audioType_ = wantType;
        audioOn_ = wantOn;
    }
    return out;
}

}  // namespace nw
