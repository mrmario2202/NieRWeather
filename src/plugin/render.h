// NieRWeather - D3D11 hooks and weather rendering.
#pragma once
#include "common.h"

namespace nw {

bool RenderInstallHooks();  // creates a dummy swapchain to find the DXGI vtable and hooks Present

}  // namespace nw
