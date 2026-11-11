// Exercise the real renderer's resource tracking against D3D11 WARP, without a game or window.
#include "../src/plugin/render.cpp"
#include <cstdlib>
using namespace nw;
static void check(bool ok, const char* text) { if (!ok) { fprintf(stderr, "FAIL: %s\n", text); exit(1); } }
static ULONG refs(IUnknown* p) { p->AddRef(); return p->Release(); }
static ID3D11Texture2D* texture(DXGI_FORMAT format, UINT bind) {
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = d.Height = 16; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = format; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = bind;
    ID3D11Texture2D* t = nullptr;
    check(SUCCEEDED(R.dev->CreateTexture2D(&d, nullptr, &t)), "create WARP fixture texture");
    return t;
}
int main() {
    HMODULE dll = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create = (decltype(&D3D11CreateDevice))GetProcAddress(dll, "D3D11CreateDevice");
    check(create != nullptr, "D3D11 available");
    D3D_FEATURE_LEVEL level;
    check(SUCCEEDED(create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &R.dev, &level, &R.ctx)), "create windowless WARP device");
    g_cfg.logFrameStructure = false;
    R.bbDesc.Width = R.bbDesc.Height = 16;
    auto* depth = texture(DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL);
    ULONG base = refs(depth);
    R.curDSV = depth; OnDraw();
    check(refs(depth) == base + 1, "counted depth retains one frame reference");
    R.curDSV = nullptr;
    depth->Release(); // game drops its ownership before EndFrame
    R.dsvCounts[0].draws = 51;
    EndFrame();
    check(R.depthTex == depth && !R.dsvCountN, "frame-end selection survives game release and drains tracking refs");
    R.backbuffer = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
    ID3D11DepthStencilView* dsv = nullptr;
    check(SUCCEEDED(R.dev->CreateDepthStencilView(R.depthTex, nullptr, &dsv)), "create fixture depth view");
    auto* linear = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    ID3D11RenderTargetView* rtv = nullptr;
    check(SUCCEEDED(R.dev->CreateRenderTargetView(linear, nullptr, &rtv)), "create linear fixture view");
    base = refs(linear);
    OnBind(1, &rtv, dsv);
    check(R.linCand == linear && refs(linear) == base + 1, "linear candidate owns a reference while pending");
    rtv->Release(); linear->Release(); // only the tracked candidate now keeps this alive
    R.linCandDraws = 51;
    EndFrame();
    check(R.linTex == linear && R.linSRV && !R.linCand, "linear selection survives game release and clears candidate");
    auto* replacement = texture(DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL);
    ChooseDepth(replacement); replacement->Release();
    check(!R.linTex && !R.linSRV && !R.linCand, "new scene depth invalidates old linear generation");
    // Rejected candidates and resize cleanup must release their temporary ownership too.
    auto* shortLived = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET);
    base = refs(shortLived); R.linCand = shortLived; shortLived->AddRef(); R.linCandDraws = 1;
    EndFrame(); check(!R.linCand && refs(shortLived) == base, "below-threshold candidate is released");
    R.curDSV = shortLived; OnDraw(); R.curDSV = nullptr;
    check(refs(shortLived) == base + 1, "resize fixture is retained");
    ReleaseSizeDependent();
    check(!R.dsvCountN && !R.linCand && refs(shortLived) == base, "resize drains all tracked references");
    shortLived->Release(); dsv->Release(); SafeRelease(R.ctx); SafeRelease(R.dev);
    puts("PASS: WARP depth/linear lifetime, replacement invalidation, rejection and resize cleanup");
}
