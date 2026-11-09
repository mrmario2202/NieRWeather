/* NieRWeather - COM vtable slot indices taken from the SDK headers (C interface structs). */
#define COBJMACROS
#define CINTERFACE
#include <stddef.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#define IDX(T, m) (int)(offsetof(T##Vtbl, m) / sizeof(void*))

int nw_vt_swapchain_present(void) { return IDX(IDXGISwapChain1, Present); }
int nw_vt_swapchain_present1(void) { return IDX(IDXGISwapChain1, Present1); }
int nw_vt_swapchain_resizebuffers(void) { return IDX(IDXGISwapChain1, ResizeBuffers); }
int nw_vt_ctx_draw(void) { return IDX(ID3D11DeviceContext, Draw); }
int nw_vt_ctx_drawindexed(void) { return IDX(ID3D11DeviceContext, DrawIndexed); }
int nw_vt_ctx_drawinstanced(void) { return IDX(ID3D11DeviceContext, DrawInstanced); }
int nw_vt_ctx_drawindexedinstanced(void) { return IDX(ID3D11DeviceContext, DrawIndexedInstanced); }
int nw_vt_ctx_omsetrendertargets(void) { return IDX(ID3D11DeviceContext, OMSetRenderTargets); }
int nw_vt_ctx_omsetrtuav(void) { return IDX(ID3D11DeviceContext, OMSetRenderTargetsAndUnorderedAccessViews); }
