// NieRWeather - weather scheduler: decides when weather happens and blends the per-zone looks.
#pragma once
#include "game.h"
#include "zones.h"
#include <string>

namespace nw {

struct WeatherOutput {
    Look look;              // final blended look (already scaled by event fade / suppression)
    float particleVis = 0;  // 0..1 multiplier for particles (pause hides them instantly-ish)
    float audioDuck = 0;    // 0..1
    float flash = 0;        // lightning flash brightness 0..1 this frame
    float groundWet = 0;    // 0..1 accumulated ground wetness / puddle level (builds up during rain, dries slowly)
    float snowCover = 0;    // 0..1 light snow cover on up-facing surfaces
    bool snowMelting = false;
    float boltIntensity = 0; // visible lightning bolt brightness this frame (0 = none)
    float boltX = 0, boltY = 0, boltZ = 0, boltSeed = 0, boltDist = 0;
    bool boltDebug = false;
    int zone = 0;
    bool active = false;    // something visible
    // audio commands (apply when audioChanged)
    bool audioChanged = false;
    wxa::Weather audioType = wxa::Weather::None;
    float audioIntensity = 0, audioFade = 0;
    bool audioQuiet = false;  // intensity drift within an event (don't log)
    // once per event, the first frame the weather can be seen (not in a menu / cutscene / loading screen)
    bool announce = false;
    int announceZone = 0;
    EventKind announceKind = EventKind::None;
    AlertPhase announcePhase = AlertPhase::Approaching;
    float thunderDelay = -1;  // >= 0: trigger thunder after this many seconds
    float thunderDistance = 0.8f;
};

// Lightning distance -> the normalised value the thunder synth receives (0 = 300 m, 1 = 2000 m); natural strikes are 450..1950 m.
constexpr float kStrikeNearM = 300.f, kStrikeSpanM = 1700.f;
inline float StrikeNormFromMetres(float m) { float n = (m - kStrikeNearM) / kStrikeSpanM; return n < 0.f ? 0.f : n > 1.f ? 1.f : n; }
inline float StrikeMetresFromNorm(float n) { return kStrikeNearM + kStrikeSpanM * n; }

class WeatherSystem {
public:
    void Init();
    void ConfigurePersistence(const std::wstring& path); // load once; checkpoint eligible play every 10 s
    // Explicit synchronous diagnostics/init APIs; serialize with Update on the owning thread.
    bool SaveState(const std::wstring& path) const;
    bool LoadState(const std::wstring& path); // validated transaction: failure leaves this instance unchanged
    // dt in seconds (real time). openness: 0 = indoors/covered, 1 = open sky.
    WeatherOutput Update(const GameState& gs, float dt, float openness);

    // debug / hotkeys
    void RequestStatus() { pendingStatus_ = true; } // silent HUD query; never changes simulation
    void ForceNext();                      // cycle rain -> storm -> snow -> clear -> auto (preview off)
    void ForceAuto() { testEvent_ = true; ReturnToAuto(); }   // what the F9 Auto step does
    void ReturnToAuto();                   // release the preview; schedule/RNG untouched
    void ForceClear();
    void CyclePreviewZone();               // debug: show another zone's look here (F8)
    int PreviewZone() const { return previewZone_; }
    void SetPreviewZone(int zone) { previewZone_ = zone > 0 && zone < Zone_Count ? zone : -1; }
    void Force(EventKind kind);            // test: start this kind now with a quick fade (None = clear)
    // test: repeatable frames for screenshot comparison - instant fades and surfaces, no swell/gust/veer, no random
    // lightning (forced strikes still work). Particle time is pinned by the renderer.
    void SetFrozen(bool f) { frozen_ = f; }
    bool Frozen() const { return frozen_; }
    void ForceStrike(float metres = 600.f) { forceStrike_ = true; forceDist_ = metres; }   // debug: strike in view now (F7), default 600 m (normalised 0.176)
    const char* DescribeState(char* buf, size_t n) const;

private:
    bool StoreState(const std::wstring& path, bool background) const;
    void Checkpoint(const GameState& gs, float dt);
    std::wstring persistPath_;
    float persistWait_ = 0;
    EventKind checkpointKind_ = EventKind::None;
    bool restoredWaitingForWorld_ = false;
    float Rand01();
    void UpdateDynamics(float dt);   // swell / gust / veer random walks while an event is shown
    void StartEvent(EventKind kind, float durationSec);
    void UpdateAnnouncements(WeatherOutput& out, float dt, bool paused, bool suppressed);
    EventKind RollKind(int zone);

    uint32_t rng_ = 0x12345678u;
    EventKind kind_ = EventKind::None;
    float eventLeft_ = 0;     // seconds of event remaining
    float nextCheck_ = 0;     // seconds of eligible play until the next roll
    float eventLevel_ = 0;    // 0..1 event fade
    float suppress_ = 1;      // 1 = allowed, 0 = suppressed (cutscenes etc.)
    float pauseVis_ = 1;      // hides during pause menus
    int zone_ = 0, prevZone_ = 0;
    float zoneBlend_ = 1;     // 0..1 blend from prevZone_ look to zone_ look
    Look zoneFrom_;           // snapshot when zone changed
    float flash_ = 0, nextFlash_ = 10;
    EventKind shownKind_ = EventKind::None;  // kind whose look is shown (kept during fade-out)
    float fadeSec_ = 60;                     // current event fade time
    bool pendingForce_ = false;
    bool testEvent_ = false;
    bool frozen_ = false;
    bool pendingAnnounce_ = false; // approaching alert deferred until the event is eligible
    bool pendingSelection_ = false; // latest hotkey choice, including Clear; transient and coalesced
    bool cycleClear_ = false;      // F9 cycle sits on Clear; the next F9 returns to Auto
    bool autoReturn_ = false;      // preview released; drop test pacing once the fade-out ends
    bool selectionAuto_ = false;   // pending selection card is "Auto" rather than a mode
    bool pendingZoneNote_ = false; // F8 zone-preview change card
    bool pendingStatus_ = false; // coalesced read-only request, not checkpointed
    bool seenEvent_ = false, easingAnnounced_ = false;
    int seenZone_ = Zone_None;
    EventKind clearedKind_ = EventKind::None;
    float alertCooldown_ = 0, clearedWait_ = 0;
    float eventAge_ = 0, eventDur_ = 0;
    int stableZone_ = 0;      // zone with hysteresis (borders don't flicker as the camera swings)
    float zoneHold_ = 0;
    EventKind pendingForceKind_ = EventKind::Normal;
    int previewZone_ = -1;
    float wetAccum_ = 0;
    float snowAccum_ = 0;
    struct SurfaceState { float wet = 0, snow = 0; };
    SurfaceState surfaces_[Zone_Count] = {}; // world surfaces stay with their zone, never travel with the player
    bool snowMelting_ = false;
    float strikeT_ = -1.f, strikePeak_ = 0.f, strikeHold_ = 0.f;
    bool boltVisible_ = false;
    bool forceStrike_ = false;
    float forceDist_ = 600.f;
    bool lastStrikeForced_ = false;
    float boltX_ = 0, boltY_ = 0, boltZ_ = 0, boltSeed_ = 0, boltDist_ = 0;
    // within-event dynamics: slow swells of intensity, wind gusts, wind direction veer
    float swell_ = 1, swellV_ = 0, swellTarget_ = 1, swellTimer_ = 0;
    float gust_ = 1, gustV_ = 0, gustTarget_ = 1, gustTimer_ = 0;
    float veer_ = 0, veerV_ = 0, veerTarget_ = 0, veerTimer_ = 0;
    float audioSwellSent_ = 1;
    wxa::Weather audioType_ = wxa::Weather::None;
    bool audioOn_ = false;
    int lastLoggedZone_ = -1;
    uint32_t lastSta0_ = 0, lastSta1_ = 0;
};

extern WeatherSystem g_weather;

// classification helpers (also used for logging)
bool IsSuppressed(const GameState& gs);   // story / cutscene / not in the open world
bool IsPausedUI(const GameState& gs);     // menus that freeze gameplay

}  // namespace nw
