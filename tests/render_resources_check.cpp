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
    float elapsed = -1;
    check(TrackReflectionHistory({0,0,0},Zone_CityRuins,100,&elapsed) && elapsed==0, "first reflection view resets cache");
    for(int x=1;x<=30;++x)
        check(!TrackReflectionHistory({(float)x,0,0},Zone_CityRuins,100+x,&elapsed), "small camera steps stay in cache radius");
    check(TrackReflectionHistory({31,0,0},Zone_CityRuins,131,&elapsed), "walking beyond cache origin resets despite tiny frame step");
    check(!TrackReflectionHistory({31,0,0},Zone_CityRuins,132,&elapsed) && elapsed==1, "elapsed cache time recorded");
    check(TrackReflectionHistory({31,0,0},Zone_Desert,133,&elapsed), "zone change clears history");
    check(!TrackReflectionHistory({60,0,0},Zone_Desert,134,&elapsed), "camera remains within anchor radius");
    check(TrackReflectionHistory({2,0,0},Zone_Desert,135,&elapsed), "large jump across anchor still clears history");
    check(TrackReflectionHistory({2,0,0},Zone_Desert,200,&elapsed), "long pause or unused cache is discarded");
    R.envWasActive=false;
    check(TrackReflectionHistory({2,0,0},Zone_Desert,201,&elapsed), "re-enabling cache starts fresh");
    check(TrackReflectionHistory({2,0,0},Zone_Desert,199,&elapsed), "backwards clock resets safely");
    check(TrackReflectionHistory({NAN,0,0},Zone_Desert,202,&elapsed) && !R.envWasActive, "invalid origin cannot poison cache tracking");
    R.bbDesc.Width = 1920; R.bbDesc.Height = 1080;
    check(SceneSized(960,540) && SceneSized(3840,2160), "internal half and double resolution qualify");
    check(!SceneSized(1024,1024) && !SceneSized(640,360) && !SceneSized(8000,4500), "shadow and out-of-range buffers rejected");
    // Use an actual half-resolution scene below, including frame-end selection and linear depth.
    R.bbDesc.Width = R.bbDesc.Height = 32;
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
    R.envWasActive = true;
    ReleaseSizeDependent();
    check(!R.dsvCountN && !R.linCand && refs(shortLived) == base && !R.envWasActive, "resize drains tracking and invalidates reflection history");
    shortLived->Release(); dsv->Release();
    // A graphics mod/game can leave an append UAV beside its colour target.
    // Restoring eight RTV slots must not silently unbind that UAV or reset its counter.
    auto* colour = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
    ID3D11RenderTargetView* colourView = nullptr;
    check(SUCCEEDED(R.dev->CreateRenderTargetView(colour, nullptr, &colourView)), "create state fixture RTV");
    D3D11_BUFFER_DESC bd = {}; bd.ByteWidth = 64; bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS; bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; bd.StructureByteStride = 4;
    ID3D11Buffer* append = nullptr; check(SUCCEEDED(R.dev->CreateBuffer(&bd, nullptr, &append)), "create append buffer");
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.Format = DXGI_FORMAT_UNKNOWN; ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = 16; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_APPEND;
    ID3D11UnorderedAccessView* uav = nullptr;
    check(SUCCEEDED(R.dev->CreateUnorderedAccessView(append, &ud, &uav)), "create append UAV");
    UINT initial = 7;
    R.ctx->OMSetRenderTargetsAndUnorderedAccessViews(1, &colourView, nullptr, 1, 1, &uav, &initial);
    oOMSetRT = [](ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* views, ID3D11DepthStencilView* depth) -> void {
        c->OMSetRenderTargets(n, views, depth);
    };
    StateBackup backup; backup.Save(R.ctx);
    R.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    backup.Restore(R.ctx);
    ID3D11UnorderedAccessView* restored = nullptr;
    R.ctx->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 1, 1, &restored);
    check(restored == uav, "state restore retains output-merger UAV binding");
    SafeRelease(restored);
    bd.ByteWidth = 16; bd.BindFlags = bd.MiscFlags = bd.StructureByteStride = 0;
    ID3D11Buffer* counter = nullptr;
    check(SUCCEEDED(R.dev->CreateBuffer(&bd, nullptr, &counter)), "create counter copy");
    R.ctx->CopyStructureCount(counter, 0, uav);
    bd.Usage = D3D11_USAGE_STAGING; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Buffer* readback = nullptr;
    check(SUCCEEDED(R.dev->CreateBuffer(&bd, nullptr, &readback)), "create counter readback");
    R.ctx->CopyResource(readback, counter);
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(SUCCEEDED(R.ctx->Map(readback, 0, D3D11_MAP_READ, 0, &mapped)), "map counter");
    check(*(const UINT*)mapped.pData == 7, "state restore preserves append counter");
    R.ctx->Unmap(readback, 0); R.ctx->ClearState();
    readback->Release(); counter->Release(); uav->Release(); append->Release(); colourView->Release(); colour->Release();
    SafeRelease(R.ctx); SafeRelease(R.dev);
    puts("PASS: WARP resource lifetime, resize/replacement cleanup, OM UAV binding and append counter");
}
