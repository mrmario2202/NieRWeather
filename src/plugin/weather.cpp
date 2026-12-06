#include "weather.h"
#include "config.h"
#include <cstring>
#include <cstddef>

namespace nw {

WeatherSystem g_weather;

namespace {
// Fixed/versioned checkpoint. All padding is zeroed before hashing/writing.
struct SavedWeather {
    uint32_t magic, version, zones, rng, kind, shown;
    float left, nextCheck, level, fade, age, duration;
    float wet[Zone_Count], snow[Zone_Count];
    float swell, gust, veer;
    uint32_t checksum;
};
uint32_t StateHash(const SavedWeather& s) {
    uint32_t hash = 2166136261u;
    auto bytes = reinterpret_cast<const unsigned char*>(&s);
    for (size_t i = 0; i < offsetof(SavedWeather, checksum); ++i) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}
bool InRange(float x, float lo, float hi) { return std::isfinite(x) && x >= lo && x <= hi; }

#ifdef NW_CHECKPOINT_TESTING
HANDLE testWriterEntered = nullptr, testWriterRelease = nullptr;
HANDLE testIdleWaitEntered = nullptr;
bool testSubmitFailure = false;
volatile LONG testWriterCalls = 0;
DWORD testWriterThreadId = 0;
#endif

bool WriteSnapshot(const wchar_t* path, const SavedWeather& s) {
#ifdef NW_CHECKPOINT_TESTING
    InterlockedIncrement(&testWriterCalls);
    testWriterThreadId = GetCurrentThreadId();
    if (testWriterEntered) SetEvent(testWriterEntered);
    if (testWriterRelease && WaitForSingleObject(testWriterRelease,10000)!=WAIT_OBJECT_0) return false;
#endif
    const std::wstring temporary = std::wstring(path) + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, &s, sizeof(s), &written, nullptr) && written == sizeof(s);
    if (ok) ok = FlushFileBuffers(file) != 0;
    CloseHandle(file);
    if (ok) ok = MoveFileExW(temporary.c_str(), path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}

// One in-flight immutable snapshot and one replaceable pending snapshot. This
// process-lifetime state has no destructor/thread join under the loader lock.
// Dynamic DLL unload still requires external coordination, as with audio/render hooks.
struct SnapshotWriter {
    SRWLOCK lock = SRWLOCK_INIT;
    CONDITION_VARIABLE changed = CONDITION_VARIABLE_INIT;
    SavedWeather queued = {};
    wchar_t path[1024] = {};
    bool pending = false, active = false, lastOk = true;
} writer;

void CALLBACK WriteSnapshotWorker(PTP_CALLBACK_INSTANCE, void*) {
    for (;;) {
        SavedWeather s; wchar_t path[1024];
        AcquireSRWLockExclusive(&writer.lock);
        if (!writer.pending) {
            writer.active = false;
            WakeAllConditionVariable(&writer.changed);
            ReleaseSRWLockExclusive(&writer.lock);
            return;
        }
        s = writer.queued; wcscpy(path, writer.path); writer.pending = false;
        ReleaseSRWLockExclusive(&writer.lock);
        // No queue lock is held during file creation, flush, rename or logging.
        bool ok = WriteSnapshot(path, s);
        AcquireSRWLockExclusive(&writer.lock);
        writer.lastOk = ok;
        ReleaseSRWLockExclusive(&writer.lock);
        if (!ok) Log("weather: background checkpoint write failed; retaining the last good file");
    }
}

bool QueueSnapshot(const std::wstring& path, const SavedWeather& s) {
    if (path.empty() || path.size() >= 1024) return false;
    AcquireSRWLockExclusive(&writer.lock);
    writer.queued = s; wcscpy(writer.path,path.c_str()); writer.pending = true;
    bool ok = true;
    if (!writer.active) {
        writer.active = true;
#ifdef NW_CHECKPOINT_TESTING
        if (testSubmitFailure) { testSubmitFailure=false; ok=false; }
        else
#endif
        ok = TrySubmitThreadpoolCallback(WriteSnapshotWorker,nullptr,nullptr) != 0;
        if (!ok) {
            writer.active = writer.pending = false; writer.lastOk = false;
            WakeAllConditionVariable(&writer.changed);
        }
    }
    ReleaseSRWLockExclusive(&writer.lock);
    return ok;
}

bool WaitSnapshotIdle(DWORD timeout=10000) {
    ULONGLONG start=GetTickCount64();
    AcquireSRWLockExclusive(&writer.lock);
    while(writer.active || writer.pending) {
#ifdef NW_CHECKPOINT_TESTING
        if (testIdleWaitEntered) SetEvent(testIdleWaitEntered);
#endif
        ULONGLONG elapsed=GetTickCount64()-start;
        if(elapsed>=timeout || !SleepConditionVariableSRW(&writer.changed,&writer.lock,(DWORD)(timeout-elapsed),0)) {
            ReleaseSRWLockExclusive(&writer.lock); return false;
        }
    }
    ReleaseSRWLockExclusive(&writer.lock); return true;
}

bool SnapshotHealthy() {
    AcquireSRWLockShared(&writer.lock); bool ok=writer.lastOk; ReleaseSRWLockShared(&writer.lock); return ok;
}

const char* SnapshotStatus() {
    AcquireSRWLockShared(&writer.lock);
    const char* status=(writer.active || writer.pending)?"pending":(writer.lastOk?"idle":"error");
    ReleaseSRWLockShared(&writer.lock); return status;
}
}

bool WeatherSystem::SaveState(const std::wstring& path) const {
    return StoreState(path, false);
}

bool WeatherSystem::StoreState(const std::wstring& path, bool background) const {
    // Development forcing/previews must not replace ordinary play's checkpoint.
    if (testEvent_ || frozen_ || previewZone_ > 0 || path.empty()) return false;
    SavedWeather s = {};
    s.magic = 0x5453574Eu; s.version = 1; s.zones = Zone_Count; s.rng = rng_;
    s.kind = (uint32_t)kind_; s.shown = (uint32_t)shownKind_;
    s.left = fmaxf(0.f, eventLeft_); s.nextCheck = fmaxf(0.f, nextCheck_); s.level = eventLevel_;
    s.fade = fadeSec_; s.age = eventAge_; s.duration = eventDur_;
    for (int z = 0; z < Zone_Count; ++z) { s.wet[z] = surfaces_[z].wet; s.snow[z] = surfaces_[z].snow; }
    s.swell = swell_; s.gust = gust_; s.veer = veer_;
    s.checksum = StateHash(s);
    if (background) return QueueSnapshot(path,s);
    // Explicit synchronous save is used by diagnostics/tests, never the render loop.
    return WaitSnapshotIdle() && WriteSnapshot(path.c_str(),s);
}

bool WeatherSystem::LoadState(const std::wstring& path) {
    if (!WaitSnapshotIdle()) return false;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    SavedWeather s = {}; DWORD read = 0; LARGE_INTEGER size = {};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart == sizeof(s) &&
              ReadFile(file, &s, sizeof(s), &read, nullptr) && read == sizeof(s);
    CloseHandle(file);
    if (!ok || s.magic != 0x5453574Eu || s.version != 1 || s.zones != Zone_Count || !s.rng ||
        s.checksum != StateHash(s) || s.kind > 3 || s.shown > 3 ||
        !InRange(s.left,0,36000) || !InRange(s.nextCheck,0,45000) || !InRange(s.level,0,1) ||
        !InRange(s.fade,1,600) || !InRange(s.age,0,108001) || !InRange(s.duration,0,36000) ||
        !InRange(s.swell,0,2) || !InRange(s.gust,0,2.5f) || !InRange(s.veer,-1,1)) return false;
    if ((s.kind && (!s.shown || s.left <= 0 || s.duration <= 0 || s.kind != s.shown)) ||
        (!s.shown && s.level > 0)) return false;
    for (int z = 0; z < Zone_Count; ++z)
        if (!InRange(s.wet[z],0,1) || !InRange(s.snow[z],0,1)) return false;
    // Construct a fresh simulation before applying persistent fields. Runtime-only
    // lightning, audio, previews, announcements and menu/zone suppression are not restored.
    WeatherSystem restored;
    restored.persistPath_ = persistPath_;
    restored.rng_ = s.rng; restored.kind_ = (EventKind)s.kind; restored.shownKind_ = (EventKind)s.shown;
    restored.eventLeft_ = s.left; restored.nextCheck_ = s.nextCheck; restored.eventLevel_ = s.level;
    restored.fadeSec_ = s.fade; restored.eventAge_ = s.age; restored.eventDur_ = s.duration;
    restored.swell_ = restored.swellTarget_ = s.swell;
    restored.gust_ = restored.gustTarget_ = s.gust;
    restored.veer_ = restored.veerTarget_ = s.veer;
    for (int z = 0; z < Zone_Count; ++z) restored.surfaces_[z] = {s.wet[z], s.snow[z]};
    restored.suppress_ = 0; // re-enter the new view gently, including before world loading completes
    restored.checkpointKind_ = restored.kind_;
    restored.restoredWaitingForWorld_ = true;
    *this = restored;
    return true;
}

void WeatherSystem::ConfigurePersistence(const std::wstring& path) {
    persistPath_ = path;
    if (g_cfg.persistWeather && !pendingForce_ && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        Log("weather: checkpoint %s", LoadState(path) ? "restored" : "invalid/unreadable - using fresh weather");
    checkpointKind_ = kind_;
}

void WeatherSystem::Checkpoint(const GameState& gs, float dt) {
    if (persistPath_.empty() || !g_cfg.persistWeather || !gs.valid || !gs.worldLoaded ||
        !gs.cameraValid || IsPausedUI(gs) || testEvent_ || frozen_ || previewZone_ > 0) return;
    persistWait_ -= dt;
    if (persistWait_ > 0 && kind_ == checkpointKind_) return;
    checkpointKind_ = kind_;
    bool ok = StoreState(persistPath_,true);
    persistWait_ = ok && SnapshotHealthy() ? 10.f : 30.f;
    if (!ok) Log("weather: checkpoint could not be queued; retrying later");
}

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
    const char* fw = g_cfg.forceWeather;
    if (fw[0] && _stricmp(fw, "none") && _stricmp(fw, "off") && _stricmp(fw, "0") && _stricmp(fw, "false")) {
        if (!_stricmp(fw, "snow")) pendingForceKind_ = EventKind::Snow;
        else if (!_stricmp(fw, "storm") || !_stricmp(fw, "thunderstorm")) pendingForceKind_ = EventKind::Storm;
        else if (!_stricmp(fw, "rain") || !_stricmp(fw, "normal") || !_stricmp(fw, "sandstorm") || !_stricmp(fw, "1"))
            pendingForceKind_ = EventKind::Normal;
        else { Log("ForceWeather=%s not recognised (rain, storm, snow) - ignored", fw); fw = ""; }
        pendingForce_ = fw[0] != 0;
    }
    Log("weather: first roll in %.1f min, chance %.2f, snow share %.2f", nextCheck_ / 60.f, g_cfg.chance, g_cfg.snowChance);
}

float WeatherSystem::Rand01() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return (rng_ >> 8) * (1.0f / 16777216.0f);
}

EventKind WeatherSystem::RollKind(int zone) {
    if (zone > 0 && zone < Zone_Count) switch (g_cfg.regional[zone].look) {
        case RegionalLook::Snow: return EventKind::Snow;
        case RegionalLook::Storm: return EventKind::Storm;
        case RegionalLook::Rain: case RegionalLook::Sandstorm: case RegionalLook::Drizzle: case RegionalLook::Mist:
            return EventKind::Normal;
        default: break;
    }
    bool cityRuins = zone == Zone_CityRuins || zone == Zone_ResistanceCamp;   // the camp shares the City Ruins sky
    if (cityRuins && Rand01() < g_cfg.snowChance) return EventKind::Snow;
    if (cityRuins && Rand01() < g_cfg.stormChance) return EventKind::Storm;
    return EventKind::Normal;
}

// critically damped spring towards a target (implicit, stable for any dt)
static void Spring(float& x, float& v, float target, float omega, float dt) {
    float f = 1.f + 2.f * dt * omega, oo = omega * omega, hoo = dt * oo, hhoo = dt * hoo;
    float inv = 1.f / (f + hhoo);
    float nx = (f * x + dt * v + hhoo * target) * inv;
    v = (v + hoo * (target - x)) * inv;
    x = nx;
}

void WeatherSystem::UpdateDynamics(float dt) {
    Look local = ZoneLook(zone_, shownKind_);
    bool custom = zone_ > 0 && zone_ < Zone_Count && g_cfg.regional[zone_].look != RegionalLook::Auto;
    bool storm = custom ? (local.lightning > .01f || local.sand > 0) : (shownKind_ == EventKind::Storm || local.sand > 0);
    // intensity swells: a new target every 30-90 s; showers come and go
    if ((swellTimer_ -= dt) <= 0.f) {
        swellTimer_ = 30.f + 60.f * Rand01();
        float r = Rand01();
        swellTarget_ = storm ? 0.55f + 0.8f * r : 0.6f + 0.65f * r;
    }
    Spring(swell_, swellV_, swellTarget_, 0.09f, dt);
    // gusts: every 2-7 s, quick
    if ((gustTimer_ -= dt) <= 0.f) {
        gustTimer_ = 2.f + 5.f * Rand01();
        bool snowy = custom ? local.snow > 0 : shownKind_ == EventKind::Snow;
        float amp = storm ? 0.55f : (snowy ? 0.3f : 0.4f);
        gustTarget_ = 1.f + amp * (Rand01() * 2.f - 1.f) * (Rand01() < 0.2f ? 1.6f : 1.f);
    }
    Spring(gust_, gustV_, gustTarget_, 0.8f, dt);
    // wind direction drifts a little
    if ((veerTimer_ -= dt) <= 0.f) {
        veerTimer_ = 20.f + 40.f * Rand01();
        veerTarget_ = (Rand01() * 2.f - 1.f) * 0.3f;
    }
    Spring(veer_, veerV_, veerTarget_, 0.06f, dt);
    if (!std::isfinite(swell_ + gust_ + veer_)) { swell_ = gust_ = 1.f; veer_ = 0.f; swellV_ = gustV_ = veerV_ = 0.f; }
}

void WeatherSystem::StartEvent(EventKind kind, float durationSec) {
    pendingSelection_ = false;
    cycleClear_ = autoReturn_ = selectionAuto_ = false;
    pendingAnnounce_ = true;
    seenEvent_ = easingAnnounced_ = false; seenZone_ = Zone_None;
    clearedKind_ = EventKind::None; clearedWait_ = 0;
    kind_ = kind;
    shownKind_ = kind;
    eventLeft_ = durationSec;
    // weather builds in: start below average and let the first swell decide where it goes
    swell_ = swellTarget_ = 0.7f; swellV_ = 0.f; swellTimer_ = 20.f + 20.f * Rand01();
    gust_ = gustTarget_ = 1.f; gustV_ = 0.f;
    audioSwellSent_ = 1.f;
    nextFlash_ = 5.f + 10.f * Rand01();
    eventAge_ = 0.f; eventDur_ = durationSec;
    Log("weather: event START kind=%s duration=%.1f min zone=%s", EventKindName(kind),
        durationSec / 60.f, ZoneName(zone_));
}

void WeatherSystem::ForceNext() {
    // cycle: rain -> thunderstorm -> snow -> clear (storm and snow are City Ruins looks)
    testEvent_ = true;
    if (kind_ == EventKind::None && cycleClear_) { ReturnToAuto(); return; }
    if (kind_ == EventKind::None) { fadeSec_ = 4.f; StartEvent(EventKind::Normal, 30 * 60.f); }
    else if (kind_ == EventKind::Normal) { fadeSec_ = 4.f; StartEvent(EventKind::Storm, 30 * 60.f); }
    else if (kind_ == EventKind::Storm) { fadeSec_ = 4.f; StartEvent(EventKind::Snow, 30 * 60.f); }
    else { ForceClear(); cycleClear_ = true; }
    pendingAnnounce_ = false;
    pendingSelection_ = true;
}

void WeatherSystem::ReturnToAuto() {
    // Ends any previewed event with the quick fade. Does not touch nextCheck_, RNG, cooldowns or surfaces.
    if (kind_ != EventKind::None) Log("weather: preview off (back to automatic schedule)");
    cycleClear_ = false; autoReturn_ = true;
    fadeSec_ = 4.f;
    kind_ = EventKind::None;
    eventLeft_ = 0;
    clearedKind_ = EventKind::None;
    pendingAnnounce_ = false;
    pendingSelection_ = selectionAuto_ = true;
}

void WeatherSystem::Force(EventKind kind) {
    if (kind == EventKind::None) { ForceClear(); return; }
    testEvent_ = true;
    fadeSec_ = 4.f;
    StartEvent(kind, 30 * 60.f);
}

void WeatherSystem::ForceClear() {
    if (kind_ != EventKind::None) Log("weather: event cleared (hotkey)");
    testEvent_ = true;
    cycleClear_ = autoReturn_ = selectionAuto_ = false;
    fadeSec_ = 4.f;
    kind_ = EventKind::None;
    eventLeft_ = 0;
    clearedKind_ = EventKind::None;
    pendingAnnounce_ = false;
    pendingSelection_ = true;
}

void WeatherSystem::UpdateAnnouncements(WeatherOutput& out, float dt, bool paused, bool suppressed) {
    const bool eligible = !paused && !suppressed && out.zone > Zone_None && !frozen_;
    if (eligible) alertCooldown_ = fmaxf(0.f, alertCooldown_ - dt);
    // Manual selection feedback bypasses the natural-event cooldown, but still respects
    // HUD disabling, pause/story protection and clean screenshot freeze mode.
    if (!g_cfg.announcements || frozen_) pendingSelection_ = pendingZoneNote_ = selectionAuto_ = false;
    if (pendingSelection_ && eligible) {
        pendingSelection_ = false;
        out.announce = true; out.announceZone = out.zone; out.announceKind = kind_;
        out.announcePhase = selectionAuto_ ? AlertPhase::Auto : AlertPhase::Selected;
        selectionAuto_ = false;
        alertCooldown_ = g_cfg.announcementCooldownSeconds;
    }
    if (pendingZoneNote_ && eligible && !out.announce) {
        pendingZoneNote_ = false;
        out.announce = true; out.announceZone = out.zone;
        out.announceKind = previewZone_ > 0 ? EventKind::Normal : EventKind::None;
        out.announcePhase = AlertPhase::ZonePreview;
    }
    if (kind_ == EventKind::None) pendingAnnounce_ = false;
    else if (pendingAnnounce_ && !out.announce && !paused && !suppressed) {
        pendingAnnounce_ = false;
        out.announce = true; out.announceZone = out.zone; out.announceKind = kind_;
        out.announcePhase = AlertPhase::Approaching;
        alertCooldown_ = g_cfg.announcementCooldownSeconds;
    }
    if (eligible && shownKind_ != EventKind::None && eventLevel_ > .1f && suppress_ > .5f) {
        seenEvent_ = true; seenZone_ = out.zone;
    }
    if (!g_cfg.announcements || !g_cfg.lifecycleAnnouncements || testEvent_ || frozen_) {
        clearedKind_ = EventKind::None; clearedWait_ = 0; return;
    }
    if (eligible && seenEvent_ && seenZone_ == out.zone && !easingAnnounced_ && !out.announce &&
        kind_ != EventKind::None && eventLeft_ > 0 && eventLeft_ <= fmaxf(30.f, fadeSec_) &&
        eventLevel_ > .9f && alertCooldown_ <= 0) {
        out.announce = true; out.announceZone = out.zone; out.announceKind = kind_;
        out.announcePhase = AlertPhase::Easing;
        easingAnnounced_ = true; alertCooldown_ = g_cfg.announcementCooldownSeconds;
    }
    if (clearedKind_ != EventKind::None && eventLevel_ <= .001f) {
        // Don't replay an "all clear" for an event that ended unseen during loading/story scenes.
        if (suppressed || !seenEvent_ || seenZone_ != out.zone || clearedWait_ > 30.f) {
            clearedKind_ = EventKind::None; return;
        }
        if (!eligible) return;
        if (!out.announce && alertCooldown_ <= 0) {
            out.announce = true; out.announceZone = out.zone; out.announceKind = clearedKind_;
            out.announcePhase = AlertPhase::Cleared;
            clearedKind_ = EventKind::None; alertCooldown_ = g_cfg.announcementCooldownSeconds;
        } else clearedWait_ += dt;
    }
}

void WeatherSystem::CyclePreviewZone() {
    previewZone_ = previewZone_ + 1 >= Zone_Count ? -1 : (previewZone_ < 1 ? 1 : previewZone_ + 1);
    Log("preview zone -> %s", previewZone_ < 0 ? "(off)" : ZoneName(previewZone_));
    pendingZoneNote_ = true;
}

const char* WeatherSystem::DescribeState(char* buf, size_t n) const {
    snprintf(buf, n, "kind=%d shown=%d level=%.2f left=%.0fs nextRoll=%.0fs zone=%s suppress=%.2f pause=%.2f swell=%.2f gust=%.2f wet=%.2f snow=%.2f checkpoint=%s",
             (int)kind_, (int)shownKind_, eventLevel_, eventLeft_, nextCheck_, ZoneName(zone_), suppress_, pauseVis_, swell_, gust_, wetAccum_, snowAccum_, SnapshotStatus());
    return buf;
}

WeatherOutput WeatherSystem::Update(const GameState& gs, float dt, float openness) {
    WeatherOutput out;
    if (!g_cfg.announcements || frozen_) pendingStatus_ = false;
    // A restored event must not age/dry while the player sits at the title screen.
    if (restoredWaitingForWorld_) {
        if (!gs.valid || !gs.worldLoaded || !gs.cameraValid) { out.audioDuck = 1; return out; }
        restoredWaitingForWorld_ = false;
    }
    if (!std::isfinite(dt)) dt = 0.f;
    if (dt > 0.1f) dt = 0.1f;
    if (dt < 0.f) dt = 0.f;

    // zone under the player (camera as a fallback), committed only after it has held for a moment. Held while paused:
    // the access-point map flies the camera over other regions, which would switch the sound under the menu.
    bool paused = IsPausedUI(gs);
    if (!paused) {
        int raw = Zone_None;
        if (gs.cameraValid) raw = gs.playerValid ? ZoneAt(gs.playerPos.x, gs.playerPos.z) : ZoneAt(gs.camPos.x, gs.camPos.z);
        if (raw == Zone_None || stableZone_ == Zone_None) { stableZone_ = raw; zoneHold_ = 0.f; }
        else if (raw != stableZone_) { if ((zoneHold_ += dt) > 1.5f) { stableZone_ = raw; zoneHold_ = 0.f; } }
        else zoneHold_ = 0.f;
    }
    int zone = stableZone_;
    if (previewZone_ > 0 && zone != Zone_None) zone = previewZone_;
    bool zoneOn = zone != Zone_None && g_cfg.zoneEnabled[zone];
    bool suppressed = IsSuppressed(gs) || !zoneOn;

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
    zoneBlend_ = frozen_ ? 1.f : fminf(1.f, zoneBlend_ + dt / 12.f);

    // scheduling (game time only - frozen while paused)
    if (!paused) {
        if (pendingForce_ && !suppressed) {
            pendingForce_ = false;
            testEvent_ = true;
            fadeSec_ = 4.f;
            StartEvent(pendingForceKind_, 30 * 60.f);
        }
        if (kind_ != EventKind::None) {
            // time passes slowly while the weather is hidden (Bunker, cutscenes) so an event isn't lost unseen,
            // but no event outlasts three times its length
            eventLeft_ -= dt * (suppressed ? 0.25f : 1.f);
            eventAge_ += dt;
            if (eventLeft_ <= 0.f || eventAge_ > 3.f * eventDur_) {
                Log("weather: event END (fading out over %.0f s)", fadeSec_);
                clearedKind_ = seenEvent_ && !testEvent_ && !suppressed ? kind_ : EventKind::None;
                clearedWait_ = 0;
                kind_ = EventKind::None;
            }
        } else if (!suppressed && eventLevel_ < 0.01f) {
            nextCheck_ -= dt;
            if (nextCheck_ <= 0.f) {
                float interval = g_cfg.checkIntervalMin * 60.f;
                nextCheck_ = interval * (0.75f + 0.5f * Rand01());
                float r = Rand01();
                const auto& region = g_cfg.regional[zone];
                float chance = region.chance >= 0 ? region.chance : g_cfg.chance;
                Log("weather: roll %.3f vs chance %.3f in %s", r, chance, ZoneName(zone));
                if (r < chance) {
                    testEvent_ = false;
                    fadeSec_ = g_cfg.fadeSeconds;
                    float mn = (region.minDurationMin >= 0 ? region.minDurationMin : g_cfg.minDurationMin) * 60.f;
                    float mx = fmaxf(mn, (region.maxDurationMin >= 0 ? region.maxDurationMin : g_cfg.maxDurationMin) * 60.f);
                    StartEvent(RollKind(zone), mn + (mx - mn) * Rand01());
                }
            }
        }
        float target = kind_ != EventKind::None ? 1.f : 0.f;
        float step = frozen_ ? 1.f : dt / fmaxf(fadeSec_, 0.1f);
        eventLevel_ = eventLevel_ < target ? fminf(target, eventLevel_ + step) : fmaxf(target, eventLevel_ - step);
        if (eventLevel_ <= 0.f && kind_ == EventKind::None) {
            shownKind_ = EventKind::None;
            fadeSec_ = g_cfg.fadeSeconds;
            if (autoReturn_) { autoReturn_ = false; testEvent_ = false; }
        }
    }

    // look
    int lookZone = zoneOn ? zone_ : Zone_None;
    Look zoneLook = LerpLook(zoneFrom_, ZoneLook(lookZone, shownKind_), smooth01(zoneBlend_));
    // staged: the sky greys over and the wind picks up first, the precipitation follows; at the end the rain
    // stops first and the sky clears afterwards
    float level = smooth01(fminf(1.f, eventLevel_ * 1.5f)) * suppress_;
    float precip = smooth01(clamp01((eventLevel_ - 0.3f) / 0.7f)) * suppress_;
    out.look = LerpLook(Look{}, zoneLook, level);
    out.look.rain = zoneLook.rain * precip;
    out.look.snow = zoneLook.snow * precip;
    out.look.sand = zoneLook.sand * fminf(1.f, precip * 1.5f);   // dust rides the wind, so it comes in sooner
    if (frozen_) { swell_ = gust_ = 1.f; veer_ = 0.f; swellV_ = gustV_ = veerV_ = 0.f; }
    else if (!paused) UpdateDynamics(dt);
    if (shownKind_ != EventKind::None) {
        out.look.rain *= swell_; out.look.snow *= swell_; out.look.sand *= swell_;
        out.look.fogDensity *= 0.85f + 0.15f * swell_;            // heavier showers thicken the air
        float wm = gust_ * (0.85f + 0.15f * swell_), c = cosf(veer_), s = sinf(veer_);
        float wx = out.look.windX, wz = out.look.windZ;
        out.look.windX = (wx * c - wz * s) * wm;
        out.look.windZ = (wx * s + wz * c) * wm;
    }
    // Evolve the surface weather in each zone, even while elsewhere. A global
    // event has a local look: a City snowstorm must not carry snow to the Desert,
    // and returning to the City should find its own wet/snow state still there.
    if (!paused) {
        float quick = testEvent_ ? 0.15f : 1.f;   // hotkey-forced events build/dry fast for testing
        float quickS = testEvent_ ? 0.12f : 1.f;
        for (int z = 1; z < Zone_Count; ++z) {
            Look local = g_cfg.zoneEnabled[z] ? ZoneLook(z, shownKind_) : Look{};
            float wetTarget = smooth01(eventLevel_) * local.wet;
            float snowTarget = smooth01(eventLevel_) * (local.snow > 0.f ? 1.f : 0.f);
            auto& surface = surfaces_[z];
            surface.wet = frozen_ ? wetTarget : approach(surface.wet, wetTarget, dt, (wetTarget > surface.wet ? 50.f : 150.f) * quick);
            float nextSnow = frozen_ ? snowTarget : approach(surface.snow, snowTarget, dt, (snowTarget < surface.snow ? 200.f : 150.f) * quickS);
            // Meltwater wets the exposed ground; it then dries through the same reservoir as rain.
            surface.wet = clamp01(surface.wet + fmaxf(surface.snow - nextSnow, 0.f) * 0.8f);
            surface.snow = nextSnow;
        }
    }
    wetAccum_ = surfaces_[lookZone].wet;
    snowAccum_ = surfaces_[lookZone].snow;
    snowMelting_ = smooth01(eventLevel_) * (ZoneLook(lookZone, shownKind_).snow > 0.f ? 1.f : 0.f) < snowAccum_;
    out.groundWet = wetAccum_ * suppress_;
    // after the rain: a thin mist hangs low over the wet ground while it dries
    float residual = clamp01(out.groundWet - level);
    if (residual > 0.01f) {
        float w = residual / (residual + level + 1e-3f);   // how much the mist, not the event, shapes the fog
        out.look.fogDensity = fmaxf(out.look.fogDensity, 0.0045f * residual);
        out.look.fogFalloff = lerpf(out.look.fogFalloff, 1.f / 5.f, w);
        out.look.fogEven = lerpf(out.look.fogEven, 0.05f, w);
    }
    out.particleVis = pauseVis_;
    out.zone = zone;
    UpdateAnnouncements(out, dt, paused, suppressed);
    out.active = level > 0.001f || out.groundWet > 0.01f;
    out.audioDuck = fmaxf(1.f - suppress_, paused ? 1.f : 0.f);

    // lightning (only during storms, only while unpaused). A strike = a sky flash with re-strikes; most strikes
    // also show a visible bolt somewhere in the distance, biased towards where the camera is looking.
    bool forced = forceStrike_;
    forceStrike_ = false;
    // rate of the zone we are heading into (not the crossfaded one, which can be ~0 and roll a huge gap)
    float boltRate = ZoneLook(lookZone, shownKind_).lightning;
    if (boltRate > 0.01f) nextFlash_ = fminf(nextFlash_, 180.f / boltRate);   // longest interval the roll below can give
    if (!std::isfinite(nextFlash_)) nextFlash_ = 10.f;
    if (!paused && !suppressed && ((!frozen_ && boltRate > 0.01f && zoneLook.lightning > 0.01f && level > 0.3f) || forced)) {
        nextFlash_ -= dt;
        if (nextFlash_ <= 0.f || forced) {
            if (boltRate > 0.01f) nextFlash_ = 60.f / (boltRate * fmaxf(swell_, 0.5f)) * (0.5f + Rand01());   // busier at the peaks
            strikeT_ = 0.f;
            strikeHold_ = forced ? 1.5f : 0.f;
            lastStrikeForced_ = forced;   // debug strikes stay lit so they can be inspected
            strikePeak_ = 0.6f + 0.4f * Rand01();
            float dist = forced ? forceDist_ : 450.f + 1500.f * Rand01() * Rand01();   // mostly closer, sometimes far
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
            out.thunderDistance = StrikeNormFromMetres(dist);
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
        if (strikeHold_ > 0.f) { strike = 1.f; if (!paused) strikeHold_ -= dt; }
        else if (!paused) strikeT_ += dt;
        if (strikeT_ > 1.5f) strikeT_ = -1.f;
    }
    flash_ = strike;
    float strikeVis = fmaxf(level, 0.6f * (strikeT_ >= 0.f ? 1.f : 0.f));
    // Never carry the flash floor into a cutscene/loading screen or disabled zone.
    const float lightningVis = suppressed ? 0.f : strikeVis * pauseVis_;
    out.flash = g_cfg.lightningFlashes ? flash_ * lightningVis : 0.f;
    out.boltIntensity = (boltVisible_ && g_cfg.lightningBolts) ? strike * lightningVis : 0.f;
    if (out.boltIntensity > 0.001f || out.flash > 0.001f) out.active = true;
    out.boltX = boltX_; out.boltY = boltY_; out.boltZ = boltZ_; out.boltSeed = boltSeed_; out.boltDist = boltDist_; out.boltDebug = lastStrikeForced_;

    // Snow cover comes from this zone's bank, not the last area the player visited.
    out.snowCover = snowAccum_ * suppress_;
    out.snowMelting = snowMelting_;
    if (out.snowCover > 0.01f) out.active = true;
    // audio: discrete commands, the synth does the smooth morphing
    // the sound starts once the rain is about to arrive (not with the first grey in the sky)
    wxa::Weather wantType = (shownKind_ != EventKind::None && kind_ != EventKind::None && zoneOn &&
                             (audioOn_ || eventLevel_ >= 0.2f))
                                ? ZoneLook(zone_, shownKind_).audio : wxa::Weather::None;
    bool wantOn = wantType != wxa::Weather::None;
    if (wantType != audioType_ || wantOn != audioOn_) {
        out.audioChanged = true;
        out.audioType = wantType;
        out.audioIntensity = wantOn ? ZoneLook(zone_, shownKind_).audioIntensity : 0.f;
        // event start/end use the event fade; zone changes use a shorter crossfade
        out.audioFade = (wantOn != audioOn_) ? fadeSec_ * (wantOn ? 0.8f : 0.7f) : 12.f;
        audioType_ = wantType;
        audioOn_ = wantOn;
        audioSwellSent_ = 1.f;
    } else if (wantOn && eventLevel_ >= 1.f && !paused && fabsf(swell_ - audioSwellSent_) > 0.1f) {
        // follow the swells: heavier showers sound heavier (the synth morphs over the fade)
        audioSwellSent_ = swell_;
        out.audioChanged = true;
        out.audioQuiet = true;
        out.audioType = wantType;
        out.audioIntensity = clamp01(ZoneLook(zone_, shownKind_).audioIntensity * (0.72f + 0.28f * swell_));
        out.audioFade = 8.f;
    }
    Checkpoint(gs, dt);
    // A query observes this frame after the complete local look/surface outputs exist. It does not
    // consume RNG, change cooldowns or replace a start/selection/lifecycle alert on the same frame.
    if (pendingStatus_ && !out.announce && !paused && !suppressed && out.zone > Zone_None) {
        pendingStatus_ = false;
        out.announce = true; out.announceZone = out.zone; out.announceKind = shownKind_;
        out.announcePhase = AlertPhase::Status;
        AlertSetStatusNote(testEvent_ && !autoReturn_ && (kind_ != EventKind::None || cycleClear_), previewZone_);
    }
    return out;
}

}  // namespace nw
