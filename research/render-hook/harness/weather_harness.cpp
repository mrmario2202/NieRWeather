// weather_harness.cpp - standalone validation of the NieR:Automata weather render hook.
//
// Part A ("fake game") renders a frame shaped like the real game's: ClearState, SceneBuffer @ VS b0 (dynamic,
// re-mapped with an ortho matrix for the UI), opaque MRT pass writing a linear depth (g_ZTexture), an effect
// pass that binds that depth at PS t13 + CamParam at PS b13, a tonemap pass reading the scene colour, then a
// UI pass with a 144-byte cbUIParam at VS b1, then Present.
// Part B ("plugin") is the hook layer as it would run inside the game: it patches the REAL immediate-context
// and swap-chain vtables, discovers scene colour / linear depth / SceneBuffer from the game's own bindings,
// snapshots the camera cbuffer on the GPU, and injects precipitation right before post-processing starts
// (fallback: right before the first UI draw). All HLSL is compiled at runtime with D3DCompile from
// d3dcompiler_47.dll (LoadLibrary, no import lib), exactly like the plugin.
//
// Usage: weather_harness.exe <harness dir> [--show] [--fallback-ui] [--no-matrices] [--frames N]
// Writes <dir>\out\<mode>.bmp and prints GPU time of the injected work.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>

// ------------------------------------------------------------------------------------------------ utils
static void Fail(const char *what, HRESULT hr) { std::printf("FAIL %s hr=0x%08lx\n", what, (unsigned long)hr); std::fflush(stdout); ExitProcess(1); }
#define CHECK(x) do { HRESULT hr_ = (x); if (FAILED(hr_)) Fail(#x, hr_); } while (0)
template <class T> static void SafeRelease(T *&p) { if (p) { p->Release(); p = nullptr; } }

typedef HRESULT (WINAPI *PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *,
                                         LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
static PFN_D3DCompile g_D3DCompile = nullptr;

static std::string ReadFileStr(const std::string &path)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("cannot open %s\n", path.c_str()); ExitProcess(1); }
    std::string s; char buf[4096]; size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    std::fclose(f);
    return s;
}
static ID3DBlob *Compile(const std::string &src, const char *name, const char *entry, const char *target)
{
    ID3DBlob *code = nullptr, *err = nullptr;
    HRESULT hr = g_D3DCompile(src.data(), src.size(), name, nullptr, nullptr, entry, target,
                              (1 << 15) /*D3DCOMPILE_OPTIMIZATION_LEVEL3*/ | (1 << 11) /*D3DCOMPILE_ENABLE_STRICTNESS*/,
                              0, &code, &err);
    if (err) { std::printf("[%s %s] %.*s\n", name, entry, (int)err->GetBufferSize(), (const char *)err->GetBufferPointer()); err->Release(); }
    if (FAILED(hr)) Fail(entry, hr);
    std::printf("compiled %-20s %-7s %6zu bytes\n", entry, target, (size_t)code->GetBufferSize());
    return code;
}

// ------------------------------------------------------------------------------------------------ math (row k dotted with column vector = output k; same memory layout as the game's SceneBuffer)
struct V3 { float x, y, z; };
static V3 sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 norm(V3 a) { float l = std::sqrt(dot(a, a)); return { a.x / l, a.y / l, a.z / l }; }
struct M4 { float m[4][4]; };
static M4 Mul(const M4 &a, const M4 &b) { M4 r{}; for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) for (int k = 0; k < 4; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j]; return r; }
struct SceneBufferData { M4 view, proj, viewProj, viewInv; };   // 256 bytes, == game cbuffer SceneBuffer
static SceneBufferData MakeCamera(V3 eye, V3 at, float fovY, float aspect, float zn, float zf)
{
    V3 f = norm(sub(at, eye)), r = norm(cross({ 0, 1, 0 }, f)), u = cross(f, r);
    SceneBufferData s{};
    s.view = { { { r.x, r.y, r.z, -dot(r, eye) }, { u.x, u.y, u.z, -dot(u, eye) }, { f.x, f.y, f.z, -dot(f, eye) }, { 0, 0, 0, 1 } } };
    float yS = 1.0f / std::tan(fovY * 0.5f);
    s.proj = { { { yS / aspect, 0, 0, 0 }, { 0, yS, 0, 0 }, { 0, 0, zf / (zf - zn), -zn * zf / (zf - zn) }, { 0, 0, 1, 0 } } };
    s.viewProj = Mul(s.proj, s.view);
    s.viewInv = { { { r.x, u.x, f.x, eye.x }, { r.y, u.y, f.y, eye.y }, { r.z, u.z, f.z, eye.z }, { 0, 0, 0, 1 } } };
    return s;
}
static SceneBufferData MakeOrtho(float w, float h)
{
    SceneBufferData s{};
    M4 I = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };
    s.view = I; s.viewInv = I;
    s.proj = { { { 2 / w, 0, 0, -1 }, { 0, -2 / h, 0, 1 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };
    s.viewProj = s.proj;
    return s;
}

// ================================================================================================ PART B: plugin
namespace plugin {

struct WeatherParams {   // must match cbuffer WeatherParams in weather.hlsl (12 x float4)
    float time[4], viewport[4], depthParams[4], depthSize[4], volume[4], wind[4], shape[4], color[4], fog[4], shelter[4], mode[4], misc[4];
};
static_assert(sizeof(WeatherParams) == 192, "WeatherParams layout");

struct Preset { const char *name; int particleMode; int particles; int atmosphere; WeatherParams p; };

// ---- vtable slot indices (validated at startup against the SDK's C vtable layout, see vtidx.c)
enum : int {
    CTX_PSSetShaderResources = 8, CTX_PSSetShader = 9, CTX_DrawIndexed = 12, CTX_Draw = 13,
    CTX_PSSetConstantBuffers = 16, CTX_DrawIndexedInstanced = 20, CTX_DrawInstanced = 21,
    CTX_OMSetRenderTargets = 33, CTX_ClearState = 110, CTX_VSSetConstantBuffers = 7,
    SC_Present = 8, SC_ResizeBuffers = 13,
};

typedef void (STDMETHODCALLTYPE *PFN_SetCB)(ID3D11DeviceContext *, UINT, UINT, ID3D11Buffer *const *);
typedef void (STDMETHODCALLTYPE *PFN_SetSRV)(ID3D11DeviceContext *, UINT, UINT, ID3D11ShaderResourceView *const *);
typedef void (STDMETHODCALLTYPE *PFN_OMSetRT)(ID3D11DeviceContext *, UINT, ID3D11RenderTargetView *const *, ID3D11DepthStencilView *);
typedef void (STDMETHODCALLTYPE *PFN_Draw)(ID3D11DeviceContext *, UINT, UINT);
typedef void (STDMETHODCALLTYPE *PFN_DrawIndexed)(ID3D11DeviceContext *, UINT, UINT, INT);
typedef void (STDMETHODCALLTYPE *PFN_DrawInstanced)(ID3D11DeviceContext *, UINT, UINT, UINT, UINT);
typedef void (STDMETHODCALLTYPE *PFN_DrawIndexedInstanced)(ID3D11DeviceContext *, UINT, UINT, UINT, INT, UINT);
typedef void (STDMETHODCALLTYPE *PFN_ClearState)(ID3D11DeviceContext *);
typedef HRESULT (STDMETHODCALLTYPE *PFN_Present)(IDXGISwapChain *, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *PFN_ResizeBuffers)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);

static PFN_SetCB o_VSSetCB, o_PSSetCB; static PFN_SetSRV o_PSSetSRV; static PFN_OMSetRT o_OMSetRT;
static PFN_Draw o_Draw; static PFN_DrawIndexed o_DrawIndexed; static PFN_DrawInstanced o_DrawInstanced;
static PFN_DrawIndexedInstanced o_DrawIndexedInstanced; static PFN_ClearState o_ClearState;
static PFN_Present o_Present; static PFN_ResizeBuffers o_ResizeBuffers;

static void *PatchSlot(void *obj, int idx, void *hook)
{
    void **vt = *(void ***)obj;
    DWORD old;
    VirtualProtect(&vt[idx], sizeof(void *), PAGE_READWRITE, &old);
    void *orig = vt[idx];
    vt[idx] = hook;
    VirtualProtect(&vt[idx], sizeof(void *), old, &old);
    FlushInstructionCache(GetCurrentProcess(), &vt[idx], sizeof(void *));
    return orig;
}

// ---- tracked game state (raw pointers = "currently bound", never dereferenced after the game unbinds them)
static ID3D11Device *g_dev; static ID3D11DeviceContext *g_ctx;
static ID3D11RenderTargetView *g_curRTV0; static ID3D11DepthStencilView *g_curDSV;
static ID3D11ShaderResourceView *g_curT13; static ID3D11Buffer *g_curPSCB13, *g_curVSCB0, *g_curVSCB1;
static ID3D11Buffer *g_lastVSCB1Seen; static UINT g_lastVSCB1Size;
static ID3D11Buffer *g_lastVSCB0Seen; static UINT g_lastVSCB0Size;
static bool g_inside;                // re-entrancy guard: our own calls go straight to the originals

// ---- per-frame captures (AddRef'd, released at Present)
static ID3D11RenderTargetView *g_sceneRTV; static ID3D11Texture2D *g_sceneTex; static ID3D11DepthStencilView *g_sceneDSV;
static ID3D11ShaderResourceView *g_linZ; static bool g_haveCam, g_haveCamParam; static bool g_injected; static int g_injectedVia;

// ---- our resources
static ID3D11VertexShader *s_vsPrecip, *s_vsFs; static ID3D11PixelShader *s_psPrecip, *s_psAtmo, *s_psSSRain;
static ID3D11Buffer *s_cbScene /*DEFAULT, GPU copy of SceneBuffer*/, *s_cbParams, *s_cbCam /*DEFAULT, GPU copy of CamParam*/;
static ID3D11BlendState *s_blendPremul; static ID3D11RasterizerState *s_rs; static ID3D11DepthStencilState *s_dssOff, *s_dssTest;
static ID3D11SamplerState *s_samp;
static ID3D11Texture2D *s_copyTex; static ID3D11ShaderResourceView *s_copySRV; static UINT s_copyW, s_copyH, s_copyMips; static DXGI_FORMAT s_copyFmt;
static ID3D11Query *s_qDisjoint, *s_qBegin, *s_qEnd; static double s_gpuMsSum; static int s_gpuMsCount; static bool s_queryPending;

// ---- config (would come from the INI / the weather state machine)
static Preset g_preset; static bool g_noMatrices; static bool g_disablePrimary; static float g_time;

static ID3D11Resource *ResOf(ID3D11View *v) { ID3D11Resource *r = nullptr; if (v) v->GetResource(&r); return r; }

struct StateBackup {   // everything Inject() touches
    D3D11_PRIMITIVE_TOPOLOGY topo; ID3D11InputLayout *il; ID3D11Buffer *vb; UINT vbStride, vbOffset; ID3D11Buffer *ib; DXGI_FORMAT ibFmt; UINT ibOff;
    ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11GeometryShader *gs; ID3D11HullShader *hs; ID3D11DomainShader *ds;
    ID3D11Buffer *vsCB[3], *psCB[3]; ID3D11ShaderResourceView *psSRV[2], *vsSRV[2]; ID3D11SamplerState *psSamp;
    ID3D11RenderTargetView *rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]; ID3D11DepthStencilView *dsv;
    ID3D11BlendState *bs; float bf[4]; UINT sm; ID3D11DepthStencilState *dss; UINT sref; ID3D11RasterizerState *rs;
    D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT nvp; D3D11_RECT sc[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT nsc;
    void Save(ID3D11DeviceContext *c)
    {
        c->IAGetPrimitiveTopology(&topo); c->IAGetInputLayout(&il); c->IAGetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset); c->IAGetIndexBuffer(&ib, &ibFmt, &ibOff);
        c->VSGetShader(&vs, nullptr, nullptr); c->PSGetShader(&ps, nullptr, nullptr); c->GSGetShader(&gs, nullptr, nullptr); c->HSGetShader(&hs, nullptr, nullptr); c->DSGetShader(&ds, nullptr, nullptr);
        c->VSGetConstantBuffers(0, 3, vsCB); c->PSGetConstantBuffers(0, 3, psCB); c->PSGetShaderResources(0, 2, psSRV); c->VSGetShaderResources(0, 2, vsSRV); c->PSGetSamplers(0, 1, &psSamp);
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv); c->OMGetBlendState(&bs, bf, &sm); c->OMGetDepthStencilState(&dss, &sref); c->RSGetState(&rs);
        nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE; c->RSGetViewports(&nvp, vp); nsc = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE; c->RSGetScissorRects(&nsc, sc);
    }
    void Restore(ID3D11DeviceContext *c)
    {
        c->IASetPrimitiveTopology(topo); c->IASetInputLayout(il); c->IASetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset); c->IASetIndexBuffer(ib, ibFmt, ibOff);
        c->VSSetShader(vs, nullptr, 0); c->PSSetShader(ps, nullptr, 0); c->GSSetShader(gs, nullptr, 0); c->HSSetShader(hs, nullptr, 0); c->DSSetShader(ds, nullptr, 0);
        o_VSSetCB(c, 0, 3, vsCB); o_PSSetCB(c, 0, 3, psCB); o_PSSetSRV(c, 0, 2, psSRV); c->VSSetShaderResources(0, 2, vsSRV); c->PSSetSamplers(0, 1, &psSamp);
        o_OMSetRT(c, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv); c->OMSetBlendState(bs, bf, sm); c->OMSetDepthStencilState(dss, sref); c->RSSetState(rs);
        c->RSSetViewports(nvp, vp); c->RSSetScissorRects(nsc, sc);
        IUnknown *all[] = { il, vb, ib, vs, ps, gs, hs, ds, vsCB[0], vsCB[1], vsCB[2], psCB[0], psCB[1], psCB[2], psSRV[0], psSRV[1], vsSRV[0], vsSRV[1], psSamp, dsv, bs, dss, rs };
        for (IUnknown *u : all) if (u) u->Release();
        for (auto *r : rtv) if (r) r->Release();
    }
};

static void ReleaseFrameCaptures()
{
    SafeRelease(g_sceneRTV); SafeRelease(g_sceneTex); SafeRelease(g_sceneDSV); SafeRelease(g_linZ);
    g_haveCam = false; g_haveCamParam = false; g_injected = false;
}

static void EnsureCopyTarget(ID3D11Texture2D *src)
{
    D3D11_TEXTURE2D_DESC d; src->GetDesc(&d);
    if (s_copyTex && s_copyW == d.Width && s_copyH == d.Height && s_copyFmt == d.Format) return;
    SafeRelease(s_copySRV); SafeRelease(s_copyTex);
    D3D11_TEXTURE2D_DESC c = {};
    c.Width = d.Width; c.Height = d.Height; c.MipLevels = 0; c.ArraySize = 1; c.Format = d.Format; c.SampleDesc.Count = 1;
    c.Usage = D3D11_USAGE_DEFAULT; c.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; c.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    CHECK(g_dev->CreateTexture2D(&c, nullptr, &s_copyTex));
    CHECK(g_dev->CreateShaderResourceView(s_copyTex, nullptr, &s_copySRV));
    s_copyTex->GetDesc(&c);
    s_copyW = d.Width; s_copyH = d.Height; s_copyFmt = d.Format; s_copyMips = c.MipLevels;
}

// Draw the weather into `rtv` (scene colour), depth-tested against the game's linear depth.
static void Inject(ID3D11RenderTargetView *rtv, int via)
{
    if (g_injected || !rtv || !g_linZ || !g_haveCamParam || g_preset.p.time[2] <= 0.0f) return;
    g_injected = true; g_injectedVia = via;
    g_inside = true;
    ID3D11DeviceContext *c = g_ctx;
    StateBackup sb = {}; sb.Save(c);
    if (!s_queryPending) { c->Begin(s_qDisjoint); c->End(s_qBegin); }

    ID3D11Resource *res = ResOf(rtv); ID3D11Texture2D *tex = nullptr;
    res->QueryInterface(__uuidof(ID3D11Texture2D), (void **)&tex); res->Release();
    D3D11_TEXTURE2D_DESC td; tex->GetDesc(&td);
    EnsureCopyTarget(tex);
    if (td.SampleDesc.Count > 1) c->ResolveSubresource(s_copyTex, 0, tex, 0, td.Format);
    else c->CopySubresourceRegion(s_copyTex, 0, 0, 0, 0, tex, 0, nullptr);
    c->GenerateMips(s_copySRV);

    ID3D11Resource *zr = ResOf(g_linZ); ID3D11Texture2D *zt = nullptr; zr->QueryInterface(__uuidof(ID3D11Texture2D), (void **)&zt); zr->Release();
    D3D11_TEXTURE2D_DESC zd; zt->GetDesc(&zd); zt->Release();

    WeatherParams p = g_preset.p;
    p.time[0] = g_time; p.time[1] = 1.0f / 60.0f;
    p.viewport[0] = 0; p.viewport[1] = 0; p.viewport[2] = (float)td.Width; p.viewport[3] = (float)td.Height;
    p.depthParams[2] = 1.0f; p.depthParams[3] = 0.999f;   // linear g_ZTexture; raw value >= 0.999 treated as sky (to be confirmed in-game)
    p.depthSize[0] = (float)zd.Width; p.depthSize[1] = (float)zd.Height; p.depthSize[2] = 1.0f / zd.Width; p.depthSize[3] = 1.0f / zd.Height;
    p.mode[2] = (g_haveCam && !g_noMatrices) ? 1.0f : 0.0f;
    p.misc[0] = (float)s_copyMips; p.misc[1] = 1.0f;
    c->UpdateSubresource(s_cbParams, 0, nullptr, &p, 0, 0);

    D3D11_VIEWPORT vp = { 0, 0, (float)td.Width, (float)td.Height, 0, 1 };
    c->RSSetViewports(1, &vp); c->RSSetState(s_rs);
    ID3D11RenderTargetView *rtvs[1] = { rtv };
    o_OMSetRT(c, 1, rtvs, nullptr);
    float bf[4] = { 0, 0, 0, 0 };
    c->OMSetBlendState(s_blendPremul, bf, 0xffffffff); c->OMSetDepthStencilState(s_dssOff, 0);
    c->IASetInputLayout(nullptr); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->GSSetShader(nullptr, nullptr, 0); c->HSSetShader(nullptr, nullptr, 0); c->DSSetShader(nullptr, nullptr, 0);
    ID3D11Buffer *cbs[3] = { s_cbScene, s_cbParams, s_cbCam };
    o_VSSetCB(c, 0, 3, cbs); o_PSSetCB(c, 0, 3, cbs);
    ID3D11ShaderResourceView *srvs[2] = { g_linZ, s_copySRV };
    o_PSSetSRV(c, 0, 2, srvs); c->VSSetShaderResources(0, 2, srvs);
    c->PSSetSamplers(0, 1, &s_samp);

    const bool matrices = p.mode[2] > 0.5f;
    if (g_preset.atmosphere >= 2) {          // full-screen layer first (haze / mist / overcast)
        WeatherParams a = p; a.mode[0] = (float)g_preset.atmosphere;
        c->UpdateSubresource(s_cbParams, 0, nullptr, &a, 0, 0);
        c->VSSetShader(s_vsFs, nullptr, 0); c->PSSetShader(s_psAtmo, nullptr, 0);
        o_Draw(c, 3, 0);
        c->UpdateSubresource(s_cbParams, 0, nullptr, &p, 0, 0);
    }
    if (g_preset.particles > 0) {
        if (matrices) {
            c->VSSetShader(s_vsPrecip, nullptr, 0); c->PSSetShader(s_psPrecip, nullptr, 0);
            o_DrawInstanced(c, 6, (UINT)g_preset.particles, 0, 0);
        } else if (g_preset.particleMode == 0) {   // no camera: screen-space layered rain, still depth-tested
            c->VSSetShader(s_vsFs, nullptr, 0); c->PSSetShader(s_psSSRain, nullptr, 0);
            o_Draw(c, 3, 0);
        }
    }
    ID3D11ShaderResourceView *nulls[2] = {};
    o_PSSetSRV(c, 0, 2, nulls); c->VSSetShaderResources(0, 2, nulls);
    if (!s_queryPending) { c->End(s_qEnd); c->End(s_qDisjoint); s_queryPending = true; }
    sb.Restore(c);
    tex->Release();
    g_inside = false;
}

// Called before every game draw: capture the "main scene" the first time an effect draw (t13 bound) runs.
static void OnDraw()
{
    if (g_inside) return;
    if (!g_sceneRTV && g_curT13 && g_curRTV0 && g_curDSV) {
        g_sceneRTV = g_curRTV0; g_sceneRTV->AddRef();
        ID3D11Resource *r = ResOf(g_sceneRTV); r->QueryInterface(__uuidof(ID3D11Texture2D), (void **)&g_sceneTex); r->Release();
        g_sceneDSV = g_curDSV; g_sceneDSV->AddRef();
        g_linZ = g_curT13; g_linZ->AddRef();
        if (g_curVSCB0 && g_lastVSCB0Seen == g_curVSCB0 && g_lastVSCB0Size == 256) {
            g_ctx->CopyResource(s_cbScene, g_curVSCB0);     // GPU-side snapshot of the main camera (game may re-map it for UI)
            g_haveCam = true;
        }
        if (g_curPSCB13) {                                   // CamParam (32 bytes): GPU copy as well, no CPU stall
            D3D11_BUFFER_DESC d; g_curPSCB13->GetDesc(&d);
            if (d.ByteWidth == 32) { g_ctx->CopyResource(s_cbCam, g_curPSCB13); g_haveCamParam = true; }
        }
    }
    // Fallback trigger: first UI draw (VS b1 is a 144-byte cbUIParam or 112-byte UIParam). Draws into the current
    // RTV = already tonemapped image; only used when the primary trigger did not fire.
    if (!g_injected && g_sceneRTV && g_curVSCB1 && g_curVSCB1 == g_lastVSCB1Seen && (g_lastVSCB1Size == 144 || g_lastVSCB1Size == 112))
        Inject(g_curRTV0, 2);
}

static void STDMETHODCALLTYPE hk_VSSetCB(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11Buffer *const *pp)
{
    o_VSSetCB(c, s, n, pp);
    if (g_inside) return;
    for (UINT i = 0; i < n; ++i) {
        UINT slot = s + i; ID3D11Buffer *b = pp ? pp[i] : nullptr;
        if (slot == 0) { g_curVSCB0 = b; if (b && b != g_lastVSCB0Seen) { D3D11_BUFFER_DESC d; b->GetDesc(&d); g_lastVSCB0Seen = b; g_lastVSCB0Size = d.ByteWidth; } }
        if (slot == 1) { g_curVSCB1 = b; if (b && b != g_lastVSCB1Seen) { D3D11_BUFFER_DESC d; b->GetDesc(&d); g_lastVSCB1Seen = b; g_lastVSCB1Size = d.ByteWidth; } }
    }
}
static void STDMETHODCALLTYPE hk_PSSetCB(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11Buffer *const *pp)
{
    o_PSSetCB(c, s, n, pp);
    if (!g_inside && s <= 13 && 13 < s + n) g_curPSCB13 = pp ? pp[13 - s] : nullptr;
}
static void STDMETHODCALLTYPE hk_PSSetSRV(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11ShaderResourceView *const *pp)
{
    if (!g_inside && !g_injected && !g_disablePrimary && g_sceneTex && pp) {
        // Primary trigger: the scene colour is about to be READ (post-processing starts) -> draw weather first.
        for (UINT i = 0; i < n; ++i) {
            if (!pp[i]) continue;
            ID3D11Resource *r = ResOf(pp[i]);
            bool hit = (r == g_sceneTex);
            r->Release();
            if (hit) { Inject(g_sceneRTV, 1); break; }
        }
    }
    o_PSSetSRV(c, s, n, pp);
    if (!g_inside && s <= 13 && 13 < s + n) g_curT13 = pp ? pp[13 - s] : nullptr;
}
static void STDMETHODCALLTYPE hk_OMSetRT(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *pp, ID3D11DepthStencilView *dsv)
{
    o_OMSetRT(c, n, pp, dsv);
    if (g_inside) return;
    g_curRTV0 = (n && pp) ? pp[0] : nullptr; g_curDSV = dsv;
}
static void STDMETHODCALLTYPE hk_ClearState(ID3D11DeviceContext *c)
{
    o_ClearState(c);
    g_curRTV0 = nullptr; g_curDSV = nullptr; g_curT13 = nullptr; g_curPSCB13 = g_curVSCB0 = g_curVSCB1 = nullptr;
}
static void STDMETHODCALLTYPE hk_Draw(ID3D11DeviceContext *c, UINT a, UINT b) { OnDraw(); o_Draw(c, a, b); }
static void STDMETHODCALLTYPE hk_DrawIndexed(ID3D11DeviceContext *c, UINT a, UINT b, INT d) { OnDraw(); o_DrawIndexed(c, a, b, d); }
static void STDMETHODCALLTYPE hk_DrawInstanced(ID3D11DeviceContext *c, UINT a, UINT b, UINT d, UINT e) { OnDraw(); o_DrawInstanced(c, a, b, d, e); }
static void STDMETHODCALLTYPE hk_DrawIndexedInstanced(ID3D11DeviceContext *c, UINT a, UINT b, UINT d, INT e, UINT f) { OnDraw(); o_DrawIndexedInstanced(c, a, b, d, e, f); }

static void CollectGpuTime()
{
    if (!s_queryPending) return;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; UINT64 t0, t1;
    while (g_ctx->GetData(s_qDisjoint, &dj, sizeof dj, 0) == S_FALSE) Sleep(0);
    g_ctx->GetData(s_qBegin, &t0, sizeof t0, 0); g_ctx->GetData(s_qEnd, &t1, sizeof t1, 0);
    if (!dj.Disjoint) { s_gpuMsSum += double(t1 - t0) / double(dj.Frequency) * 1000.0; s_gpuMsCount++; }
    s_queryPending = false;
}

static HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain *sc, UINT sync, UINT flags)
{
    HRESULT hr = o_Present(sc, sync, flags);
    if (g_dev && g_dev->GetDeviceRemovedReason() != S_OK) { ReleaseFrameCaptures(); return hr; }   // device lost: stop
    ReleaseFrameCaptures();   // per-frame discovery: robust to resolution changes and to the game recreating targets
    return hr;
}
static HRESULT STDMETHODCALLTYPE hk_ResizeBuffers(IDXGISwapChain *sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl)
{
    ReleaseFrameCaptures();                // must not hold anything that might reference the back buffers
    SafeRelease(s_copySRV); SafeRelease(s_copyTex);
    return o_ResizeBuffers(sc, n, w, h, f, fl);
}

static void CreateResources(const std::string &hlsl)
{
    ID3DBlob *b;
    b = Compile(hlsl, "weather.hlsl", "VS_Precip", "vs_5_0"); CHECK(g_dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_vsPrecip)); b->Release();
    b = Compile(hlsl, "weather.hlsl", "PS_Precip", "ps_5_0"); CHECK(g_dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_psPrecip)); b->Release();
    b = Compile(hlsl, "weather.hlsl", "VS_Fullscreen", "vs_5_0"); CHECK(g_dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_vsFs)); b->Release();
    b = Compile(hlsl, "weather.hlsl", "PS_Atmosphere", "ps_5_0"); CHECK(g_dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_psAtmo)); b->Release();
    b = Compile(hlsl, "weather.hlsl", "PS_ScreenSpaceRain", "ps_5_0"); CHECK(g_dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_psSSRain)); b->Release();
    b = Compile(hlsl, "weather.hlsl", "PS_LinearizeDepth", "ps_5_0"); b->Release();   // compile check only
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = 256; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    CHECK(g_dev->CreateBuffer(&bd, nullptr, &s_cbScene));
    bd.ByteWidth = sizeof(WeatherParams); CHECK(g_dev->CreateBuffer(&bd, nullptr, &s_cbParams));
    bd.ByteWidth = 32; CHECK(g_dev->CreateBuffer(&bd, nullptr, &s_cbCam));
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE; bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA; bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;  // keep game alpha
    CHECK(g_dev->CreateBlendState(&bl, &s_blendPremul));
    D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    CHECK(g_dev->CreateRasterizerState(&rd, &s_rs));
    D3D11_DEPTH_STENCIL_DESC dd = {}; CHECK(g_dev->CreateDepthStencilState(&dd, &s_dssOff));
    dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    CHECK(g_dev->CreateDepthStencilState(&dd, &s_dssTest));
    D3D11_SAMPLER_DESC sd = {}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    CHECK(g_dev->CreateSamplerState(&sd, &s_samp));
    D3D11_QUERY_DESC q = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }; CHECK(g_dev->CreateQuery(&q, &s_qDisjoint));
    q.Query = D3D11_QUERY_TIMESTAMP; CHECK(g_dev->CreateQuery(&q, &s_qBegin)); CHECK(g_dev->CreateQuery(&q, &s_qEnd));
}

// In the game this runs from the first hooked Present (device/context obtained from the real swap chain).
static void Install(IDXGISwapChain *sc, const std::string &hlsl)
{
    CHECK(sc->GetDevice(__uuidof(ID3D11Device), (void **)&g_dev));
    g_dev->GetImmediateContext(&g_ctx);
    CreateResources(hlsl);
    o_VSSetCB = (PFN_SetCB)PatchSlot(g_ctx, CTX_VSSetConstantBuffers, (void *)hk_VSSetCB);
    o_PSSetCB = (PFN_SetCB)PatchSlot(g_ctx, CTX_PSSetConstantBuffers, (void *)hk_PSSetCB);
    o_PSSetSRV = (PFN_SetSRV)PatchSlot(g_ctx, CTX_PSSetShaderResources, (void *)hk_PSSetSRV);
    o_OMSetRT = (PFN_OMSetRT)PatchSlot(g_ctx, CTX_OMSetRenderTargets, (void *)hk_OMSetRT);
    o_Draw = (PFN_Draw)PatchSlot(g_ctx, CTX_Draw, (void *)hk_Draw);
    o_DrawIndexed = (PFN_DrawIndexed)PatchSlot(g_ctx, CTX_DrawIndexed, (void *)hk_DrawIndexed);
    o_DrawInstanced = (PFN_DrawInstanced)PatchSlot(g_ctx, CTX_DrawInstanced, (void *)hk_DrawInstanced);
    o_DrawIndexedInstanced = (PFN_DrawIndexedInstanced)PatchSlot(g_ctx, CTX_DrawIndexedInstanced, (void *)hk_DrawIndexedInstanced);
    o_ClearState = (PFN_ClearState)PatchSlot(g_ctx, CTX_ClearState, (void *)hk_ClearState);
    o_Present = (PFN_Present)PatchSlot(sc, SC_Present, (void *)hk_Present);
    o_ResizeBuffers = (PFN_ResizeBuffers)PatchSlot(sc, SC_ResizeBuffers, (void *)hk_ResizeBuffers);
    std::printf("hooks installed on context vtable %p, swapchain vtable %p\n", *(void **)g_ctx, *(void **)sc);
}

} // namespace plugin

// ================================================================================================ PART A: fake game
struct Vtx { float p[3], n[3], c[3]; };
static void AddBox(std::vector<Vtx> &v, V3 lo, V3 hi, V3 col)
{
    V3 P[8] = { { lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z }, { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z } };
    int F[6][4] = { { 0, 3, 2, 1 }, { 4, 5, 6, 7 }, { 0, 4, 7, 3 }, { 1, 2, 6, 5 }, { 3, 7, 6, 2 }, { 0, 1, 5, 4 } };
    V3 N[6] = { { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 } };
    for (int f = 0; f < 6; ++f) {
        int idx[6] = { F[f][0], F[f][1], F[f][2], F[f][0], F[f][2], F[f][3] };
        for (int k : idx) v.push_back({ { P[k].x, P[k].y, P[k].z }, { N[f].x, N[f].y, N[f].z }, { col.x, col.y, col.z } });
    }
}

static void SaveBMP(const char *path, const uint8_t *rgba, UINT w, UINT h, UINT pitch)
{
    FILE *f = std::fopen(path, "wb"); if (!f) return;
    UINT row = w * 3, pad = (4 - row % 4) % 4, size = 54 + (row + pad) * h;
    uint8_t hd[54] = { 'B', 'M' };
    auto put32 = [&](int o, uint32_t v) { std::memcpy(hd + o, &v, 4); };
    put32(2, size); put32(10, 54); put32(14, 40); put32(18, w); put32(22, h); hd[26] = 1; hd[28] = 24; put32(34, size - 54);
    std::fwrite(hd, 1, 54, f);
    std::vector<uint8_t> line(row + pad, 0);
    for (int y = (int)h - 1; y >= 0; --y) {
        const uint8_t *s = rgba + y * pitch;
        for (UINT x = 0; x < w; ++x) { line[x * 3] = s[x * 4 + 2]; line[x * 3 + 1] = s[x * 4 + 1]; line[x * 3 + 2] = s[x * 4]; }
        std::fwrite(line.data(), 1, line.size(), f);
    }
    std::fclose(f);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

static plugin::Preset MakePreset(const char *name, int pm, int count, int atmo, float intensity)
{
    plugin::Preset P = {}; P.name = name; P.particleMode = pm; P.particles = count; P.atmosphere = atmo;
    plugin::WeatherParams &p = P.p;
    p.time[2] = intensity; p.time[3] = 1234.0f;
    p.volume[0] = 36; p.volume[1] = 22; p.volume[2] = 36;
    p.mode[0] = (float)pm; p.mode[1] = 0; p.mode[3] = 1.0f;
    p.shelter[0] = 1; p.shelter[1] = 1.5f; p.shelter[2] = 6.0f; p.shelter[3] = 4;
    p.fog[3] = 1.0f;
    if (pm == 0) {   // rain
        p.wind[0] = 1.5f; p.wind[1] = -9.0f; p.wind[2] = 0.5f; p.wind[3] = 0.045f;
        p.shape[0] = 0.012f; p.shape[1] = 6; p.shape[2] = 0.6f; p.shape[3] = 0.6f;
        p.color[0] = 0.8f; p.color[1] = 0.85f; p.color[2] = 0.9f; p.color[3] = 0.55f;
    } else if (pm == 1) {   // snow
        p.wind[0] = 0.4f; p.wind[1] = -1.1f; p.wind[2] = 0.2f; p.wind[3] = 0.0f;
        p.shape[0] = 0.035f; p.shape[1] = 1; p.shape[2] = 0.4f; p.shape[3] = 0.5f;
        p.color[0] = 1.0f; p.color[1] = 1.0f; p.color[2] = 1.05f; p.color[3] = 0.9f;
    } else {   // sand grit
        p.wind[0] = 14.0f; p.wind[1] = -0.6f; p.wind[2] = 3.0f; p.wind[3] = 0.02f;
        p.shape[0] = 0.01f; p.shape[1] = 3; p.shape[2] = 0.5f; p.shape[3] = 0.5f;
        p.color[0] = 0.9f; p.color[1] = 0.72f; p.color[2] = 0.48f; p.color[3] = 0.5f;
    }
    if (atmo == 2) { p.fog[0] = 0.02f; p.color[0] = 0.92f; p.color[1] = 0.74f; p.color[2] = 0.5f; p.fog[3] = 0.85f; }
    if (atmo == 3) { p.fog[0] = 0.025f; p.fog[1] = 0.0f; p.fog[2] = 0.15f; p.fog[3] = 0.8f; p.color[0] = 0.85f; p.color[1] = 0.9f; p.color[2] = 0.88f; }
    if (atmo == 4) { p.fog[3] = 0.7f; p.color[0] = 0.9f; p.color[1] = 0.92f; p.color[2] = 1.0f; }
    return P;
}

int main(int argc, char **argv)
{
    if (argc < 2) { std::printf("usage: weather_harness <harness dir> [--show] [--fallback-ui] [--no-matrices] [--frames N] [--warp]\n"); return 2; }
    std::string dir = argv[1];
    bool show = false, warp = false; int frames = 40;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--show")) show = true;
        else if (!std::strcmp(argv[i], "--fallback-ui")) plugin::g_disablePrimary = true;
        else if (!std::strcmp(argv[i], "--no-matrices")) plugin::g_noMatrices = true;
        else if (!std::strcmp(argv[i], "--warp")) warp = true;
        else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::atoi(argv[++i]);
    }
    HMODULE dc = LoadLibraryA("d3dcompiler_47.dll");
    if (!dc) Fail("LoadLibrary d3dcompiler_47.dll", HRESULT_FROM_WIN32(GetLastError()));
    g_D3DCompile = (PFN_D3DCompile)GetProcAddress(dc, "D3DCompile");
    const std::string weatherSrc = ReadFileStr(dir + "\\weather.hlsl"), gameSrc = ReadFileStr(dir + "\\fakegame.hlsl");
    CreateDirectoryA((dir + "\\out").c_str(), nullptr);

    const UINT W = 1280, H = 720;
    WNDCLASSA wc = {}; wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "WeatherHarness";
    RegisterClassA(&wc);
    RECT rc = { 0, 0, (LONG)W, (LONG)H }; AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA("WeatherHarness", "weather harness", WS_OVERLAPPEDWINDOW, 40, 40, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (show) ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    // Device the way the game makes it (Flags=0, one feature level 11_0), swap chain like the game (flip, R10G10B10A2, UAV usage)
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0, got;
    CHECK(D3D11CreateDevice(nullptr, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, &got, &ctx));
    IDXGIDevice *dxd; dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxd);
    IDXGIAdapter *ad; dxd->GetAdapter(&ad); DXGI_ADAPTER_DESC add; ad->GetDesc(&add);
    std::printf("adapter: %ls\n", add.Description);
    IDXGIFactory2 *fac; ad->GetParent(__uuidof(IDXGIFactory2), (void **)&fac);
    DXGI_SWAP_CHAIN_DESC1 scd = {}; scd.Width = W; scd.Height = H; scd.Format = DXGI_FORMAT_R10G10B10A2_UNORM; scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_UNORDERED_ACCESS; scd.BufferCount = 3; scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    IDXGISwapChain1 *sc; CHECK(fac->CreateSwapChainForHwnd(dev, hwnd, &scd, nullptr, nullptr, &sc));

    plugin::Install(sc, weatherSrc);   // == first hooked Present inside the game

    // fake game resources
    ID3DBlob *b;
    ID3D11VertexShader *vsScene, *vsFs, *vsUI; ID3D11PixelShader *psScene, *psSky, *psEffect, *psTone, *psUI; ID3D11InputLayout *il;
    b = Compile(gameSrc, "fakegame.hlsl", "VS_Scene", "vs_5_0"); CHECK(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vsScene));
    D3D11_INPUT_ELEMENT_DESC ie[3] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                                       { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                                       { "COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    CHECK(dev->CreateInputLayout(ie, 3, b->GetBufferPointer(), b->GetBufferSize(), &il)); b->Release();
    b = Compile(gameSrc, "fakegame.hlsl", "VS_Fs", "vs_5_0"); CHECK(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vsFs)); b->Release();
    b = Compile(gameSrc, "fakegame.hlsl", "VS_UI", "vs_5_0"); CHECK(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vsUI)); b->Release();
    b = Compile(gameSrc, "fakegame.hlsl", "PS_Scene", "ps_5_0"); CHECK(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &psScene)); b->Release();
    b = Compile(gameSrc, "fakegame.hlsl", "PS_Sky", "ps_5_0"); CHECK(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &psSky)); b->Release();
    b = Compile(gameSrc, "fakegame.hlsl", "PS_Effect", "ps_5_0"); CHECK(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &psEffect)); b->Release();
    b = Compile(gameSrc, "fakegame.hlsl", "PS_Tonemap", "ps_5_0"); CHECK(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &psTone)); b->Release();
    b = Compile(gameSrc, "fakegame.hlsl", "PS_UI", "ps_5_0"); CHECK(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &psUI)); b->Release();

    std::vector<Vtx> geo;
    AddBox(geo, { -100, -1, -100 }, { 100, 0, 100 }, { 0.42f, 0.40f, 0.36f });     // ground
    AddBox(geo, { -6, 0, 12 }, { 6, 9, 24 }, { 0.55f, 0.55f, 0.6f });            // building
    AddBox(geo, { -3, 3.2f, 5 }, { 3, 3.5f, 12 }, { 0.5f, 0.35f, 0.3f });        // canopy / roof slab (shelter test)
    AddBox(geo, { -3, 0, 5 }, { -2.7f, 3.2f, 5.3f }, { 0.3f, 0.3f, 0.3f });     // canopy posts
    AddBox(geo, { 2.7f, 0, 5 }, { 3, 3.2f, 5.3f }, { 0.3f, 0.3f, 0.3f });
    for (int i = 0; i < 6; ++i) AddBox(geo, { -30.0f + i * 12, 0, 40 }, { -26.0f + i * 12, 6.0f + (i % 3) * 5, 46 }, { 0.5f, 0.52f, 0.5f });
    ID3D11Buffer *vb; D3D11_BUFFER_DESC bd = {}; bd.ByteWidth = (UINT)(geo.size() * sizeof(Vtx)); bd.Usage = D3D11_USAGE_IMMUTABLE; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd = { geo.data(), 0, 0 }; CHECK(dev->CreateBuffer(&bd, &sd, &vb));
    std::vector<Vtx> fx; AddBox(fx, { 4, 0.5f, 9 }, { 5, 1.5f, 10 }, { 1.5f, 0.7f, 0.2f });
    ID3D11Buffer *vbFx; bd.ByteWidth = (UINT)(fx.size() * sizeof(Vtx)); sd.pSysMem = fx.data(); CHECK(dev->CreateBuffer(&bd, &sd, &vbFx));

    ID3D11Buffer *cbScene, *cbCam, *cbUI;   // dynamic, like the game's
    bd = {}; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = 256; CHECK(dev->CreateBuffer(&bd, nullptr, &cbScene));
    bd.ByteWidth = 32; CHECK(dev->CreateBuffer(&bd, nullptr, &cbCam));
    bd.ByteWidth = 144; CHECK(dev->CreateBuffer(&bd, nullptr, &cbUI));
    auto MapWrite = [&](ID3D11Buffer *buf, const void *data, size_t n) { D3D11_MAPPED_SUBRESOURCE m; CHECK(ctx->Map(buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); std::memcpy(m.pData, data, n); ctx->Unmap(buf, 0); };

    auto MakeTarget = [&](DXGI_FORMAT f, UINT bind, ID3D11Texture2D **t) { D3D11_TEXTURE2D_DESC d = {}; d.Width = W; d.Height = H; d.MipLevels = 1; d.ArraySize = 1; d.Format = f; d.SampleDesc.Count = 1; d.BindFlags = bind; CHECK(dev->CreateTexture2D(&d, nullptr, t)); };
    ID3D11Texture2D *sceneTex, *linZTex, *depthTex, *ldrTex;
    MakeTarget(DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, &sceneTex);
    MakeTarget(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, &linZTex);
    MakeTarget(DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL, &depthTex);
    MakeTarget(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, &ldrTex);
    ID3D11RenderTargetView *sceneRTV, *linZRTV, *ldrRTV; ID3D11ShaderResourceView *sceneSRV, *linZSRV; ID3D11DepthStencilView *dsv;
    CHECK(dev->CreateRenderTargetView(sceneTex, nullptr, &sceneRTV)); CHECK(dev->CreateShaderResourceView(sceneTex, nullptr, &sceneSRV));
    CHECK(dev->CreateRenderTargetView(linZTex, nullptr, &linZRTV)); CHECK(dev->CreateShaderResourceView(linZTex, nullptr, &linZSRV));
    CHECK(dev->CreateRenderTargetView(ldrTex, nullptr, &ldrRTV)); CHECK(dev->CreateDepthStencilView(depthTex, nullptr, &dsv));
    ID3D11Texture2D *staging; { D3D11_TEXTURE2D_DESC d = {}; d.Width = W; d.Height = H; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; CHECK(dev->CreateTexture2D(&d, nullptr, &staging)); }
    ID3D11DepthStencilState *dssOn, *dssOff; ID3D11BlendState *bsAdd; ID3D11SamplerState *samp; ID3D11RasterizerState *rs;
    { D3D11_DEPTH_STENCIL_DESC d = {}; d.DepthEnable = TRUE; d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; d.DepthFunc = D3D11_COMPARISON_LESS; CHECK(dev->CreateDepthStencilState(&d, &dssOn)); d = {}; CHECK(dev->CreateDepthStencilState(&d, &dssOff)); }
    { D3D11_BLEND_DESC d = {}; d.RenderTarget[0].BlendEnable = TRUE; d.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE; d.RenderTarget[0].DestBlend = D3D11_BLEND_ONE; d.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
      d.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; d.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; d.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; d.RenderTarget[0].RenderTargetWriteMask = 15; CHECK(dev->CreateBlendState(&d, &bsAdd)); }
    { D3D11_SAMPLER_DESC d = {}; d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; d.MaxLOD = D3D11_FLOAT32_MAX; CHECK(dev->CreateSamplerState(&d, &samp)); }
    { D3D11_RASTERIZER_DESC d = {}; d.FillMode = D3D11_FILL_SOLID; d.CullMode = D3D11_CULL_BACK; d.DepthClipEnable = TRUE; CHECK(dev->CreateRasterizerState(&d, &rs)); }

    const float zn = 0.1f, zf = 1000.0f;
    plugin::Preset presets[] = {
        MakePreset("city_rain", 0, 24000, 0, 1.0f),
        MakePreset("city_snow", 1, 9000, 0, 1.0f),
        MakePreset("desert_sandstorm", 2, 14000, 2, 1.0f),
        MakePreset("forest_mist_drizzle", 0, 7000, 3, 0.7f),
        MakePreset("camp_overcast", 0, 0, 4, 1.0f),
    };
    for (plugin::Preset &pr : presets) {
        plugin::g_preset = pr;
        plugin::s_gpuMsSum = 0; plugin::s_gpuMsCount = 0;
        int via = 0;
        for (int f = 0; f < frames; ++f) {
            float t = f / 60.0f; plugin::g_time = 10.0f + t;
            MSG msg; while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
            // ---------------- fake game frame
            ctx->ClearState();
            SceneBufferData cam = MakeCamera({ -1.0f + t * 0.6f, 1.7f, -2.0f }, { 1.0f, 2.4f, 14.0f }, 0.9f, float(W) / H, zn, zf);
            MapWrite(cbScene, &cam, sizeof cam);
            float camParam[8] = { zn, zf - zn, 0, 0, 0, 0, 0, 0 }; MapWrite(cbCam, camParam, sizeof camParam);
            D3D11_VIEWPORT vp = { 0, 0, (float)W, (float)H, 0, 1 }; ctx->RSSetViewports(1, &vp); ctx->RSSetState(rs);
            ID3D11RenderTargetView *mrt[2] = { sceneRTV, linZRTV };
            ctx->OMSetRenderTargets(2, mrt, dsv);
            float black[4] = { 0, 0, 0, 1 }, one[4] = { 1, 1, 1, 1 };
            ctx->ClearRenderTargetView(sceneRTV, black); ctx->ClearRenderTargetView(linZRTV, one); ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
            ctx->VSSetConstantBuffers(0, 1, &cbScene); ctx->PSSetConstantBuffers(13, 1, &cbCam);
            ctx->OMSetDepthStencilState(dssOn, 0);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(vsFs, nullptr, 0); ctx->PSSetShader(psSky, nullptr, 0); ctx->OMSetDepthStencilState(dssOff, 0); ctx->Draw(3, 0);
            ctx->OMSetDepthStencilState(dssOn, 0);
            UINT stride = sizeof(Vtx), off = 0;
            ctx->IASetInputLayout(il); ctx->IASetVertexBuffers(0, 1, &vb, &stride, &off);
            ctx->VSSetShader(vsScene, nullptr, 0); ctx->PSSetShader(psScene, nullptr, 0);
            ctx->Draw((UINT)geo.size(), 0);
            // effects: linear depth at t13, CamParam at b13, scene colour + depth bound
            ctx->OMSetRenderTargets(1, &sceneRTV, dsv);
            ctx->PSSetShaderResources(13, 1, &linZSRV);
            float bf[4] = {}; ctx->OMSetBlendState(bsAdd, bf, 0xffffffff);
            ctx->IASetVertexBuffers(0, 1, &vbFx, &stride, &off); ctx->PSSetShader(psEffect, nullptr, 0);
            ctx->Draw((UINT)fx.size(), 0);
            ctx->OMSetBlendState(nullptr, bf, 0xffffffff);
            // post: tonemap reads the scene colour -> primary injection trigger fires inside PSSetShaderResources
            ctx->OMSetRenderTargets(1, &ldrRTV, nullptr);
            ctx->PSSetShaderResources(0, 1, &sceneSRV); ctx->PSSetSamplers(0, 1, &samp);
            ctx->IASetInputLayout(nullptr); ctx->VSSetShader(vsFs, nullptr, 0); ctx->PSSetShader(psTone, nullptr, 0); ctx->OMSetDepthStencilState(dssOff, 0);
            ctx->Draw(3, 0);
            ID3D11ShaderResourceView *nullSRV = nullptr; ctx->PSSetShaderResources(0, 1, &nullSRV);
            // UI: SceneBuffer re-used with an ortho matrix (the plugin's GPU snapshot must not see this), cbUIParam at VS b1
            SceneBufferData ortho = MakeOrtho((float)W, (float)H); MapWrite(cbScene, &ortho, sizeof ortho);
            float ui[36] = {}; ui[28] = (float)W; ui[29] = (float)H; ui[32] = 40; ui[33] = 40; ui[34] = 360; ui[35] = 28;
            MapWrite(cbUI, ui, sizeof ui);
            ctx->VSSetConstantBuffers(0, 1, &cbScene); ctx->VSSetConstantBuffers(1, 1, &cbUI);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            ctx->VSSetShader(vsUI, nullptr, 0); ctx->PSSetShader(psUI, nullptr, 0);
            ctx->Draw(4, 0);
            ui[33] = 76; ui[34] = 220; ui[35] = 14; MapWrite(cbUI, ui, sizeof ui); ctx->Draw(4, 0);
            via = plugin::g_injectedVia;
            if (f == frames - 1) {
                ctx->CopyResource(staging, ldrTex);
                D3D11_MAPPED_SUBRESOURCE m; CHECK(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m));
                std::string path = dir + "\\out\\" + pr.name + (plugin::g_noMatrices ? "_nomatrix" : "") + (plugin::g_disablePrimary ? "_uifallback" : "") + ".bmp";
                SaveBMP(path.c_str(), (const uint8_t *)m.pData, W, H, m.RowPitch);
                ctx->Unmap(staging, 0);
            }
            sc->Present(show ? 1 : 0, 0);   // hooked: releases the per-frame captures
            plugin::CollectGpuTime();
        }
        std::printf("%-22s injected via %s, particles %5d, GPU %.3f ms (avg of %d)\n", pr.name,
                    via == 1 ? "PRIMARY(scene colour read)" : via == 2 ? "FALLBACK(first UI draw)" : "NONE",
                    pr.particles, plugin::s_gpuMsCount ? plugin::s_gpuMsSum / plugin::s_gpuMsCount : -1.0, plugin::s_gpuMsCount);
    }
    // resize path (what the game does when the user changes resolution / toggles borderless)
    HRESULT hr = sc->ResizeBuffers(3, 1600, 900, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
    std::printf("ResizeBuffers through hook: hr=0x%08lx\n", (unsigned long)hr);
    std::printf("done\n");
    return 0;
}
