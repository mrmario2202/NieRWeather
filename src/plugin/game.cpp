#include "game.h"
#include <cstring>
#include <vector>

namespace nw {

static uint8_t* g_base = nullptr;
static size_t g_size = 0;
static const uint32_t* g_sta = nullptr;       // status flags dword[0..]
static const uint8_t* g_worldLoaded = nullptr;
static const uint8_t* g_roomSlots = nullptr;  // 16 x 0x178
static const uint8_t* g_cameraGame = nullptr; // CCameraGame object
static uint8_t* g_wetMgr = nullptr;           // CWetObjManager: CRITICAL_SECTION lock @0, init flag @0x28, local handles @0x30
using SetWetFn = char(__fastcall*)(void* mgr, uint8_t level, int slot);
static SetWetFn g_setWet = nullptr;
// the game's own volume settings (target values of its Volume_* audio parameters; float globals)
static const float* g_volMaster = nullptr;
static const float* g_volSe = nullptr;
static const float* g_volVoice = nullptr;
static const float* g_volEnv = nullptr;
constexpr size_t kCamFollowEntityOff = 0xD8;  // CCameraGame::m_pEntity (Pl0000*)
constexpr size_t kEntityPosOff = 0x50;        // Pl0000::m_vPosition

constexpr size_t kRoomSlotStride = 0x178;
constexpr int kRoomSlotCount = 16;
constexpr size_t kCamInstanceOff = 0x60;      // CCameraBase::m_pInstance

// ---------------------------------------------------------------- signature scanning
static bool ParsePattern(const char* pat, std::vector<int>* out) {
    out->clear();
    while (*pat) {
        if (*pat == ' ') { ++pat; continue; }
        if (*pat == '?') { out->push_back(-1); while (*pat == '?') ++pat; continue; }
        char hex[3] = {pat[0], pat[1], 0};
        if (!pat[1]) return false;
        out->push_back((int)strtoul(hex, nullptr, 16));
        pat += 2;
    }
    return !out->empty();
}

static std::vector<uint8_t*> FindAll(const char* pattern) {
    std::vector<int> p;
    std::vector<uint8_t*> hits;
    if (!ParsePattern(pattern, &p)) return hits;
    auto* nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (int s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* start = g_base + sec->VirtualAddress;
        size_t len = sec->Misc.VirtualSize;
        if (len < p.size()) continue;
        for (size_t i = 0; i + p.size() <= len; ++i) {
            size_t k = 0;
            for (; k < p.size(); ++k)
                if (p[k] >= 0 && start[i + k] != (uint8_t)p[k]) break;
            if (k == p.size()) hits.push_back(start + i);
        }
    }
    return hits;
}

// Resolve rip-relative target: disp32 at match+dispOff, next instruction at disp address + toNext.
static const uint8_t* Resolve(const char* name, const char* pattern, int dispOff, int toNext, size_t bytes = 1) {
    auto hits = FindAll(pattern);
    if (hits.size() != 1) {
        Log("signature %s: %zu matches (need exactly 1)", name, hits.size());
        return nullptr;
    }
    int32_t disp;
    memcpy(&disp, hits[0] + dispOff, 4);
    uintptr_t address = (uintptr_t)hits[0] + dispOff + toNext + (intptr_t)disp;
    uintptr_t base = (uintptr_t)g_base;
    if (address < base || bytes > g_size || address - base > g_size - bytes) {
        Log("signature %s: resolved target outside game module - ignored", name);
        return nullptr;
    }
    const uint8_t* tgt = (const uint8_t*)address;
    Log("signature %s -> RVA 0x%llx", name, (unsigned long long)(tgt - g_base));
    return tgt;
}

bool GameInit() {
    g_base = (uint8_t*)GetModuleHandleW(nullptr);
    auto* nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    g_size = nt->OptionalHeader.SizeOfImage;
    Log("game module base %p size 0x%zx timestamp 0x%08lx", g_base, g_size, nt->FileHeader.TimeDateStamp);

    g_sta = (const uint32_t*)Resolve("StatusFlags", "48 83 EC 18 F7 05 ? ? ? ? 00 00 10 00 48 8D 04 24", 6, 8, 8);
    g_roomSlots = Resolve("RoomSlots", "45 33 F6 48 89 74 24 78 41 8B EE 48 89 7C 24 30 48 8D 1D ? ? ? ?", 19, 4, kRoomSlotStride * kRoomSlotCount);
    g_cameraGame = Resolve("CameraGame", "81 25 ? ? ? ? ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8B 03", 13, 4, kCamFollowEntityOff + sizeof(void*));
    g_worldLoaded = Resolve("WorldLoaded", "48 83 EC 28 E8 ? ? ? ? C7 05 ? ? ? ? 01 00 00 00", 11, 8);

    // optional: character wetness (2B Hook patterns, verified unique in build 25901062)
    g_wetMgr = (uint8_t*)Resolve("WetObjectManager", "48 8B D9 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8D 8B", 6, 4, 0x38);
    g_setWet = (SetWetFn)Resolve("WetObjectManager::SetWet", "E8 ? ? ? ? 41 BE ? ? ? ? FF C7", 1, 4);

    // optional: the game's volume sliders. The Master update and the SE / Voice / Environment update each load
    // "current" then "target" and ease one towards the other (verified unique in build 25901062).
    g_volMaster = (const float*)Resolve("Volume Master", "0F 29 74 24 30 E8 ? ? ? ? F3 0F 10 05 ? ? ? ? F3 0F 10 35 ? ? ? ? 0F 2E C6 74 32", 22, 4, 4);
    {
        const char* seFn = "40 53 48 83 EC 40 F3 0F 10 05 ? ? ? ? 0F 29 74 24 30 F3 0F 10 35 ? ? ? ? 0F 2E C6 74 32";
        g_volSe = (const float*)Resolve("Volume SE", seFn, 23, 4, 4);
        // Voice and Environment follow in the same function; each block starts with movss xmm6, [target]
        auto hits = FindAll(seFn);
        static const uint8_t kLoad6[4] = {0xF3, 0x0F, 0x10, 0x35};
        auto at = [&](int off) -> const float* {
            if (hits.size() != 1 || memcmp(hits[0] + off - 4, kLoad6, 4) != 0) return nullptr;
            int32_t disp; memcpy(&disp, hits[0] + off, 4);
            uintptr_t a = (uintptr_t)hits[0] + off + 4 + (intptr_t)disp, b = (uintptr_t)g_base;
            return (a >= b && a - b <= g_size - 4) ? (const float*)a : nullptr;
        };
        g_volVoice = at(86);
        g_volEnv = at(157);
        Log("signature Volume Voice/Environment %s", g_volVoice && g_volEnv ? "OK" : "not found");
    }

    bool ok = g_sta && g_roomSlots && g_cameraGame && g_worldLoaded;
    Log(ok ? "game signatures OK" : "game signatures FAILED - weather disabled (unsupported game build?)");
    return ok;
}

// Copies game memory that may be freed under us (loading screens): ReadProcessMemory fails cleanly on unmapped pages
// where a plain read would crash the game (no SEH with this toolchain).
static bool SafeRead(const void* src, void* dst, size_t n) {
    SIZE_T got = 0;
    return src && ReadProcessMemory(GetCurrentProcess(), src, dst, n, &got) && got == n;
}

static bool MatNear(const float4x4& a, const float4x4& b) {
    float maxAbs = 1e-6f, maxErr = 0.f;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            maxAbs = fmaxf(maxAbs, fabsf(b.m[i][j]));
            maxErr = fmaxf(maxErr, fabsf(a.m[i][j] - b.m[i][j]));
        }
    return maxErr <= maxAbs * 2e-3f;
}

static bool Finite(const float4x4& m) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            if (!std::isfinite(m.m[i][j])) return false;
    return true;
}

static void ReadCamera(GameState* s);

bool GameReadState(GameState* s) {
    *s = GameState{};
    if (!g_sta) return false;
    s->valid = true;
    s->sta0 = g_sta[0];
    s->sta1 = g_sta[1];
    s->worldLoaded = *g_worldLoaded != 0;

    s->onlyOpenWorldRooms = true;
    for (int i = 0; i < kRoomSlotCount; ++i) {
        const uint8_t* e = g_roomSlots + i * kRoomSlotStride;
        int id = *(const int*)e, st = *(const int*)(e + 4);
        if (id == 0 && st == 0) continue;
        s->rooms[s->roomCount++] = {id, st};
        int stage = (id >> 8) & 0xf;
        if (stage != 1 && stage != 2) s->onlyOpenWorldRooms = false;
    }
    if (s->roomCount == 0) s->onlyOpenWorldRooms = false;
    ReadCamera(s);
    return true;
}

// followed character + camera matrices; the view, projection and their product must agree (rejects torn reads)
static void ReadCamera(GameState* s) {
    // followed entity (player) position, sanity-checked against the camera
    const uint8_t* ent = *(const uint8_t* const*)(g_cameraGame + kCamFollowEntityOff);
    float pp[3];
    if (ent && SafeRead(ent + kEntityPosOff, pp, sizeof(pp))) {
        if (std::isfinite(pp[0]) && std::isfinite(pp[1]) && std::isfinite(pp[2])) {
            s->playerPos = {pp[0], pp[1], pp[2]};
            s->playerValid = true;
        }
    }

    const uint8_t* inst = *(const uint8_t* const*)(g_cameraGame + kCamInstanceOff);
    uint8_t cam[0xC0];
    if (inst && SafeRead(inst, cam, sizeof(cam))) {
        memcpy(&s->view, cam + 0x00, 64);
        memcpy(&s->proj, cam + 0x40, 64);
        memcpy(&s->viewProj, cam + 0x80, 64);
        float4x4 vp = Mul(s->view, s->proj);
        float4x4 inv;
        if (Finite(s->view) && Finite(s->proj) && Finite(s->viewProj) && Finite(vp) &&
            fabsf(s->proj.m[0][0]) > 1e-6f && fabsf(s->proj.m[1][1]) > 1e-6f &&
            MatNear(vp, s->viewProj) && Invert(s->view, &inv)) {
            s->cameraValid = true;
            s->camPos = {inv.m[3][0], inv.m[3][1], inv.m[3][2]};
            // depth: view distance w = z*P23, device depth d = P22/P23 + P32/w. The game uses a right-handed,
            // infinite-far, standard-Z projection (P22 ~ -1, P23 = -1, P32 = -near); reversed Z would have P32 > 0.
            s->depthP22 = s->proj.m[2][2];
            s->depthP32 = s->proj.m[3][2];
            s->reversedZ = s->depthP32 > 0.f;
            s->nearZ = fabsf(s->depthP32);
            s->farZ = 10000.f;
            if (s->playerValid) {
                float dx = s->playerPos.x - s->camPos.x, dy = s->playerPos.y - s->camPos.y, dz = s->playerPos.z - s->camPos.z;
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > 40.f * 40.f) s->playerValid = false;   // not plausibly the followed character
            }
            if (!std::isfinite(s->farZ) || s->farZ <= 0) s->farZ = 1e6f;
        }
    }
}

bool GameTeleport(float x, float y, float z) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    if (!g_cameraGame) return false;
    uint8_t* ent = *(uint8_t* const*)(g_cameraGame + kCamFollowEntityOff);
    float p[3] = {x, y, z};
    SIZE_T done = 0;
    return ent && WriteProcessMemory(GetCurrentProcess(), ent + kEntityPosOff, p, sizeof(p), &done) && done == sizeof(p);
}

bool GameReadVolumes(GameVolumes* v) {
    *v = GameVolumes{};
    if (!g_volMaster || !g_volSe || !g_volVoice || !g_volEnv) return false;
    float m, s, vo, e;
    if (!SafeRead(g_volMaster, &m, 4) || !SafeRead(g_volSe, &s, 4) || !SafeRead(g_volVoice, &vo, 4) || !SafeRead(g_volEnv, &e, 4))
        return false;
    if (!std::isfinite(m + s + vo + e)) return false;
    v->master = m; v->se = s; v->voice = vo; v->env = e; v->valid = true;
    return true;
}

bool GameWetAvailable() { return g_wetMgr && g_setWet; }

bool GameWetLocalCharacters(uint8_t level) {
    if (!GameWetAvailable()) return false;
    if (*(const int*)(g_wetMgr + 0x28) == 0) return false;      // lock not initialised yet
    for (int slot = 0; slot < 2; ++slot) {
        if (*(const uint32_t*)(g_wetMgr + 0x30 + slot * 4) == 0) continue;   // empty slot (no partner)
        g_setWet(g_wetMgr, level, slot);   // takes the manager's lock, validates the handle, restarts drying timer
    }
    return true;
}

}  // namespace nw
