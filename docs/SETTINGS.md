# NieRWeather settings

All settings live in `NieRWeather.ini` next to `NieRWeather.dll` (created with defaults on first start). Most changes
apply a few seconds after you save the file while the game runs; `Enabled` and `DrawMode` need a game restart.
Numbers use a decimal point (`0.25`). Inline `;` and `#` comments are allowed. Out-of-range numbers are clamped to
the range shown, and invalid values fall back to the default (a `config:` line in `NieRWeather.log` says so). Booleans
accept `1`/`0`, `true`/`false`, `yes`/`no`, `on`/`off`.

Ready-made presets are in the `examples` folder: merge their keys into your INI.

## [General]

| Key | Default | Range | Meaning |
|---|---|---|---|
| Enabled | 1 | 0/1 | Turns the whole mod off (restart needed). |
| PersistWeather | 1 | 0/1 | Keeps the natural weather event and surface wetness/snow in `NieRWeather.state` across restarts (never touches game saves). |
| Volume | 0.8 | 0 - 2 | Overall weather sound volume; 0 is silent weather. |
| ShelterDetailVolume | 1.0 | 0 - 2 | Volume of nearby roof taps and eaves drips only; 0 keeps just the distant muffled weather. |
| ZoneWeatherGain | 1.0 | 0 - 2 | Scales the built-in per-zone sound boost (Amusement Park +3 dB); 0 turns it off. |
| FollowGameVolume | 1 | 0/1 | Also follow the game's own Master, Environment and Sound Effects sliders. |
| WetFootsteps | 0 | 0/1 | Adds splashy or crunchy footsteps on wet ground, puddles and snow. |
| FootstepVolume | 1.0 | 0 - 2 | Wet footstep volume relative to `Volume`. |
| Announcements | 1 | 0/1 | Shows the weather card and plays the incoming-call ring when weather arrives (also gates hotkey cards). |
| LifecycleAnnouncements | 0 | 0/1 | Adds "easing" and "cleared" cards for natural events. |
| LifecycleAnnouncementSound | 0 | 0/1 | Lets those follow-up cards ring too. |
| AnnouncementCooldownSeconds | 60 | 10 - 3600 | Minimum gap between follow-up cards. |
| AnnouncementVolume | 1.0 | 0 - 2 | Ring volume only (relative to `Volume`); 0 mutes the ring but keeps the card. |
| AnnouncementScale | 1.0 | 0.65 - 1.5 | Size of the card and its text. |
| AnnouncementX | 0.035 | 0 - 1 | Card left edge as a fraction of the screen width (clamped to fit). |
| AnnouncementY | 0.19 | 0 - 1 | Card top edge as a fraction of the screen height (clamped to fit). |
| AnnouncementDuration | 5.5 | 1 - 20 | Seconds the card is held, plus the short reveal and fade. |
| DrawMode | Auto | Auto, BeforeUI, Present | Where weather is drawn: Auto (before the HUD if possible), BeforeUI, or Present (on top of everything). Restart needed; unknown names use Auto. |
| Hotkeys | 1 | 0/1 | Enables F6 to F11 (see [TROUBLESHOOTING.md](TROUBLESHOOTING.md)). |
| LogFrameStructure | 1 | 0/1 | Writes the game's render pass structure to the log to help diagnose drawing problems. |

## [Schedule]

| Key | Default | Range | Meaning |
|---|---|---|---|
| CheckIntervalMinutes | 20 | 0.5 - 600 | Minutes of outdoor play between weather rolls. |
| FirstCheckSooner | 1 | 0/1 | Makes the first roll after about a third of the interval. |
| Chance | 0.25 | 0 - 1 | Chance that a roll starts weather. |
| MinDurationMinutes | 5 | 0.25 - 600 | Shortest event length. |
| MaxDurationMinutes | 15 | MinDurationMinutes - 600 | Longest event length (never below the minimum). |
| FadeSeconds | 60 | 1 - 600 | Fade in and fade out time. |
| SnowChance | 0.10 | 0 - 1 | Share of City Ruins events that are snow instead of rain. |
| StormChance | 0.30 | 0 - 1 | Share of City Ruins rain that becomes a thunderstorm. |

## [Zones]

Each key is 0/1 and controls whether weather is shown in that zone. Defaults: all 1 except `Factory=0`.
Keys: `CityRuins`, `ResistanceCamp`, `Factory`, `AmusementPark`, `PascalsVillage`, `Desert`, `Forest`, `FloodedCity`.

## [Weather.Zone]

Optional per-zone overrides; replace `Zone` with one of the zone keys above (for example `[Weather.Desert]`). See
[examples/RegionalWeather.ini](../examples/RegionalWeather.ini).

| Key | Default | Range | Meaning |
|---|---|---|---|
| Weather | Auto | Auto, Rain, Snow, Storm, Sandstorm, Drizzle, Mist | Look used there; Auto keeps the zone's original climate. Unknown names use Auto. |
| Chance | the `[Schedule]` value | 0 - 1 | Chance of starting an event while in this zone; 0 prevents new starts there. |
| MinDurationMinutes | the `[Schedule]` value | 0.25 - 600 | Shortest event length for this zone. |
| MaxDurationMinutes | the `[Schedule]` value | zone minimum - 600 | Longest event length for this zone. |

## [Visual]

| Key | Default | Range | Meaning |
|---|---|---|---|
| QualityPreset | Custom | Custom, Low, Medium, High | Low/Medium/High override ParticleDensity, PuddleReflections, ReflectionMemory and SurfaceOcclusion (Low: 0.5, off, off, off; Medium: 0.75, on, off, off; High: 1.0, on, on, on). Unknown names use Custom. |
| ParticleDensity | 1.0 | 0 - 2 | Number of raindrops, snowflakes and sand streaks. Changes the look only; it does not measurably change GPU cost. |
| AtmosphereStrength | 1.0 | 0 - 2 | Strength of fog and colour changes. |
| LightningFlashes | 1 | 0/1 | Sky flashes during storms. |
| LightningBolts | 1 | 0/1 | Visible lightning bolts (thunder is kept either way). |
| PuddleReflections | 1 | 0/1 | Screen-space puddle reflections; 0 uses cheaper sky-colour reflections. |
| ReflectionMemory | 1 | 0/1 | Puddles keep reflecting lights and sky seen a moment ago, even off screen. |
| SurfaceOcclusion | 0 | 0/1 | More precise roof checks for wet and snowy ground (extra GPU cost). |
| CharacterWetness | 1 | 0/1 | 2B gets soaked in rain using the game's own wetness effect. |

## [Debug]

| Key | Default | Range | Meaning |
|---|---|---|---|
| ForceWeather | (empty) | rain, storm, snow | Forces an event at startup for testing; leave empty for normal play. |
| DebugView | 0 | 0 - 2 | 0 off, 1 depth view, 2 sky-openness bar along the bottom of the screen. |
| CountContextCalls | 0 | 0/1 | Developer counter of intercepted draw calls; leave off. |
