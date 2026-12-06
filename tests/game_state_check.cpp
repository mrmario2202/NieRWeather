// Synthetic camera memory exercises actual SafeRead/validation, without scanning or touching the game.
#include "../src/plugin/game.cpp"
#include <limits>
#include <cstdlib>
using namespace nw;
static void check(bool ok, const char* why) { if (!ok) { fprintf(stderr, "FAIL: %s\n", why); exit(1); } }
int main() {
    alignas(8) uint8_t cameraGame[0xe0] = {}, camera[0xc0] = {}, entity[0x80] = {};
    const uint8_t* inst = camera; const uint8_t* ent = entity;
    memcpy(cameraGame + kCamInstanceOff, &inst, sizeof inst);
    memcpy(cameraGame + kCamFollowEntityOff, &ent, sizeof ent);
    g_cameraGame = cameraGame;
    float4x4 view = {}, projection = {};
    for (int i = 0; i < 4; ++i) view.m[i][i] = 1.f;
    projection.m[0][0] = projection.m[1][1] = 1.f;
    projection.m[2][2] = projection.m[2][3] = -1.f; projection.m[3][2] = -.1f;
    auto update = [&] {
        auto vp = Mul(view, projection);
        memcpy(camera, &view, 64); memcpy(camera + 0x40, &projection, 64); memcpy(camera + 0x80, &vp, 64);
    };
    update(); GameState valid; ReadCamera(&valid);
    check(valid.cameraValid && valid.playerValid && valid.nearZ == .1f, "valid RH camera accepted");
    float nan = std::numeric_limits<float>::quiet_NaN();
    memcpy(camera + 0x80, &nan, sizeof nan);
    GameState invalidProduct; ReadCamera(&invalidProduct);
    check(!invalidProduct.cameraValid, "nonfinite view-projection is rejected");
    projection.m[0][0] = 0; update(); GameState zeroScale; ReadCamera(&zeroScale);
    check(!zeroScale.cameraValid, "zero projection scale cannot divide by zero in shaders");
    projection.m[0][0] = 1; update();
    memcpy(entity + kEntityPosOff, &nan, sizeof nan);
    GameState badPlayer; ReadCamera(&badPlayer);
    check(badPlayer.cameraValid && !badPlayer.playerValid, "invalid player does not poison a valid camera");
    inst = (const uint8_t*)1; memcpy(cameraGame + kCamInstanceOff, &inst, sizeof inst);
    GameState freed; ReadCamera(&freed);
    check(!freed.cameraValid, "unmapped camera instance fails SafeRead cleanly");
    float4x4 out, bad = view; bad.m[0][0] = nan;
    check(!Invert(bad, &out), "generic inverse rejects nonfinite input");
#ifdef NIERWEATHER_DEVTOOLS
    check(!GameTeleport(nan, 0, 0), "nonfinite teleport rejected before writing memory");
#endif
    std::vector<uint8_t> image(4096);
    g_base = image.data(); g_size = image.size();
    ((IMAGE_DOS_HEADER*)g_base)->e_lfanew = 128;
    auto* nt = (IMAGE_NT_HEADERS*)(g_base + 128);
    nt->FileHeader.NumberOfSections = 1;
    auto* section = IMAGE_FIRST_SECTION(nt);
    section->VirtualAddress = 512; section->Misc.VirtualSize = 128; section->Characteristics = IMAGE_SCN_MEM_EXECUTE;
    const uint8_t op[] = {0x48,0x8d,0x0d}; memcpy(g_base + 512, op, 3);
    auto target = [&](int offset) {
        int32_t disp = offset - 519; memcpy(g_base + 515, &disp, 4);
        return Resolve("fixture", "48 8D 0D ? ? ? ?", 3, 4, 8);
    };
#ifdef NIERWEATHER_DEVTOOLS
    {   // access-point menu: fields read only when the layout check (list vtable + capacity) matches
        std::vector<uint8_t> menu(kApDialogText + 0x200);
        ApMenu m;
        check(!GameReadApMenu(&m) && m.row == -1, "access-point menu unavailable before it is resolved");
        g_apMenu = menu.data(); g_apListVtable = 0x140D038B0;
        uint64_t vt = g_apListVtable, cap = kApListCapacityValue;
        memcpy(&menu[kApListVtable], &vt, 8); memcpy(&menu[kApListCapacity], &cap, 8);
        int32_t st = 2, row = 1, ts = 2, tr = 14;
        memcpy(&menu[kApState], &st, 4); memcpy(&menu[kApRow], &row, 4);
        memcpy(&menu[kApTransportState], &ts, 4); memcpy(&menu[kApTransportRow], &tr, 4);
        const char* text = "Move to Flooded City: Coast?";
        for (size_t i = 0; text[i]; ++i) { uint16_t w = (uint8_t)text[i]; memcpy(&menu[kApDialogText + 2 * i], &w, 2); }
        check(GameReadApMenu(&m) && m.state == 2 && m.row == 1 && m.transportState == 2 && m.transportRow == 14 &&
              !strcmp(m.dialog, text), "access-point menu fields and confirmation text read");
        uint16_t accent = 0x2019; memcpy(&menu[kApDialogText + 2 * 8], &accent, 2);
        check(GameReadApMenu(&m) && m.dialog[8] == '?', "non-ASCII confirmation characters cannot match a name");
        cap = 0x95; memcpy(&menu[kApListCapacity], &cap, 8);
        check(!GameReadApMenu(&m) && m.row == -1, "layout check: wrong list capacity refuses");
        cap = kApListCapacityValue; memcpy(&menu[kApListCapacity], &cap, 8); vt += 8; memcpy(&menu[kApListVtable], &vt, 8);
        check(!GameReadApMenu(&m), "layout check: wrong list vtable refuses");
        g_apMenu = (const uint8_t*)1;
        check(!GameReadApMenu(&m), "unmapped access-point menu fails SafeRead cleanly");
        g_apMenu = nullptr; g_apListVtable = 0;
    }
#endif
    check(target(1024) == g_base + 1024, "in-module resolved span accepted");
    check(target(4095) == nullptr && target(5000) == nullptr && target(-100) == nullptr,
          "resolved target spans cannot escape module bounds");
    puts("PASS: camera snapshots, matrix/projection validation, unmapped memory and invalid teleport guards");
}
