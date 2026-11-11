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
    check(!GameTeleport(nan, 0, 0), "nonfinite teleport rejected before writing memory");
    puts("PASS: camera snapshots, matrix/projection validation, unmapped memory and invalid teleport guards");
}
