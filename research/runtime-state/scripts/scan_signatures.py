"""Scan the INSTALLED NieRAutomata.exe (read-only) for every candidate signature
collected from open-source NieR:Automata mods, plus anchors derived for the
2026 build, and report: match count / uniqueness, match RVA, whether the match
is a .pdata function start, and the resolved RIP-relative / call target RVA.

Usage:
  python -I scan_signatures.py "C:/Program Files (x86)/Steam/steamapps/common/NieRAutomata/NieRAutomata.exe" [--json out.json]

Nothing is written next to the game; output goes to stdout (and optional JSON path).

Signature entry fields
  id        unique id
  item      which runtime-state item it serves (zone/cutscene/pause/loading/boss/player/camera/time/misc/drift)
  source    repo + file:line it came from (or 'derived-2026' for anchors built here)
  pattern   IDA-style bytes, '?' wildcard
  ref       byte offset inside the match of a rel32/disp32 to resolve (None = report match only)
  kind      'func' (match should be a function start), 'data' (resolve to data), 'call' (E8 target),
            'code' (a code location/patch point)
  note      free text
String-anchor entries (praydog style) use: string, then 'disasm' = (max_insns, pattern, ref_offset)
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nier_pe import PEImage, decode, rip_refs_fast, scan_disasm  # noqa: E402

TB = "Martymoose98/2BHook DLLMain.cpp FindSteamOffsets (2021 Steam build)"
TBD = "Martymoose98/2BHook DLLMain.cpp FindDenuvoSteamOffsets (2017 Denuvo build)"
AMP = "praydog/AutomataMP"
SIY = "Siyan's NieR Automata Cheat Table 1.1 (Nexus 101, Apr 2021)"

SIGS = [
    # ---------------- 2B Hook (2021 Steam build, FindSteamOffsets) ----------------
    dict(id="2bh.DebugFlags", item="misc", source=TB + ":743", pattern="8B 05 ? ? ? ? 0F BA E0 0E 73 07", ref=2, kind="data",
         note="DBG flag dword (LodMod Flag_DBG)"),
    dict(id="2bh.CameraFlags", item="camera", source=TB + ":744", pattern="81 0D ? ? ? ? ? ? ? ? B9 01 00 00 00 81 0D", ref=2, kind="data"),
    dict(id="2bh.GameFlags", item="pause", source=TB + ":745", pattern="0F B6 05 ? ? ? ? F6 D0", ref=3, kind="data"),
    dict(id="2bh.GameFlags2", item="misc", source=TB + ":746", pattern="85 05 ? ? ? ? 75 ? 39 59 24", ref=2, kind="data",
         note="bit 4 = framerate cap toggle"),
    dict(id="2bh.EntityList", item="player", source=TB + ":748", pattern="44 8B 0D ? ? ? ? 44 39 0D ? ? ? ? 75 24", ref=3, kind="data"),
    dict(id="2bh.LocalPlayerHandle", item="player", source=TB + ":749",
         pattern="48 8D 15 ? ? ? ? 48 8D 4C 24 ? E8 ? ? ? ? 48 8B D0 48 8D 4C 24 ? E8 ? ? ? ? 48 8B C8 E8 ? ? ? ? 48 8B C8 E8 ? ? ? ? 48 8B D0",
         ref=3, kind="data"),
    dict(id="2bh.EmilHandle", item="misc", source=TB + ":750", pattern="0F 84 ? ? ? ? 48 8D 15 ? ? ? ? 48 8D 4D 77", ref=9, kind="data"),
    dict(id="2bh.Money", item="misc", source=TB + ":751", pattern="48 83 EC 68 4C 8D 05 ? ? ? ? 48 8D 15", ref=7, kind="data"),
    dict(id="2bh.Experience", item="misc", source=TB + ":752", pattern="8B 15 ? ? ? ? 48 8D 8F ? ? ? ? E8 ? ? ? ? 8B 48 04", ref=2, kind="data"),
    dict(id="2bh.JobManager", item="misc", source=TB + ":754", pattern="48 8D 0D ? ? ? ? E8 ? ? ? ? 85 C0 0F 84 00 01 00 00", ref=3, kind="data"),
    dict(id="2bh.SceneEntitySystem", item="zone", source=TB + ":755",
         pattern="48 8D 35 ? ? ? ? 48 89 74 24 ? C7 44 24 ? ? ? ? ? C7 44 24", ref=3, kind="data"),
    dict(id="2bh.SceneStateSystem", item="zone", source=TB + ":756",
         pattern="48 89 05 ? ? ? ? 48 8D 0D ? ? ? ? 48 8D 05 ? ? ? ? 48 89 05 ? ? ? ? E8", ref=3, kind="data"),
    dict(id="2bh.WetObjectManager", item="misc", source=TB + ":757", pattern="48 8B D9 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8D 8B", ref=6, kind="data",
         note="CWetObjManager: the game's own 'wet' (rain) object system"),
    dict(id="2bh.CollisionDataObjectManager", item="misc", source=TB + ":758", pattern="48 8D 0D ? ? ? ? E8 ? ? ? ? 48 83 C4 58 C3", ref=3, kind="data"),
    dict(id="2bh.TextureResourceManager", item="misc", source=TB + ":759",
         pattern="48 8D 0D ? ? ? ? E8 ? ? ? ? 90 48 8B 4B 10 48 85 C9", ref=3, kind="data"),
    dict(id="2bh.ModelAnalyzer", item="misc", source=TB + ":760", pattern="48 8D 4D E7 48 8D 05 ? ? ? ?", ref=7, kind="data"),
    dict(id="2bh.ItemManager", item="misc", source=TB + ":761",
         pattern="48 8D 0D ? ? ? ? 8B 94 87 ? ? ? ? E8 ? ? ? ? 85 C0 74 4F", ref=3, kind="data"),
    dict(id="2bh.YorhaManager", item="misc", source=TB + ":762",
         pattern="48 89 0D ? ? ? ? 48 83 C4 28 C3 48 85 C0 48 89 05 ? ? ? ? 48 8B C8 0F 95 C0 48 83 C4 28 C3 CC 89 91",
         ref=3, kind="data"),
    dict(id="2bh.NPCManager", item="misc", source=TB + ":763",
         pattern="48 89 1D ? ? ? ? 48 85 DB 40 0F 95 C7 8B C7 48 8B 5C 24 ? 48 83 C4 30", ref=3, kind="data"),
    dict(id="2bh.EnemyManager", item="boss", source=TB + ":764",
         pattern="48 8B 0D ? ? ? ? 48 8B 01 8B D3 FF 90 ? ? ? ? 48 8B 0D ? ? ? ? 48 8B 01 8B D3 FF 90 ? ? ? ? 44 89 BE",
         ref=3, kind="data", note="CEmBaseManager* (enemy list; boss detection candidate)"),
    dict(id="2bh.UserManager", item="misc", source=TB + ":765", pattern="48 89 1D ? ? ? ? 48 85 DB 74 2A", ref=3, kind="data"),
    dict(id="2bh.NetworkDevice", item="misc", source=TB + ":766", pattern="48 8B 3D ? ? ? ? 33 DB 48 8B EA", ref=3, kind="data"),
    dict(id="2bh.MemoryDevice", item="misc", source=TB + ":767", pattern="4C 89 64 24 ? 48 8D 0D ? ? ? ? 4C 89 7C 24", ref=8, kind="data"),
    dict(id="2bh.CameraGame", item="camera", source=TB + ":769",
         pattern="81 25 ? ? ? ? ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8B 03", ref=13, kind="data",
         note="CCameraGame instance (pos +0x10, target +0x20, up +0x30, rot +0x40, instance* +0x60)"),
    dict(id="2bh.CameraFlagsAnd", item="camera", source=TB + ":769 (first insn)",
         pattern="81 25 ? ? ? ? ? ? ? ? 48 8D 0D ? ? ? ? E8 ? ? ? ? 48 8B 03", ref=2, kind="data"),
    dict(id="2bh.ViewMatrix", item="camera", source=TB + ":770", pattern="48 8D 4E 10 48 8D 15 ? ? ? ?", ref=7, kind="data"),
    dict(id="2bh.CRILogBuffer", item="misc", source=TB + ":771", pattern="4C 8D 35 ? ? ? ? BD 00 01 00 00", ref=3, kind="data"),
    dict(id="2bh.DataDirectoryPath", item="misc", source=TB + ":772", pattern="48 8D 3D ? ? ? ? 48 8B CF FF 15", ref=3, kind="data"),
    dict(id="2bh.DirectInput8", item="misc", source=TB + ":773", pattern="0F 88 ? ? ? ? 48 8B 0D ? ? ? ? 4C 8D 0D", ref=9, kind="data"),
    dict(id="2bh.Keyboard", item="misc", source=TB + ":774", pattern="48 8B 0D ? ? ? ? 4C 8D 44 24 ? BA", ref=3, kind="data"),
    dict(id="2bh.Mouse", item="misc", source=TB + ":775", pattern="B8 ? ? ? ? 48 89 0D ? ? ? ? C7 05", ref=8, kind="data"),
    dict(id="2bh.OtManager", item="misc", source=TB + ":776", pattern="4C 8B C1 48 8B 0D ? ? ? ? 48 85 C9", ref=6, kind="data"),
    dict(id="2bh.ModelManager", item="misc", source=TB + ":777", pattern="48 8B F9 48 8B 35 ? ? ? ?", ref=6, kind="data"),
    dict(id="2bh.Graphics", item="misc", source=TB + ":778", pattern="48 89 1D ? ? ? ? 48 85 DB 0F 84 ? ? ? ? 49 8B D6", ref=3, kind="data"),
    dict(id="2bh.hWnd", item="misc", source=TB + ":783", pattern="48 8B 15 ? ? ? ? 48 8B 01 FF 50 68 85 C0 0F 88 ? ? ? ? 85 DB", ref=3, kind="data"),
    # functions (2021)
    dict(id="2bh.fn.CalculateLevel", item="drift", source=TB + ":678", pattern="E8 ? ? ? ? 45 33 FF 8B 48 10", ref=1, kind="call"),
    dict(id="2bh.fn.GetConstructionInfo", item="drift", source=TB + ":679", pattern="33 D2 48 8D 05 ? ? ? ? 44 8B C2", ref=None, kind="func"),
    dict(id="2bh.fn.CreateWork", item="drift", source=TB + ":680",
         pattern="48 89 5C 24 08 57 48 83 EC 20 8B F9 E8 ? ? ? ? 48 8B D8 48 85 C0 0F", ref=None, kind="func"),
    dict(id="2bh.fn.FindObjectWork", item="drift", source=TB + ":681", pattern="48 89 5C 24 08 57 48 83 EC 20 8B F9 48 8B 0D", ref=None, kind="func"),
    dict(id="2bh.fn.GetEntityInfoFromHandle", item="player", source=TB + ":683", pattern="8B 11 85 D2 74 ? 8B C2", ref=None, kind="func"),
    dict(id="2bh.fn.GetEntityFromHandle", item="player", source=TB + ":684", pattern="E8 ? ? ? ? 48 85 C0 75 5C", ref=1, kind="call"),
    dict(id="2bh.fn.GetEntityFromHandle2", item="player", source=TB + ":685", pattern="E8 ? ? ? ? 8B EE 48 85 C0", ref=1, kind="call"),
    dict(id="2bh.fn.ResetCamera", item="camera", source=TB + ":692", pattern="E8 ? ? ? ? 41 81 A6", ref=1, kind="call"),
    dict(id="2bh.fn.SceneStateSystem_Set", item="zone", source=TB + ":700",
         pattern="48 89 5C 24 ? 57 48 83 EC 20 48 8B 02 48 8B FA", ref=None, kind="func"),
    dict(id="2bh.fn.SceneEntitySystem_FindSceneState", item="zone", source=TB + ":697",
         pattern="40 56 57 41 54 41 56 41 57 48 83 EC ? 48 C7 44 24 ? ? ? ? ? 48 89 5C 24 ? 48 89 6C 24 ? 4D 8B F1",
         ref=None, kind="func"),
    dict(id="2bh.fn.ExecuteSound", item="misc", source=TB + ":704",
         pattern="40 56 57 41 56 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 58 48 89 6C 24 60 48 8B E9",
         ref=None, kind="func", note="PlaySound by name (useful for ambient weather SFX via the game's Wwise wrapper)"),
    dict(id="2bh.fn.FNV1Hash", item="drift", source=TB + ":706", pattern="40 56 48 81 EC ? ? ? ? 48 8B F1 48 85 C9", ref=None, kind="func"),
    dict(id="2bh.fn.HashStringCRC32", item="drift", source=TB + ":707",
         pattern="48 85 C9 0F 85 ? ? ? ? 33 C0 C3 CC CC CC CC 48 89 5C 24", ref=None, kind="func"),
    dict(id="2bh.fn.CreateUIFromId", item="drift", source=TB + ":709", pattern="40 53 48 83 EC 20 44 8B 0D", ref=None, kind="func"),
    dict(id="2bh.fn.SaveFileIO", item="loading", source=TB + ":713", pattern="8B 4B 30 83 E9 01", ref=None, kind="code"),
    dict(id="2bh.fn.WetObjectManager_SetWet", item="misc", source=TB + ":729", pattern="E8 ? ? ? ? 41 BE ? ? ? ? FF C7", ref=1, kind="call"),
    dict(id="2bh.fn.CameraGame_SetLookAt", item="camera", source=TB + ":731", pattern="E8 ? ? ? ? 33 C9 4C 89 67 18", ref=1, kind="call"),
    dict(id="2bh.fn.CameraGame_SetLookAtNoDistance", item="camera", source=TB + ":732",
         pattern="40 53 48 81 EC 80 00 00 00 0F 29 74 24 70 0F 57", ref=None, kind="func"),
    dict(id="2bh.fn.CameraGame_FreeCamMove", item="camera", source="Martymoose98/2BHook Hooks.cpp:739",
         pattern="48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 60 83", ref=None, kind="func"),
    dict(id="2bh.fn.CreateEntity", item="player", source="Martymoose98/2BHook DLLMain.cpp:147",
         pattern="E8 ? ? ? ? 48 89 47 60 48 85 C0 75 9D", ref=1, kind="call"),
    # ---------------- 2B Hook (2017 Denuvo build) : expected to FAIL, drift reference only ----------------
    dict(id="2bh17.EntityList", item="drift", source=TBD + ":625", pattern="4C 8B 4A 10 48 8D 15 ? ? ? ? 4D 8D 89", ref=7, kind="data"),
    dict(id="2bh17.Camera", item="drift", source=TBD + ":639", pattern="4C 8D 05 ? ? ? ? 4C 89 D1", ref=3, kind="data"),
    dict(id="2bh17.ViewMatrix", item="drift", source=TBD + ":654", pattern="0F 29 02 0F 28 2D", ref=6, kind="data"),
    # ---------------- AutomataMP (praydog), byte patterns ----------------
    dict(id="amp.isLoading", item="loading", source=AMP + " shared/sdk/Game.cpp:15",
         pattern="48 83 EC 28 E8 ? ? ? ? C7 05 ? ? ? ? 01 00 00 00", ref=11, kind="data",
         note="bool; game is NOT loading when *ptr == 1 (AutomataMP: return !*is_loading_ptr)"),
    dict(id="amp.EntityList", item="player", source=AMP + " shared/sdk/EntityList.cpp:30",
         pattern="48 C1 E1 04 48 03 ? ? ? ? ? 8B 01 33 C2 A9 00 FF FF FF 75 0F 48 8B 41 08", ref=7, kind="data",
         note="EntityList** ; handle -> index = (handle>>8)&0xFFFF, 16-byte entries {handle, Entity*}"),
    dict(id="amp.mruby", item="misc", source=AMP + " shared/sdk/mruby.cpp:26",
         pattern="48 8D 0D ? ? ? ? E8 ? ? ? ? 48 89 47 08 48 85 C0", ref=3, kind="data"),
    dict(id="amp.MidHook1", item="drift", source=AMP + " src/mods/multiplayer/MidHooks.cpp:30",
         pattern="? 89 ? E8 00 00 00 ? 89 ? F0 00 00 00 ? ? ? E8 ? ? ? ? ? ? ? ? ? 00 00", ref=None, kind="code"),
    dict(id="amp.MidHook2", item="drift", source=AMP + " src/mods/multiplayer/MidHooks.cpp:59",
         pattern="C7 ? 90 07 00 00 14 00 00 00 48", ref=None, kind="code"),
    # ---------------- Siyan CE table AOBs (2021 build) : code-drift indicators ----------------
    dict(id="siyan.InfJumps", item="drift", source=SIY, pattern="89 83 A8 14 00 00 89", ref=None, kind="code"),
    dict(id="siyan.InfHomingAttack", item="drift", source=SIY, pattern="C7 87 A8 14 00 00 02 00 00 00", ref=None, kind="code"),
    dict(id="siyan.InfDash", item="drift", source=SIY, pattern="C7 83 88 0A 01 00 01 00 00 00", ref=None, kind="code"),
    dict(id="siyan.AerialDelay", item="drift", source=SIY, pattern="41 89 96 90 78 01 00 44", ref=None, kind="code"),
    dict(id="siyan.DoubleJumpAtk", item="drift", source=SIY, pattern="C2 41 0F 2F C0 76 0F", ref=None, kind="code"),
    dict(id="siyan.FastHoming", item="drift", source=SIY, pattern="85 C0 0F 84 1D 02 00 00 FF", ref=None, kind="code"),
    dict(id="siyan.InfPodWire", item="drift", source=SIY, pattern="45 39 BE A4 14 00 00 74 07", ref=None, kind="code"),
    dict(id="siyan.NoPodCooldown", item="drift", source=SIY,
         pattern="F3 0F 11 84 C3 24 6A 01 00 F3 0F 11 84 C3 ? ? ? ? 83 FE 01", ref=None, kind="code"),
    dict(id="cainh.NoClip", item="drift", source="NieRAutomata NoClip.CT (cainh, 2022)", pattern="75 29 44 39 A7 88 64 01 00",
         ref=None, kind="code"),
]

# praydog-style string anchors: find string -> first code xref -> scan forward N instructions for a pattern
ANCHORS = [
    dict(id="amp.CameraGame", item="camera", source=AMP + " shared/sdk/CameraGame.cpp", string="Step : %d / %d",
         disasm=(100, "48 8D 0D", 3), note="lea rcx, cCameraGame instance"),
    dict(id="amp.CurrentPlayerHandle", item="player", source=AMP + " shared/sdk/EntityList.cpp", string="core_AccelTime_Out",
         disasm=(10, "48 8D 15", 3), note="uint32 handle of the possessed/local player entity"),
    dict(id="amp.ScriptFunctions", item="misc", source=AMP + " shared/sdk/ScriptFunctions.cpp",
         string="EntityLayout.enableCreateEntity", disasm=(10, "48 8B 05", 3),
         note="head of the script-function registry (crc32(name) -> function); gives MiscState.STA_CK etc."),
    dict(id="amp.TokenCategoryFirst", item="zone", source=AMP + " shared/sdk/hap/TokenCategory.cpp", string="GlobalPhase",
         disasm=(100, "48 89 ? ? ? ? ? 48 89 ? ? ? ? ?", 10),
         note="head of hap::TokenCategory list (GlobalPhase, GlobalRoom, @SceneState, ...)"),
    dict(id="amp.SpawnThis", item="misc", source=AMP + " shared/sdk/EntityList.cpp", string="MapInstance",
         disasm=(30, "48 8D 0D", 3), note="spawn manager this-ptr"),
]


def resolve_ref(pe, match, ref):
    """Decode instructions from the match start; find the one containing offset `ref`; return its target."""
    ip = match
    pos = match + ref
    for _ in range(64):
        try:
            ins = decode(pe.img, ip)
        except ValueError:
            break
        if ip <= pos < ip + ins.length:
            if ins.rip_target is not None and ins.ip + ins.disp_off == pos:
                return ins.rip_target, "rip"
            if ins.rel_target is not None:
                return ins.rel_target, "rel"
            break
        ip += ins.length
    # fallback: naive 2BHook FindPatternPtr semantics
    return pos + 4 + pe.i32(pos), "naive"


def describe(pe, rva):
    sec = pe.section_of(rva)
    extra = ""
    if sec == ".text":
        extra = " funcstart" if pe.is_func_start(rva) else ""
    elif sec in (".rdata", ".data"):
        s = pe.cstr(rva, 48)
        if len(s) >= 4 and all(32 <= ord(c) < 127 for c in s):
            extra = f' str="{s}"'
    return f"{rva:#x} [{sec}]{extra}"


def run(path, json_out=None):
    pe = PEImage(path)
    results = []
    print(f"# exe: {path}")
    print(f"# timestamp {pe.timestamp:#x}  SizeOfImage {pe.size_of_image:#x}  .pdata funcs {len(pe.funcs)}")
    print()
    print(f"{'id':<38} {'item':<8} {'hits':>4}  match / resolved")
    for s in SIGS:
        hits = pe.find_pattern(s["pattern"], limit=20)
        r = dict(id=s["id"], item=s["item"], source=s["source"], pattern=s["pattern"], hits=len(hits),
                 unique=len(hits) == 1, matches=[hex(h) for h in hits[:5]])
        line = f"{s['id']:<38} {s['item']:<8} {len(hits):>4}  "
        if hits:
            m = hits[0]
            line += f"match {m:#x}"
            if s["kind"] == "func":
                fs = pe.is_func_start(m)
                r["func_start"] = fs
                line += " (funcstart)" if fs else " (NOT funcstart)"
            if s.get("ref") is not None:
                tgt, how = resolve_ref(pe, m, s["ref"])
                r["target_rva"] = hex(tgt)
                r["resolve"] = how
                line += f" -> {describe(pe, tgt)} via {how}"
                if len(hits) > 1:
                    tg = set()
                    for h in hits[:20]:
                        tg.add(resolve_ref(pe, h, s["ref"])[0])
                    r["distinct_targets"] = len(tg)
                    line += f" (distinct targets among hits: {len(tg)})"
        print(line)
        results.append(r)
    print()
    print("# string anchors (praydog-style: string -> code xref -> scan N insns for pattern)")
    for a in ANCHORS:
        strs = pe.find_string(a["string"])
        r = dict(id=a["id"], item=a["item"], source=a["source"], string=a["string"], string_hits=len(strs))
        line = f"{a['id']:<38} {a['item']:<8} str={len(strs)} "
        if strs:
            refs = rip_refs_fast(pe, strs[0])
            # keep refs that are real disp32 fields of decoded instructions
            good = []
            for rf in refs:
                f = pe.func_containing(rf)
                if not f:
                    continue
                ip = f[0]
                try:
                    while ip <= rf:
                        ins = decode(pe.img, ip)
                        if ip <= rf < ip + ins.length:
                            if ins.disp_off is not None and ins.ip + ins.disp_off == rf:
                                good.append(ins)
                            break
                        ip += ins.length
                except ValueError:
                    pass
            r["xrefs"] = len(good)
            line += f"xrefs={len(good)} "
            if good:
                n, pat, off = a["disasm"]
                hit = scan_disasm(pe.img, good[0].ip + good[0].length, n, pat)
                if hit is not None:
                    tgt, how = resolve_ref(pe, hit, off)
                    r["insn_rva"] = hex(hit)
                    r["target_rva"] = hex(tgt)
                    line += f"insn {hit:#x} -> {describe(pe, tgt)}"
                else:
                    line += "pattern not found after xref"
        print(line)
        results.append(r)
    if json_out:
        with open(json_out, "w") as f:
            json.dump(results, f, indent=1)
    return pe, results


if __name__ == "__main__":
    out = None
    if "--json" in sys.argv:
        out = sys.argv[sys.argv.index("--json") + 1]
    run(sys.argv[1], out)
