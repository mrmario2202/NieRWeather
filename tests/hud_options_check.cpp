// Windowless real HUD checks. Include implementation to inspect its private texture/cache and constants.
#include "../src/plugin/hud.cpp"
#include <stdexcept>
namespace nw { Config g_cfg; void Log(const char*, ...) {} }
static void Check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
// Save actual GPU texture pixels and count dark body glyphs below the first line.
static UINT SavePanel(ID3D11Device* dev, ID3D11DeviceContext* ctx, const wchar_t* name, UINT below) {
    using namespace nw;
    D3D11_TEXTURE2D_DESC desc={}; H.tex->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* read=nullptr;
    Check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&read)), "capture panel texture");
    ctx->CopyResource(read,H.tex);
    D3D11_MAPPED_SUBRESOURCE mapped={};
    HRESULT hr=ctx->Map(read,0,D3D11_MAP_READ,0,&mapped);
    if(FAILED(hr)){read->Release(); Check(false,"read rendered card pixels");}
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr,exe,MAX_PATH);
    std::wstring path(exe); path=path.substr(0,path.find_last_of(L"\\/")+1)+name;
    FILE* f=_wfopen(path.c_str(),L"wb");
    if(!f){ctx->Unmap(read,0);read->Release();Check(false,"write card evidence");}
    BITMAPFILEHEADER fh={}; BITMAPINFOHEADER ih={};
    fh.bfType=0x4d42; fh.bfOffBits=sizeof(fh)+sizeof(ih); fh.bfSize=fh.bfOffBits+desc.Width*desc.Height*4;
    ih.biSize=sizeof(ih);ih.biWidth=desc.Width;ih.biHeight=-(LONG)desc.Height;
    ih.biPlanes=1;ih.biBitCount=32;ih.biCompression=BI_RGB;
    bool ok=fwrite(&fh,sizeof(fh),1,f)==1 && fwrite(&ih,sizeof(ih),1,f)==1;
    UINT ink=0;
    for(UINT y=0;y<desc.Height;++y){
        const auto* row=(const unsigned char*)mapped.pData+y*mapped.RowPitch;
        ok=ok && fwrite(row,desc.Width*4,1,f)==1;
        if(y>=below && y+16<desc.Height) for(UINT x=26;x+12<desc.Width;++x)
            if(row[x*4]<108 && row[x*4+1]<108 && row[x*4+2]<108) ++ink;
    }
    ok=fclose(f)==0 && ok; ctx->Unmap(read,0);read->Release();
    Check(ok,"save complete card evidence");return ink;
}
static void Run(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    using namespace nw;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = 1920; td.Height = 1080; td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* target = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    Check(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &target)), "offscreen texture");
    ID3D11Texture2D* targetKeep = target; targetKeep->AddRef();
    HRESULT hr = dev->CreateRenderTargetView(target, nullptr, &rtv); target->Release();
    Check(SUCCEEDED(hr), "offscreen target");
    ctx->OMSetRenderTargets(1, &rtv, nullptr); rtv->Release();
    D3D11_VIEWPORT vp = {0, 0, 1920, 1080, 0, 1}; ctx->RSSetViewports(1, &vp);
    g_cfg = Config{};
    HudShow(L"CITY RUINS", L"Thunderstorm approaching.");
    HudDraw(dev, ctx, 1920, 1080, .35f, false);
    Check(H.srv && H.ph == 100 && H.pw >= 480 && H.pw <= 1152, "default panel geometry");
    {   // Output colour: card paper must sit near the game's own UI level (measured ~125-130/255 luminance live), not full white.
        D3D11_TEXTURE2D_DESC sd = {}; targetKeep->GetDesc(&sd);
        sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Texture2D* st = nullptr; Check(SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &st)), "card output staging");
        ctx->CopyResource(st, targetKeep);
        D3D11_MAPPED_SUBRESOURCE mp = {}; Check(SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &mp)), "map card output");
        // Mean over a flat paper area (right of the text, below the rule): the grid darkens individual pixels only.
        const UINT cx0 = (UINT)(g_cfg.announcementX * 1920), cy0 = (UINT)(g_cfg.announcementY * 1080);
        const int rx0 = (int)H.pw - 200, rx1 = (int)H.pw - 30, ry0 = 46, ry1 = (int)H.ph - 18;
        double sum[3] = {0, 0, 0}, colMean[200] = {}, rowMean[100] = {};
        for (int y = ry0; y < ry1; ++y)
            for (int x = rx0; x < rx1; ++x) {
                const unsigned char* q = (const unsigned char*)mp.pData + (cy0 + y) * mp.RowPitch + (cx0 + x) * 4;
                for (int k = 0; k < 3; ++k) sum[k] += q[k];
                colMean[x - rx0] += q[1]; rowMean[y - ry0] += q[1];
            }
        const double n = (double)(rx1 - rx0) * (ry1 - ry0);
        const int cr = (int)(sum[0] / n + .5), cg = (int)(sum[1] / n + .5), cb = (int)(sum[2] / n + .5);
        // Grid present at the expected pitch: columns inside a gutter are darker than the cell columns, and the number
        // of gutter runs across the strip equals strip width / pitch.
        const float gp = HudGridPitch(1080);
        double inD = 0, outD = 0; int nIn = 0, nOut = 0, runs = 0; bool prev = false;
        for (int x = rx0; x < rx1; ++x) {
            const float cov = HudGridGutter((float)x, gp);
            const double v = colMean[x - rx0] / (ry1 - ry0);
            if (cov >= 1.f) { inD += v; ++nIn; } else if (cov <= 0.f) { outD += v; ++nOut; }
            const bool dark = cov > .5f; if (dark && !prev) ++runs; prev = dark;
        }
        double inR = 0, outR = 0; int nInR = 0, nOutR = 0;
        for (int y = ry0; y < ry1; ++y) {
            const float cov = HudGridGutter((float)y, gp), v = (float)(rowMean[y - ry0] / (rx1 - rx0));
            if (cov >= 1.f) { inR += v; ++nInR; } else if (cov <= 0.f) { outR += v; ++nOutR; }
        }
        Check(nIn > 10 && nOut > 10 && nInR > 2 && nOutR > 2, "grid sampling regions");
        Check(outD / nOut - inD / nIn > 1.0 && outD / nOut - inD / nIn < 8, "menu grid: vertical gutters darker than cells by the expected amount");
        Check(outR / nOutR - inR / nInR > 1.0 && outR / nOutR - inR / nInR < 8, "menu grid: horizontal gutters darker than cells");
        Check(abs(runs - (int)((rx1 - rx0) / gp)) <= 1, "menu grid has the expected pitch");
        const double lum = 0.2126 * cr + 0.7152 * cg + 0.0722 * cb;
        ctx->Unmap(st, 0); st->Release(); targetKeep->Release();
        // Pause-menu page measured live on screen: about (133,133,125). Per-channel tolerance catches a yellow/tan tint.
        Check(abs(cr - 133) <= 6 && abs(cg - 133) <= 6 && abs(cb - 125) <= 6, "card background colour matches the pause-menu page (no tint)");
        Check(lum > 95 && lum < 140, "card background luminance matches the game's native panel level (not full bright)");
    }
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
    // A narrow card must retain long message text on multiple rendered lines.
    g_cfg.announcementScale=1.f;
    HudShow(L"DESERT ZONE",L"Snowfall has ended. Snow cover may remain.");
    HudDraw(dev,ctx,400,720,0,false);
    Check(H.ph>67 && H.ph<=147 && H.pw<=240,"narrow alert grows within bounded screen budget");
    Check(SavePanel(dev,ctx,L"hud_wrapped.bmp",51)>10,"second body line contains actual rendered glyphs");
    HudShow(L"DESERT ZONE",L"Selected: Clear.");
    HudDraw(dev,ctx,640,720,0,false);
    Check(H.ph==67,"short replacement shrinks back to compact card");
    SavePanel(dev,ctx,L"hud_compact.bmp",51);
    g_cfg.announcementScale=1.5f;
    HudShow(L"FLOODED CITY",L"Thunderstorm approaching. Lightning activity confirmed.");
    HudDraw(dev,ctx,640,720,0,false);
    Check(H.ph>100 && H.ph<=220 && H.pw<=576,"large-font long alert wraps instead of truncating");
    Check(SavePanel(dev,ctx,L"hud_large_wrapped.bmp",75)>10,"large-font second line rendered");
    g_cfg.announcementDuration = 1.f;
    HudDraw(dev, ctx, 640, 720, 1.96f, false);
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
    // C2: a card whose pipeline failed must not stay "active" forever.
    g_cfg = Config{}; HudRelease();
    HudShow(L"CITY RUINS", L"Rain approaching.");
    H.failed = true;
    HudDraw(dev, ctx, 640, 720, .1f, false);
    Check(!HudActive(), "failed pipeline does not leave a stale active card");
    HudRelease(); Check(!H.failed, "release (new device) clears sticky failure");
    // C2: device change without HudRelease must not reuse the old device's objects.
    HudShow(L"CITY RUINS", L"Rain approaching.");
    HudDraw(dev, ctx, 640, 720, .1f, false);
    Check(H.vs != nullptr, "pipeline built on first device");
    ID3D11Device* dev2 = nullptr; ID3D11DeviceContext* ctx2 = nullptr;
    Check(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev2, nullptr, &ctx2)), "second device");
    HudDraw(dev2, ctx2, 640, 720, .1f, false);
    ID3D11Device* owner = nullptr; H.vs->GetDevice(&owner);
    bool moved = owner == dev2; owner->Release();
    HudRelease(); ctx2->ClearState(); ctx2->Release(); dev2->Release();
    Check(moved, "device change rebuilds pipeline and card on the new device");
    // Rapid repeated shows must not accumulate textures: each show drops the old card.
    HudShow(L"A", L"one"); HudDraw(dev, ctx, 640, 720, .1f, false);
    HudShow(L"B", L"two"); HudShow(L"C", L"three");
    Check(!H.srv && !H.tex && H.body == L"three" && H.t == 0, "newest show wins and drops old texture");
    HudShow(nullptr, nullptr); HudDraw(dev, ctx, 640, 720, 0, false);
    Check(H.srv && H.ph >= 67, "empty text still draws a card");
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
