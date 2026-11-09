"""Verify the runtime signatures used by NieRWeather.dll against the installed exe (read-only).
Each entry: name, pattern, offset of rel32 disp from match, bytes from disp to end of instruction (rip base)."""
import sys, struct
sys.path.insert(0, __file__.rsplit('\\', 1)[0])
import nier_re as R

SIGS = [
    # name, pattern, disp_off, disp_to_next_insn, expected_rva
    ("StatusFlags (event_mode? impl)", "48 83 EC 18 F7 05 ? ? ? ? 00 00 10 00 48 8D 04 24", 6, 8, 0x1029b00),
    ("RoomSlots (room DAT loader)", "45 33 F6 48 89 74 24 78 41 8B EE 48 89 7C 24 30 48 8D 1D ? ? ? ?", 19, 4, 0x130c890),
    ("CameraGame (2B Hook)", "81 25 ? ? ? ? ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8B 03", 13, 4, 0x1020bb0),
    ("WorldLoaded (AutomataMP isLoading)", "48 83 EC 28 E8 ? ? ? ? C7 05 ? ? ? ? 01 00 00 00", 11, 8, 0x176e010),
    ("WetObjectManager (2B Hook)", "48 8B D9 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8D 8B", 6, 4, 0x1250628),
    ("WetObjectManager::SetWet (2B Hook)", "E8 ? ? ? ? 41 BE ? ? ? ? FF C7", 1, 4, 0x81a570),
    ("LocalPlayerHandle (2B Hook)", "48 8D 15 ? ? ? ? 48 8D 4C 24 ? E8 ? ? ? ? 48 8B D0 48 8D 4C 24 ? E8 ? ? ? ? 48 8B C8 E8 ? ? ? ? 48 8B C8 E8 ? ? ? ? 48 8B D0", 3, 4, 0x12505dc),
]

ok = True
for name, pat, off, nxt, exp in SIGS:
    hits = R.find_bytes(pat)
    res = []
    for h in hits:
        disp = struct.unpack_from('<i', R.image, h + off)[0]
        res.append(h + off + nxt + disp)
    good = len(hits) == 1 and res[0] == exp
    ok &= good
    print(f"{'OK ' if good else 'BAD'} {name}: hits={len(hits)} -> {[hex(r) for r in res]} expected {exp:#x}")
print('ALL OK' if ok else 'SOME FAILED')
