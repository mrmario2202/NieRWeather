# Runtime-state detection for a NieR:Automata plugin DLL (2026 build)

Status: IN PROGRESS (resumed run). Sections are filled incrementally.

## Target binary (verified locally, read-only)
- `NieRAutomata.exe` 17,601,536 bytes, sha256 `6e038e27c2c707afbadb53b3bf15cc46b4d7c018584206280cbaf468bf24e468`
- PE32+ x64, TimeDateStamp 0x6ac89519 = 2026-10-09 07:17:45 UTC, ImageBase 0x140000000, SizeOfImage 0x18be000
- PDB path: `D:\project\PRJ_028\p2\common\project\build\exe\x64\Release\PRJ_028_gdk.pdb` (GDK-based build)
- Sections: .text .rdata .data .pdata _RDATA .gehcont .rsrc .reloc; .text entropy 6.52; entry in .text; full .pdata (exception directory) present.
- NOT packed: no SteamStub `.bind` section, no Denuvo-style high-entropy sections, normal import table (steam_api64 imported directly). Static signature scanning is viable.
- A second exe `NieRAutomataCompat.exe` (timestamp 0x6ac89501) also ships; same layout minus `.gehcont`.

## Findings
(pending)

### Interim (resumed run, step 1): signature scan executed
`python -I scripts/scan_signatures.py "<exe>" --json extracted/scan_results.json` -> `extracted/scan_results.txt`.
- 52 of 52 2B Hook (2021 Steam build) patterns match in the 2026 exe, almost all uniquely (3 with 3 hits but one distinct target).
- AutomataMP patterns: isLoading, EntityList, mruby, CameraGame (string anchor "Step : %d / %d"), CurrentPlayerHandle (anchor "core_AccelTime_Out"), TokenCategory head ("GlobalPhase") all resolve.
- Cross-checks: CameraGame resolves to RVA 0x1020bb0 via BOTH 2B Hook pattern and AutomataMP string anchor; local player handle to 0x12505dc via both.
- 2017 Denuvo-era patterns fail (expected).

Zone mapping (from Vluurie/NierDocs mapArea.md + NAER nier_maps.dart): room ids are hex `rXYZ`, file `st%1x/r%03x.dat` (format string present in exe at RVA 0xce6350):
r100 City Ruins (pre-crater), r200 City Ruins (post-crater), r110 Resistance Camp, r120 Factory, r130 Amusement Park, r140 Pascal's Village, r150 Desert, r160 Forest, r170 Flooded City,
r500 Tower, r501 Copied City, r502 crater cave, r503 Emil/Kaine cave, r520 underground Factory, r530 underground Amusement Park, r550 Bunker, r551 ocean, r5a0-r5a2 Resource Recovery Units, r5a8-r5ac DLC.

2021 Steam (v1.02) static RVAs from jackalstomper/AutomataSpeedrunMod DLLMain.cpp:120-129 (NOT valid for 2026 build): currentPhase 0xF64B10 (char[]), isWorldLoaded 0xF6E240, playerSetName 0x124DE4C, isLoading 0x14005F4, playerLocation 0x12553E0.
rodg/drakenier-splitters v1.02: isCutscenePlaying 0x102A244, currentCutscene [0x17805F0]+0x294 (string "movie/evXXXX.usm").

### Interim step 2: current PHASE located in the 2026 exe (verified by static analysis)
Global phase table in .data, 4 entries x 0x28 bytes: `struct PhaseSlot { int32 phaseNo; uint32 subphaseCrc; char subphaseName[32]; }`
- 0xf64a9c int32 phase-transition state (values 1,2,4,6,8 written by state machine func 0x86255d)
- 0xf64aa0 CURRENT  (name at 0xf64aa8)  <- referenced by ~300 `lea rcx,[rip+X]` sites (phase compare helpers)
- 0xf64ac8 PREVIOUS (copied from CURRENT at 0x86273c..)
- 0xf64af0 QUEUED   (moved into REQUESTED at 0x862840..)
- 0xf64b18 REQUESTED/NEXT (written by request funcs 0x85c160, 0x85ea30, 0x85f290, 0x85f760; copied into CURRENT at 0x862736..)
Initializer: func 0x85f8f0 (also loads "PhaseInfo.bxm"). The 2021 speedrun-mod "currentPhase" char[] (0xF64B10) is this same struct family.
