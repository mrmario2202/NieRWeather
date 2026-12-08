# NieRWeather

[![CI](https://github.com/mrmario2202/NieRWeather/actions/workflows/ci.yml/badge.svg)](https://github.com/mrmario2202/NieRWeather/actions/workflows/ci.yml)

Occasional, zone-specific weather for **NieR:Automata** on PC: rain showers and thunderstorms over the City Ruins,
a sandstorm in the Desert, mist in the Forest Kingdom, a sea storm over the Flooded City and the odd snowfall, each
with its own procedural ambient sound.

NieRWeather is visual and audio only. It does not change gameplay, edit game files or touch your saves.

Current version: **0.9.2** ([changelog](CHANGELOG.md)). Download the ZIP from the
[Releases](../../releases) page.

## Screenshots

<!-- SCREENSHOTS -->

![Lightning over the City Ruins](docs/images/city-ruins-lightning.jpg)

| | |
|---|---|
| ![Thunderstorm in the City Ruins](docs/images/city-ruins-storm.jpg) | ![Flooded City thunderstorm](docs/images/flooded-city-thunderstorm.jpg) |
| ![Snow settling on the City Ruins](docs/images/city-ruins-snow-path.jpg) | ![Snowfall over the City Ruins](docs/images/city-ruins-snow.jpg) |
| ![Desert sandstorm](docs/images/desert-sandstorm.jpg) | ![Forest Kingdom mist and drizzle](docs/images/forest-mist.jpg) |

## Features

| Zone | Weather | Sound |
|---|---|---|
| City Ruins | Rain showers, sometimes a thunderstorm with visible lightning bolts; rare snow with light snow cover | light rain, storm and thunder, soft hush in snow |
| Resistance Camp | Shares the City Ruins sky, a little sheltered | as City Ruins, a little quieter |
| Amusement Park | Night drizzle, haze | drizzle with metallic tinks |
| Pascal's Village | Gentle rain | rain on wood, drips |
| Desert | Sandstorm | gusting wind, grit |
| Forest Kingdom | Mist and light drizzle | drizzle on leaves |
| Flooded City | Sea storm with lightning | storm, surf, thunder |
| Factory (off by default; `Factory=1` in `[Zones]`) | Faint dust haze | light dust ambience |
| Bunker, Tower, Copied City, underground areas | none | none |

- **Weather that comes and goes.** By default a roll happens about every 20 minutes of outdoor play with a 25% chance;
  an event lasts 5-15 minutes and fades in and out over a minute. Showers swell and ease, wind gusts and veers, and
  storms flash more often at their peaks. Weather never starts during cutscenes, movies, hacking, flight-unit
  sections or menus; it fades out quickly if a cutscene or scripted section begins, and pauses (particles hidden,
  sound ducked) while a menu is open.
- **Wet ground and puddles.** Up-facing surfaces darken and turn faintly reflective; puddles grow on flat ground,
  reflect the scene with raindrop ripples, and dry over a few minutes. Raindrops splash on visible ground but not
  indoors or under visible cover.
- **Snow cover and footprints.** During snow, surfaces whiten gradually and melt into wet slush afterwards. 2B leaves
  footprints that fill in again.
- **Atmosphere.** Low-lying fog, a drifting cloud deck when overcast, mist after rain, lightning with thunder that
  rolls in from the side of the strike.
- **Character wetness.** 2B and a partner get soaked through the game's own wet-character effect and dry naturally.
- **Procedural sound.** All weather audio is synthesized at runtime (no recorded samples). It follows the game's
  volume sliders, ducks in menus and cutscenes and is muffled under cover. Optional wet footsteps.
- **Weather alert card.** A small card in the game's menu style (and an optional ring) announces new weather.
- **Configurable.** Per-zone on/off, per-zone climate overrides, schedule, volumes, quality presets and HUD placement,
  most of which apply live while the game runs.
- **Persistence.** The current event and each area's wetness and snow survive a restart (in a separate file, never in
  your saves).

The whole weather pass costs roughly 1-1.7 ms of GPU time per frame at 2048x1280, depending on the weather.

### Hotkeys

Active only while the game window is focused and ignored while Alt, Ctrl or Shift is held; set `Hotkeys=0` to turn
them off.

| Key | Action |
|---|---|
| F6 | Show the current local weather and any lingering wetness or snow (silent card) |
| F7 | Lightning strike straight ahead (for testing) |
| F8 | Preview another zone's look where you stand (cycles zones, then off) |
| F9 | Start weather now; press again for storm, snow, clear, then back to the automatic schedule (storm and snow look different from rain only in the City Ruins and Resistance Camp) |
| F10 | Clear weather |
| F11 | Cycle debug views |

## Requirements

- NieR:Automata for PC (Steam), tested on build 25901062 (`NieRAutomata.exe` dated 2026-10-09). Game addresses are
  found by signature scanning; on a build where they do not match, the mod disables itself and logs
  `game signatures FAILED`. Other versions are untested.
- Windows 10 or 11, 64-bit.
- One of these to load it (NieRWeather ships no CPKs):
  - [nier-mod-loader](https://github.com/xxk-i/nier-mod-loader) by xxk-i, installed in the game folder (`d3d11.dll`
    next to `NieRAutomata.exe`), for the game started from Steam; or
  - [YoRHa Protocol](https://www.nexusmods.com/nierautomata/mods/772) / YoRHa Continuum, which start the game through
    their own host, NAMS (`nams.exe`), and load it from `<game>\nams\thirdparty\game\`.

## Install

1. Download `NieRWeather-<version>.zip` from the Releases page.
2. Copy the `NieRWeather` folder from the ZIP into the folder for the way you start the game:
   - **Steam with nier-mod-loader:** `<game>\data\mods\plugins\`, so the DLL ends up at
     `<game>\data\mods\plugins\NieRWeather\NieRWeather.dll`. Install nier-mod-loader first if you have not already.
   - **YoRHa Protocol / YoRHa Continuum (NAMS):** `<game>\nams\thirdparty\game\` (create the `thirdparty\game` folders
     if they are missing), so the DLL ends up at `<game>\nams\thirdparty\game\NieRWeather\NieRWeather.dll`. Keep the
     graphics backend on Direct3D 11 (the default); the weather does not draw with NAMS' Direct3D 12 backend.
3. Start the game. `NieRWeather.ini` (settings) and `NieRWeather.log` are created next to the DLL.

`<game>` is the NieR:Automata folder, by default `C:\Program Files (x86)\Steam\steamapps\common\NieRAutomata`. If you
use both ways of starting the game, install the folder in both places; each copy keeps its own settings. If both
copies ever load into the same game, the second one stays off and says so in its log.

To try it straight away, load a save, go outdoors in the City Ruins and press **F9**.

## Uninstall

Close the game and delete the `NieRWeather` folder you installed: `<game>\data\mods\plugins\NieRWeather\` or
`<game>\nams\thirdparty\game\NieRWeather\`. That folder also holds the settings and the weather checkpoint
(`NieRWeather.state`); nothing else is changed.

## Settings

All keys, defaults and ranges are listed in [docs/SETTINGS.md](docs/SETTINGS.md). Ready-made presets
(`Quiet.ini`, `Performance.ini`, `Frequent.ini`, `RegionalWeather.ini`) are in [examples/](examples/); merge their keys
into your `NieRWeather.ini`. Most changes apply a few seconds after saving the file; `Enabled` and `DrawMode` need a
restart.

For example, to allow snow in the Desert:

```ini
[Zones]
Desert=1

[Weather.Desert]
Weather=Snow
Chance=0.5
```

## Troubleshooting

See [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md): where the log is, which lines to look for, what to check
when no weather appears, and how to turn off the sound, the card or the hotkeys.

## Compatibility

- **Special K**: works since 0.7.2 in the arrangement NieR Automata Mod Hub uses: Special K as `dxgi.dll` in the game
  folder, the mod loader renamed from `d3d11.dll` to `modloader.dll`, and `dxgi.ini` importing it:

  ```ini
  [Import.ModLoader]
  Filename=modloader.dll
  When=Early
  ```

  Leaving the loader as `d3d11.dll` does not work with Special K. Tested with Special K 25.5.15.1 (the FAR build
  shipped by the Mod Hub) and its default settings; HDR retrofit and texture injection were not exercised.
- **YoRHa Protocol / NAMS**: works since 0.9.2 when installed in `<game>\nams\thirdparty\game\NieRWeather\` (see
  Install). NAMS runs the game as `game.bin` inside `nams.exe`; NieRWeather finds the game there, and weather, sound,
  hotkeys, pause detection and character wetness behave as under Steam. Tested with NAMS 4.0.1 (December 2026) on the Direct3D
  11 backend. With the Direct3D 12 backend the mod turns itself off and logs why. The YoRHa Protocol plugin itself
  was not running in that test: its current build crashed while loading on that NAMS version, with or without
  NieRWeather installed.
- **ReShade**: passed matched-camera comparisons with one effect chain; other effect chains are untested.
- **Resolution mods**: the scene and depth buffers are recognised by aspect ratio, so scaled render resolutions are
  supported.
- If drawing before the HUD fails, the mod falls back to drawing on top of everything (`DrawMode` in the settings).

## How it works

NieRWeather is a DLL plugin, loaded by nier-mod-loader or by NAMS. It finds the game's state (pause, cutscene and loading flags, current area, camera) by
signature scanning, maps the camera position to a zone with a grid built offline from the game's area scripts
(`tools/zones/`), and hooks Direct3D 11 to draw weather into the game's HDR scene buffer before bloom, tonemapping and
the HUD. Particles, fog, wet surfaces and reflections use the game's depth buffers. Sound is synthesized and played
through XAudio2. Details are in the source comments and in [docs/](docs/).

## Building from source

Requirements: Windows, PowerShell, and the portable [Zig](https://ziglang.org/) 0.17.1 toolchain unpacked to
`%LOCALAPPDATA%\zig\zig-x86_64-windows-0.17.1\` (no Visual Studio needed). Python 3 is used by some checks and tools.

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

The DLL is written to `build\NieRWeather.dll`. Copy it to the plugin folder yourself, or use `tools\install.ps1`
(game closed), which backs up the previous DLL, keeps your INI and records hashes. The install scripts default to the
standard Steam path; pass `-GameDir` to `tools\install.ps1` if your game is elsewhere, and `-Nams` to install into
`nams\thirdparty\game\` for YoRHa Protocol / NAMS instead of the nier-mod-loader plugin folder.

Other developer tools:

- `tools\check.ps1` runs the offline test suite (config, weather, audio, shaders, HUD, installer and more) and saves
  reports under `build\`.
- `tools\package.ps1` builds the release ZIP from a clean, validated commit.
- `tools\inspect_state.py` prints the saved weather checkpoint (`NieRWeather.state`) without starting the game.
- `research/` holds the reverse-engineering scripts and reports written while building the mod. They read your own
  game installation; game data and derived dumps are not included.

Contributions are welcome: see [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits and licenses

NieRWeather is released under the [MIT License](LICENSE). It bundles [MinHook](https://github.com/TsudaKageyu/minhook)
(BSD 2-Clause, including the Hacker Disassembler Engine). Several game signatures come from the public mods 2B Hook
and AutomataMP, and the format research builds on the NieR modding community's documentation and tools (NierDocs,
F-SERVO, NieR2Blender2NieR). Thanks to xxk-i for nier-mod-loader. Full details: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Disclaimer

NieRWeather is an unofficial fan project. It is not affiliated with, endorsed by or sponsored by Square Enix or
PlatinumGames. NieR:Automata and all related names are trademarks of their respective owners. This repository and
the release downloads contain no game files or game assets; you need your own copy of the game. Use at your own
risk.
