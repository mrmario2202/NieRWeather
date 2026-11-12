// Windowless real HUD checks. Include implementation to inspect its private texture/cache and constants.
#include "../src/plugin/hud.cpp"
#include <stdexcept>
namespace nw { Config g_cfg; void Log(const char*, ...) {} }
static void Check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
static void Run(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    using namespace nw;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = 1920; td.Height = 1080; td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* target = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    Check(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &target)), "offscreen texture");
    HRESULT hr = dev->CreateRenderTargetView(target, nullptr, &rtv); target->Release();
    Check(SUCCEEDED(hr), "offscreen target");
    ctx->OMSetRenderTargets(1, &rtv, nullptr); rtv->Release();
    D3D11_VIEWPORT vp = {0, 0, 1920, 1080, 0, 1}; ctx->RSSetViewports(1, &vp);
    g_cfg = Config{};
    HudShow(L"CITY RUINS", L"Thunderstorm approaching.");
    HudDraw(dev, ctx, 1920, 1080, .35f, false);
    Check(H.srv && H.ph == 100 && H.pw >= 480 && H.pw <= 1152, "default panel geometry");
    Check(H.texW == 1920 && H.texH == 1080 && H.texScale == 1.f, "default cache");
    // Rapid hotkey choices replace the active card and restart its hold rather than queueing old modes.
    HudShow(L"CITY RUINS", L"Selected: Clear.");
    Check(H.t == 0 && H.pending && H.body == L"Selected: Clear.", "latest selection replaces active HUD message");
    HudDraw(dev, ctx, 1920, 1080, .35f, false);
    const UINT defaultW = H.pw;
    HudDraw(dev, ctx, 1920, 1080, 50.f, true);
    Check(HudActive() && H.t == .35f, "hidden timer pauses");
    HudDraw(dev, ctx, 1920, 1080, 5.5f, false);
    Check(HudActive(), "default hold survives until fade");
    HudDraw(dev, ctx, 1920, 1080, .61f, false);
    Check(!HudActive(), "default reveal hold fade expires");
    HudShow(L"CITY RUINS", L"Thunderstorm approaching.");
    g_cfg.announcementScale = 1.5f;
    HudDraw(dev, ctx, 1920, 1080, .35f, false);
    Check(H.ph == 150 && H.pw > defaultW && H.texScale == 1.5f, "live scale rebuilds card and fonts");
    HudDraw(dev, ctx, 640, 1080, 0, false);
    Check(H.texW == 640 && H.pw <= 640, "width-only resize rebuilds and caps texture");
    g_cfg.announcementX = g_cfg.announcementY = 1.f;
    HudDraw(dev, ctx, 640, 720, 0, false);
    Check(H.texH == 720 && H.ph == 100, "height resize rebuilds");
    D3D11_BUFFER_DESC bd = {}; H.cb->GetDesc(&bd);
    bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Buffer* read = nullptr;
    Check(SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &read)), "read constants buffer");
    ctx->CopyResource(read, H.cb);
    D3D11_MAPPED_SUBRESOURCE m = {};
    hr = ctx->Map(read, 0, D3D11_MAP_READ, 0, &m);
    if (FAILED(hr)) { read->Release(); Check(false, "read layout constants"); }
    const float* rect = (const float*)m.pData;
    const bool fits = rect[0] >= -1.f && rect[1] <= 1.f && rect[2] <= 1.00001f && rect[3] >= -1.00001f;
    const bool corner = fabsf(rect[2] - 1.f) < .00001f && fabsf(rect[3] + 1.f) < .00001f;
    ctx->Unmap(read, 0); read->Release();
    Check(fits && corner, "panel clamped inside lower-right screen corner");
    g_cfg.announcementDuration = 1.f;
    HudDraw(dev, ctx, 640, 720, 1.61f, false);
    Check(!HudActive(), "live shorter duration expires existing alert");
    g_cfg.announcementDuration = 20.f; g_cfg.announcementVolume = 0;
    HudShow(L"CITY RUINS", L"Thunderstorm approaching.");
    HudDraw(dev, ctx, 640, 720, 10.f, false);
    Check(HudActive(), "long duration and ring mute keep HUD visible");
    g_cfg.announcements = false;
    HudDraw(dev, ctx, 0, 0, 0, true);
    Check(!HudActive() && !H.pending && !H.srv, "disable clears visible HUD even hidden/without target");
    g_cfg.announcements = true;
    Check(!HudActive(), "re-enable does not resurrect alert");
    g_cfg.announcements = false; HudShow(L"CITY RUINS", L"Rain approaching.");
    Check(!HudActive(), "disabled does not queue alert");
    g_cfg.announcements = true; HudShow(L"CITY RUINS", L"Rain approaching.");
    g_cfg.announcements = false;
    Check(!HudActive() && !H.pending, "active query clears queued alert immediately");
}
int main() {
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return 1;
    int result = 0;
    try { Run(dev, ctx); puts("HUD options checks passed"); }
    catch (const std::exception& e) { fprintf(stderr, "HUD options check failed: %s\n", e.what()); result = 1; }
    nw::HudRelease(); ctx->ClearState(); ctx->Release(); dev->Release();
    return result;
}
