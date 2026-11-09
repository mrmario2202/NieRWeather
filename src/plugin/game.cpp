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
static const uint8_t* Resolve(const char* name, const char* pattern, int dispOff, int toNext) {
    auto hits = FindAll(pattern);
    if (hits.size() != 1) {
        Log("signature %s: %zu matches (need exactly 1)", name, hits.size());
        return nullptr;
    }
    int32_t disp;
    memcpy(&disp, hits[0] + dispOff, 4);
    const uint8_t* tgt = hits[0] + dispOff + toNext + disp;
    Log("signature %s -> RVA 0x%llx", name, (unsigned long long)(tgt - g_base));
    return tgt;
}

bool GameInit() {
    g_base = (uint8_t*)GetModuleHandleW(nullptr);
    auto* nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    g_size = nt->OptionalHeader.SizeOfImage;
    Log("game module base %p size 0x%zx timestamp 0x%08lx", g_base, g_size, nt->FileHeader.TimeDateStamp);

    g_sta = (const uint32_t*)Resolve("StatusFlags", "48 83 EC 18 F7 05 ? ? ? ? 00 00 10 00 48 8D 04 24", 6, 8);
    g_roomSlots = Resolve("RoomSlots", "45 33 F6 48 89 74 24 78 41 8B EE 48 89 7C 24 30 48 8D 1D ? ? ? ?", 19, 4);
    g_cameraGame = Resolve("CameraGame", "81 25 ? ? ? ? ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8B 03", 13, 4);
    g_worldLoaded = Resolve("WorldLoaded", "48 83 EC 28 E8 ? ? ? ? C7 05 ? ? ? ? 01 00 00 00", 11, 8);

    bool ok = g_sta && g_roomSlots && g_cameraGame && g_worldLoaded;
    Log(ok ? "game signatures OK" : "game signatures FAILED - weather disabled (unsupported game build?)");
    return ok;
}

static bool Readable(const void* p, size_t n) {
    static const void* lastOk = nullptr;
    static int sinceCheck = 0;
    if (p == lastOk && ++sinceCheck < 240) return true;
    sinceCheck = 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!p || !VirtualQuery(p, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    if ((const uint8_t*)p + n > (const uint8_t*)mbi.BaseAddress + mbi.RegionSize) return false;
    lastOk = p;
    return true;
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

    const uint8_t* inst = *(const uint8_t* const*)(g_cameraGame + kCamInstanceOff);
    if (inst && Readable(inst, 0x100)) {
        memcpy(&s->view, inst + 0x00, 64);
        memcpy(&s->proj, inst + 0x40, 64);
        memcpy(&s->viewProj, inst + 0x80, 64);
        float4x4 vp = Mul(s->view, s->proj);
        float4x4 inv;
        if (Finite(s->view) && Finite(s->proj) && MatNear(vp, s->viewProj) && Invert(s->view, &inv)) {
            s->cameraValid = true;
            s->camPos = {inv.m[3][0], inv.m[3][1], inv.m[3][2]};
            // depth: view distance w = z*P23, device depth d = P22/P23 + P32/w. The game uses a right-handed,
            // infinite-far, standard-Z projection (P22 ~ -1, P23 = -1, P32 = -near); reversed Z would have P32 > 0.
            s->depthP22 = s->proj.m[2][2];
            s->depthP32 = s->proj.m[3][2];
            s->reversedZ = s->depthP32 > 0.f;
            s->nearZ = fabsf(s->depthP32);
            s->farZ = 10000.f;
            if (!std::isfinite(s->farZ) || s->farZ <= 0) s->farZ = 1e6f;
        }
    }
    return true;
}

}  // namespace nw
