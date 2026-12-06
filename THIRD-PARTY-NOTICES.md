# Third-party notices

NieRWeather's own code is under the MIT License (see [LICENSE](LICENSE)). It includes or builds on the following.

## Bundled code

| Component | Version | Location | License | License text |
|---|---|---|---|---|
| MinHook (Tsuda Kageyu and contributors) | 1.3.x | `src/third_party/minhook/` | BSD 2-Clause | [src/third_party/minhook/LICENSE.txt](src/third_party/minhook/LICENSE.txt) |
| Hacker Disassembler Engine 32/64 (Vyacheslav Patkov), part of MinHook | 2008-2009 | `src/third_party/minhook/src/hde/` | BSD 2-Clause | included in the same LICENSE.txt |

The release ZIP ships this license as `MinHook-LICENSE.txt` at the root of the archive (next to `README.md`,
`LICENSE` and this file), as the BSD license requires for binary redistribution.

`src/third_party/weather_audio.cpp/.h` is NieRWeather's own procedural sound synthesizer (MIT), not third-party code;
it sits in that folder because it was developed as a self-contained drop-in component.

## Reused facts and references (no code copied)

- Several byte signatures used to locate game state (camera, local player, character wetness, world-loaded flag) come
  from the public NieR:Automata mods **2B Hook** (Martymoose98) and **AutomataMP** (praydog, MIT). They were
  re-verified against the 2026 game build; see `tools/re/verify_sigs.py` and `research/runtime-state/`.
- File-format knowledge (CPK, DAT, PAK, BXM) and the area-script structure used to build the zone grid come from the
  public documentation and tools of the NieR modding community, in particular NierDocs, F-SERVO and
  NieR2Blender2NieR. The readers under `research/` are independent implementations.

## Runtime requirements (not included)

- [nier-mod-loader](https://github.com/xxk-i/nier-mod-loader) by xxk-i loads the plugin. It is not redistributed here.
- The build uses the [Zig](https://ziglang.org/) toolchain (MIT) and its bundled MinGW-w64 headers and import
  libraries; nothing from them is committed to this repository.
