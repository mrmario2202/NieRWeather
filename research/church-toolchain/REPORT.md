# Church mod toolchain for the NieR:Automata weather mod — REPORT (in progress)

Status: WORK IN PROGRESS (resumed run, 2026-11-08). Sections are filled incrementally.

Prior-run artifacts reused (all under this folder):
- downloads/: clones of ArthurHeitmann F-SERVO, NierDocs, nier_cli, NierAutoRebuild, rusty_platinum_utils; WoefulWolf NieR2Blender2NieR, wax, kajiki-mod, ocular-rs, tether-rs, Automata_MCD_Patcher; DevolasRevenge DevolasReincarnation, EFXRadarNieR, NieRCameraGen; Brolijah YACpkTool; F-SERVO wiki, N2B2N wiki; F-SERVO v1.4.13 release 7z (+ extracted, NOT run).
- scripts/: self-written read-only readers (nier_formats.py: CPK/CRILAYLA/DAT/PAK/YAX/BXM), list_cpk.py, extract_selected.py, exe_strings.py.
- extracted/: CPK listings (data000/002/010/012/100), extracted r100/r120 .eff, core_hap.pak (phase/script XML), exe string dumps.

(Findings below.)

---
## 1. Who is who (Church mod team) — CONFIRMED

- "The NieR:Automata Church" (released 2022-09-06, began as the "sadfutago" hoax) was made by **DevolasRevenge** (map/environment design), **Woeful_Wolf** (Blender tools/add-ons for all new assets) and **RaiderB** (scripting tools). Sources: Wikipedia "The Nier: Automata Church", GamesRadar interview, PC Gamer.
- **RaiderB = GitHub ArthurHeitmann** (high confidence, verified in source): F-SERVO README "My Discord name: @raiderbv"; N2B2N `blender_manifest.toml` maintainer = "Woeful_Wolf & RaiderB" and ArthurHeitmann is a contributor (fork of Nier2Blender2NieR in his account; NierDocs README links N2B2N as related project).
- RaiderB's releases (all read in downloads/):
  - **F-SERVO** ("File and Scripts EditoR Version One", Flutter GUI) — DAT/DTT, PAK/YAX/XML quest scripts, BIN (mruby), BXM, WTA/WTP/WTB, BNK/WEM/WAI/WSP audio, TMD/MCD/SMD, FTB, CPK *extract only*, saves, EST effects. Latest Automata release **v1.4.13 (2025-10-18)**; repo last push 2026-01-18 (unreleased fixes). This is the successor to the old "Nier Scripts Editor"/pakScriptTools.
  - **NierDocs** (last commit 2026-07-12) — XML/HAP scripting doc, Ruby scripting doc, cpk/dat contents lists, map-area list, effects notes, 010 Editor binary templates (incl. NierA_EST.bt, NierA_PAK.bt, NierA_YAX.bt, NierA_BXM.bt), data-mining results (ActionCodes.json: 106 HAP action types; AllLabels.json: 691 command/condition labels; XmlScriptingSchema.xml), deprecated python tools (pakScriptTools, bxmScriptTools, datRepacker, effEstTools/estParse.py, NierSarBlenderTools).
  - **nier_cli** v1.4.0 (2023-12-22, CLI, Dart): extract CPK; extract+repack DAT, PAK, BXM, YAX, Ruby BIN, BNK, WEM/WAV. **No CPK repack.**
  - **MrubyDecompiler** (mruby 2015 bytecode decompile/compile), **NierAutoRebuild** (deprecated watcher that rebuilds pak/ruby), **rusty_platinum_utils** (Rust FFI lib used by F-SERVO), **NierMusicModManager**, nier_level_scaler, NierCharacterTools.
  - Co-maintainer of N2B2N (xmlScripting importer + F-SERVO<->Blender websocket "sync" for script entities/areas).

## 2. Woeful_Wolf tools

- **NieR2Blender2NieR (N2B2N)** master, v0.4.10, last commit 2025-11-23 (repo pushed 2026-08-06). Import/export WMB/WTP/WTA/DAT/DTT/LAY/COL, MOT, BXM (CLP/CLH cloth, SAR), XML-script entity visualisation + live sync with F-SERVO (websocket client on ws://127.0.0.1:<port>, pip-installs `websocket-client` into Blender's Python on first use). `blender_manifest.toml`: `blender_version_min = "4.2.0"`, no max.
  - **Blender 5.x: NOT fully compatible (verified by code reading against the Blender 5.0 Python API release notes):**
    - Blender 5.0 removed the legacy Action API (`action.fcurves`, `action.groups`) -> N2B2N MOT import/export uses `action.fcurves` (mot/common/motUtils.py:58,64; mot/exporter/motExporter.py:21; pl000fChecks.py) -> animation features break.
    - Blender 5.0 renamed `bpy.data.grease_pencils_v3` -> `bpy.data.grease_pencils`; N2B2N bxm/importer/clpImporter.py:381 uses `grease_pencils_v3` for >= 4.3 -> CLP cloth visualisation breaks.
    - `Mesh.vertex_colors` (deprecated since 3.2) and `Material.blend_method` (deprecated 4.2) are still used; not confirmed removed in 5.0 but risky.
    - WMB/DAT/DTT/COL/LAY and XML-sync code paths likely still work on 5.x but are untested; no GitHub issue about Blender 5 exists (search 2026-11-08).
  - **Safest Blender: 4.5 LTS portable zip** (>= 4.2 min, legacy Action API still present, grease_pencils_v3 name valid, last 4.x LTS). 4.2 LTS is the fallback. Run it portable (unzip anywhere; create a `portable` folder next to blender.exe — in 4.2+ the folder is named `portable`) so add-ons/config never touch the user's Blender 5.2 profile in %APPDATA%\Blender Foundation.
  - F-SERVO wiki still says "use the custom_bones branch" — outdated; master has since absorbed it (branches still listed: cam_mot_import, custom_bones, datEditingUpdates, dev, master, newLayVisualization). Use master.
  - Optional release assets: `assetLib_v1.0.0` (pre-imported asset library, textures 0.3-4 GB) and `worldMap_v1.0.0` (world_lite.7z 587 MB / world_original.7z 989 MB) — useful for placing weather-area boxes in 3D.
- **wax** ("Wolf's Automata eXtensions") — repo is EMPTY (single "Initial commit" 2024-10-27, README only). Nothing usable.
- **kajiki-mod** (Rust, NieR:Automata player-sync/visualisation overlay; proxies dxgi/d3d11/dinput8; read-only game memory). Relevant only as an example of a Rust D3D11 overlay in NieR.
- **ocular-rs** (Rust DX11 hooking lib on retour; updated 2026-10-20) and **ocular** (C++) — Present/ResizeBuffers etc. hooks; usable for the runtime DLL's render side.
- **tether-rs / tether** — drag&drop DLL proxy (dxgi/dinput8/d3d11) — NOT needed (the existing mod loader is the proxy).
- **Automata_MCD_Patcher** (python MCD<->JSON) — UI text only.
- **imping / imping-hook / imping-ghidra / imping-codegen** (new, 2026-10/11): Rust toolkit for typed bindings from a Ghidra analysis + in-process hooking. Generic; not NieR-specific in description. Could be useful for the runtime DLL but not required.
- NARoIP (race-over-IP mod), Replicant2Blender, replicant_toolkit — not relevant.

## 3. DevolasRevenge tools (all small helpers; his Church work = map/environment design done in Blender with N2B2N)
- **EFXRadarNieR** (2023-12): python batch tool that copies an EST effect into weapon `.eff` packages (folder = `header.bxm` + `001.est`) and repacks each with an external "DATrepacker" (`dat.py`, not included). Shows the EFF container layout; not otherwise useful.
- **NieRCameraGen** (2023-03): Blender camera export -> `CameraAction` HAP XML + a ruby driver using `self.enable/disable(action)` and `self.wait(n)`. Proof that ruby scripts can sequence/timer actions.
- **DevolasReincarnation** (Blender add-on for porting Replicant models), **DevolasDDSConverter** (Blender add-on batch-converting images to DDS for WTP), nier_mask_splitter, folder_compare, file_imitator.
- He has no dedicated "environment editor" release; environment edits = N2B2N (WMB/COL/LAY in Blender) + F-SERVO (scripts, BXM such as GAArea/SoundFX) + EST edits.

## 4. What the game's script system can do (HAP XML in PAK/YAX + mruby BIN) — for "occasional" weather

Sources: NierDocs xmlScripting.md / rubyScripting.md, NierDocs dataMiningResults (ActionCodes.json, AllLabels.json), F-SERVO wiki Quest-Scripts, plus local verification in the 2026 exe strings (extracted/exe_strings.txt) and scripts extracted from the installed data002/012.cpk (extracted/).

Where scripts live / when active (F-SERVO wiki, verified in CPK listings): `core/corehap.dat` (always active), phase DATs `ph1/p100.dat`, `ph2/p200.dat`, `ph3/p300.dat` (story phase), area DATs `st1/r1x0.dat`, `st2/r200.dat`, `st5/r5xx.dat` (map area), `quest/qXXX.dat` (side quests). Each DAT holds `*.pak` (HAP XML actions, groups with OR'd enable conditions) and `*_scp.bin` (mruby bytecode).

| Need | Available? | Evidence (confidence) |
|---|---|---|
| Random numbers | YES (ruby) | Exe embeds **mruby 1.1.1 (2014-11-19)** with the mruby-random gem: strings `Random`, `rand`, `srand`, `shuffle`, `sample` at exe offset 0xdb79f0 (verified locally). 8 shipped scripts reference the `rand` symbol (e.g. corehap global_d595bcd1_scp.bin, r140_29cb90b_scp.bin; verified). HAP also has `EntityLayoutLottery`, `RandomCommandsArea`, `RandomCommands` (random pick of layouts/commands). High. |
| Timers / waiting | YES | HAP `DelayAction` (blocking delay, attribute 0x8), `UITimerAction` (+ `UITimerAction.getMsec`, `TIMEOVER` condition); ruby `self.wait(n)` used in 161 shipped scripts (verified); DevolasRevenge's NieRCameraGen emits `self.wait(frames)` so the unit is frames (medium). |
| Area / zone check | YES | Area DATs are only active in their room (r100/r200/r150/...), so per-zone logic = put it in that zone's DAT. HAP `AreaAction`/`AreaCommand` box/cylinder volumes; ruby-side `Room` ("Room r%03x"), `GlobalPhase`, `SceneStateSystem.has/set/reset`, group conditions. High. |
| Phase / story gating | YES | phase DATs + group conditions on quest/scene states (wiki examples); `ON_EVENT_SKIP`, `event_mode?` / `event_mode_begin` / `event_mode_end` ruby methods (strings in exe). Detecting *every* cutscene/boss fight generically from a script is NOT documented (low). |
| Play/stop effects | PARTIAL | No generic "PlayEffect" HAP action among the 106 action types. Effects are reachable via entity commands: `BehaviorSwitchEffect.turnON/turnOFF` (an on/off effect-object behaviour; strings in exe; no shipped usage found in the extracted XML), per-entity `onEff*/offEff*` (e.g. `Bunker.onEff_SpaceDebris`, `Em1100.onWarEff`), placing entities with `EntityLayoutAction`. Area-bound effects come from `effect/rXXX.eff` (`rXXX_EffectArea.bxm` volumes + EST/SST) — static data, not script-toggled as far as documented. Medium/low. |
| Sandstorm | EXISTS (desert edges) | `HapSandStormAreaAction` (code 0x3ff17a64) used once: `st1/r150.dat` r150_hap.pak 8.xml "砂嵐エリア管理" with 7 BoxArea hitAreas along the desert border (verified). Runtime behaviour (visual only? pushes player back?) undocumented. |
| Lighting / fog / grading | PARTIAL, promising | Per-room `GAArea.bxm` maps volumes to `GraphicAdjustInfo{FilterName, FilterId (-> NN.gad), FogId, GradingId, SkyId, TransitionFrame, Priority}`; `NN.gad` holds FogParam/fogNear/fogFar/color/DOF/glare/light/Shadow (verified in r150.dat). Script commands **`MiscState.setSuspendGA` / `MiscState.resetSuspendGA`** with args like `"0x5a0 Default"` (room id + FilterName; used in p300_hap 273.xml) let a script force a GA preset with that preset's TransitionFrame blend. Semantics inferred from one usage: medium/low. |
| Sounds | YES (existing events only) | `MiscState.callSe <WwiseEventName>` (e.g. `M0010_S0700_GM_squeal_far`), `MiscState.callBgm`, `BehaviorBg.callSEformObj`, area SE via `rXXX_Se.sar` / `rXXX_SoundFX.sar`. Loops stop via separate `Stop_*` events (pattern `Stop_core_hak_noise_level_03_loop`). F-SERVO can only *replace WEMs* inside existing BNKs ("Editing of playlists is not supported"); adding brand-new Wwise events is not supported by the toolchain. |
| Variables / persistence | YES | `MiscState.setvar`, `SceneStateSystem.set`, ruby trigger states. |

**Can a script-only approach do "occasional" weather?** Partly, in theory: a ruby script in each allowed zone's area DAT can `rand` + `wait` to roll "~25 % every 20 min", then `setSuspendGA` a custom overcast/fog GA preset (added to that room's GAArea.bxm/gad) and `callSe` an ambient loop, and later reset. **But** (a) there is no documented script path to spawn camera-following rain/snow particles; (b) suppression during all cutscenes/boss fights cannot be expressed generically; (c) replacing area DATs (r100/r150/r160/r170/r130/r140/r110/r200) collides with story/quest logic in those same DATs and with any other mod touching them, and must be rebuilt from the 2026 files; (d) a global manager would belong in `core/corehap.dat`, which the mod loader cannot load from mod CPKs (README: "Planned: Add support for loading core\ files from mod CPK's"); (e) 60 s sound fades are not scriptable (no Wwise RTPC control documented). Verdict: **scripts are the wrong tool for the scheduler/blending; keep that in the DLL (as already decided) and use the Church tools for content.** Confidence: medium.

## 5. Delivering files: mod loader, CPK building, DAT/DTT repacking

### 5.1 nier-mod-loader facts (source read + local binary checks)
- Installed `d3d11.dll` = **nier-mod-loader v1.1** (2023-04-21 `mod_loader.dll`, 951,808 bytes, identical size; verified). No commits since 2023-09-28; no 2026 update.
- Paths (src/lib.rs): the init thread waits until the process CWD ends with `data`, then uses `.\mods\plugins\**\*.dll`, `.\mods\cpks\**\*.cpk` and **`.\mods\config.ini`**, i.e. `<game>\data\mods\config.ini` (the README's "data\config.ini" is wrong). No `data\mods` and no config file exist now, so the loader has never completed a run with mods on this install (verified, read-only listing).
- CPKs are mounted by calling a hard-coded game function at RVA **0x86AD60** (`LoadCPKFromPath`, arg = path without extension) from a detour on RVA **0x281FD0** (`SteamLoadDLCCPK`, the main-menu DLC mount). Both constants are present in the installed d3d11.dll. **In the 2026 exe (TimeDateStamp 2026-10-09) neither RVA is a function start in .pdata; both land mid-function** (scripts/check_loader_offsets.py, verified locally). So **CPK mounting is broken on build 25901062, and installing the detour at a mid-function address will likely crash at the main menu.** High confidence.
- Hooks are only installed when at least one CPK is enabled, and LATE plugins are only loaded from inside that hook. So with zero CPKs the loader stays safe, **EARLY plugins still load** (dll-syringe injection by process name; no offsets), and **LATE plugins never load** (on any build). Ship the weather DLL as `EARLY`, and ship **no** mod CPKs unless our own DLL re-implements mounting via a signature-scanned LoadCPK function (coordinate with the runtime-state topic).
- Practical content delivery today = **loose files** in `data\<dir>\...` (the game's own override path; loads last). The user already relies on this: data-inventory/inventory/loose_vs_cpk.tsv shows 139 loose ba/bg/wd* DATs with modified `.col` files. Loose-file loading on the 2026 build is assumed, not verified (game not launched).

### 5.2 CPK building tools (if/when a CPK is needed)
- Game CPKs (verified with scripts/nier_formats.py): `CpkMode 1` (TOC with file names, no ITOC/GTOC), `Align 2048`, ETOC present, `Codec 0`, files uncompressed or per-file CRILAYLA, built with "CPKMC2.49.32, DLL3.24.00" (CRI CPK Maker). Any mode-1 writer should be accepted.
- F-SERVO and nier_cli: **extract only, no CPK packing.**
- **YACpkTool** (Brolijah, 2017, C# / .NET 4.6): `YACpkTool.exe <folder> [out.cpk]` or `-P -i folder --align 2048 --codec none|layla`; it only wraps CRI's proprietary `CpkMaker.dll` (bundled binary, 661,504 bytes). Works, but relies on a closed-source CRI binary of unclear licence.
- **CriPakTools** (esperknight 2018 / wmltogether GUI): list / extract / *replace inside an existing* CPK; not a clean builder.
- **PyCriCodecsEx** (YumYummity, 2025-12, cloned to downloads/, read only): `CPKBuilder(mode=1)` with `add_file(src,dst)` / `save()`; imports its C extension (`CriCodecsEx`) at module import even when not compressing.
- Recommended: our own small uncompressed mode-1 writer (scripts/cpk_write.py, see 5.4); no third-party binaries.

### 5.3 DAT/DTT/PAK repacking
- DAT/DTT layout (F-SERVO lib/fileTypeUtils/dat/datRepacker.dart, read): header `DAT\0`, fileCount, offsets of [fileOffsets, extensions (3+1 chars), names (nameLength + fixed-width names), sizes, hashMap]; file data aligned to 32 bytes; hash map = preHashShift + bucket table + name hashes + indices (`datHashGenerator.dart`). File order is preserved from the original (`datFileOrder.dart`).
- Tools that repack: **F-SERVO** (right-click DAT -> "Repack DAT"; XML scripts auto-convert XML -> YAX -> PAK and ruby .rb -> .bin on save), **nier_cli** (drag & drop folder / CLI), **N2B2N** DAT/DTT exporter (WMB+WTP go in the DTT, WTA etc. in the DAT). NierDocs datRepacker.py is deprecated ("Don't use this").
- WARNING: F-SERVO's "Data export path" setting auto-writes repacked DATs into that folder; the wiki tells users to set it to `<game>\data`. For us it must point at a staging folder (e.g. `NieRWeatherMod\build\data`), never the game folder.
