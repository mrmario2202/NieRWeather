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
        const int rx0 = (int)H.pw - 150, rx1 = (int)H.pw - 30, ry0 = 46, ry1 = (int)H.ph - 18;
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

// ---- Resolution matrix: render the real card at many screen sizes/scales, save PNGs, assert layout and grid ----
#include <direct.h>
#include <cstdint>
#include <algorithm>
static std::wstring ExeDir() { wchar_t e[MAX_PATH]; GetModuleFileNameW(nullptr, e, MAX_PATH); std::wstring p(e); return p.substr(0, p.find_last_of(L"\\/") + 1); }
static uint32_t Crc32(const unsigned char* d, size_t n, uint32_t c = 0) {
    static uint32_t t[256]; static bool init = false;
    if (!init) { for (uint32_t i = 0; i < 256; ++i) { uint32_t v = i; for (int k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; t[i] = v; } init = true; }
    c = ~c; for (size_t i = 0; i < n; ++i) c = t[(c ^ d[i]) & 255] ^ (c >> 8); return ~c;
}
// Minimal PNG writer (stored deflate); rgb is w*h*3 bytes, scaled by nearest neighbour `up` times.
static bool WritePng(const std::wstring& path, const std::vector<unsigned char>& rgb, int w, int h, int up) {
    const int W = w * up, H2 = h * up;
    std::vector<unsigned char> raw; raw.reserve((size_t)(W * 3 + 1) * H2);
    for (int y = 0; y < H2; ++y) { raw.push_back(0); for (int x = 0; x < W; ++x) { const unsigned char* q = &rgb[((size_t)(y / up) * w + x / up) * 3]; raw.insert(raw.end(), q, q + 3); } }
    std::vector<unsigned char> z = {0x78, 0x01}; uint32_t a = 1, b = 0;
    for (unsigned char c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (size_t o = 0; o < raw.size(); o += 65535) {
        const size_t n = std::min<size_t>(65535, raw.size() - o); const bool last = o + n >= raw.size();
        z.push_back(last ? 1 : 0); z.push_back(n & 255); z.push_back(n >> 8); z.push_back(~n & 255); z.push_back((~n >> 8) & 255);
        z.insert(z.end(), raw.begin() + o, raw.begin() + o + n);
    }
    uint32_t ad = (b << 16) | a; for (int i = 3; i >= 0; --i) z.push_back((ad >> (8 * i)) & 255);
    FILE* f = _wfopen(path.c_str(), L"wb"); if (!f) return false;
    auto be = [](uint32_t v) { return std::vector<unsigned char>{(unsigned char)(v >> 24), (unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v}; };
    auto chunk = [&](const char* type, const std::vector<unsigned char>& d) {
        std::vector<unsigned char> body(type, type + 4); body.insert(body.end(), d.begin(), d.end());
        auto l = be((uint32_t)d.size()); fwrite(l.data(), 1, 4, f); fwrite(body.data(), 1, body.size(), f);
        auto c = be(Crc32(body.data(), body.size())); fwrite(c.data(), 1, 4, f);
    };
    const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10}; fwrite(sig, 1, 8, f);
    std::vector<unsigned char> ihdr; for (uint32_t v : {(uint32_t)W, (uint32_t)H2}) { auto q = be(v); ihdr.insert(ihdr.end(), q.begin(), q.end()); }
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk("IHDR", ihdr); chunk("IDAT", z); chunk("IEND", {});
    return fclose(f) == 0;
}
static std::vector<uint32_t> ReadTex(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* src, UINT& w, UINT& h) {
    D3D11_TEXTURE2D_DESC d = {}; src->GetDesc(&d); w = d.Width; h = d.Height;
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* st = nullptr; Check(SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &st)), "staging");
    ctx->CopyResource(st, src);
    D3D11_MAPPED_SUBRESOURCE m = {}; Check(SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)), "map staging");
    std::vector<uint32_t> v((size_t)w * h);
    for (UINT y = 0; y < h; ++y) memcpy(&v[(size_t)y * w], (const unsigned char*)m.pData + (size_t)y * m.RowPitch, w * 4);
    ctx->Unmap(st, 0); st->Release(); return v;
}
static int Ch(uint32_t c, int k) { return (c >> (8 * k)) & 255; }   // byte k of the little-endian pixel
// Pure-function grid analysis over 60 periods: gutter clusters of nonzero coverage.
struct GridStats { int n = 0; double minMass = 1e9, maxMass = 0, minPeak = 1e9, maxPeak = 0, minGap = 1e9, maxGap = 0; };
static GridStats GridAnalysis(UINT screenH) {
    using namespace nw; GridStats g; const float gp = HudGridPitch(screenH); const int N = (int)(gp * 60);
    double prevC = -1;
    for (int x = 0; x < N;) {
        if (HudGridGutter((float)x, gp) <= 0.f) { ++x; continue; }
        double mass = 0, cen = 0, peak = 0; int x0 = x;
        for (; x < N && HudGridGutter((float)x, gp) > 0.f; ++x) { const double c = HudGridGutter((float)x, gp); mass += c; cen += c * (x + .5); peak = std::max(peak, c); }
        if (x0 == 0 || x >= N) continue;   // partial clusters at the strip ends
        cen /= mass; ++g.n;
        g.minMass = std::min(g.minMass, mass); g.maxMass = std::max(g.maxMass, mass);
        g.minPeak = std::min(g.minPeak, peak); g.maxPeak = std::max(g.maxPeak, peak);
        if (prevC >= 0) { g.minGap = std::min(g.minGap, cen - prevC); g.maxGap = std::max(g.maxGap, cen - prevC); }
        prevC = cen;
    }
    return g;
}
static void RunResolutions(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    using namespace nw;
    const std::wstring dir = ExeDir(), outDir = dir + L"hud_res\\", fixDir = dir + L"..\\tests\\fixtures\\";
    _wmkdir(outDir.c_str());
    struct Res { UINT w, h; } const res[] = {{1280, 720}, {1920, 1080}, {2048, 1280}, {2560, 1440}, {3840, 2160}, {3440, 1440}, {1280, 1024}};
    const wchar_t* shortMsg = L"Thunderstorm approaching.";
    const wchar_t* longMsg = L"Thunderstorm approaching. Lightning activity confirmed. Flooding is likely across low-lying streets and the old subway entrance; stay clear of metal structures until the storm passes.";
    struct Msg { const wchar_t* tag; const wchar_t* place; const wchar_t* body; } const msgs[] = {
        {L"short", L"CITY RUINS", shortMsg}, {L"long", L"CITY RUINS", longMsg},
        {L"zone", L"RESISTANCE CAMP", shortMsg},   // longest zone name
        {L"hdrstress", L"THE VERY LONG FLOODED INDUSTRIAL DISTRICT OF THE OLD WESTERN COAST REGION AND THE SUNKEN HARBOUR BEYOND THE SEAWALL", shortMsg}};
    struct Sc { const wchar_t* tag; float v; } const scs[] = {{L"min", .65f}, {L"def", 1.f}, {L"max", 1.5f}};
    int cases = 0; const bool wroteFix = getenv("HUD_WRITE_FIXTURE") != nullptr;
    for (const Res& r : res) for (const Msg& m : msgs) for (const Sc& sc : scs) {
        if (wroteFix && r.w != 2048) continue;   // HUD_WRITE_FIXTURE=1 only (re)captures the 2048x1280 references
        g_cfg = Config{}; g_cfg.announcementScale = sc.v;
        D3D11_TEXTURE2D_DESC td = {}; td.Width = r.w; td.Height = r.h; td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D* rt = nullptr; ID3D11RenderTargetView* rtv = nullptr;
        Check(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &rt)) && SUCCEEDED(dev->CreateRenderTargetView(rt, nullptr, &rtv)), "matrix target");
        const float bg[4] = {.16f, .2f, .24f, 1.f}; ctx->ClearRenderTargetView(rtv, bg);
        ctx->OMSetRenderTargets(1, &rtv, nullptr); rtv->Release();
        D3D11_VIEWPORT vp = {0, 0, (float)r.w, (float)r.h, 0, 1}; ctx->RSSetViewports(1, &vp);
        HudShow(m.place, m.body); HudDraw(dev, ctx, r.w, r.h, .35f, false);
        char what[160]; snprintf(what, sizeof what, "%ux%u %ls scale %ls", r.w, r.h, m.tag, sc.tag);
        auto fail = [&](const char* why) { char b[320]; snprintf(b, sizeof b, "%s: %s", what, why); throw std::runtime_error(b); };
        if (!H.srv) fail("no card");
        const int pw = (int)H.pw, ph = (int)H.ph;
        const float s = r.h / 1080.f * sc.v; auto S = [&](float v) { return (int)(v * s + .5f); };
        const int edge = s > 1.4f ? 2 : 1;
        // placement: read the constants the shader gets
        D3D11_BUFFER_DESC bd = {}; H.cb->GetDesc(&bd); bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Buffer* rb = nullptr; Check(SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &rb)), "cb staging"); ctx->CopyResource(rb, H.cb);
        D3D11_MAPPED_SUBRESOURCE mp = {}; Check(SUCCEEDED(ctx->Map(rb, 0, D3D11_MAP_READ, 0, &mp)), "map cb");
        float rc[8]; memcpy(rc, mp.pData, sizeof rc); ctx->Unmap(rb, 0); rb->Release();
        const int px = (int)((rc[0] + 1.f) / 2.f * r.w + .5f), py = (int)((1.f - rc[1]) / 2.f * r.h + .5f);
        if (px < 0 || py < 0 || px + pw > (int)r.w || py + ph > (int)r.h) fail("card outside the screen");
        const int wantX = (int)fminf(g_cfg.announcementX * r.w, (float)(r.w - pw)), wantY = (int)fminf(g_cfg.announcementY * r.h, (float)(r.h - ph));
        if (abs(px - wantX) > 1 || abs(py - wantY) > 1) fail("card not at the configured margins");
        if (pw > (int)(r.w * fminf(1.f, .6f * sc.v)) + 1) fail("card wider than the width budget");
        UINT tw, th; std::vector<uint32_t> tex = ReadTex(dev, ctx, H.tex, tw, th);
        if ((int)tw != pw || (int)th != ph) fail("texture size differs from card size");
        // composite crop (what the player sees), with a margin of background around it
        UINT cw, chh; std::vector<uint32_t> scr = ReadTex(dev, ctx, rt, cw, chh);
        const int pad = 6, ox = std::max(0, px - pad), oy = std::max(0, py - pad), ex = std::min((int)r.w, px + pw + pad), ey = std::min((int)r.h, py + ph + pad);
        std::vector<unsigned char> rgb; rgb.reserve((size_t)(ex - ox) * (ey - oy) * 3);
        for (int y = oy; y < ey; ++y) for (int x = ox; x < ex; ++x) { uint32_t c = scr[(size_t)y * r.w + x]; rgb.push_back(Ch(c, 0)); rgb.push_back(Ch(c, 1)); rgb.push_back(Ch(c, 2)); }   // RGBA bytes
        wchar_t nm[300]; swprintf(nm, 300, L"%ls%ux%u_%ls_%ls.png", outDir.c_str(), r.w, r.h, m.tag, sc.tag);
        Check(WritePng(nm, rgb, ex - ox, ey - oy, 1), "save PNG");
        // ---- layout: nothing dark where only paper / decoration may be (texture bytes: B,G,R,A) ----
        auto ink = [&](int x, int y) { const uint32_t c = tex[(size_t)y * pw + x]; return Ch(c, 0) < 150 && Ch(c, 1) < 150 && Ch(c, 2) < 150; };
        auto inkIn = [&](int x0, int y0, int x1, int y1) { int n = 0; for (int y = std::max(0, y0); y < std::min(ph, y1); ++y) for (int x = std::max(0, x0); x < std::min(pw, x1); ++x) n += ink(x, y); return n; };
        if (inkIn(pw - S(11), edge, pw - edge, ph - edge)) fail("text reaches the right margin/frame");
        if (inkIn(S(15), edge, S(25), ph - edge)) fail("ink in the gap beside the accent bar");
        if (inkIn(edge, edge, S(10), ph - edge)) fail("ink between frame and accent bar");
        if (inkIn(S(15), ph - S(15), pw - S(11), ph - edge)) fail("text overlaps the bottom ornament/frame");
        if (inkIn(S(15), edge, pw - S(11), S(9))) fail("text overlaps the top frame");
        if (inkIn(S(15), S(38), pw - S(11), S(38) + edge)) fail("text crosses the rule");
        if (inkIn(S(26), S(38) + edge, pw - S(11), S(43))) fail("body text above its box (touches the rule)");
        if (inkIn(S(15), S(37), pw - S(11), S(38))) fail("header descends onto the rule");
        { const uint32_t c = tex[(size_t)(ph / 2) * pw + S(12)]; if (abs(Ch(c, 1) - 116) > 6) fail("accent bar damaged"); }
        double paper = 0; int np = 0;
        for (int y = S(46); y < ph - S(18); ++y) for (int x = pw - S(10); x < pw - S(3); ++x) { paper += Ch(tex[(size_t)y * pw + x], 1); ++np; }
        paper /= np;
        auto rowMean = [&](int y, int x0, int x1) { double a = 0; for (int x = x0; x < x1; ++x) a += Ch(tex[(size_t)y * pw + x], 1); return a / (x1 - x0); };
        auto colMean = [&](int x, int y0, int y1) { double a = 0; for (int y = y0; y < y1; ++y) a += Ch(tex[(size_t)y * pw + x], 1); return a / (y1 - y0); };
        if (paper - rowMean(0, S(30), pw - S(30)) < 30 || paper - rowMean(ph - 1, S(30), pw - S(30)) < 30 ||
            paper - colMean(0, S(30), ph - S(30)) < 30 || paper - colMean(pw - 1, S(30), ph - S(30)) < 30) fail("hairline frame not visible against paper");
        if (paper - rowMean(S(38), S(30), pw - S(30)) < 20) fail("rule not visible");
        // paper colour (composite, with the shader gain) unchanged; right-margin pixels follow the baked grid
        { double cs[3] = {}; int n = 0; const float gp = HudGridPitch(r.h); int bad = 0;
          for (int y = S(46); y < ph - S(18); ++y) for (int x = pw - S(10); x < pw - S(3); ++x) {
              const uint32_t c = scr[(size_t)(py + y) * r.w + px + x]; cs[0] += Ch(c, 0); cs[1] += Ch(c, 1); cs[2] += Ch(c, 2); ++n;
              const float mm = 1.f - kHudGridDepth * fmaxf(HudGridGutter((float)x, gp), HudGridGutter((float)y, gp)); const uint32_t t = tex[(size_t)y * pw + x];
              if (abs(Ch(t, 2) - (int)(208 * mm + .5f)) > 1 || abs(Ch(t, 0) - (int)(195 * mm + .5f)) > 1) ++bad; }
          if (fabs(cs[0] / n - 133) > 6 || fabs(cs[1] / n - 133) > 6 || fabs(cs[2] / n - 125) > 6) fail("mean paper colour drifted");
          if (bad) fail("paper pixels do not match the baked grid"); }
        // ---- type size and proportion ----
        if (S(23) < 9 || S(15) < 7) fail("fonts below the legibility floor");
        if (sc.v == 1.f && r.h >= 720 && (S(23) < 15 || S(15) < 10)) fail("default-scale text below 15/10 px");
        if (wcscmp(m.tag, L"short") == 0 && sc.v == 1.f && abs(ph - (int)(100 * r.h / 1080.f + .5f)) > 2) fail("short card height not proportional to screen height");
        // ---- 2048x1280 default must stay identical to the verified reference ----
        if (r.w == 2048 && sc.v == 1.f && (wcscmp(m.tag, L"short") == 0 || wcscmp(m.tag, L"long") == 0)) {
            std::wstring fp = fixDir + L"hud_2048x1280_" + m.tag + L".bin";
            if (wroteFix) { FILE* f = _wfopen(fp.c_str(), L"wb"); Check(f != nullptr, "write fixture"); uint32_t hd[2] = {(uint32_t)pw, (uint32_t)ph}; fwrite(hd, 4, 2, f); fwrite(tex.data(), 4, tex.size(), f); fclose(f); }
            FILE* f = _wfopen(fp.c_str(), L"rb"); if (!f) fail("missing 2048x1280 reference fixture");
            uint32_t hd[2] = {}; bool ok = fread(hd, 4, 2, f) == 2 && (int)hd[0] == pw && (int)hd[1] == ph;
            std::vector<uint32_t> ref(tex.size()); ok = ok && fread(ref.data(), 4, ref.size(), f) == ref.size(); fclose(f);
            if (!ok) fail("2048x1280 card size changed vs reference");
            int worst = 0; for (size_t i = 0; i < ref.size(); ++i) for (int k = 0; k < 3; ++k) worst = std::max(worst, abs(Ch(ref[i], k) - Ch(tex[i], k)));
            if (worst > 1) { char b[100]; snprintf(b, sizeof b, "2048x1280 card differs from reference by %d levels", worst); fail(b); }
        }
        ++cases;
        ctx->ClearState(); rt->Release();
    }
    // ---- grid pitch scales with resolution; regular, >= 1 px gutters, no aliasing at small pitches ----
    for (const Res& r : res) {
        if (wroteFix) break;
        const float gp = HudGridPitch(r.h); const GridStats g = GridAnalysis(r.h);
        char what[120]; snprintf(what, sizeof what, "grid at %ux%u (pitch %.2f)", r.w, r.h, gp);
        printf("%s: gutters %d mass %.2f-%.2f peak %.2f-%.2f spacing %.2f-%.2f\n", what, g.n, g.minMass, g.maxMass, g.minPeak, g.maxPeak, g.minGap, g.maxGap);
        auto gf = [&](const char* why) { char b[200]; snprintf(b, sizeof b, "%s: %s", what, why); throw std::runtime_error(b); };
        if (fabsf(gp - 6.5f * r.h / 1080.f) > .5f) gf("pitch does not scale with screen height");
        if (g.minMass < .99) gf("gutter narrower than 1 px");
        if (g.maxMass - g.minMass > .26) gf("gutter width varies between gutters (banding)");
        if (g.maxGap - g.minGap > .5) gf("gutter spacing irregular (moire)");
        if (g.minPeak < .5) gf("gutters smeared across pixels (weak peaks)");
        if (gp < 6.f && g.maxPeak - g.minPeak > .01) gf("small pitch not snapped: gutters unevenly sampled");
    }
    printf("HUD resolution matrix passed (%d cards, images in build\\hud_res)\n", cases);
}
int main() {
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return 1;
    int result = 0;
    try { Run(dev, ctx); RunResolutions(dev, ctx); puts("HUD options checks passed"); }
    catch (const std::exception& e) { fprintf(stderr, "HUD options check failed: %s\n", e.what()); result = 1; }
    nw::HudRelease(); ctx->ClearState(); ctx->Release(); dev->Release();
    return result;
}
