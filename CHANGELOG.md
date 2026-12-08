# Changelog

## 0.9.2

- **YoRHa Protocol / NAMS:** NieRWeather now works when the game is started through YoRHa Protocol or YoRHa Continuum.
  Put the `NieRWeather` folder in `<game>\nams\thirdparty\game\` (see Install in the README). Weather, sound, pause
  detection and character wetness work as they do when the game is started from Steam.
- With NAMS' Direct3D 12 graphics backend the mod now switches itself off, sound included, and says why in its log,
  instead of playing weather sound with nothing on screen.
- If two copies of the mod load into the same game, the second one stays off instead of drawing the weather twice.
- The log now says what loaded the mod (`host: ...`).

## 0.9.1

- **Resistance Camp:** weather now shows in the camp. It was being drawn too early in the frame, before the game's
  lighting painted over it, so you heard rain under a clear, bright sky.
- **Alt-tab:** weather sound now fades out when the game loses focus, the same way the game mutes itself, and comes
  back when you return.
- **Sandstorms:** sand grains and streaks are now clearly visible. Before, they were so faint and so close to the haze
  colour that a sandstorm looked like a sandy sky.
- **Access-point map:** scrolling the fast-travel map no longer switches the weather sound to the zone under the map
  camera (for example a sandstorm while standing in the Forest).
- **Sound follows the picture:** if the weather ever fails to draw, its sound, wet footsteps and alert ring go quiet
  too instead of playing over a clear sky.
- The release ZIP now includes the MIT license and third-party notices.

## 0.9.0

- Snow has its own hollow wind layer and sits just below rain in loudness.
- Close lightning strikes add a sharp crack; each strike varies slightly in loudness, brightness and echo.
- Sandstorm sound is a little less harsh.
- Settings, troubleshooting and example INI files ship in the ZIP.

## 0.8.0

- Rebalanced weather sound: fuller snow, a warmer rain body and per-zone loudness (the Amusement Park drizzle is
  louder).
- Weather alert card snaps to the game's menu grid.

## 0.7.x

- Special K compatibility.
- Weather alert card restyled to match the pause menu (colours, grid overlay, smoother text).
- Layered snowfall with depth, and HUD reliability fixes.

## 0.6.0

- Surface, audio and configuration improvements; graphics compatibility fixes.

## 0.5.0

- Optional per-zone climate overrides (regional weather) and optional alerts when weather eases or clears.

## 0.4.x

- Graphics quality presets that apply live.
- Weather checkpoint saving moved off the render thread (no hitches).

## 0.3.x

- Weather persists across restarts (the current event and each area's wetness and snow).
- Customizable weather alert card.

## 0.1

- First release: occasional, zone-specific weather with procedural sound.
