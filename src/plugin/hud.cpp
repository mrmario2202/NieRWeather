#include "hud.h"
#include "config.h"
#include "hud_shader.h"
#include <d3dcompiler.h>
#include <string>
#include <vector>

namespace nw {

// Timing (seconds): reveal, then hold, then fade
static constexpr float kReveal = 0.35f, kFade = 0.6f;

static struct {
    std::wstring place, body;
    bool pending = false, active = false;
    float t = 0;
    UINT texW = 0, texH = 0; // backbuffer dimensions used for the texture
    float texScale = 0;
    UINT pw = 0, ph = 0;
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11RasterizerState* rs = nullptr;
    ID3D11DepthStencilState* ds = nullptr;
    ID3D11SamplerState* samp = nullptr;
    bool failed = false;
} H;

template <class T> static void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

void HudRelease() {
    Rel(H.srv); Rel(H.tex); Rel(H.vs); Rel(H.ps); Rel(H.cb); Rel(H.blend); Rel(H.rs); Rel(H.ds); Rel(H.samp);
    H.texW = H.texH = 0;
    H.failed = false;   // a new device gets a fresh pipeline attempt
}

static bool AnnouncementsEnabled() {
    if (g_cfg.announcements) return true;
    H.pending = H.active = false;
    H.t = 0;
    H.place.clear(); H.body.clear();
    Rel(H.srv); Rel(H.tex);
    return false;
}

void HudShow(const wchar_t* place, const wchar_t* body) {
    if (!AnnouncementsEnabled()) return;
    H.place = place ? place : L"";
    H.body = body ? body : L"";
    H.pending = true;     // a new message replaces the one on screen
    H.active = true;
    H.t = 0;
    Rel(H.srv); Rel(H.tex);
    H.texW = H.texH = 0;
}

bool HudActive() { return AnnouncementsEnabled() && H.active; }

using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                                      UINT, UINT, ID3DBlob**, ID3DBlob**);

static bool CreatePipeline(ID3D11Device* dev) {
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll");
    if (!dc) dc = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto compile = dc ? (D3DCompileFn)GetProcAddress(dc, "D3DCompile") : nullptr;
    if (!compile) return false;
    ID3DBlob *vb = nullptr, *pb = nullptr, *err = nullptr;
    size_t n = sizeof(kHudShaderSource) - 1;
    if (FAILED(compile(kHudShaderSource, n, "hud", nullptr, nullptr, "VS_Hud", "vs_5_0", 0, 0, &vb, &err)) ||
        FAILED(compile(kHudShaderSource, n, "hud", nullptr, nullptr, "PS_Hud", "ps_5_0", 0, 0, &pb, &err))) {
        if (err) { Log("hud: shader error %s", (const char*)err->GetBufferPointer()); err->Release(); }
        Rel(vb); Rel(pb);
        return false;
    }
    bool ok = SUCCEEDED(dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &H.vs)) &&
              SUCCEEDED(dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &H.ps));
    Rel(vb); Rel(pb);
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = 32; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ok = ok && SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &H.cb));
    D3D11_BLEND_DESC bl = {};
    auto& rt = bl.RenderTarget[0];
    rt.BlendEnable = TRUE; rt.SrcBlend = D3D11_BLEND_SRC_ALPHA; rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = D3D11_BLEND_OP_ADD; rt.SrcBlendAlpha = D3D11_BLEND_ZERO; rt.DestBlendAlpha = D3D11_BLEND_ONE;
    rt.BlendOpAlpha = D3D11_BLEND_OP_ADD; rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED |
        D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bl, &H.blend));
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    ok = ok && SUCCEEDED(dev->CreateRasterizerState(&rd, &H.rs));
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = FALSE; dd.StencilEnable = FALSE;
    ok = ok && SUCCEEDED(dev->CreateDepthStencilState(&dd, &H.ds));
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ok = ok && SUCCEEDED(dev->CreateSamplerState(&sd, &H.samp));
    if (!ok) { HudRelease(); Log("hud: pipeline creation failed - alerts will be sound only"); }
    return ok;
}

// Menu-style grid: gutters are kGutter of the pitch wide, coverage averaged over 4 sub-samples per pixel.
static constexpr float kHudGridDepth = 0.025f, kHudGridGutter = 0.33f;
// Small pitches snap to whole pixels so every gutter samples identically (4.33 px at 720 high otherwise beats into uneven stripes).
static float HudGridPitch(UINT screenH) {   // 7.7 px at 1280 high
    const float p = 6.5f * screenH / 1080.f;
    return p < 6.f ? fmaxf(3.f, floorf(p + .5f)) : p;
}
static float HudGridGutter(float v, float pitch) {
    float n = 0;
    for (int i = 0; i < 4; ++i) {
        float f = (v + (i + .5f) * .25f) / pitch;
        f -= floorf(f);
        if (f < fmaxf(kHudGridGutter, 1.f / pitch)) n += 1.f;   // gutters are never thinner than 1 px
    }
    return n * .25f;
}

// The panel: neutral grey-beige card (the pause menu's hue), dark accent bar on the left, a small-caps header with a square marker, a thin rule,
// the message, and a row of small squares along the bottom edge. Drawn with GDI at the backbuffer's scale.
static bool MakePanel(ID3D11Device* dev, UINT screenW, UINT screenH) {
    float s = screenH / 1080.f * g_cfg.announcementScale;
    auto S = [&](float v) { return (int)(v * s + 0.5f); };
    // The card uses a scaled 60% width budget capped to the actual screen; text is measured in that same
    // ClearType DC (a plain memory DC measures narrower glyphs), then only the used width goes into the texture.
    const int maxW = (int)fminf((float)screenW, screenW * 0.6f * g_cfg.announcementScale);
    const int maxH = (int)fminf((float)screenH, (float)S(220));
    if (maxW < 64 || maxH < 16) return false;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = maxW; bi.bmiHeader.biHeight = -maxH;   // top-down
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!bmp) { if (dc) DeleteDC(dc); return false; }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    HFONT head = CreateFontW(-S(15), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HFONT body = CreateFontW(-S(23), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    // Layout is measured with the ClearType fonts above (unchanged card sizes); the glyphs are drawn with greyscale
    // smoothing, like the game's menu text: ClearType's subpixel rendering left orange/blue fringes on the card.
    HFONT headDraw = CreateFontW(-S(15), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HFONT bodyDraw = CreateFontW(-S(23), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(dc, head);
    std::wstring header = L"WEATHER ALERT   /   " + H.place;
    int headerSpacing = S(3);
    SetTextCharacterExtra(dc, headerSpacing);
    SIZE hs = {}, bs = {};
    GetTextExtentPoint32W(dc, header.c_str(), (int)header.size(), &hs);
    if (hs.cx + S(56) > maxW) {
        // Keep the region name readable before resorting to header ellipsis.
        headerSpacing = 0;
        SetTextCharacterExtra(dc, headerSpacing);
        GetTextExtentPoint32W(dc, header.c_str(), (int)header.size(), &hs);
    }
    SelectObject(dc, body);
    SetTextCharacterExtra(dc, 0);
    GetTextExtentPoint32W(dc, H.body.c_str(), (int)H.body.size(), &bs);
    int textW = (int)hs.cx + S(18) > (int)bs.cx ? (int)hs.cx + S(18) : (int)bs.cx;   // header starts after the marker
    int pw = textW + S(26) + S(28);                                                  // left inset + right margin
    if (pw < S(480)) pw = S(480);
    if (pw > maxW) pw = maxW;
    // Measure with the same font, spacing and width used to draw; tall cards are bounded.
    RECT measure = {0, 0, (LONG)fmaxf(1.f, (float)(pw - S(38))), 0};
    DrawTextW(dc, H.body.c_str(), -1, &measure, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    const int bodyHeight = measure.bottom - measure.top;
    const int ph = (int)fminf((float)maxH, fmaxf((float)S(100), (float)(S(60) + bodyHeight)));
    H.pw = (UINT)pw; H.ph = (UINT)ph;

    auto fill = [&](int x0, int y0, int x1, int y1, COLORREF c) {
        RECT r = {x0, y0, x1, y1};
        HBRUSH br = CreateSolidBrush(c); FillRect(dc, &r, br); DeleteObject(br);
    };
    const COLORREF paper = RGB(208, 208, 195), ink = RGB(117, 116, 106), soft = RGB(164, 164, 153), text = RGB(97, 95, 88);   // x0.64 gain = menu's on-screen colours
    int edge = s > 1.4f ? 2 : 1;
    fill(0, 0, pw, ph, paper);
    fill(0, 0, pw, edge, soft); fill(0, ph - edge, pw, ph, soft);              // hairline frame
    fill(0, 0, edge, ph, soft); fill(pw - edge, 0, pw, ph, soft);
    fill(S(10), S(12), S(10) + S(4), ph - S(12), ink);                         // inset accent stripe
    fill(S(26), S(16), S(26) + S(9), S(16) + S(9), ink);                       // header marker
    fill(S(26), S(38), pw - S(24), S(38) + edge, soft);                        // rule
    for (int x = S(26); x < pw * 2 / 5; x += S(11))                            // dotted ornament
        fill(x, ph - S(12), x + S(4), ph - S(8), soft);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, headDraw ? headDraw : head);
    SetTextColor(dc, ink);
    SetTextCharacterExtra(dc, headerSpacing);
    RECT hr = {S(44), S(10), pw - S(12), S(36)};
    DrawTextW(dc, header.c_str(), -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, bodyDraw ? bodyDraw : body);
    SetTextColor(dc, text);
    SetTextCharacterExtra(dc, 0);
    RECT br = {S(26), S(44), pw - S(12), ph - S(16)};
    br.top += (LONG)fmaxf(0.f, (float)(br.bottom - br.top - bodyHeight) * .5f);
    DrawTextW(dc, H.body.c_str(), -1, &br, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
    GdiFlush();
    // GDI leaves alpha at 0: make the card opaque (the shader applies the panel's opacity)
    // The game overlays its whole UI with a fine grid (measured at 2048x1280: ~7.7 px pitch, 3 px darker gutters on
    // both axes, ~2-5% darker, passing over text too); reproduced here by baking it into the card, so it costs nothing per frame.
    const float gp = HudGridPitch(screenH);
    uint32_t* px = (uint32_t*)bits;
    for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x) {
            uint32_t c = px[y * maxW + x];
            const float m = 1.f - kHudGridDepth * fmaxf(HudGridGutter((float)x, gp), HudGridGutter((float)y, gp));
            const uint32_t b = (uint32_t)((c & 0xFF) * m + .5f), g = (uint32_t)(((c >> 8) & 0xFF) * m + .5f),
                           r = (uint32_t)(((c >> 16) & 0xFF) * m + .5f);
            px[y * maxW + x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)pw; td.Height = (UINT)ph; td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = {bits, (UINT)maxW * 4, 0};   // rows keep the bitmap's full pitch
    bool ok = SUCCEEDED(dev->CreateTexture2D(&td, &init, &H.tex)) &&
              SUCCEEDED(dev->CreateShaderResourceView(H.tex, nullptr, &H.srv));
    SelectObject(dc, oldFont); SelectObject(dc, oldBmp);
    DeleteObject(head); DeleteObject(body); if (headDraw) DeleteObject(headDraw); if (bodyDraw) DeleteObject(bodyDraw); DeleteObject(bmp); DeleteDC(dc);
    if (!ok) { Rel(H.srv); Rel(H.tex); }
    return ok;
}

void HudDraw(ID3D11Device* dev, ID3D11DeviceContext* ctx, UINT w, UINT h, float dt, bool hidden) {
    if (!AnnouncementsEnabled()) return;
    if (!H.active || !dev || !ctx || w == 0 || h == 0) return;
    if (hidden) return;   // waits through menus / cutscenes; the timer doesn't run
    // Resources belong to one device: after a device change (recreated swap chain/device) drop them. Children keep
    // their device alive, so the pointer comparison cannot match a recycled address.
    if (H.vs) {
        ID3D11Device* owner = nullptr; H.vs->GetDevice(&owner);
        const bool same = owner == dev;
        if (owner) owner->Release();
        if (!same) HudRelease();
    }
    if (H.failed) { H.active = false; return; }   // no pipeline: don't leave a card that can never draw
    if (!H.vs && !CreatePipeline(dev)) { H.failed = true; return; }
    if (!H.srv || H.texW != w || H.texH != h || H.texScale != g_cfg.announcementScale) {
        Rel(H.srv); Rel(H.tex);
        if (!MakePanel(dev, w, h)) { H.active = false; Log("hud: panel texture failed"); return; }
        H.texW = w; H.texH = h; H.texScale = g_cfg.announcementScale;
    }
    if (H.pending) { H.pending = false; Log("hud: showing alert '%ls'", H.body.c_str()); }
    H.t += std::isfinite(dt) ? fmaxf(0.f, dt) : 0.f;
    const float kHold = g_cfg.announcementDuration;
    float t = H.t;
    if (t > kReveal + kHold + kFade) { H.active = false; return; }
    float reveal = fminf(1.f, t / kReveal);
    reveal = reveal * reveal * (3.f - 2.f * reveal);
    float alpha = t < kReveal + kHold ? fminf(1.f, t / 0.12f) : 1.f - (t - kReveal - kHold) / kFade;
    // placement: left side, below the game's health bar; slides in a little while it reveals
    float px = g_cfg.announcementX * w - (1.f - reveal) * 24.f * (h / 1080.f) * g_cfg.announcementScale;
    float py = g_cfg.announcementY * h;
    px = fmaxf(0.f, fminf(px, (float)(w - H.pw)));
    py = fmaxf(0.f, fminf(py, (float)(h - H.ph)));
    float rect[8] = {px / w * 2.f - 1.f, 1.f - py / h * 2.f, (px + H.pw) / w * 2.f - 1.f, 1.f - (py + H.ph) / h * 2.f,
                     alpha, reveal, 0.f, 0.f};
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx->Map(H.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, rect, sizeof(rect));
    ctx->Unmap(H.cb, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(H.vs, nullptr, 0);
    ctx->PSSetShader(H.ps, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &H.cb);
    ctx->PSSetShaderResources(0, 1, &H.srv);
    ctx->PSSetSamplers(0, 1, &H.samp);
    float bf[4] = {};
    ctx->OMSetBlendState(H.blend, bf, 0xffffffff);
    ctx->OMSetDepthStencilState(H.ds, 0);
    ctx->RSSetState(H.rs);
    ctx->Draw(4, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
}

}  // namespace nw
