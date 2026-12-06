// NieRWeather - read-only access to NieR:Automata game state (signature-scanned, verified for build 25901062).
#pragma once
#include "common.h"

namespace nw {

// Status flags (lib STA_FLAG enum, stored MSB-first: flag N -> bit (31 - N % 32) of dword N / 32).
// Verified: the mruby binding `event_mode?` tests STA_SCRIPT_EVENT_MODE (11) as 0x00100000 of dword 0.
namespace sta {
constexpr uint32_t Bit(int n) { return 1u << (31 - (n & 31)); }
// dword 0
constexpr uint32_t PAUSE = Bit(0), EVENT = Bit(1), SOFT_EVENT = Bit(2), EVENT_2MOVE = Bit(3), SUSPEND = Bit(5),
                   CREDIT_NO_PLAYABLE = Bit(7), BUNKER = Bit(9), QTE = Bit(10), SCRIPT_EVENT_MODE = Bit(11),
                   EVENT_CAMERA_LINK = Bit(12), HACKING_TRANSITION = Bit(16), GALLERY = Bit(17), SHOOTING = Bit(19),
                   PAUSE_CAPTURE = Bit(21), FAST_TRAVEL = Bit(24), NOVEL = Bit(26), DIALOG_PAUSE = Bit(27),
                   PAUSE_IMAGE_VIEW = Bit(28), ENDROLL_SHOOTING = Bit(30), MOVIE = Bit(31);
// dword 1
constexpr uint32_t PAUSE_TUTORIAL = Bit(33), NOVEL_PLAY = Bit(41), KAIJU_STG = Bit(63);
}  // namespace sta

struct RoomSlot { int id; int state; };

struct GameState {
    bool valid = false;          // signatures resolved
    bool worldLoaded = false;
    uint32_t sta0 = 0, sta1 = 0;
    // rooms currently in the area-loading table
    RoomSlot rooms[16] = {};
    int roomCount = 0;
    bool onlyOpenWorldRooms = false;  // every loaded room is st1/st2 (open world surface)
    // camera
    bool cameraValid = false;
    float4x4 view{}, proj{}, viewProj{};
    float3 camPos{};
    float nearZ = 0.1f, farZ = 1000.f;
    bool reversedZ = false;
    float depthP22 = 0, depthP32 = 0;   // view z = P32 / (d - P22)
    // the entity the game camera follows (normally the player), position = feet
    bool playerValid = false;
    float3 playerPos{};
};

bool GameInit();                 // scan signatures; returns false if the game build is unsupported
bool GameReadState(GameState* out);
// The game's volume sliders as it stores them (raw values; scale checked at runtime). false if not found.
struct GameVolumes { float master = 1, se = 1, voice = 1, env = 1; bool valid = false; };
bool GameReadVolumes(GameVolumes* v);
#ifdef NIERWEATHER_DEVTOOLS
bool GameTeleport(float x, float y, float z);   // test tool: moves the followed character
// Test tools (devtools dbgflag / bgmvol; docs/RE-ENEMY-DISABLE.md). Debug flags live behind the status flags:
// byteOff = bytes from the status-flag base. false when unresolved, out of range or the page is unreadable.
bool GameSetDebugFlag(uint32_t byteOff, uint32_t mask, bool on);
// BGM option float (RVA 0xF64CB4); only on the build the RVA was read from (PE timestamp 0x6AC89519).
bool GameReadBgmVolume(float* v);
bool GameWriteBgmVolume(float v);
// Access-point enemy-lock code patch (RVA 0x5F7497, 4 bytes; dbgflags.h ApClassify). Known build only.
enum class ApPatch { Off, On, Unsupported, Mismatch };
ApPatch GameApPatchState();
bool GameApPatchSet(bool on);   // false unless the state was Off/On and the write succeeded

// The access-point menu as the game shows it (docs/RE-NOTES-2026-11-12.md; read live on build timestamp 0x6AC89519).
// One static object (RVA 0x140E6F0, found through its static initializer); refuses (false) on any other build or when
// its layout check fails, so fast travel can refuse instead of pressing A on an unknown row.
struct ApMenu {
    int state = -1;           // 0/1 opening, 2 = top-level menu ready, 3 = Transport list (other values: closed)
    int row = -1;             // top-level cursor: 0 Quick Save, 1 Transport, 2 Inbox, 3 Chapter Select (stale while opening)
    int transportState = -1;  // 1 = list ready, 2 = "Move to ...?" confirmation open
    int transportRow = -1;    // highlighted Transport row (greyed rows count, the list wraps; -1 while it opens)
    char dialog[96] = {};     // confirmation text, e.g. "Move to Forest Zone: Center?" (non-ASCII -> '?')
};
constexpr int kApRowQuickSave = 0, kApRowTransport = 1;
constexpr int kApStateMenu = 2, kApStateTransport = 3, kApTransportList = 1, kApTransportDialog = 2;
bool GameReadApMenu(ApMenu* out);
#endif  // NIERWEATHER_DEVTOOLS

// Character wetness through the game's own WetObjectManager (the system used when wading in water).
// level: 0..3 (the game uses 2-3 for water; 3 = soaked). Wets the local player slots (player + partner).
// Returns false if the wet system wasn't found.
bool GameWetLocalCharacters(uint8_t level);
bool GameWetAvailable();

}  // namespace nw
