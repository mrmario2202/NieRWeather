# NieRWeather

Occasional, zone-specific weather for NieR:Automata (Steam, 2026 build 25901062), with procedural ambient sound.
Purely visual: no gameplay changes.

| Zone | Weather | Sound |
|---|---|---|
| City Ruins | Rain showers, sometimes a **thunderstorm** with visible lightning bolts; **rare snow** (NieR Replicant callback) with light snow cover | light rain / storm + thunder / soft hush |
| Resistance Camp | Shares the City Ruins sky: the same rain, storm or snow, a little sheltered | as City Ruins, a little quieter |
| Amusement Park | Night drizzle, haze | drizzle with metallic tinks |
| Pascal's Village | Gentle rain | rain on wood, drips |
| Desert | Sandstorm | gusting wind, grit |
| Forest Kingdom | Mist + light drizzle | drizzle on leaves |
| Flooded City | Sea storm with lightning | storm, surf, thunder |
| Factory (off by default), Bunker, Tower, Copied City, underground areas | none | none |

Weather is alive while it lasts: showers swell and ease over a minute or two (the sound follows), the wind gusts and
slowly veers (rain slants with it), and storms flash more often at their peaks. Clouds and wind arrive before the rain
does; at the end the rain stops first and the sky clears afterwards. Fog settles low: it is thickest near the ground and
thins with height, so tall ruins rise out of it and the forest fills with ground mist. Overcast skies get a drifting
cloud deck (heavy and dark in storms, soft in snow), and after the rain a thin mist hangs over the wet ground until it
dries. Thunder rolls in from the side the
lightning struck.

During rain the ground gets wet: darker, faintly reflective surfaces, and puddles on flat smooth ground that grow over about a minute of rain, reflect the scene (screen-space reflections) with raindrop ripples, and dry over a few minutes after the rain ends. Raindrops splash on visible flat ground (more in heavy rain, none indoors or under visible overhead cover, not on the player character). 2B and a partner get soaked by the game's own wet-character effect while standing in the rain and dry off naturally afterwards (CharacterWetness). Measured cost of the whole weather pass: ~1.1-1.3 ms per frame at 2048x1280 (snow with footprints, heavy storm).

Weather is rolled every ~20 minutes of outdoor play (25% chance), lasts 5-15 minutes and fades in/out over 60 s.
It never starts during cutscenes, movies, hacking, flight-unit sections or menus, and fades out quickly if one begins.
In City Ruins, 10% of weather events are snow instead of rain, and 30% of the rain events are thunderstorms (SnowChance, StormChance). During snow, up-facing surfaces gradually whiten (patchy, then fuller, keeping the shadows of the ground beneath, with faint glints) and melt into wet slush afterwards. 2B leaves footprints in the snow that fill in again over a couple of minutes, and kicks up spray where her feet land in puddles.

## Install

Requires the mod loader already in the game folder (`d3d11.dll`, nier-mod-loader by xxk-i).

1. Copy `NieRWeather.dll` to `<game>\data\mods\plugins\NieRWeather\NieRWeather.dll`.
2. Start the game. `NieRWeather.ini` and `NieRWeather.log` are created next to the DLL.

Uninstall: delete the `NieRWeather` folder.

## Settings (`NieRWeather.ini`)

`[Schedule]` interval / chance / duration / fade / `SnowChance`; `[Zones]` per-zone on/off; `[Visual]` particle density and
fog strength; `[General]` volume. Most changes apply a few seconds after saving the file, while the game runs
(`Enabled` and `DrawMode` need a restart). Values may carry `;` comments.

Hotkeys (`Hotkeys=1`; ignored while Alt, Ctrl or Shift is held, so overlay shortcuts like Alt+F10 don't trigger them):

| Key | Action |
|---|---|
| F9 | Start weather now (again: City Ruins thunderstorm, again: snow, again: clear) |
| F10 | Clear weather |
| F7 | Lightning strike straight ahead (held lit 1.5 s, for testing) |
| F8 | Preview another zone's look where you are standing (cycles all zones, then off) |
| F11 | Debug views: depth, sky openness |

## How it works

- **Loading:** an EARLY plugin of the existing mod loader. The loader's CPK mounting is broken on the 2026 game build,
  so the mod ships no CPKs and edits no game files.
- **Game state** (signature-scanned, verified unique in the 2026 exe): status flags (pause/event/movie/bunker/...),
  the area-loading room table, the game camera (view/projection matrices), the world-loaded flag.
- **Zones:** camera position looked up in a 10 m grid built offline from the game's own area-script volumes
  (`r100`..`r200` HAP scripts, extracted with the Church-mod format readers; see `tools/zones`).
- **Rendering:** D3D11 hooks (Present via vtable, OMSetRenderTargets via vtable, Draw* inline with MinHook because the
  engine caches draw function pointers). Weather is drawn into the game's HDR scene buffer at the moment the bloom
  chain starts, so bloom, tonemapping and the HUD are applied on top. Particles use the game's depth buffer for
  hardware occlusion and its linear-depth target (view distance / 10000) for fog, soft particles and a sky-openness
  estimate that stops rain under roofs and indoors. Fog and particle brightness are calibrated to the game's own sky.
- **Wet ground:** world position and surface normal are reconstructed per pixel from the linear depth; up-facing smooth surfaces get wetness, world-anchored noise puddles (level follows accumulated rain), procedural ripple rings and screen-space reflections refined by bisection, falling back to the overcast sky colour.
- **Splashes:** each splash instance picks a random visible pixel, reconstructs the ground point and normal from the linear depth, and plays a ~0.25 s crown (flaring rim + 3-5 droplets on parabolas) there if the surface is flat and up-facing.
- **Character wetness:** calls the game's WetObjectManager::SetWet(manager, level, slot) (the function the water system uses; it takes the manager's lock and validates the entity handle) every 2 s for the two local character slots while outdoors in rain; the game's own drying timer handles the rest.
- **Wet footsteps:** steps are detected from the followed character's movement (stride from ground speed, airborne/landing from vertical speed). On wet ground, puddles (same puddle pattern as the shader, computed on the CPU) or snow cover, a procedural slap+droplets, splash+bubbles or crunch is mixed into the weather audio (WetFootsteps, FootstepVolume). Dry ground keeps only the game's own footsteps.
- **Audio:** procedural synthesis (no samples) through XAudio2; ducks in menus/cutscenes, muffles distant weather under cover while nearby roof taps and eaves drips remain audible during rain. Output-device/voice errors trigger worker-owned engine recreation while retaining the synth state. Recovery uses five attempts with increasing delays; persistent failure disables output until the next game start.
- **Footprints:** while the followed character is grounded on snow cover, a print is placed every stride (left/right
  alternating, stride length from speed). The last 48 go to the shader in four spatial groups; each is a boot-sized
  hollow with a scuffed ring that fades as fresh snow fills it.
- **Test tools (development):** the mod reads commands from `NieRWeather.cmd` next to the DLL (list in
  `src/plugin/devtools.h`): force weather, preview zones, in-game screenshots (`shot`, saved under `shots\`), a virtual
  XInput controller (`pad` / `move` / `cam` / `approach`), teleport, and checked macros that drive the game's own menus.
  `tools/boot.ps1` starts the game and loads save slot 1 without any keyboard input; `tools/nwcmd.ps1` sends commands
  and prints the results; `tools/travel.ps1 "Desert: Camp"` fast travels through the access point menu (arrival
  positions in `tools/access_points.json`). The virtual controller only appears once a pad command has been used.
- **Shader hot reload (development):** `tools/push_hlsl.py` writes the HLSL from `shaders.h` to `NieRWeather.hlsl`
  next to the DLL; the running game recompiles it within a second (`--remove` returns to the built-in shaders).

## Build

`powershell -ExecutionPolicy Bypass -File build.ps1 [-Install]` (portable Zig toolchain at
`%LOCALAPPDATA%\zig\zig-x86_64-windows-0.17.1`). `tests/shader_compile.cpp` checks all HLSL entry points compile.

Third-party: MinHook (BSD-2), see `src/third_party/minhook/LICENSE.txt`.

Offline audio checks: `powershell -ExecutionPolicy Bypass -File tools/check_audio.ps1` verifies all weather presets,
mute and clear transitions, and exports `build/sheltered_storm.wav` (6 s outdoors, 8 s entering shelter,
6 s returning outside, then clearing). `tools/check_audio_recovery.ps1` exercises real XAudio2 in a separate muted
process: fault recovery, synth retention, queued output, retry exhaustion and shutdown during backoff. It requires an
available Windows output device and does not control the game. These checks do not replace in-game listening.

Live audio capture: `tools/check_live_audio.ps1` waits for the scripted boot, captures 12-second speaker-loopback
recordings for rain, storm, pause menu and clear weather under `build/audio_live_*.wav`, and restores normal zone
selection/clear weather afterwards. Requires Python `soundcard`, `numpy` and `scipy`. It records the default
speaker output (including game music and other system playback), never the physical microphone. Each capture
has a JSON report with RMS, peak and clipped-sample count. Signal checks cannot judge the subjective sound.
