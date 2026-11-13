# NieRWeather

Occasional, zone-specific weather for NieR:Automata (Steam, 2026 build 25901062), with procedural ambient sound.
Purely visual: no gameplay changes.

Version 0.9.0 adds a soft wind layer to snow, a crack to near thunder strikes, a softer sandstorm, and restricts the test channel to sessions started by `toolsoot.ps1` (no gameplay change). Version 0.8.0 mixes the weather sound differently (snow louder, rain with more body, per-zone gain via `[General] ZoneWeatherGain`), makes the weather card grid crisp at small sizes, and adds test-only devtools commands (no gameplay change in normal use). Version 0.7.7 removes the colour fringes from the weather card's text (greyscale smoothing, like the menu). Version 0.7.6 adds the game menu's fine grid overlay to the weather card. Version 0.7.5 recolours the weather card to match the pause menu (neutral grey-beige, opaque, instead of yellowish). Version 0.7.4 hardens the test tooling (interruption-safe Special K/ReShade switching, exact restore after live checks, HDR-safe screenshots; no gameplay change). Version 0.7.3 makes the test automation (scripted boot and fast travel) work under Special K too (no gameplay change). Version 0.7.2 makes the mod work alongside **Special K** (see "Special K" below). Version 0.7.1 adds a one-command regression tour and devtools `key` commands (no gameplay change). Version 0.7 adds **layered snowfall** (big soft near flakes, shrinking mid flakes, fine far specks), an **Auto step
at the end of the F9 cycle** that returns to the natural schedule with a card, an F8 zone-preview card, a status
card that notes an active preview, and more reliable HUD cards under rapid changes and resizing. Version 0.6 added
the silent **F6 current-weather card**, adjustable shelter-detail sound, and fixes for scaled-depth surfaces,
shader-state compatibility, audio recovery and live INI editing.
Regional climates, lifecycle alerts, F9 selection cards, adaptive HUD layout, quality presets and persistence
remain available. Existing personal settings keep their previous defaults.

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

Every key, with default and range, is listed in [docs/SETTINGS.md](docs/SETTINGS.md); presets (`Quiet.ini`,
`Performance.ini`, `Frequent.ini`) are in `examples/`; problems are covered in [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md).
Summary: `[Schedule]` interval / chance / duration / fade / `SnowChance`; `[Zones]` per-zone on/off; `[Visual]` particle density and
fog strength; `[General]` volume. Most changes apply a few seconds after saving the file, while the game runs
(`Enabled` and `DrawMode` need a restart). Values may carry `;` comments.

`[Visual] LightningFlashes=0` disables sky flashes; `LightningBolts=0` independently disables visible bolts.
Both default to `1` and apply live; thunder is retained. `[Schedule] FirstCheckSooner=0` uses a full interval before
the first weather roll instead of the usual shorter first wait. Invalid numbers use bounded defaults, with dot
decimals accepted independently of the game's locale.

Regional settings apply live. For example, merge this into your existing INI to allow Desert snow:

```ini
[Zones]
Desert=1

[Weather.Desert]
Weather=Snow
Chance=0.5
MinDurationMinutes=5
MaxDurationMinutes=10

[General]
LifecycleAnnouncements=1
LifecycleAnnouncementSound=0
AnnouncementCooldownSeconds=60
```

`Weather` accepts `Auto`, `Rain`, `Snow`, `Storm`, `Sandstorm`, `Drizzle` or `Mist` (case-insensitive).
`Auto` retains the original climate. A fixed palette changes an active event's precipitation, atmosphere,
surface targets and sound; it does not make weather permanent. Regional chance/duration values inherit
`[Schedule]` when omitted. There is one shared event and schedule: entering another region does not start a
separate clock or change an existing event's duration. `Chance=0` prevents new starts there; the `[Zones]`
flag controls whether existing weather is visible. Cutscene, menu, loading and supported-world guards remain.
See [regional settings](docs/SETTINGS.md) and [a mergeable example](examples/RegionalWeather.ini).

`LifecycleAnnouncements=1` adds easing and cleared cards for natural events. Follow-up rings default to silent;
`LifecycleAnnouncementSound=1` enables them. The cooldown defaults to 60 seconds (10-3600); short events may omit
a follow-up. Hidden endings are discarded, and cleared cards mention lingering snow or wet ground. Defaults
retain start-only alerts.

`[General] ZoneWeatherGain=1.0` scales the built-in per-zone weather-bed gain table (currently the Amusement Park bed is +3 dB; 0-2, 0 turns the table off, 1 = as built). Changes ramp smoothly.

`[General] ShelterDetailVolume=1.0` adjusts only nearby roof taps and eaves drips (0-2). Zero removes those
local details while retaining distant muffled weather. Changes ramp smoothly; the default preserves the original
sound. Weather/master volume and menu muting still apply. Active announcement rings now follow live volume
and disabling controls, and old one-shot sounds are discarded during output-device recovery.

F6 displays current local conditions and any remaining wet ground/snow cover without changing the weather or
schedule. This card is always silent, even if lifecycle announcement sounds are enabled. Like other HUD cards,
it respects `Announcements=0` and waits through protected menus/story scenes. Screenshot freeze hides active
cards too. Live INI reload now waits for two stable observations and retains the last good settings while an editor
holds a file open for writing; allow a few seconds after saving.

Optional graphics controls apply live: `PuddleReflections=0` keeps inexpensive sky-colour reflections instead
of tracing screen-space reflections; `SurfaceOcclusion=1` uses more precise visible-roof checks for wetness, puddles
and snow. Surface occlusion costs extra GPU time and cannot detect off-screen roofs. Defaults are reflections on
and precise surface occlusion off.

Snowfall is drawn in depth layers inside the same single snow draw: near large out-of-focus flakes, mid flakes
that shrink with distance, and fine far specks beyond the old 26 m box. `ParticleDensity` also chooses the layer
count: below 0.6 gives 1 layer (mid only), 0.6 to under 0.9 gives 2 (mid + far), 0.9 and above gives 3 (+ near).
The Low / Medium / High presets (0.5 / 0.75 / 1.0) therefore draw 1 / 2 / 3 layers. Rain is unchanged.

`[Visual] QualityPreset=Custom` is the default and keeps your individual graphics settings. Change it to `Low`,
`Medium` or `High` for a bundled setting. Presets override the individual `ParticleDensity`, `PuddleReflections`,
`ReflectionMemory` and `SurfaceOcclusion` values, including values already present in older INIs. Switch back to
`Custom` to use those individual values again. Other controls, including atmosphere strength, lightning, sound,
weather scheduling and alerts, remain independent. Names are case-insensitive; unknown names use Custom.

- Low: half particle density, sky-colour puddles, reflection memory and precise roof checks off.
- Medium: 0.75 particle density, screen-space puddle reflections on, memory and precise roof checks off.
- High: normal particle density, screen-space reflections, memory and precise roof checks on.

These options select work already supported by the renderer; actual frame-rate gains depend on the scene/hardware.

Reflection memory (`ReflectionMemory=1`): the game only draws what is on screen, so a screen-space reflection of
something above or behind the camera finds nothing. The mod keeps a small 256 x 256 dome of what the camera has seen
in each direction (only things further than 6 m away, graded like the weather), filled in a little every frame and
reset on a zone change, fast travel, or moving more than 30 m from the cache's origin. Unrefreshed directions lose
confidence with an approximately 20-second half-life, returning toward the current sky colour. Re-enabling memory,
resizing, or returning after more than a minute without updates starts fresh. Puddle reflections that leave the screen read from it instead of a flat overcast
colour, so lights and bright sky you just looked at keep shining in the water. Directions never seen fall back to the
overcast colour, and nearby objects reflect slightly off-position (ripples hide it).
`ReflectionMemory=0` disables this memory while retaining screen-space reflections. `PuddleReflections=0`
disables both scene-reflection paths and the memory update pass, keeping the sky-colour fallback.

Resolution mods and scaling: the scene and depth buffers are recognised by aspect ratio (0.4x to 4x the window
width), not by matching the window size. Windowless tests cover half- and double-resolution recognition and actual
half-resolution depth selection. Special K: see the Special K section. ReShade passed matched-camera clear/drizzle comparisons and a scene/depth/audio smoke check
with the existing configuration; this does not cover arbitrary effect chains, resolutions or every weather type.

The weather sound follows the game's own volume sliders: Master x Environment for rain, wind and thunder, Master x
Sound Effects for wet footsteps and the alert ring (`FollowGameVolume=1`; `Volume` still scales the result).

Weather alerts: when new weather arrives (and you are not in a menu, cutscene or loading screen) an incoming-call ring
plays and a small panel slides in on the left of the screen, e.g. "WEATHER ALERT / CITY RUINS - Thunderstorm
approaching. Lightning activity confirmed." It is held for 5.5 seconds by default (`AnnouncementDuration`) and waits through menus. `[General]
Announcements=0` turns it off; `AnnouncementVolume` sets the ring's volume relative to `Volume`.

Announcement settings apply live under `[General]`. `AnnouncementScale` scales the card and fonts (0.65-1.5,
default 1). `AnnouncementX` and `AnnouncementY` place its top-left corner as fractions of the screen (0-1,
defaults 0.035 and 0.19); the card is clamped to fit on screen. `AnnouncementDuration` is the hold time (1-20 seconds,
default 5.5), plus the short reveal and fade. `AnnouncementVolume=0` mutes only the ring. Disabling announcements
also clears an existing panel; turning them back on does not replay that alert.

Weather persistence is on by default (`[General] PersistWeather=1`). A separate `NieRWeather.state` beside the DLL
keeps the natural event, its remaining time/fade, next-roll timer, and each area's wetness and snow. It checkpoints
every ten seconds of unpaused loaded-world play and when the event changes. File creation, flushing and atomic
replacement run on a background writer, with one in-flight snapshot and one pending slot that keeps the newest
state. Rendering does not wait for that disk I/O. A quick exit before a queued write finishes, or a disk failure,
can leave an earlier checkpoint; startup uses the last complete valid file. Disabling persistence stops new
requests but an already-queued write may finish. The `status` command reports checkpoint pending/idle/error.
Time does not advance while the game is closed or before the restored world loads. The file is shared across save
slots in that game installation; it never edits game saves. Restoring an event does not repeat its announcement.
Manually/debug-forced weather, previews and frozen screenshot tests do not overwrite the ordinary checkpoint.
`PersistWeather=0` disables loading/writing; it leaves the existing file in place. To start fresh, close the game
and remove `NieRWeather.state`. Invalid, damaged or incompatible checkpoints are ignored safely. A configured
`ForceWeather` override takes precedence over restoring the checkpoint.

Read-only checkpoint diagnostics: `python tools/inspect_state.py` inspects the installed checkpoint, or pass a
path such as `python tools/inspect_state.py path/to/NieRWeather.state`. It reads at most 137 bytes, checks the
format/checksum/field bounds, and prints JSON with event timing and per-zone surfaces. Exit code 0 means valid;
2 means missing, unreadable or invalid. It never changes or repairs the file and needs no game, compiler, audio,
GPU or Python packages. Run its tiny fixtures alone with `python tests/state_inspector_check.py`.

Wetness and snow stay with their area. Traveling from snowy City Ruins to the Desert does not bring snow or puddles
along; the City keeps developing or drying its own surfaces while you are away. Melting snow leaves wet ground.

Hotkeys (`Hotkeys=1`; ignored while Alt, Ctrl or Shift is held, so overlay shortcuts like Alt+F10 don't trigger them):

| Key | Action |
|---|---|
| F9 | Start weather now (again: City Ruins thunderstorm, again: snow, again: clear, again: Auto = preview off, back to the natural schedule) |
| F10 | Clear weather |
| F6 | Show current local weather and lingering wetness/snow without changing conditions |
| F7 | Lightning strike straight ahead (held lit 1.5 s, for testing) |
| F8 | Preview another zone's look where you are standing (cycles all zones, then off); shows a `Zone preview` card on and off |
| F11 | Debug views: depth, sky openness |

F9 shows a HUD card for every selection: `Selected: Rain`, `Storm`, `Snow`, or `Clear`; the fifth press shows
`Preview off: automatic weather schedule.` and leaves no forced event active (the schedule and RNG are untouched).
F6 appends `(F9 preview active)` or `(F8 zone preview active)` while a preview is on. Preview/Auto cards also ring
the alert sound like other selections; the zone-preview and F6 cards are silent.
Rapid changes replace the previous card without waiting for the natural-event cooldown. If the region uses a
different palette, the card also names the local weather (for example `Selected: Snow (local: Sandstorm)`).
Long announcement bodies wrap and the card grows vertically within a bounded height. Short messages shrink
back to the compact card, and narrow headers reduce letter spacing to keep the region name readable.
F10 also confirms Clear. These cards use your existing announcement size/position/duration/ring settings;
`Announcements=0` disables them. Menu/story protection remains, and screenshot freeze mode hides them.


## Special K

Tested with Special K 25.5.15.1 (the FAR plugin build that NieR Automata Mod Hub ships as `NAMH\Injectors\FAR\FAR.dll`)
in the arrangement the Mod Hub uses: Special K as `dxgi.dll` in the game folder, the mod loader renamed from
`d3d11.dll` to `modloader.dll`, and `dxgi.ini` importing it (`[Import.ModLoader] Filename=modloader.dll When=Early`).
Leaving the loader at `d3d11.dll` does not work with Special K (it cannot hook the loader's exports).
`tools\thirdparty.ps1 -Enable SpecialK` switches to this arrangement and `-Enable None` switches back;
`tools\check_specialk.ps1` runs the whole live check (enable, boot, `regression_tour.ps1 -Attach` with one fast
travel, Special K log scan, normal close, restore).
Since 0.7.4 the switch is interruption-safe: `installed.json` is replaced atomically and records the intended files before
anything moves, a run that finds an interrupted switch rolls it back first, enabling what is already enabled does nothing,
the script refuses while `NieRAutomata.exe` runs, and a file that cannot be restored (changed, missing or conflicting)
keeps its manifest entry and makes the script exit non-zero. `check_specialk.ps1` snapshots the initial selection,
`dxgi.ini`, `FAR.ini`, `ReShade.ini` and Special K's `Global` folder and restores exactly that (files it created are removed)
in a `finally` block. `tools\check_thirdparty.ps1` tests all of this offline against a temporary fake game folder.

Result with the 0.7.2 code (build/specialk/): weather contribution rain 7.7 and snow 7.1 (clear control 0.2), weather pass
1.67 ms (rain) and 1.39 ms (snow), status/alert cards shown once, in-game `shot` capture working, fast travel to
Desert: Camp, normal close; Special K initialised, kept its overlay context and shut down cleanly.
0.7.1 and earlier removed the game's D3D11 device a few seconds after start-up when Special K was active (black
screen): Special K mistook the mod's temporary hook-setup swap chain for the game's. Fixed in 0.7.2.
Known limits: only this Special K build and its existing settings (flip model, 10-bit swap chain) were tested; Special K's
HDR retrofit and texture-injection options beyond the installed pack were not exercised.

Test automation under Special K (0.7.3): FAR's `UncapFPS` runs the game at ~120 fps and the game reads the controller
once per frame, so menu auto-repeat (counted in frames) runs twice as fast for any controller. The devtools now press
buttons as taps counted in the game's own controller reads and frames (`tap`), and `boot` follows the game's state
(title loaded, attract movie, load dialog, loading) instead of a timetable; `tools\travel.ps1` checks the arrival
against `tools\access_points.json`. Verified with and without Special K: boot unaided, Park <-> Desert: Camp.

## Regression tour

`powershell -ExecutionPolicy Bypass -File tools\regression_tour.ps1 [-Zones "Desert: Camp;Forest Zone: Center"] [-Attach] [-DryRun]`
runs one bounded live pass of the installed build (target under 10 minutes, no travel by default) and writes
`build\regression\<timestamp>\report.json`, `report.md` and `contact_sheet.png`. The report starts with build identity
(git commit and dirty flag, installed DLL SHA256 compared with `build\install-receipt.json`, INI SHA256 before/after) and
has one row per step with PASS / FAIL / SKIPPED and its evidence (log line, measured number or screenshot). Steps: boot and
world, F6 status card, the F9 cycle Rain/Storm/Snow/Clear/Auto and the F8 zone preview on/off, driven by the devtools `key f9` / `key f8` commands (same code and cards as the physical keys), card burst,
shotdiff weather contribution, GPU weather-pass time (`-GpuThresholdMs`), optional fast travel, normal close. Each step has
a timeout and one retry. It uses the devtools channel only (no keyboard input, no save commands, never City Ruins: Center),
refuses to start if the game is running (unless `-Attach`), and always returns weather to Auto, closes a game it started and
restores the INI from a preflight backup if its hash moved. Exit code 0 means no FAIL. `-DryRun` launches nothing and prints
the plan; `tools\check_regression_tour.ps1` (part of `tools\check.ps1`) tests the plan and report offline.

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
- **Audio:** procedural synthesis (no samples) through XAudio2; ducks in menus/cutscenes, muffles distant weather under cover while nearby roof taps and eaves drips remain audible during rain. Output-device/voice errors trigger worker-owned engine recreation while retaining the synth state. Five fast retries are followed by quiet retries every 30 seconds, including when no output device exists at startup. The combined weather/footstep source has a smooth output safety limit, and footstep tails follow menu muting and live disabling.
- **Footprints:** while the followed character is grounded on snow cover, a print is placed every stride (left/right
  alternating, stride length from speed). The last 48 go to the shader in four spatial groups; each is a boot-sized
  hollow with a scuffed ring that fades as fresh snow fills it.
- **Screenshot comparison (development):** `tools/visual_check.ps1` captures the views in `tests/visual/views.json`
  with the mod's `freeze` test mode (pinned particle time and wind, instant fades, no random lightning), waits for the
  game camera to stop drifting, and compares each view with its baseline on a 16 x 10 tile grid. Thresholds per tile
  and for the whole frame come from `-Calibrate` (three captures in a row measure the game's own idle animation / HUD
  noise; the HUD corners are masked). It writes one report image (baseline | current | difference) for changed views.
  `-Update` stores new baselines; `-ViewsFile tests\visual\views_detect.json` is a self-test that must fail.
  Each paired capture also writes camera-position/view/projection sidecars. Baselines and calibration must match
  within 0.5 m, 3 degrees of orientation and 1 degree of FOV. Missing metadata or different framing reports
  `incomparable` with a failing exit code instead of classifying the pixels. Older baselines require `-Update`
  and `-Calibrate` with the current DLL. This avoids mistaking a different camera view for a rendering regression.
- **Test tools (development):** the mod reads commands from `NieRWeather.cmd` next to the DLL (list in
  `src/plugin/devtools.h`): force weather, preview zones, in-game screenshots (`shot`, saved under `shots\`), a virtual
  XInput controller (`pad` / `move` / `cam` / `approach`), teleport, and checked macros that drive the game's own menus.
  `tools/boot.ps1` starts the game and loads save slot 1 without any keyboard input; `tools/nwcmd.ps1` sends commands
  and prints the results; `tools/travel.ps1 "Desert: Camp"` fast travels through the access point menu (arrival
  positions in `tools/access_points.json`). The virtual controller only appears once a pad command has been used.
  `tools/playtest_regional.ps1` runs a bounded natural Desert-snow lifecycle check, rain reload and disabled-zone
  check, closes normally and restores the original INI/state in `finally`. It loads slot 1 without saving.
  Verified fast travel: `travel <row> [destination]` is built from `untilmenu`, `apselect`, `tselect <row> [destination]`, `apback`, `apmenu` (logs the menu state) and `abort <text>`; every A is sent only after reading the access-point menu state from the game (Transport only on cursor row 1 in state 2, the row only when the list cursor reads it, Yes only when the confirmation text reads `Move to <destination>?`), otherwise the menu is closed with B and the batch aborts. `audiodump start <name> [seconds]` / `audiodump stop` / `audiodump status` write the mod's own final mix (no game audio) to `audiodump\<name>.wav` next to the DLL (float32 stereo 48 kHz, default 15 s, max 120 s); `tools\check_audio_dump.ps1` tests it offline. `status` reports current weather, wetness/snow, depth/openness and audio recovery generation immediately.
  `dbgflag <dbg|dbstp|dbdisp> <hex index> <on|off>` holds a game debug flag on (re-applied every frame; `dbgflag list` /
  `dbgflag clear`; all released at exit; max 8 held), `noenemy on|off` = enemy freeze (DBSTP 2) + player no damage (DBG 0x30)
  for the two enemy-heavy access points (`needsNoEnemy` in `tools/access_points.json`), and `apnoenemy on|off|status` patches 4 bytes of game code (RVA 0x5F7497, known build and 18-byte signature only; `noenemy` applies it too; restored at exit) so access points ignore nearby enemies, and `bgmvol <0..1>|restore` writes the
  BGM option float without saving settings (restored at exit). Findings: `docs\RE-ENEMY-DISABLE.md`. `audiodump status|stop` append ` error=<n>` after a failed dump write.
  `audiofault` exercises recovery without resetting weather. Failed commands stop the batch immediately; the sender
  correlates each batch with unique markers. Screenshots use simple names and are acknowledged one frame at a time.
  `profile 240` collects a bounded weather-pass GPU timing sample. `nwcmd.ps1 -CancelPending` preempts old queued
  actions; sender timeouts also queue cancellation. `pad off` disconnects the virtual pad when testing is done.
- **Shader hot reload (development):** `tools/push_hlsl.py` writes the HLSL from `shaders.h` to `NieRWeather.hlsl`
  next to the DLL; the running game recompiles it within a second (`--remove` returns to the built-in shaders).

## Build

`powershell -ExecutionPolicy Bypass -File build.ps1 [-Install]` (portable Zig toolchain at
`%LOCALAPPDATA%\zig\zig-x86_64-windows-0.17.1`). `tests/shader_compile.cpp` checks all HLSL entry points compile.

Third-party: MinHook (BSD-2), see `src/third_party/minhook/LICENSE.txt`.

`tools/install.ps1` rebuilds and installs only while the game is closed, keeps a rollback DLL/settings copy, preserves
the existing INI and verifies its hash. The installation receipt is `build/install-receipt.json`.
`tools/check.ps1 [-IncludeDevice]` runs one bounded validation pass and saves reports under `build/`.
`tools/package.ps1` requires a clean committed checkout, rebuilds it and creates `dist/NieRWeather-0.9.0.zip` with
a source commit/DLL hash manifest. A passing validation fingerprint must match the current source/tests/tools;
stale results are refused. Packages contain no personal settings, logs or saves.
Test tooling (tools\*.ps1, docs\DEVTOOLS.md) is inactive in normal play: the mod's command channel and virtual pad exist only if devtools.enable is in the plugin folder at game start, which toolsoot.ps1 creates.

Offline audio checks: `powershell -ExecutionPolicy Bypass -File tools/check_audio.ps1` verifies all weather presets,
mute and clear transitions, and exports `build/sheltered_storm.wav` (6 s outdoors, 8 s entering shelter,
6 s returning outside, then clearing). `tools/check_audio_recovery.ps1` exercises real XAudio2 in a separate muted
process: fault recovery, synth retention, queued output, slow retry, initial-device failure and shutdown during backoff. It requires an
available Windows output device and does not control the game. These checks do not replace in-game listening.

Live audio capture: `tools/check_live_audio.ps1` waits for the scripted boot, captures 12-second speaker-loopback
recordings for rain, storm, pause menu and clear weather under `build/audio_live_*.wav`, and restores normal zone
selection/clear weather afterwards. Requires Python `soundcard`, `numpy` and `scipy`. It records the default
speaker output (including game music and other system playback), never the physical microphone. Each capture
has a JSON report with RMS, peak and clipped-sample count. Signal checks cannot judge the subjective sound.
