// NieRWeather - weather scheduler: decides when weather happens and blends the per-zone looks.
#pragma once
#include "game.h"
#include "zones.h"

namespace nw {

struct WeatherOutput {
    Look look;              // final blended look (already scaled by event fade / suppression)
    float particleVis = 0;  // 0..1 multiplier for particles (pause hides them instantly-ish)
    float audioDuck = 0;    // 0..1
    float flash = 0;        // lightning flash brightness 0..1 this frame
    float groundWet = 0;    // 0..1 accumulated ground wetness / puddle level (builds up during rain, dries slowly)
    int zone = 0;
    bool active = false;    // something visible
    // audio commands (apply when audioChanged)
    bool audioChanged = false;
    wxa::Weather audioType = wxa::Weather::None;
    float audioIntensity = 0, audioFade = 0;
    float thunderDelay = -1;  // >= 0: trigger thunder after this many seconds
    float thunderDistance = 0.8f;
};

class WeatherSystem {
public:
    void Init();
    // dt in seconds (real time). openness: 0 = indoors/covered, 1 = open sky.
    WeatherOutput Update(const GameState& gs, float dt, float openness);

    // debug / hotkeys
    void ForceNext();
    void ForceClear();
    void CyclePreviewZone();               // debug: show another zone's look here (F8)
    const char* DescribeState(char* buf, size_t n) const;

private:
    float Rand01();
    void StartEvent(EventKind kind, float durationSec);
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
    EventKind pendingForceKind_ = EventKind::Normal;
    int previewZone_ = -1;
    float wetAccum_ = 0;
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
