// NieRWeather - weather alert panel drawn over the game's HUD.
#pragma once
#include "common.h"
#include <d3d11.h>

namespace nw {

// Queue an alert: place like L"CITY RUINS", body like L"Thunderstorm approaching." (render thread)
void HudShow(const wchar_t* place, const wchar_t* body);
bool HudActive(); // also clears queued/visible alerts when Announcements is disabled
// Draws the panel into the bound render target (w x h). The caller saves/restores pipeline state and binds the
// target and viewport. hidden: menus / cutscenes - the panel waits and its timer stops.
// Live config controls scale, screen-fraction position and hold time; disabling clears even hidden alerts.
void HudDraw(ID3D11Device* dev, ID3D11DeviceContext* ctx, UINT w, UINT h, float dt, bool hidden);
void HudRelease();   // device resources (recreated on demand)

}  // namespace nw
