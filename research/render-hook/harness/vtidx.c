/* Computes COM vtable slot indices from the C interface declarations (CINTERFACE), so the
   plugin's hard-coded indices can be validated against the SDK headers instead of memory. */
#define CINTERFACE
#define COBJMACROS
#include <stddef.h>
#include <d3d11.h>
#include <dxgi1_4.h>

#define IDX(T, m) ((int)(offsetof(T, m) / sizeof(void *)))

typedef struct { const char *name; int index; } vt_entry;

static const vt_entry g_entries[] = {
    { "IDXGISwapChain::Present",                     IDX(IDXGISwapChainVtbl, Present) },
    { "IDXGISwapChain::ResizeBuffers",               IDX(IDXGISwapChainVtbl, ResizeBuffers) },
    { "IDXGISwapChain::SetFullscreenState",          IDX(IDXGISwapChainVtbl, SetFullscreenState) },
    { "IDXGISwapChain1::Present1",                   IDX(IDXGISwapChain1Vtbl, Present1) },
    { "IDXGISwapChain3::ResizeBuffers1",             IDX(IDXGISwapChain3Vtbl, ResizeBuffers1) },
    { "IDXGISwapChain3::SetColorSpace1",             IDX(IDXGISwapChain3Vtbl, SetColorSpace1) },
    { "ID3D11Device::CreateBuffer",                  IDX(ID3D11DeviceVtbl, CreateBuffer) },
    { "ID3D11Device::CreateTexture2D",               IDX(ID3D11DeviceVtbl, CreateTexture2D) },
    { "ID3D11Device::CreateVertexShader",            IDX(ID3D11DeviceVtbl, CreateVertexShader) },
    { "ID3D11Device::CreatePixelShader",             IDX(ID3D11DeviceVtbl, CreatePixelShader) },
    { "ID3D11DeviceContext::VSSetConstantBuffers",   IDX(ID3D11DeviceContextVtbl, VSSetConstantBuffers) },
    { "ID3D11DeviceContext::PSSetShaderResources",   IDX(ID3D11DeviceContextVtbl, PSSetShaderResources) },
    { "ID3D11DeviceContext::PSSetShader",            IDX(ID3D11DeviceContextVtbl, PSSetShader) },
    { "ID3D11DeviceContext::VSSetShader",            IDX(ID3D11DeviceContextVtbl, VSSetShader) },
    { "ID3D11DeviceContext::DrawIndexed",            IDX(ID3D11DeviceContextVtbl, DrawIndexed) },
    { "ID3D11DeviceContext::Draw",                   IDX(ID3D11DeviceContextVtbl, Draw) },
    { "ID3D11DeviceContext::Map",                    IDX(ID3D11DeviceContextVtbl, Map) },
    { "ID3D11DeviceContext::Unmap",                  IDX(ID3D11DeviceContextVtbl, Unmap) },
    { "ID3D11DeviceContext::PSSetConstantBuffers",   IDX(ID3D11DeviceContextVtbl, PSSetConstantBuffers) },
    { "ID3D11DeviceContext::DrawIndexedInstanced",   IDX(ID3D11DeviceContextVtbl, DrawIndexedInstanced) },
    { "ID3D11DeviceContext::DrawInstanced",          IDX(ID3D11DeviceContextVtbl, DrawInstanced) },
    { "ID3D11DeviceContext::OMSetRenderTargets",     IDX(ID3D11DeviceContextVtbl, OMSetRenderTargets) },
    { "ID3D11DeviceContext::DrawIndexedInstancedIndirect", IDX(ID3D11DeviceContextVtbl, DrawIndexedInstancedIndirect) },
    { "ID3D11DeviceContext::Dispatch",               IDX(ID3D11DeviceContextVtbl, Dispatch) },
    { "ID3D11DeviceContext::CopyResource",           IDX(ID3D11DeviceContextVtbl, CopyResource) },
    { "ID3D11DeviceContext::UpdateSubresource",      IDX(ID3D11DeviceContextVtbl, UpdateSubresource) },
    { "ID3D11DeviceContext::ClearRenderTargetView",  IDX(ID3D11DeviceContextVtbl, ClearRenderTargetView) },
    { "ID3D11DeviceContext::ClearDepthStencilView",  IDX(ID3D11DeviceContextVtbl, ClearDepthStencilView) },
    { "ID3D11DeviceContext::ExecuteCommandList",     IDX(ID3D11DeviceContextVtbl, ExecuteCommandList) },
    { "ID3D11DeviceContext::CSSetShader",            IDX(ID3D11DeviceContextVtbl, CSSetShader) },
    { "ID3D11DeviceContext::ClearState",             IDX(ID3D11DeviceContextVtbl, ClearState) },
};

int vt_count(void) { return (int)(sizeof g_entries / sizeof g_entries[0]); }
const char *vt_name(int i) { return g_entries[i].name; }
int vt_index(int i) { return g_entries[i].index; }
