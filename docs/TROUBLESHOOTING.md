# Troubleshooting NieRWeather

## Where is the log?

`NieRWeather.log` is next to `NieRWeather.dll`: in `<game>\data\mods\plugins\NieRWeather\` with nier-mod-loader, or
in `<game>\nams\thirdparty\game\NieRWeather\` with YoRHa Protocol / NAMS. Settings are in `NieRWeather.ini` in the
same folder. Lines to look for:

- `NieRWeather <version> starting (plugin dir ...)`: the plugin loaded, and which version it is. If this line is
  missing, the mod loader did not load the plugin: check the install path and that the mod loader (`d3d11.dll`) is
  present. Under NAMS, check that the DLL is in `nams\thirdparty\game\NieRWeather\` and that NAMS' "Disable game mods
  loading" setting (`disable_game_mods_loading` in `nams\nams.toml`) is off; NAMS' own log (`logs\nams.log` next to
  `nams.exe`) has a `[GameMods] loading NieRWeather.dll` line when it loads the mod.
- `host: ...`: what loaded the mod, `NieRAutomata.exe` (Steam) or `NAMS (YoRHa Protocol)`.
- `another copy is already running in this game ...; this copy stays off`: the mod is installed twice in a way that
  loads both copies into one game. Remove one of them.
- `render: the game is not rendering with Direct3D 11 ...`: NAMS is set to its Direct3D 12 backend. Set it back to
  Direct3D 11 (`graphics_backend = "d3d11"` in `<game>\nams\nams.toml`, or in YoRHa Protocol's settings).
- `disabled in NieRWeather.ini`: `Enabled=0`.
- `game window not found - weather disabled`: the game window did not appear in time.
- `render: swapchain hooks installed (...)` and `render: context hooks installed`: the D3D11 hooks worked.
  `FAILED`, `render hooks failed - weather disabled` or `render: disabled` means drawing is off.
- `render: first Present seen`: the mod is attached to the game's swap chain.
- `render: HDR scene injection point not found - switching to Present mode (...)`: weather still works but is drawn over the HUD.
- `audio unavailable - continuing without sound`: no usable audio output; visuals still work.
- `init complete`: start-up finished.
- `config: ...`: a value in the INI was invalid or out of range and was replaced.
- `gpu: weather pass avg ... ms`: logged about once a minute while weather is drawn; shows the cost of the weather pass.
- `status: world=... mode=...`: a once-a-minute state line (`world=1` once a save is loaded).

## No weather appears

1. Weather is rolled about every 20 minutes of outdoor play with a 25% chance (`[Schedule]`), so it can take a while. Press **F9** to start weather now.
2. Check the log for the lines above (hooks installed, `init complete`).
3. `Enabled=1`, and your zone is on in `[Zones]` (Factory is off by default). Bunker, Tower, Copied City and underground areas have no weather.
4. Weather does not start during cutscenes, movies, hacking, flight-unit sections or menus.
5. A `[Weather.<Zone>]` section with `Chance=0` prevents new events in that zone.
6. Check that `ParticleDensity` and `AtmosphereStrength` are not set low, and that `QualityPreset` is not `Low` (it halves particle density).

## Turn the sound off

Set `Volume=0` in `[General]` (applies live). `ShelterDetailVolume=0` removes only roof taps and drips;
`AnnouncementVolume=0` mutes only the incoming-call ring.

## Turn the weather card off

Set `Announcements=0` in `[General]`. This also disables the cards the hotkeys show. `LifecycleAnnouncements` is off by
default, so only the start-of-weather card appears.

## Hotkeys

Active when `Hotkeys=1`, only while the game window is focused, and ignored while Alt, Ctrl or Shift is held.

| Key | Action |
|---|---|
| F6 | Show current local weather (silent card) |
| F7 | Lightning strike straight ahead (testing) |
| F8 | Preview another zone's look where you stand (cycles zones, then off) |
| F9 | Start the next weather type (rain, storm, snow, clear, then back to automatic) |
| F10 | Clear weather |
| F11 | Cycle debug views |

Set `Hotkeys=0` if a key clashes with another tool.

## Compatibility

- Special K works since 0.7.2, with the mod loader renamed to `modloader.dll` and imported from `dxgi.ini` (see "Special K" in the README).
- ReShade passed matched-camera comparisons with the tested effect chain (0.6.0); arbitrary effect chains were not covered.
- YoRHa Protocol / NAMS works since 0.9.2 with the mod in `<game>\nams\thirdparty\game\NieRWeather\` and the Direct3D
  11 graphics backend (the default).
- Needs nier-mod-loader (`d3d11.dll` in the game folder) or NAMS to load it. The mod ships no CPKs and edits no game
  files.

## Uninstall

Close the game and delete the `NieRWeather` folder from `<game>\data\mods\plugins\` or `<game>\nams\thirdparty\game\`.
