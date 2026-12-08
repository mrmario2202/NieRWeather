#include "render.h"
#include <string>
#include "audio_out.h"
#include "footsteps.h"
#include "config.h"
#ifdef NIERWEATHER_DEVTOOLS
#include "devtools.h"
#endif
#include "game.h"
#include "hud.h"
#include "shaders.h"
#include "weather.h"
#include <d3d11.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <cstring>
#include "../third_party/minhook/include/MinHook.h"

extern "C" {
int nw_vt_swapchain_present(void);
int nw_vt_swapchain_present1(void);
int nw_vt_swapchain_resizebuffers(void);
int nw_vt_ctx_draw(void);
int nw_vt_ctx_drawindexed(void);
int nw_vt_ctx_drawinstanced(void);
int nw_vt_ctx_drawindexedinstanced(void);
int nw_vt_ctx_omsetrendertargets(void);
int nw_vt_ctx_omsetrtuav(void);
}

namespace nw {

template <class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

// ================================================================== vtable patching
static bool PatchSlot(void** vtbl, int idx, void* fn, void** orig) {
    DWORD old;
    if (!VirtualProtect(&vtbl[idx], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
    *orig = vtbl[idx];
    vtbl[idx] = fn;
    VirtualProtect(&vtbl[idx], sizeof(void*), old, &old);
    FlushInstructionCache(GetCurrentProcess(), &vtbl[idx], sizeof(void*));
    return true;
}

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using DrawFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT);
using DrawIndexedFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);
using DrawInstancedFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, UINT);
using DrawIndexedInstancedFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
using OMSetRTFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);
using OMSetRTUAVFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*,
                                              UINT, UINT, ID3D11UnorderedAccessView* const*, const UINT*);

static PresentFn oPresent = nullptr;
static Present1Fn oPresent1 = nullptr;
static ResizeFn oResize = nullptr;
static DrawFn oDraw = nullptr;
static DrawIndexedFn oDrawIndexed = nullptr;
static DrawInstancedFn oDrawInstanced = nullptr;
static DrawIndexedInstancedFn oDrawIndexedInstanced = nullptr;
static OMSetRTFn oOMSetRT = nullptr;
static OMSetRTUAVFn oOMSetRTUAV = nullptr;

// ================================================================== renderer state
static thread_local bool t_inOurCode = false;

struct Renderer {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* swap = nullptr;
    bool ctxHooked = false;
    bool failed = false;

    // backbuffer
    ID3D11Texture2D* backbuffer = nullptr;
    ID3D11RenderTargetView* bbRTV = nullptr;
    D3D11_TEXTURE2D_DESC bbDesc{};
    ID3D11Texture2D* sceneCopy = nullptr;           // copy of the target we draw into (format/size follow it)
    ID3D11ShaderResourceView* sceneSRV = nullptr;
    D3D11_TEXTURE2D_DESC sceneCopyDesc{};

    // HDR scene target (last screen-sized float RT drawn with the scene depth), AddRef'd
    ID3D11RenderTargetView* sceneRTV = nullptr;
    ID3D11Texture2D* sceneTex = nullptr;
    ID3D11DepthStencilView* sceneDSV = nullptr;     // the game's scene depth view, for hardware depth testing
    int sceneFrames = 0;

    // linear depth candidate: screen-sized R32_FLOAT target drawn with the scene depth (the game's depth pre-pass)
    ID3D11Resource* linCand = nullptr;            // retained until EndFrame/resize, even if the game unbinds/releases it
    int linCandDraws = 0;
    ID3D11Texture2D* linTex = nullptr;              // AddRef'd
    ID3D11ShaderResourceView* linSRV = nullptr;
    ID3D11Texture2D* linCopy = nullptr;             // when the game's has no SRV flag
    ID3D11Texture2D* probeStaging = nullptr;
    // GPU timing of the weather pass (logged)
    ID3D11Query* qDisjoint[4] = {};
    ID3D11Query* qBegin[4] = {};
    ID3D11Query* qEnd[4] = {};
    int qFrame = 0;
    bool qIssued[4] = {};
    double gpuMsSum = 0; int gpuMsN = 0; float gpuMsMax = 0;
    int profileLeft = 0, profileN = 0, profileSkip = 0;
    double profileSum = 0; float profileMax = 0;
    double lastProbe = 0;

    // depth
    ID3D11Texture2D* depthTex = nullptr;        // game's chosen depth buffer (AddRef'd)
    ID3D11Texture2D* depthCopy = nullptr;       // our SRV-able copy when the game's has no SRV flag
    ID3D11ShaderResourceView* depthSRV = nullptr;
    D3D11_TEXTURE2D_DESC depthDesc{};
    bool depthNeedsCopy = false;

    // pipeline
    ID3D11VertexShader* vsFull = nullptr;
    ID3D11VertexShader* vsPart = nullptr;
    ID3D11PixelShader* psAtmos = nullptr;
    ID3D11PixelShader* psPart = nullptr;
    ID3D11PixelShader* psOpen = nullptr;
    ID3D11PixelShader* psDbgDepth = nullptr;
    ID3D11PixelShader* psDbgOpen = nullptr;
    ID3D11PixelShader* psEnv = nullptr;
    ID3D11PixelShader* psEnvFade = nullptr;
    // remembered surroundings for off-screen puddle reflections (256 x 256 paraboloid of the sky dome)
    ID3D11Texture2D* envTex = nullptr;
    ID3D11RenderTargetView* envRTV = nullptr;
    ID3D11ShaderResourceView* envSRV = nullptr;
    ID3D11BlendState* blendEnv = nullptr;
    ID3D11BlendState* blendEnvFade = nullptr;
    float envCam[3] = {0, 0, 0}; // fixed origin of remembered surroundings
    float envPrevCam[3] = {0, 0, 0};
    double envLastUpdate = 0;
    float envFadeAge = 0;
    bool envWasActive = false;
    int envZone = -1;
    bool envOff = false;   // test: compare reflections with / without the memory
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState* blendOff = nullptr;
    ID3D11BlendState* blendAlpha = nullptr;
    ID3D11DepthStencilState* dsOff = nullptr;
    ID3D11DepthStencilState* dsTestLE = nullptr;      // read-only depth test, standard Z
    ID3D11DepthStencilState* dsTestGE = nullptr;      // read-only depth test, reversed Z
    ID3D11RasterizerState* rsNoCull = nullptr;
    ID3D11SamplerState* samp = nullptr;

    // openness readback
    ID3D11Texture2D* openTex = nullptr;             // 1x1 RGBA32F: x openness, y sky/scene brightness reference
    ID3D11RenderTargetView* openRTV = nullptr;
    ID3D11ShaderResourceView* openSRV = nullptr;
    ID3D11Texture2D* openPrev = nullptr;            // last frame's result: the brightness reference is persistent
    ID3D11ShaderResourceView* openPrevSRV = nullptr;
    ID3D11Texture2D* openStaging[6] = {};   // readback FIFO: copies wait here until the GPU has finished them
    int openFrame = 0, openHead = 0, openPending = 0, openMissed = 0;
    float openness = 1.f;      // smoothed
    float opennessRaw = 1.f;
    float refLuma = 0.f;       // learned sky brightness reference (diagnostics)

    // per-frame tracking (render thread)
    ID3D11Resource* curRT0 = nullptr;           // not AddRef'd (identity only)
    ID3D11Resource* curDSV = nullptr;
    struct DsvCount { ID3D11Resource* res; ID3D11DepthStencilView* view; int draws; bool screenSized; };
    DsvCount dsvCounts[8] = {};
    int dsvCountN = 0;
    bool injectedThisFrame = false;
    bool skipWeather = false;           // test capture (shotdiff): this frame is drawn without the weather
    bool resetRef = false;              // test: forget the learned sky brightness / openness (relearn from this view)
    bool sceneBoundThisFrame = false;   // a scene candidate was bound with the scene depth this frame (diagnostics only)
    bool sceneDrawnThisFrame = false;   // the HDR scene target received draws with the scene depth this frame
    // A screen-sized float target bound with the scene depth becomes the scene target only once the game draws into it:
    // the game also binds such targets before lighting has filled them and after bloom with no draws at all, and the
    // weather drawn into either is overwritten or never shown.
    ID3D11Texture2D* pendSceneTex = nullptr;          // not AddRef'd: bound to the context while pending
    ID3D11RenderTargetView* pendSceneRTV = nullptr;
    ID3D11DepthStencilView* pendSceneDSV = nullptr;
    int bindsThisFrame = 0, sceneDrawsThisFrame = 0;
    int earlyHalfBinds = 0;             // half-size binds after a scene bind but before any scene draw (per status period)
    bool logInjectNext = true;          // describe the next injection (the first one, and after the loaded rooms change)
    const void* lastLoggedScene = nullptr;
    const void* prevLoggedScene = nullptr;
    double lastSceneLog = 0;
    uint32_t roomHash = 0;
    int roomDumps = 0;
    double roomDumpAt = 0, lastRoomDump = 0;
    // render health: the weather sound follows the picture (see UpdateRenderHealth)
    bool drewThisFrame = false;
    float renderMissing = 0.f;
    bool renderOk = true;
    bool autoFallback = false;          // Present mode chosen automatically (switches back if the scene shows up)
    int noLinFrames = 0;                // scene frames without a linear depth target
    int cfgDebugView = 0;               // DebugView from the ini (F11 changes stay until the ini value changes)
    int framesInWorld = 0, beforeUIFrames = 0;
    bool usePresentMode = false;

    // frame-structure log
    int logFramesLeft = 0;
    int logDrawsSinceBind = 0;

    // simulation
    GameState gs{};
    WeatherOutput wo{};
    double lastTime = 0;
    float frameDt = 0;   // seconds since the previous Present
    // the game's own volume sliders (0..1), read twice a second: weather follows Master x Environment,
    // footsteps and the alert ring follow Master x Sound Effects
    float gameEnvGain = 1.f, gameSeGain = 1.f, gameVolPoll = 0.f;
    float lastRaw[4] = {-1, -1, -1, -1};
    float time = 0;
    double windOffX = 0, windOffZ = 0;   // integrated wind displacement for the particles
    float mistFloor = 0;                 // world height the low mist settles on (follows the ground the player walks on)
    bool mistInit = false;
    double lastStatusLog = 0;
    float wetTimer = 0;
    // footsteps
    bool stepHave = false;
    float3 stepPrev{};
    // footprints in snow
    struct Print { float x, y, z, yaw, t; };
    Print prints[48] = {};
    int printNext = 0;
    Print steps[8] = {};   // recent footfalls in puddles (splashes)
    int stepNext = 0;
    float printClock = 0, fpAcc = 0, fpVy = 0, fpSide = 1, fpAir = 0;
    bool fpHave = false;
    float3 fpPrev{};
    float stepDist = 0, stepAir = 0, stepVy = 0, stepSpeed = 0;
    int stepCount = 0;
    int stepKinds[3] = {};
    int stepLandings = 0;
    bool stepLeft = false;
    double stepLastLog = 0;
    int wetCalls = 0;
    bool keyDown[6] = {};
    int debugView = 0;
    bool presentSeen = false;
} R;

// The pending scene candidate holds references: a ClearState or an unhooked unbind must not leave dangling pointers.
static void ClearPendingScene() {
    SafeRelease(R.pendSceneTex);
    SafeRelease(R.pendSceneRTV);
    SafeRelease(R.pendSceneDSV);
}

static void ReleaseSizeDependent() {
    R.envWasActive = false; // the next view may use a different resolution/brightness reference
    SafeRelease(R.bbRTV);
    SafeRelease(R.backbuffer);
    SafeRelease(R.sceneSRV);
    SafeRelease(R.sceneCopy);
    SafeRelease(R.sceneRTV);
    SafeRelease(R.sceneTex);
    SafeRelease(R.sceneDSV);
    SafeRelease(R.linSRV);
    SafeRelease(R.linCopy);
    SafeRelease(R.linTex);
    SafeRelease(R.linCand);
    SafeRelease(R.depthSRV);
    SafeRelease(R.depthCopy);
    SafeRelease(R.depthTex);
    for (int i = 0; i < R.dsvCountN; ++i) SafeRelease(R.dsvCounts[i].res);
    R.dsvCountN = 0;
    R.curRT0 = R.curDSV = nullptr;
    ClearPendingScene();
    R.lastLoggedScene = R.prevLoggedScene = nullptr;
}

// ================================================================== shader compilation
using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT,
                                      ID3DBlob**, ID3DBlob**);
static D3DCompileFn g_compile = nullptr;

static ID3DBlob* Compile(const char* src, size_t len, const char* entry, const char* target) {
    ID3DBlob *code = nullptr, *err = nullptr;
    HRESULT hr = g_compile(src, len, "NieRWeather.hlsl", nullptr, nullptr, entry, target,
                           D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr)) {
        Log("shader %s failed: %s", entry, err ? (const char*)err->GetBufferPointer() : "?");
        SafeRelease(err);
        return nullptr;
    }
    SafeRelease(err);
    return code;
}

// Compiles every shader from `src`; the live set is only replaced when all of them succeed.
static bool BuildShaders(const char* src, size_t len) {
    struct { const char* e; bool vs; IUnknown** out; } list[] = {
        {"VS_Fullscreen", true, (IUnknown**)&R.vsFull}, {"VS_Particles", true, (IUnknown**)&R.vsPart},
        {"PS_Atmosphere", false, (IUnknown**)&R.psAtmos}, {"PS_Particles", false, (IUnknown**)&R.psPart},
        {"PS_Openness", false, (IUnknown**)&R.psOpen}, {"PS_DebugDepth", false, (IUnknown**)&R.psDbgDepth},
        {"PS_DebugOpen", false, (IUnknown**)&R.psDbgOpen}, {"PS_EnvUpdate", false, (IUnknown**)&R.psEnv},
        {"PS_EnvFade", false, (IUnknown**)&R.psEnvFade},
    };
    const int N = (int)(sizeof(list) / sizeof(list[0]));
    IUnknown* made[12] = {};
    bool ok = true;
    for (int i = 0; i < N && ok; ++i) {
        ID3DBlob* b = Compile(src, len, list[i].e, list[i].vs ? "vs_5_0" : "ps_5_0");
        if (!b) { ok = false; break; }
        HRESULT hr = list[i].vs
            ? R.dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, (ID3D11VertexShader**)&made[i])
            : R.dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, (ID3D11PixelShader**)&made[i]);
        b->Release();
        if (FAILED(hr)) { Log("render: create shader %s failed 0x%08lx", list[i].e, hr); ok = false; }
    }
    if (!ok) { for (auto*& m : made) if (m) m->Release(); return false; }
    for (int i = 0; i < N; ++i) { if (*list[i].out) (*list[i].out)->Release(); *list[i].out = made[i]; }
    return true;
}

// Developer aid: a NieRWeather.hlsl next to the DLL replaces the built-in shaders and is reloaded when it changes.
static FILETIME g_hlslTime = {};
static bool LoadShaderOverride(bool initial) {
    std::wstring path = std::wstring(PluginDir()) + L"NieRWeather.hlsl";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) {
        if (g_hlslTime.dwLowDateTime | g_hlslTime.dwHighDateTime) {   // override deleted: back to the built-in shaders
            g_hlslTime = {};
            bool ok = BuildShaders(kShaderSource, sizeof(kShaderSource) - 1);
            Log("render: shader override removed, built-in shaders %s", ok ? "restored" : "FAILED");
        }
        return false;
    }
    if (!initial && CompareFileTime(&fa.ftLastWriteTime, &g_hlslTime) == 0) return false;
    g_hlslTime = fa.ftLastWriteTime;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    std::string src;
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) src.append(buf, n);
    fclose(f);
    bool ok = !src.empty() && BuildShaders(src.data(), src.size());
    Log("render: shader override NieRWeather.hlsl %s", ok ? "loaded" : "FAILED (keeping previous shaders)");
    return ok;
}

static constexpr UINT kFrameCBSize = 2304;   // FrameCB (checked below)

static bool CreatePipeline() {
    HMODULE dc = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dc) { Log("render: d3dcompiler_47.dll not found"); return false; }
    g_compile = (D3DCompileFn)GetProcAddress(dc, "D3DCompile");
    if (!g_compile) return false;

    if (!BuildShaders(kShaderSource, sizeof(kShaderSource) - 1)) return false;
    LoadShaderOverride(true);

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = kFrameCBSize;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(R.dev->CreateBuffer(&bd, nullptr, &R.cb))) return false;

    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    R.dev->CreateBlendState(&bl, &R.blendOff);
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    R.dev->CreateBlendState(&bl, &R.blendAlpha);
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;          // reflection memory: alpha accumulates "seen"
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    R.dev->CreateBlendState(&bl, &R.blendEnv);
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_BLEND_FACTOR;
    R.dev->CreateBlendState(&bl, &R.blendEnvFade);

    D3D11_DEPTH_STENCIL_DESC ds = {};
    R.dev->CreateDepthStencilState(&ds, &R.dsOff);
    ds.DepthEnable = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    R.dev->CreateDepthStencilState(&ds, &R.dsTestLE);
    ds.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    R.dev->CreateDepthStencilState(&ds, &R.dsTestGE);
    D3D11_RASTERIZER_DESC rs = {};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = FALSE;
    R.dev->CreateRasterizerState(&rs, &R.rsNoCull);
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    R.dev->CreateSamplerState(&sd, &R.samp);

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = 1;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    static const float kZero4[4] = {0, 0, 0, 0};
    D3D11_SUBRESOURCE_DATA zero = {kZero4, sizeof(kZero4), 0};
    if (FAILED(R.dev->CreateTexture2D(&td, &zero, &R.openTex))) return false;
    R.dev->CreateRenderTargetView(R.openTex, nullptr, &R.openRTV);
    R.dev->CreateShaderResourceView(R.openTex, nullptr, &R.openSRV);
    if (FAILED(R.dev->CreateTexture2D(&td, &zero, &R.openPrev))) return false;
    R.dev->CreateShaderResourceView(R.openPrev, nullptr, &R.openPrevSRV);
    {   // optional: without it, off-screen reflections fall back to the overcast colour
        D3D11_TEXTURE2D_DESC ed = td;
        ed.Width = ed.Height = 256;
        ed.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (SUCCEEDED(R.dev->CreateTexture2D(&ed, nullptr, &R.envTex)) &&
            SUCCEEDED(R.dev->CreateRenderTargetView(R.envTex, nullptr, &R.envRTV)) &&
            SUCCEEDED(R.dev->CreateShaderResourceView(R.envTex, nullptr, &R.envSRV))) {
            const float clear[4] = {0, 0, 0, 0};
            R.ctx->ClearRenderTargetView(R.envRTV, clear);
        } else {
            SafeRelease(R.envSRV); SafeRelease(R.envRTV); SafeRelease(R.envTex);
            Log("render: reflection memory unavailable");
        }
    }
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (auto& s : R.openStaging)
        if (FAILED(R.dev->CreateTexture2D(&td, nullptr, &s))) return false;
    D3D11_QUERY_DESC qd = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    D3D11_QUERY_DESC qt = {D3D11_QUERY_TIMESTAMP, 0};
    for (int i = 0; i < 4; ++i) {
        R.dev->CreateQuery(&qd, &R.qDisjoint[i]);
        R.dev->CreateQuery(&qt, &R.qBegin[i]);
        R.dev->CreateQuery(&qt, &R.qEnd[i]);
    }
    Log("render: pipeline created");
    return true;
}

// ================================================================== formats
static DXGI_FORMAT TypedColor(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        default: return f;
    }
}
static DXGI_FORMAT DepthSRVFormat(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
        case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
        default: return DXGI_FORMAT_UNKNOWN;
    }
}
static DXGI_FORMAT DepthTypeless(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24G8_TYPELESS;
        case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_TYPELESS;
        case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32G8X24_TYPELESS;
        case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_TYPELESS;
        default: return f;
    }
}

// ================================================================== size-dependent resources
static bool EnsureBackbuffer() {
    if (R.backbuffer) return true;
    if (FAILED(R.swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&R.backbuffer))) return false;
    R.backbuffer->GetDesc(&R.bbDesc);
    D3D11_RENDER_TARGET_VIEW_DESC rd = {};
    rd.Format = TypedColor(R.bbDesc.Format);
    rd.ViewDimension = R.bbDesc.SampleDesc.Count > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(R.dev->CreateRenderTargetView(R.backbuffer, &rd, &R.bbRTV))) { Log("render: backbuffer RTV failed"); return false; }
    Log("render: backbuffer %ux%u format %d samples %u", R.bbDesc.Width, R.bbDesc.Height, (int)R.bbDesc.Format,
        R.bbDesc.SampleDesc.Count);
    return true;
}

// A shader-readable copy of `target` (the texture weather is drawn into), recreated when its format/size changes.
static bool EnsureSceneCopy(ID3D11Texture2D* target) {
    D3D11_TEXTURE2D_DESC td;
    target->GetDesc(&td);
    if (td.SampleDesc.Count != 1) return false;
    if (R.sceneCopy && R.sceneCopyDesc.Width == td.Width && R.sceneCopyDesc.Height == td.Height && R.sceneCopyDesc.Format == td.Format)
        return true;
    SafeRelease(R.sceneSRV);
    SafeRelease(R.sceneCopy);
    D3D11_TEXTURE2D_DESC cd = td;
    cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.CPUAccessFlags = 0;
    cd.MiscFlags = 0;
    cd.MipLevels = 1;
    if (FAILED(R.dev->CreateTexture2D(&cd, nullptr, &R.sceneCopy))) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.Format = TypedColor(cd.Format);
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    if (FAILED(R.dev->CreateShaderResourceView(R.sceneCopy, &sd, &R.sceneSRV))) { SafeRelease(R.sceneCopy); return false; }
    R.sceneCopyDesc = td;
    Log("render: scene copy %ux%u format %d", td.Width, td.Height, (int)td.Format);
    return true;
}

// Could this texture be the game's 3D scene (depth or colour)? Its aspect ratio matches the window and it is between
// 0.4x and 4x the window's width: the internal render resolution can differ from the window (resolution mods such as
// FAR, render scaling, supersampling). Square shadow maps and small effect buffers don't qualify.
static bool SceneSized(UINT w, UINT h) {
    if (!R.bbDesc.Width || !R.bbDesc.Height || !w || !h) return false;
    float aspect = (float)w / h, bbAspect = (float)R.bbDesc.Width / R.bbDesc.Height;
    float scale = (float)w / R.bbDesc.Width;
    return fabsf(aspect / bbAspect - 1.f) < 0.03f && scale > 0.4f && scale < 4.01f;
}

// A cache belongs to a place, not to the previous frame's position. Slow travel
// must invalidate it too; separate jump detection covers jumps across that origin.
static bool TrackReflectionHistory(float3 camera, int zone, double now, float* elapsed) {
    bool valid = std::isfinite(camera.x) && std::isfinite(camera.y) && std::isfinite(camera.z) && std::isfinite(now);
    *elapsed = 0;
    if (!valid) { R.envWasActive = false; return true; }
    const float current[3] = {camera.x, camera.y, camera.z};
    float distance = 0, jump = 0;
    for (int i=0; i<3; ++i) {
        float d = current[i] - R.envCam[i], j = current[i] - R.envPrevCam[i];
        distance += d*d; jump += j*j;
    }
    double gap = now - R.envLastUpdate;
    bool reset = !R.envWasActive || zone != R.envZone || distance > 30.f*30.f || jump > 50.f*50.f || gap < 0 || gap > 60;
    if (reset) {
        for (int i=0; i<3; ++i) R.envCam[i] = current[i];
        R.envFadeAge = 0;
    } else *elapsed = (float)gap;
    for (int i=0; i<3; ++i) R.envPrevCam[i] = current[i];
    R.envZone = zone; R.envLastUpdate = now; R.envWasActive = true;
    return reset;
}

// Decay premultiplied RGB and coverage together so confidence fades without
// changing the remembered colour. A half-second cadence avoids per-frame FP16 rounding drift.
static void DrawReflectionDecay(float seconds) {
    float retention = exp2f(-seconds / 20.f);
    float factor[4] = {retention,retention,retention,retention};
    R.ctx->OMSetBlendState(R.blendEnvFade, factor, 0xffffffff);
    R.ctx->PSSetShader(R.psEnvFade, nullptr, 0);
    oDraw(R.ctx, 3, 0);
}

static void ChooseDepth(ID3D11Resource* res) {
    if (!res) return;
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex))) return;
    if (tex == R.depthTex) { tex->Release(); return; }
    // Linear depth belongs to the old scene-depth generation. Relearn it from
    // this replacement's draw calls before reconstructing any world surfaces.
    SafeRelease(R.linSRV);
    SafeRelease(R.linCopy);
    SafeRelease(R.linTex);
    SafeRelease(R.linCand);
    R.linCandDraws = 0;
    R.noLinFrames = 0;
    SafeRelease(R.depthSRV);
    SafeRelease(R.depthCopy);
    SafeRelease(R.depthTex);
    R.depthTex = tex;
    tex->GetDesc(&R.depthDesc);
    DXGI_FORMAT srvFmt = DepthSRVFormat(R.depthDesc.Format);
    Log("render: scene depth %ux%u format %d samples %u bind 0x%x", R.depthDesc.Width, R.depthDesc.Height,
        (int)R.depthDesc.Format, R.depthDesc.SampleDesc.Count, R.depthDesc.BindFlags);
    if (srvFmt == DXGI_FORMAT_UNKNOWN || R.depthDesc.SampleDesc.Count > 1) {
        Log("render: depth format/MSAA unsupported - particles will not be occluded");
        return;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.Format = srvFmt;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    R.depthNeedsCopy = !(R.depthDesc.BindFlags & D3D11_BIND_SHADER_RESOURCE) ||
                       R.depthDesc.Format == DXGI_FORMAT_D24_UNORM_S8_UINT || R.depthDesc.Format == DXGI_FORMAT_D32_FLOAT ||
                       R.depthDesc.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT || R.depthDesc.Format == DXGI_FORMAT_D16_UNORM;
    if (!R.depthNeedsCopy) {
        if (FAILED(R.dev->CreateShaderResourceView(R.depthTex, &sd, &R.depthSRV))) R.depthNeedsCopy = true;
    }
    if (R.depthNeedsCopy) {
        Log("render: scene depth is not shader-readable; using hardware depth test + linear depth target instead");
        return;
        D3D11_TEXTURE2D_DESC cd = R.depthDesc;
        cd.Format = DepthTypeless(cd.Format);
        cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        cd.MiscFlags = 0;
        cd.Usage = D3D11_USAGE_DEFAULT;
        cd.CPUAccessFlags = 0;
        if (FAILED(R.dev->CreateTexture2D(&cd, nullptr, &R.depthCopy)) ||
            FAILED(R.dev->CreateShaderResourceView(R.depthCopy, &sd, &R.depthSRV))) {
            Log("render: could not create depth copy - particles will not be occluded");
            SafeRelease(R.depthCopy);
            SafeRelease(R.depthSRV);
        } else {
            Log("render: using depth copy (game depth has no SRV binding)");
        }
    }
}

// ================================================================== state backup
struct StateBackup {
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11UnorderedAccessView* uav[D3D11_PS_CS_UAV_REGISTER_COUNT] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11BlendState* blend = nullptr; float blendFactor[4]; UINT sampleMask = 0;
    ID3D11DepthStencilState* ds = nullptr; UINT stencilRef = 0;
    ID3D11RasterizerState* rs = nullptr;
    D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT vpN = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    ID3D11InputLayout* layout = nullptr; D3D11_PRIMITIVE_TOPOLOGY topo{};
    ID3D11Buffer* vb = nullptr; UINT vbStride = 0, vbOffset = 0;
    ID3D11Buffer* ib = nullptr; DXGI_FORMAT ibFmt{}; UINT ibOffset = 0;
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr; ID3D11DomainShader* dsh = nullptr;
    ID3D11Buffer* vsCB = nullptr; ID3D11Buffer* psCB = nullptr;
    ID3D11ShaderResourceView* psSRV[4] = {}; ID3D11ShaderResourceView* vsSRV[3] = {};
    ID3D11SamplerState* psSamp = nullptr;
    // Dynamic-linkage instances are part of the shader binding, not the shader object.
    ID3D11ClassInstance* classes[5][D3D11_SHADER_MAX_INTERFACES] = {};
    UINT classN[5] = {}; // VS, PS, GS, HS, DS


    void Save(ID3D11DeviceContext* c) {
        c->OMGetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv,
            0, D3D11_PS_CS_UAV_REGISTER_COUNT, uav);
        c->OMGetBlendState(&blend, blendFactor, &sampleMask);
        c->OMGetDepthStencilState(&ds, &stencilRef);
        c->RSGetState(&rs);
        vpN = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        c->RSGetViewports(&vpN, vp);
        c->IAGetInputLayout(&layout);
        c->IAGetPrimitiveTopology(&topo);
        c->IAGetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
        c->IAGetIndexBuffer(&ib, &ibFmt, &ibOffset);
        // GetShader counts are in/out capacities; reset them on every Save/Restore reuse.
        for (auto& n : classN) n = D3D11_SHADER_MAX_INTERFACES;
        c->VSGetShader(&vs, classes[0], &classN[0]);
        c->PSGetShader(&ps, classes[1], &classN[1]);
        c->GSGetShader(&gs, classes[2], &classN[2]);
        c->HSGetShader(&hs, classes[3], &classN[3]);
        c->DSGetShader(&dsh, classes[4], &classN[4]);
        c->VSGetConstantBuffers(0, 1, &vsCB);
        c->PSGetConstantBuffers(0, 1, &psCB);
        c->PSGetShaderResources(0, 4, psSRV);
        c->VSGetShaderResources(0, 3, vsSRV);
        c->PSGetSamplers(0, 1, &psSamp);
    }
    void Restore(ID3D11DeviceContext* c) {
        ID3D11ShaderResourceView* nullSRV[3] = {};
        c->PSSetShaderResources(0, 3, nullSRV);
        c->VSSetShaderResources(0, 3, nullSRV);
        UINT rtCount = 0;
        for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) if (rtv[i]) rtCount = i + 1;
        if (rtCount == D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT) {
            oOMSetRT(c, rtCount, rtv, dsv);
        } else {
            // RTV/UAV slots overlap. Restoring eight RTV slots used to erase
            // valid pixel UAVs, including those supplied by another graphics mod.
            UINT keepCounts[D3D11_PS_CS_UAV_REGISTER_COUNT];
            for (auto& count : keepCounts) count = UINT(-1); // never reset append/consume counters
            c->OMSetRenderTargetsAndUnorderedAccessViews(rtCount, rtv, dsv, rtCount,
                D3D11_PS_CS_UAV_REGISTER_COUNT - rtCount, uav + rtCount, keepCounts + rtCount);
        }
        c->OMSetBlendState(blend, blendFactor, sampleMask);
        c->OMSetDepthStencilState(ds, stencilRef);
        c->RSSetState(rs);
        c->RSSetViewports(vpN, vp);
        c->IASetInputLayout(layout);
        c->IASetPrimitiveTopology(topo);
        c->IASetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
        c->IASetIndexBuffer(ib, ibFmt, ibOffset);
        c->VSSetShader(vs, classes[0], classN[0]);
        c->PSSetShader(ps, classes[1], classN[1]);
        c->GSSetShader(gs, classes[2], classN[2]);
        c->HSSetShader(hs, classes[3], classN[3]);
        c->DSSetShader(dsh, classes[4], classN[4]);
        c->VSSetConstantBuffers(0, 1, &vsCB);
        c->PSSetConstantBuffers(0, 1, &psCB);
        c->PSSetShaderResources(0, 4, psSRV);
        c->VSSetShaderResources(0, 3, vsSRV);
        c->PSSetSamplers(0, 1, &psSamp);
        for (auto& r : rtv) SafeRelease(r);
        for (auto& view : uav) SafeRelease(view);
        for (auto& stage : classes) for (auto& instance : stage) SafeRelease(instance);
        for (auto& n : classN) n = 0;
        SafeRelease(dsv); SafeRelease(blend); SafeRelease(ds); SafeRelease(rs); SafeRelease(layout);
        SafeRelease(vb); SafeRelease(ib); SafeRelease(vs); SafeRelease(ps); SafeRelease(gs); SafeRelease(hs); SafeRelease(dsh);
        SafeRelease(vsCB); SafeRelease(psCB); SafeRelease(psSRV[0]); SafeRelease(psSRV[1]); SafeRelease(psSRV[2]); SafeRelease(psSRV[3]);
        SafeRelease(vsSRV[0]); SafeRelease(vsSRV[1]); SafeRelease(vsSRV[2]); SafeRelease(psSamp);
    }
};

// ================================================================== drawing
struct alignas(16) FrameCB {
    float viewProj[16];
    float invView[16];
    float camPosTime[4];
    float screen[4];
    float depthSize[4];
    float depthParams[4];
    float fog[4];
    float grade[4];
    float tint[4];
    float misc[4];
    float particle[4];
    float wind[4];
    float proj[4];
    float wet[4];
    float player[4];
    float bolt0[4];   // xyz bolt base (camera height, far away), w intensity
    float bolt1[4];   // x seed, y distance
    float snow[4];    // x cover, y melting
    float windOff[4]; // xz wind displacement; y precise surface occlusion, w disable SSR
    float mist[4];    // x mist floor height, y falloff (1/m), z even share
    float printBounds[4];      // xz min, xz max of the live footprints
    float printGroup[4][4];    // the same per group of 12 consecutive prints (a stretch of the trail)
    float steps[8][4];         // footfalls in puddles: xyz, w = seconds since (-1 = none)
    float printPos[48][4];     // xyz
    float printDir[48][4];     // xy = cos/sin of heading, z = strength
};

// Snowfall depth layers drawn inside the one snow draw (same instance budget): the Low/Medium/High presets set
// ParticleDensity 0.5/0.75/1.0, so the same setting picks 1 (mid only), 2 (+ far) or 3 (+ near) layers.
static float SnowLayers(float particleDensity) {
    return particleDensity >= 0.9f ? 3.f : particleDensity >= 0.6f ? 2.f : 1.f;
}

// what the particle pass actually used in the last frame (status prints it, so a tester can verify ParticleDensity live)
static struct { float density = 0, vis = 0; int rain = 0, snow = 0, sand = 0; float snowLayers = 0; } g_lastParticles;

// footprints fade as fresh snow fills them in
static void FillFootprints(FrameCB& f) {
    float mnx = 1e9f, mnz = 1e9f, mxx = -1e9f, mxz = -1e9f;
    float g[4][4];
    for (auto& b : g) { b[0] = b[1] = 1e9f; b[2] = b[3] = -1e9f; }
    for (int i = 0; i < 48; ++i) {
        const auto& p = R.prints[i];
        float age = R.printClock - p.t;
        float a = p.t > 0.f ? 1.f - smooth01((age - 50.f) / 70.f) : 0.f;
        a *= smooth01(age / 0.25f);   // pressed in as the foot lands
        f.printPos[i][0] = p.x; f.printPos[i][1] = p.y; f.printPos[i][2] = p.z;
        f.printDir[i][0] = cosf(p.yaw); f.printDir[i][1] = sinf(p.yaw); f.printDir[i][2] = a;
        if (a > 0.f) {
            mnx = fminf(mnx, p.x); mnz = fminf(mnz, p.z); mxx = fmaxf(mxx, p.x); mxz = fmaxf(mxz, p.z);
            float* b = g[i / 12];
            b[0] = fminf(b[0], p.x); b[1] = fminf(b[1], p.z); b[2] = fmaxf(b[2], p.x); b[3] = fmaxf(b[3], p.z);
        }
    }
    const float pad = 0.45f;   // print + scuffed ring radius
    f.printBounds[0] = mnx - pad; f.printBounds[1] = mnz - pad; f.printBounds[2] = mxx + pad; f.printBounds[3] = mxz + pad;
    for (int k = 0; k < 4; ++k) {
        f.printGroup[k][0] = g[k][0] - pad; f.printGroup[k][1] = g[k][1] - pad;
        f.printGroup[k][2] = g[k][2] + pad; f.printGroup[k][3] = g[k][3] + pad;
    }
    for (int i = 0; i < 8; ++i) {
        const auto& s = R.steps[i];
        float age = R.printClock - s.t;
        f.steps[i][0] = s.x; f.steps[i][1] = s.y; f.steps[i][2] = s.z;
        f.steps[i][3] = (s.t > 0.f && age < 1.f) ? age : -1.f;
    }
}

// Footprints: one per stride while the followed character is on the ground and there is snow cover, left / right
// alternating. Independent of the (optional) footstep sounds.
static float FPuddleNoise(float x, float z);

// A foot comes down at (x, y, z): a print in snow, a splash in a puddle.
static void Footfall(float x, float y, float z, float yaw, bool snow, float puddleLvl) {
    if (snow) {
        auto& pr = R.prints[R.printNext];
        R.printNext = (R.printNext + 1) % 48;
        pr = {x, y, z, yaw, R.printClock};
    } else if (FPuddleNoise(x, z) > lerpf(1.02f, 0.56f, puddleLvl) + 0.04f) {   // same puddles as the shader
        auto& st = R.steps[R.stepNext];
        R.stepNext = (R.stepNext + 1) % 8;
        st = {x, y, z, yaw, R.printClock};
    }
}

// Footfalls of the followed character: one per stride while grounded (left / right alternating, stride length from
// speed) and both feet on landing. Independent of the (optional) footstep sounds.
static void UpdateFootprints(float dt) {
    const GameState& gs = R.gs;
    if (IsPausedUI(gs) || dt <= 0.f) return;
    R.printClock += dt;
    float cover = 0.25f + 0.75f * R.openness;
    bool snow = R.wo.snowCover >= 0.15f && !R.wo.snowMelting;
    // as the shader: puddle level, and no puddles at all while any snow shows (melting slush included)
    float puddleLvl = R.wo.snowCover * cover > 0.02f ? 0.f : clamp01(R.wo.groundWet * 1.4f * cover);
    if (!gs.playerValid || IsSuppressed(gs) || (!snow && puddleLvl < 0.02f)) { R.fpHave = false; return; }
    float3 p = gs.playerPos;
    if (!R.fpHave) { R.fpPrev = p; R.fpHave = true; R.fpAcc = 0.f; R.fpVy = 0.f; R.fpAir = 0.f; return; }
    float dx = p.x - R.fpPrev.x, dy = p.y - R.fpPrev.y, dz = p.z - R.fpPrev.z;
    R.fpPrev = p;
    if (dx * dx + dy * dy + dz * dz > 9.f) { R.fpAcc = 0.f; return; }   // teleport / respawn
    R.fpVy = approach(R.fpVy, dy / dt, dt, 0.08f);
    if (fabsf(R.fpVy) > 1.5f) { R.fpAcc = 0.f; R.fpAir += dt; return; }   // jumping / falling / gliding
    float h = sqrtf(dx * dx + dz * dz);
    float yaw = h > 1e-5f ? atan2f(dz, dx) : 0.f;
    if (R.fpAir > 0.45f) {   // landing: both feet
        for (int side = -1; side <= 1; side += 2)
            Footfall(p.x - sinf(yaw) * 0.12f * side, p.y, p.z + cosf(yaw) * 0.12f * side, yaw, snow, puddleLvl);
        R.fpAcc = 0.f;
    }
    R.fpAir = 0.f;
    if (h < 1e-5f) return;
    R.fpAcc += h;
    float stride = fminf(fmaxf(0.5f + 0.1f * (h / dt), 0.55f), 1.4f);   // longer strides when running
    if (R.fpAcc < stride) return;
    R.fpAcc = 0.f;
    R.fpSide = -R.fpSide;
    Footfall(p.x - sinf(yaw) * 0.11f * R.fpSide, p.y, p.z + cosf(yaw) * 0.11f * R.fpSide, yaw, snow, puddleLvl);
}

static_assert(sizeof(FrameCB) <= kFrameCBSize, "FrameCB too large for the constant buffer");

static void UploadCB(const FrameCB& f) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(R.ctx->Map(R.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, &f, sizeof(f));
        R.ctx->Unmap(R.cb, 0);
    }
}

static void ReadOpenness() {
    // Read back every finished copy, oldest first, without stalling; then queue this frame's result in a free slot.
    // A GPU running several frames behind just means more copies in flight (a fixed 2-frame slot would never be ready).
    const int N = (int)(sizeof(R.openStaging) / sizeof(R.openStaging[0]));
    while (R.openPending > 0) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(R.ctx->Map(R.openStaging[R.openHead], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) break;
        const float* px = (const float*)m.pData;
        float v = px[0], ref = px[1];
        R.ctx->Unmap(R.openStaging[R.openHead], 0);
        if (std::isfinite(v)) R.opennessRaw = clamp01(v);
        if (std::isfinite(ref)) R.refLuma = ref;
        R.openHead = (R.openHead + 1) % N;
        --R.openPending;
    }
    if (R.openPending < N) {
        R.ctx->CopyResource(R.openStaging[(R.openHead + R.openPending) % N], R.openTex);
        ++R.openPending;
    } else {
        ++R.openMissed;
    }
    ++R.openFrame;
}

// Draws the weather into `targetTex` (the game's HDR scene buffer before bloom/tonemap/UI, or the backbuffer as a fallback).
static void RenderWeather(ID3D11RenderTargetView* targetRTV, ID3D11Texture2D* targetTex) {
    if (R.skipWeather) return;
    if (R.failed || !R.ctx || !targetRTV || !targetTex) return;
    const WeatherOutput& wo = R.wo;
    if (!wo.active && R.debugView == 0) return;
    if (!R.gs.cameraValid) return;
    // linear depth not found yet (e.g. right after a resize): skip a few frames rather than fog the whole screen;
    // if it never turns up, draw without it (light haze, no depth occlusion)
    if (targetTex == R.sceneTex && !R.linSRV && ++R.noLinFrames < 300) return;
    if (R.linSRV) R.noLinFrames = 0;
    if (!EnsureSceneCopy(targetTex)) return;
    R.drewThisFrame = true;

    t_inOurCode = true;
    StateBackup sb;
    sb.Save(R.ctx);
    int qi = R.qFrame % 4;
    bool timing = R.qDisjoint[qi] && !R.qIssued[qi];
    if (timing) { R.ctx->Begin(R.qDisjoint[qi]); R.ctx->End(R.qBegin[qi]); }

    // depth for shaders: the game's linear depth target (view distance / 10000)
    bool depthOk = R.linSRV != nullptr;
    if (depthOk && R.linCopy) R.ctx->CopyResource(R.linCopy, R.linTex);
    D3D11_TEXTURE2D_DESC ld = {};
    if (depthOk) R.linTex->GetDesc(&ld);
    R.ctx->CopyResource(R.sceneCopy, targetTex);

    const GameState& gs = R.gs;
    const Look& L = wo.look;
    float strength = fminf(fmaxf(g_cfg.atmosphereStrength, 0.f), 2.f);
    float s1 = clamp01(strength);

    FrameCB f = {};
    memcpy(f.viewProj, &gs.viewProj, 64);
    float4x4 inv;
    if (Invert(gs.view, &inv)) memcpy(f.invView, &inv, 64);
    f.proj[0] = gs.proj.m[0][0]; f.proj[1] = gs.proj.m[1][1]; f.proj[2] = gs.proj.m[2][0]; f.proj[3] = gs.proj.m[2][1];
    // wet ground: surface wetness follows the rain look; puddles follow the slower accumulated wetness
    float cover = 0.25f + 0.75f * R.openness;
    f.wet[0] = clamp01(fmaxf(L.wet * strength, wo.groundWet * 0.7f) * cover);
    f.wet[1] = clamp01(wo.groundWet * 1.4f * cover);   // City Ruins rain (wet 0.7) -> full puddles
    f.wet[2] = clamp01(L.rain * 1.5f);
    f.wet[3] = R.openness;
    f.bolt0[0] = wo.boltX; f.bolt0[1] = wo.boltY; f.bolt0[2] = wo.boltZ; f.bolt0[3] = wo.boltIntensity;
    f.bolt1[0] = wo.boltSeed; f.bolt1[1] = wo.boltDist; f.bolt1[2] = wo.boltDebug ? 1.f : 0.f;
    f.snow[0] = clamp01(wo.snowCover * cover); f.snow[1] = wo.snowMelting ? 1.f : 0.f;
    f.snow[3] = g_weather.Frozen() ? 1.f : 0.f;
    f.windOff[0] = (float)R.windOffX; f.windOff[2] = (float)R.windOffZ;
    f.windOff[1] = g_cfg.surfaceOcclusion ? 1.f : 0.f;
    f.windOff[3] = g_cfg.puddleReflections ? 0.f : 1.f;
    f.mist[0] = R.mistFloor; f.mist[1] = fmaxf(L.fogFalloff, 0.f); f.mist[2] = clamp01(L.fogEven);
    f.mist[3] = clamp01(L.clouds * s1);
    FillFootprints(f);
    if (wo.snowMelting) f.wet[0] = fmaxf(f.wet[0], clamp01(wo.snowCover * 0.6f * cover));   // melting snow leaves the ground wet
    f.player[0] = gs.playerPos.x; f.player[1] = gs.playerPos.y; f.player[2] = gs.playerPos.z; f.player[3] = gs.playerValid ? 1.f : 0.f;
    f.camPosTime[0] = gs.camPos.x; f.camPosTime[1] = gs.camPos.y; f.camPosTime[2] = gs.camPos.z; f.camPosTime[3] = R.time;
    f.screen[0] = (float)R.sceneCopyDesc.Width; f.screen[1] = (float)R.sceneCopyDesc.Height;
    f.screen[2] = 1.f / f.screen[0]; f.screen[3] = 1.f / f.screen[1];
    if (depthOk) {
        f.depthSize[0] = (float)ld.Width; f.depthSize[1] = (float)ld.Height;
        f.depthSize[2] = 1.f / f.depthSize[0]; f.depthSize[3] = 1.f / f.depthSize[1];
    }
    f.depthParams[0] = 1.f; f.depthParams[1] = 10000.f; f.depthParams[2] = 5000.f; f.depthParams[3] = depthOk ? 1.f : 0.f;
    f.fog[0] = L.fogR; f.fog[1] = L.fogG; f.fog[2] = L.fogB; f.fog[3] = L.fogDensity * strength;
    f.grade[0] = clamp01(L.desat * strength); f.grade[1] = lerpf(1.f, L.exposure, s1);
    f.grade[2] = clamp01(L.fogSky * strength); f.grade[3] = clamp01(L.wet * strength);
    f.tint[0] = lerpf(1.f, L.tintR, s1); f.tint[1] = lerpf(1.f, L.tintG, s1); f.tint[2] = lerpf(1.f, L.tintB, s1); f.tint[3] = wo.flash;
    f.misc[0] = wo.active ? 1.f : 0.f; f.misc[1] = R.openness; f.misc[2] = (float)R.debugView; f.misc[3] = gs.reversedZ ? 0.f : 1.f;

    // common pipeline
    ID3D11ShaderResourceView* nullSRV[3] = {};
    R.ctx->PSSetShaderResources(0, 3, nullSRV);
    R.ctx->IASetInputLayout(nullptr);
    R.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    R.ctx->GSSetShader(nullptr, nullptr, 0);
    R.ctx->HSSetShader(nullptr, nullptr, 0);
    R.ctx->DSSetShader(nullptr, nullptr, 0);
    R.ctx->RSSetState(R.rsNoCull);
    R.ctx->OMSetDepthStencilState(R.dsOff, 0);
    R.ctx->VSSetConstantBuffers(0, 1, &R.cb);
    R.ctx->PSSetConstantBuffers(0, 1, &R.cb);
    R.ctx->PSSetSamplers(0, 1, &R.samp);
    R.ctx->VSSetShader(R.vsFull, nullptr, 0);
    R.ctx->OMSetBlendState(R.blendOff, nullptr, 0xffffffff);
    UploadCB(f);

    // 1) sky openness + brightness reference (1x1)
    {
        D3D11_VIEWPORT v1 = {0, 0, 1, 1, 0, 1};
        R.ctx->RSSetViewports(1, &v1);
        if (R.resetRef) {   // the reference then bootstraps from this view, like the first weather frame after boot
            const float zero[4] = {0, 0, 0, 0};
            R.ctx->ClearRenderTargetView(R.openRTV, zero);
            R.resetRef = false;
        }
        R.ctx->CopyResource(R.openPrev, R.openTex);
        oOMSetRT(R.ctx, 1, &R.openRTV, nullptr);
        ID3D11ShaderResourceView* srvs[3] = {R.sceneSRV, R.linSRV, R.openPrevSRV};
        R.ctx->PSSetShaderResources(0, 3, srvs);
        R.ctx->PSSetShader(R.psOpen, nullptr, 0);
        oDraw(R.ctx, 3, 0);
        R.ctx->PSSetShaderResources(0, 3, nullSRV);
        ReadOpenness();
    }

    // 1b) reflection memory: keep it local, forget stale lighting gradually, then refresh visible directions.
    if (R.envRTV && R.blendEnv && R.blendEnvFade && R.psEnv && R.psEnvFade && depthOk && !R.envOff && g_cfg.reflectionMemory && g_cfg.puddleReflections) {
        float elapsed = 0;
        if (TrackReflectionHistory(gs.camPos, wo.zone, NowSeconds(), &elapsed)) {
            const float clear[4] = {0, 0, 0, 0};
            R.ctx->ClearRenderTargetView(R.envRTV, clear);
        }
        if (!g_weather.Frozen()) R.envFadeAge += elapsed;
        D3D11_VIEWPORT ve = {0, 0, 256, 256, 0, 1};
        R.ctx->RSSetViewports(1, &ve);
        oOMSetRT(R.ctx, 1, &R.envRTV, nullptr);
        if (R.envFadeAge >= 0.5f) { DrawReflectionDecay(R.envFadeAge); R.envFadeAge = 0; }
        R.ctx->OMSetBlendState(R.blendEnv, nullptr, 0xffffffff);
        ID3D11ShaderResourceView* esrv[3] = {R.sceneSRV, R.linSRV, R.openSRV};
        R.ctx->PSSetShaderResources(0, 3, esrv);
        R.ctx->PSSetShader(R.psEnv, nullptr, 0);
        oDraw(R.ctx, 3, 0);
        R.ctx->PSSetShaderResources(0, 3, nullSRV);
        R.ctx->OMSetBlendState(R.blendOff, nullptr, 0xffffffff);
    } else R.envWasActive = false;

    D3D11_VIEWPORT vp = {0, 0, (float)R.sceneCopyDesc.Width, (float)R.sceneCopyDesc.Height, 0, 1};
    R.ctx->RSSetViewports(1, &vp);
    oOMSetRT(R.ctx, 1, &targetRTV, nullptr);
    ID3D11ShaderResourceView* srvs[3] = {R.sceneSRV, R.linSRV, R.openSRV};
    R.ctx->PSSetShaderResources(0, 3, srvs);
    R.ctx->VSSetShaderResources(0, 3, srvs);

    // 2) atmosphere
    if (wo.active) {
        ID3D11ShaderResourceView* env = (R.envOff || !g_cfg.reflectionMemory) ? nullptr : R.envSRV;
        R.ctx->PSSetShaderResources(3, 1, &env);
        R.ctx->PSSetShader(R.psAtmos, nullptr, 0);
        oDraw(R.ctx, 3, 0);
        ID3D11ShaderResourceView* none = nullptr;
        R.ctx->PSSetShaderResources(3, 1, &none);
    }

    // 3) particles
    float vis = wo.particleVis * (0.1f + 0.9f * smooth01(R.openness)) * g_cfg.particleDensity;
    g_lastParticles = {};
    g_lastParticles.density = g_cfg.particleDensity; g_lastParticles.vis = vis;
    if (wo.active && vis > 0.01f) {
        R.ctx->OMSetBlendState(R.blendAlpha, nullptr, 0xffffffff);
        if (R.sceneDSV && targetTex == R.sceneTex) {
            oOMSetRT(R.ctx, 1, &targetRTV, R.sceneDSV);
            R.ctx->OMSetDepthStencilState(gs.reversedZ ? R.dsTestGE : R.dsTestLE, 0);
        }
        R.ctx->VSSetShader(R.vsPart, nullptr, 0);
        R.ctx->PSSetShader(R.psPart, nullptr, 0);
        struct { float amount; int type; int maxCount; float box; float fall; } layers[4] = {
            {L.rain, 1, 16000, 28.f, 9.5f},
            {L.snow, 2, 9000, 26.f, 1.3f},
            {L.sand, 3, 15000, 34.f, 0.f},
            {L.rain, 4, 1800, 0.f, 0.f},   // ground splashes
        };
        for (auto& ly : layers) {
            float a = ly.amount * vis;
            if (a <= 0.01f) continue;
            int count = (int)(ly.maxCount * fminf(a, 2.f));
            if (ly.type == 1) g_lastParticles.rain = count; else if (ly.type == 2) { g_lastParticles.snow = count; g_lastParticles.snowLayers = SnowLayers(g_cfg.particleDensity); } else if (ly.type == 3) g_lastParticles.sand = count;
            f.particle[0] = (float)ly.type; f.particle[1] = fminf(1.f, a); f.particle[2] = ly.box;
            f.particle[3] = ly.type == 2 ? SnowLayers(g_cfg.particleDensity) : L.streak;   // snow: layer count
            f.wind[0] = L.windX; f.wind[1] = ly.fall; f.wind[2] = L.windZ; f.wind[3] = (float)count;
            UploadCB(f);
            oDrawInstanced(R.ctx, 6, count, 0, 0);
        }
        // splashes where the character's feet hit puddles (3 crowns per footfall)
        bool steps = false;
        for (auto& s : f.steps) steps = steps || s[3] >= 0.f;
        if (steps) {
            f.particle[0] = 6.f; f.particle[1] = 1.f;
            UploadCB(f);
            oDrawInstanced(R.ctx, 6, 24, 0, 0);
        }
    }

    // 3b) lightning bolt (far away in the sky; closer geometry hides it via the depth test, the game's bloom makes it glow)
    if (wo.boltIntensity > 0.01f) {
        R.ctx->OMSetBlendState(R.blendAlpha, nullptr, 0xffffffff);
        if (R.sceneDSV && targetTex == R.sceneTex) {
            oOMSetRT(R.ctx, 1, &targetRTV, R.sceneDSV);
            R.ctx->OMSetDepthStencilState(gs.reversedZ ? R.dsTestGE : R.dsTestLE, 0);
        }
        R.ctx->VSSetShader(R.vsPart, nullptr, 0);
        R.ctx->PSSetShader(R.psPart, nullptr, 0);
        f.particle[0] = 5.f; f.particle[1] = wo.boltIntensity;
        UploadCB(f);
        oDrawInstanced(R.ctx, 6, 40, 0, 0);
    }

    // 4) debug views
    if (R.debugView == 1 || R.debugView == 2) {
        oOMSetRT(R.ctx, 1, &targetRTV, nullptr);
        R.ctx->OMSetDepthStencilState(R.dsOff, 0);
        R.ctx->OMSetBlendState(R.blendOff, nullptr, 0xffffffff);
        R.ctx->VSSetShader(R.vsFull, nullptr, 0);
        R.ctx->PSSetShader(R.debugView == 1 ? R.psDbgDepth : R.psDbgOpen, nullptr, 0);
        oDraw(R.ctx, 3, 0);
    }

    if (timing) { R.ctx->End(R.qEnd[qi]); R.ctx->End(R.qDisjoint[qi]); R.qIssued[qi] = true; }
    sb.Restore(R.ctx);
    t_inOurCode = false;
}

// read GPU timings issued a few frames ago (non-blocking)
static void CollectGpuTiming() {
    if (!R.ctx) return;
    for (int i = 0; i < 4; ++i) {
        if (!R.qIssued[i]) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        UINT64 t0, t1;
        if (R.ctx->GetData(R.qDisjoint[i], &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        if (R.ctx->GetData(R.qBegin[i], &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        if (R.ctx->GetData(R.qEnd[i], &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        R.qIssued[i] = false;
        if (dj.Disjoint || !dj.Frequency) continue;
        float ms = (float)((double)(t1 - t0) * 1000.0 / (double)dj.Frequency);
        R.gpuMsSum += ms; ++R.gpuMsN; if (ms > R.gpuMsMax) R.gpuMsMax = ms;
        if (R.profileLeft > 0) {
            if (R.profileSkip > 0) { --R.profileSkip; continue; }
            R.profileSum += ms; R.profileMax = fmaxf(R.profileMax, ms); ++R.profileN;
            if (--R.profileLeft == 0)
                Log("cmd: GPU profile samples=%d avg=%.3fms max=%.3fms", R.profileN, R.profileSum / R.profileN, R.profileMax);
        }
    }
    R.qFrame++;
}

// ================================================================== frame tracking hooks
static int ResLabel(void* p) {
    static void* seen[128];
    static int n = 0;
    if (!p) return -1;
    for (int i = 0; i < n; ++i)
        if (seen[i] == p) return i;
    if (n < 128) seen[n] = p;
    return n < 128 ? n++ : 127;
}

static void LogBind(ID3D11Resource* rt0, ID3D11DepthStencilView* dsv) {
    if (R.logFramesLeft <= 0) return;
    D3D11_TEXTURE2D_DESC d = {};
    ID3D11Texture2D* t = nullptr;
    if (rt0 && SUCCEEDED(rt0->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t))) { t->GetDesc(&d); t->Release(); }
    ID3D11Resource* ds = nullptr;
    if (dsv) { dsv->GetResource(&ds); ds->Release(); }
    Log("  [frame] %4d draws | bind T%-3d %4ux%-4u f%-2d  D%d%s", R.logDrawsSinceBind, ResLabel(rt0), d.Width, d.Height, (int)d.Format,
        ResLabel(ds), rt0 && rt0 == R.backbuffer ? "  <BACKBUFFER>" : "");
    R.logDrawsSinceBind = 0;
}

static bool IsFloatColor(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_R11G11B10_FLOAT || f == DXGI_FORMAT_R16G16B16A16_FLOAT || f == DXGI_FORMAT_R32G32B32A32_FLOAT;
}

// The pending scene candidate received a draw: it is the scene target from now on.
static void CommitSceneTarget() {
    if (R.sceneDSV != R.pendSceneDSV) {
        SafeRelease(R.sceneDSV);
        R.sceneDSV = R.pendSceneDSV;
        R.sceneDSV->AddRef();
    }
    if (R.sceneTex != R.pendSceneTex) {
        SafeRelease(R.sceneRTV);
        SafeRelease(R.sceneTex);
        R.sceneTex = R.pendSceneTex;
        R.sceneTex->AddRef();
        R.sceneRTV = R.pendSceneRTV;
        R.sceneRTV->AddRef();
        double now = NowSeconds();
        // the game ping-pongs between two HDR targets frame to frame: log only a target that is neither of the last two
        if (R.sceneTex != R.lastLoggedScene && R.sceneTex != R.prevLoggedScene && now - R.lastSceneLog >= 2.0) {
            R.prevLoggedScene = R.lastLoggedScene;
            D3D11_TEXTURE2D_DESC d;
            R.sceneTex->GetDesc(&d);
            Log("render: scene target -> T%d %ux%u f%d", ResLabel(R.sceneTex), d.Width, d.Height, (int)d.Format);
            R.lastLoggedScene = R.sceneTex;
            R.lastSceneLog = now;
        }
    } else if (R.sceneRTV != R.pendSceneRTV) {
        SafeRelease(R.sceneRTV);
        R.sceneRTV = R.pendSceneRTV;
        R.sceneRTV->AddRef();
    }
    R.sceneDrawnThisFrame = true;
    ClearPendingScene();
}

// Injection point: the game renders opaque + transparent geometry into a screen-sized float target with the scene
// depth bound, then binds a half-resolution target to start bloom. Weather goes into that float target right there,
// so the game's own bloom, tonemapping and HUD are applied on top. The target must have received draws this frame:
// a half-size pass between binding it and lighting it (seen as weather that plays but never shows) is not bloom.
static void OnBind(UINT n, ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv) {
    ID3D11Resource* rt0 = nullptr;
    if (n > 0 && rtvs && rtvs[0]) { rtvs[0]->GetResource(&rt0); rt0->Release(); }
    ID3D11Resource* ds = nullptr;
    if (dsv) { dsv->GetResource(&ds); ds->Release(); }
    LogBind(rt0, dsv);
    ++R.bindsThisFrame;
    ClearPendingScene();

    if (R.backbuffer && rt0) {
        ID3D11Texture2D* t = nullptr;
        if (SUCCEEDED(rt0->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t))) {
            D3D11_TEXTURE2D_DESC d;
            t->GetDesc(&d);
            // sizes relative to the chosen scene depth (the internal render resolution), not the window
            UINT sw = R.depthTex ? R.depthDesc.Width : R.bbDesc.Width, sh = R.depthTex ? R.depthDesc.Height : R.bbDesc.Height;
            bool screen = d.Width == sw && d.Height == sh;
            bool half = (d.Width == sw / 2 || d.Width == (sw + 1) / 2) && (d.Height == sh / 2 || d.Height == (sh + 1) / 2);
            if (screen && ds && ds == R.depthTex && d.Format == DXGI_FORMAT_R32_FLOAT && d.SampleDesc.Count == 1) {
                if (R.linCand != rt0) {
                    SafeRelease(R.linCand);
                    R.linCand = rt0; R.linCand->AddRef(); R.linCandDraws = 0;
                }
            }
            const bool singleRT = n == 1 || !rtvs[1];   // MRT G-buffer passes are not the lit scene
            if (screen && singleRT && ds && ds == R.depthTex && IsFloatColor(d.Format) && d.SampleDesc.Count == 1) {
                R.pendSceneTex = t;              // committed by the first draw (OnDraw)
                R.pendSceneTex->AddRef();
                R.pendSceneRTV = rtvs[0];
                R.pendSceneRTV->AddRef();
                R.pendSceneDSV = dsv;
                R.pendSceneDSV->AddRef();
                R.sceneBoundThisFrame = true;
            } else if (half && !R.injectedThisFrame && R.sceneDrawnThisFrame && R.sceneRTV && R.sceneTex) {
                // only into a scene the game actually rendered this frame (menus can blur a stale buffer)
                if (R.usePresentMode && R.autoFallback) {
                    R.usePresentMode = R.autoFallback = false;
                    Log("render: HDR scene injection point found - drawing before the HUD again");
                }
                if (!R.usePresentMode) {
                    R.injectedThisFrame = true;
                    ++R.sceneFrames;
                    if (R.logInjectNext) {
                        R.logInjectNext = false;
                        Log("render: weather injected at bind #%d into T%d after %d scene draws (half-size T%d %ux%u)", R.bindsThisFrame,
                            ResLabel(R.sceneTex), R.sceneDrawsThisFrame, ResLabel(rt0), d.Width, d.Height);
                    }
                    RenderWeather(R.sceneRTV, R.sceneTex);
                }
            } else if (half && !R.injectedThisFrame && R.sceneBoundThisFrame && !R.sceneDrawnThisFrame && !IsPausedUI(R.gs)) {
                ++R.earlyHalfBinds;   // where the weather used to be drawn too early (before lighting filled the target)
            }
            t->Release();
        }
    }
    R.curRT0 = rt0;
    R.curDSV = ds;
}

static void OnDraw() {
    if (t_inOurCode) return;
    ++R.logDrawsSinceBind;
    if (R.pendSceneTex) CommitSceneTarget();
    if (R.curRT0 && R.curRT0 == R.sceneTex && R.curDSV && R.curDSV == R.depthTex) ++R.sceneDrawsThisFrame;
    if (R.curRT0 && R.curRT0 == R.linCand) ++R.linCandDraws;
    if (R.curDSV) {
        int i = 0;
        for (; i < R.dsvCountN; ++i)
            if (R.dsvCounts[i].res == R.curDSV) { ++R.dsvCounts[i].draws; break; }
        if (i == R.dsvCountN && R.dsvCountN < 8) {
            bool screen = false;
            ID3D11Texture2D* t = nullptr;
            if (SUCCEEDED(R.curDSV->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t))) {
                D3D11_TEXTURE2D_DESC d;
                t->GetDesc(&d);
                screen = SceneSized(d.Width, d.Height) && d.ArraySize == 1;
                t->Release();
            }
            R.curDSV->AddRef(); // EndFrame dereferences it after this binding may have gone away
            R.dsvCounts[R.dsvCountN++] = {R.curDSV, nullptr, 1, screen};
        }
    }
}

static void STDMETHODCALLTYPE hkOMSetRT(ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv) {
    oOMSetRT(c, n, rtvs, dsv);
    if (!t_inOurCode && c == R.ctx) OnBind(n, rtvs, dsv);
}
static void STDMETHODCALLTYPE hkOMSetRTUAV(ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv,
                                           UINT s, UINT nu, ID3D11UnorderedAccessView* const* u, const UINT* ic) {
    oOMSetRTUAV(c, n, rtvs, dsv, s, nu, u, ic);
    if (!t_inOurCode && c == R.ctx && n != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL) OnBind(n, rtvs, dsv);
}
static void STDMETHODCALLTYPE hkDraw(ID3D11DeviceContext* c, UINT a, UINT b) {
    oDraw(c, a, b);
    if (c == R.ctx) OnDraw();
}
static void STDMETHODCALLTYPE hkDrawIndexed(ID3D11DeviceContext* c, UINT a, UINT b, INT d) {
    oDrawIndexed(c, a, b, d);
    if (c == R.ctx) OnDraw();
}
static void STDMETHODCALLTYPE hkDrawInstanced(ID3D11DeviceContext* c, UINT a, UINT b, UINT d, UINT e) {
    oDrawInstanced(c, a, b, d, e);
    if (c == R.ctx) OnDraw();
}
static void STDMETHODCALLTYPE hkDrawIndexedInstanced(ID3D11DeviceContext* c, UINT a, UINT b, UINT d, INT e, UINT g) {
    oDrawIndexedInstanced(c, a, b, d, e, g);
    if (c == R.ctx) OnDraw();
}

// ---- diagnostic: count calls per context vtable slot (enabled with [Debug] CountContextCalls=1)
// Thunks and their counters live in the same RWX page, so rip-relative addressing always reaches.
static volatile int64_t* g_slotCalls = nullptr;  // [160]
static void** g_diagVtbl = nullptr;
static void InstallSlotCounters(void** vt, int first, int last) {
    uint8_t* mem = (uint8_t*)VirtualAlloc(nullptr, 4096 * 3, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) return;
    g_slotCalls = (volatile int64_t*)(mem + 4096 * 2);
    for (int i = first; i <= last && i < 160; ++i) {
        uint8_t* t = mem + (i - first) * 32;
        void* orig = vt[i];
        // inc qword ptr [rip+disp32] ; jmp qword ptr [rip+0] ; dq orig
        t[0] = 0x48; t[1] = 0xFF; t[2] = 0x05;
        int32_t disp = (int32_t)((uint8_t*)&g_slotCalls[i] - (t + 7));
        memcpy(t + 3, &disp, 4);
        t[7] = 0xFF; t[8] = 0x25; memset(t + 9, 0, 4);
        memcpy(t + 13, &orig, 8);
        void* dummy;
        PatchSlot(vt, i, t, &dummy);
    }
    g_diagVtbl = vt;
    Log("diag: counting calls on context vtable slots %d..%d (vtable %p)", first, last, vt);
}
static void DumpSlotCounters(ID3D11DeviceContext* ctx) {
    if (!g_diagVtbl || !g_slotCalls) return;
    char line[1024];
    int n = snprintf(line, sizeof(line), "diag: vptr now %p (patched %p) calls:", *(void**)ctx, g_diagVtbl);
    for (int i = 0; i < 160 && n < (int)sizeof(line) - 24; ++i) {
        int64_t c = g_slotCalls[i];
        if (c) n += snprintf(line + n, sizeof(line) - n, " %d:%lld", i, (long long)c);
        g_slotCalls[i] = 0;
    }
    Log("%s", line);
}
static void LogContextInterfaces(ID3D11DeviceContext* ctx) {
    static const IID* iids[] = {&__uuidof(ID3D11DeviceContext), &__uuidof(ID3D11DeviceContext1)};
    for (int k = 0; k < 2; ++k) {
        IUnknown* p = nullptr;
        if (SUCCEEDED(ctx->QueryInterface(*iids[k], (void**)&p))) {
            Log("diag: QI context%d -> %p vptr %p (base %p vptr %p)", k, p, *(void**)p, ctx, *(void**)ctx);
            p->Release();
        }
    }
}

// The engine caches the Draw* function pointers at startup and calls them directly (verified: zero Draw* calls
// go through the context vtable), so draws are hooked inline with MinHook. Binds still go through the vtable.
static bool InlineHook(void* target, void* detour, void** orig, const char* name) {
    MH_STATUS s = MH_CreateHook(target, detour, orig);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) Log("render: inline hook %s failed (%s)", name, MH_StatusToString(s));
    return s == MH_OK;
}

static bool HookContext(ID3D11DeviceContext* ctx) {
    void** vt = *(void***)ctx;
    MH_STATUS mi = MH_Initialize();
    if (mi != MH_OK && mi != MH_ERROR_ALREADY_INITIALIZED) { Log("render: MinHook init failed"); return false; }
    bool ok = PatchSlot(vt, nw_vt_ctx_omsetrendertargets(), (void*)hkOMSetRT, (void**)&oOMSetRT) &&
              PatchSlot(vt, nw_vt_ctx_omsetrtuav(), (void*)hkOMSetRTUAV, (void**)&oOMSetRTUAV) &&
              InlineHook(vt[nw_vt_ctx_draw()], (void*)hkDraw, (void**)&oDraw, "Draw") &&
              InlineHook(vt[nw_vt_ctx_drawindexed()], (void*)hkDrawIndexed, (void**)&oDrawIndexed, "DrawIndexed") &&
              InlineHook(vt[nw_vt_ctx_drawinstanced()], (void*)hkDrawInstanced, (void**)&oDrawInstanced, "DrawInstanced") &&
              InlineHook(vt[nw_vt_ctx_drawindexedinstanced()], (void*)hkDrawIndexedInstanced, (void**)&oDrawIndexedInstanced,
                         "DrawIndexedInstanced");
    Log("render: context hooks %s", ok ? "installed" : "FAILED");
    return ok;
}

// CPU copy of the shader's puddle pattern, so puddle footsteps match the puddles on screen
static float FHash21(float x, float y) {
    x = x * 123.34f; y = y * 456.21f;
    x -= floorf(x); y -= floorf(y);
    float d = x * (x + 45.32f) + y * (y + 45.32f);
    x += d; y += d;
    float r = x * y;
    return r - floorf(r);
}
static float FValueNoise(float x, float y) {
    float ix = floorf(x), iy = floorf(y), fx = x - ix, fy = y - iy;
    float ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
    float a = FHash21(ix, iy), b = FHash21(ix + 1, iy), c = FHash21(ix, iy + 1), d = FHash21(ix + 1, iy + 1);
    return lerpf(lerpf(a, b, ux), lerpf(c, d, ux), uy);
}
static float FPuddleNoise(float x, float z) {
    return FValueNoise(x * 0.11f, z * 0.11f) * 0.62f + FValueNoise(x * 0.31f + 17.1f, z * 0.31f + 17.1f) * 0.26f +
           FValueNoise(x * 1.3f + 3.7f, z * 1.3f + 3.7f) * 0.12f;
}

// Footstep detection from the followed character's movement: stride-based steps while grounded, a heavier
// splash when landing after being airborne. Sound depends on the ground: snow, puddle or damp.
static void UpdateFootsteps(float dt) {
    FootstepSynth* fs = Footsteps();
    AudioSetFootstepGain(g_cfg.wetFootsteps ? g_cfg.volume * g_cfg.footstepVolume * R.gameSeGain * (R.renderOk ? 1.f - R.wo.audioDuck : 0.f) : 0.f);
    if (!fs || !g_cfg.wetFootsteps) { R.stepHave = false; return; }
    const GameState& gs = R.gs;
    if (!gs.playerValid || IsSuppressed(gs) || IsPausedUI(gs) || dt <= 0.f) { R.stepHave = false; return; }
    float3 p = gs.playerPos;
    if (!R.stepHave) { R.stepPrev = p; R.stepHave = true; R.stepDist = 0.5f; R.stepAir = 0; R.stepVy = 0; return; }
    float dx = p.x - R.stepPrev.x, dy = p.y - R.stepPrev.y, dz = p.z - R.stepPrev.z;
    R.stepPrev = p;
    if (dx * dx + dy * dy + dz * dz > 9.f) { R.stepDist = 0.5f; return; }   // teleport / respawn
    float hs = sqrtf(dx * dx + dz * dz) / dt;
    R.stepSpeed = approach(R.stepSpeed, hs, dt, 0.06f);
    R.stepVy = approach(R.stepVy, dy / dt, dt, 0.08f);
    bool grounded = fabsf(R.stepVy) < 1.8f;

    // what is underfoot
    const WeatherOutput& wo = R.wo;
    float cover = 0.25f + 0.75f * R.openness;
    float wetSurf = fmaxf(wo.look.wet * clamp01(g_cfg.atmosphereStrength), wo.groundWet * 0.7f) * cover;
    float snow = wo.snowCover * cover;
    float puddleLvl = clamp01(wo.groundWet * 1.4f * cover);
    StepKind kind;
    float wetGain;
    if (snow > 0.3f && !wo.snowMelting) { kind = StepKind::Snow; wetGain = 0.6f + 0.4f * clamp01(snow); }
    else {
        float thr = lerpf(1.02f, 0.56f, puddleLvl);
        bool puddle = puddleLvl > 0.01f && FPuddleNoise(p.x, p.z) > thr + 0.02f;
        if (puddle) { kind = StepKind::Puddle; wetGain = 1.f; }
        else if (wetSurf > 0.12f || (wo.snowMelting && snow > 0.1f)) { kind = StepKind::Damp; wetGain = 0.45f + 0.55f * clamp01(wetSurf * 1.5f); }
        else { R.stepDist = 0.5f; R.stepAir = grounded ? 0.f : R.stepAir + dt; return; }   // dry ground: game's own footsteps only
    }

    float spd = R.stepSpeed;
    if (!grounded) { R.stepAir += dt; return; }
    if (R.stepAir > 0.45f) {   // landing
        fs->Trigger(kind, 1.35f * wetGain, 0.f, true);
        ++R.stepCount; ++R.stepKinds[(int)kind]; ++R.stepLandings;
        R.stepDist = 0.f;
    }
    R.stepAir = 0.f;
    if (spd < 0.5f || spd > 18.f) { R.stepDist = 0.45f; return; }   // standing still / dashing (no footfalls)
    float stride = fminf(fmaxf(0.75f + 0.13f * spd, 0.8f), 2.4f);
    R.stepDist += spd * dt;
    if (R.stepDist >= stride) {
        R.stepDist -= stride;
        R.stepLeft = !R.stepLeft;
        float gain = fminf(fmaxf(0.6f + 0.06f * spd, 0.6f), 1.3f) * wetGain;
        fs->Trigger(kind, gain, R.stepLeft ? -0.12f : 0.12f, spd > 7.f);
        ++R.stepCount; ++R.stepKinds[(int)kind];
        double now = NowSeconds();
        if (now - R.stepLastLog > 10.0) {
            R.stepLastLog = now;
            Log("steps: %s speed %.1f m/s stride %.2f gain %.2f (total %d: damp %d puddle %d snow %d, landings %d)", kind == StepKind::Snow ? "snow" : kind == StepKind::Puddle ? "puddle" : "damp",
                spd, stride, gain, R.stepCount, R.stepKinds[0], R.stepKinds[1], R.stepKinds[2], R.stepLandings);
        }
    }
}

// ================================================================== per-frame update (Present)
// What each hotkey does (index into the key table in PollHotkeys); the devtools `key` command calls the same code.
static void HotkeyAction(int i) {
    if (i == 0) g_weather.ForceNext();
    if (i == 1) g_weather.ForceClear();
    if (i == 2) { R.debugView = (R.debugView + 1) % 3; Log("debug view %d", R.debugView); }
    if (i == 3) g_weather.CyclePreviewZone();
    if (i == 4) g_weather.ForceStrike();
    if (i == 5) g_weather.RequestStatus();
}
// devtools `key`: same action and the same Hotkeys=0 guard as a physical press (the foreground-window guard only
// exists to ignore real keystrokes sent to other windows).
bool RenderPressHotkey(int index) {
    if (!g_cfg.hotkeys || index < 0 || index > 5) return false;
    HotkeyAction(index);
    return true;
}

static void PollHotkeys() {
    if (!g_cfg.hotkeys) return;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid != GetCurrentProcessId()) return;
    const int keys[6] = {VK_F9, VK_F10, VK_F11, VK_F8, VK_F7, VK_F6};
    // Alt/Ctrl/Shift + F-key chords belong to overlays and recorders (Alt+F10 = NVIDIA "save replay")
    bool mod = (GetAsyncKeyState(VK_MENU) | GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_SHIFT)) & 0x8000;
    for (int i = 0; i < 6; ++i) {
        bool down = (GetAsyncKeyState(keys[i]) & 0x8000) != 0;
        if (mod && down) { R.keyDown[i] = true; continue; }   // swallow: no action now, none on release either
        if (down && !R.keyDown[i]) {
            HotkeyAction(i);
        }
        R.keyDown[i] = down;
    }
}

// Diagnostics for areas that render differently (the frame structure is otherwise dumped once per session): log the
// full room list when it changes, describe the next injection, and dump a few more frame structures a moment after
// new rooms load (capped, the dump is ~80 lines).
static void TrackRooms(double now) {
    if (R.gs.worldLoaded && R.gs.roomCount > 0) {
        const int n = R.gs.roomCount < 16 ? R.gs.roomCount : 16;
        uint32_t h = (uint32_t)n;
        for (int i = 0; i < n; ++i) h += (uint32_t)R.gs.rooms[i].id * 2654435761u;   // order-independent
        if (h != R.roomHash) {
            R.roomHash = h;
            char list[16 * 5 + 1] = {};
            int len = 0;
            for (int i = 0; i < n && len < (int)sizeof(list) - 5; ++i) len += snprintf(list + len, sizeof(list) - len, " %03x", R.gs.rooms[i].id & 0xfff);
            Log("rooms: %d loaded:%s", R.gs.roomCount, list);
            R.logInjectNext = true;
            if (g_cfg.logFrameStructure && R.framesInWorld > 600 && R.roomDumps < 4) R.roomDumpAt = now + 3.0;
        }
    }
    if (R.roomDumpAt > 0 && now >= R.roomDumpAt && R.logFramesLeft == 0 && !IsPausedUI(R.gs) && !IsSuppressed(R.gs)) {
        R.roomDumpAt = 0;   // waits out loading / menus instead of dropping the dump
        if (now - R.lastRoomDump >= 20.0) {
            R.lastRoomDump = now;
            ++R.roomDumps;
            R.logFramesLeft = 2;
            Log("---- frame structure (rooms changed, 2 frames) ----");
        }
    }
}

// Render health: sound only for weather that is on screen. Counts time while the weather should be drawn (active, in
// the world, not paused or hidden) but the pass did not draw (injection point lost, linear depth missing, scene copy
// failed); after 0.25 s the sound is ducked until drawing resumes. Brief gaps (a resize re-acquiring depth) pass.
static bool UpdateRenderHealth(bool expected, bool drew, float dt, float* missing) {
    if (!expected) return *missing < 0.25f;   // nothing should be drawn: hold the verdict
    // one long frame (the first after ResizeBuffers / alt-tab can take 0.25 s+) must not trip the gate alone
    *missing = drew ? 0.f : fminf(*missing + fminf(fmaxf(dt, 0.f), 1.f / 30), 10.f);
    return *missing < 0.25f;
}

static void FrameUpdate() {
    double now = NowSeconds();
    float dt = R.lastTime > 0 ? (float)(now - R.lastTime) : 0.f;
    R.frameDt = fminf(fmaxf(dt, 0.f), 0.25f);
    R.lastTime = now;
    if (g_weather.Frozen()) R.time = 100.f;   // test mode: the same particle frame every time
    else R.time += dt;
    if (R.time > 3600.f) { R.time -= 3600.f; R.windOffX = R.windOffZ = 0; }  // keep float precision for particle motion

    GameReadState(&R.gs);
    PollHotkeys();
    static float hlslPoll = 0;
    hlslPoll += dt;
    if (hlslPoll > 1.f && R.cb) {
        hlslPoll = 0;
        LoadShaderOverride(false);
        if (ReloadConfigIfChanged() && g_cfg.debugView != R.cfgDebugView) R.debugView = R.cfgDebugView = g_cfg.debugView;
    }
    R.openness = approach(R.openness, R.opennessRaw, dt, 0.6f);
    R.wo = g_weather.Update(R.gs, dt, R.openness);
    if ((R.gameVolPoll -= dt) <= 0.f) {
        R.gameVolPoll = 0.5f;
        GameVolumes v;
        if (GameReadVolumes(&v)) {
            float raw[4] = {v.master, v.se, v.voice, v.env};
            if (memcmp(raw, R.lastRaw, sizeof(raw)) != 0) {
                memcpy(R.lastRaw, raw, sizeof(raw));
                Log("game volume: master %.3f  sound effects %.3f  voice %.3f  environment %.3f", v.master, v.se, v.voice, v.env);
            }
            auto unit = [](float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); };
            R.gameEnvGain = g_cfg.followGameVolume ? unit(v.master) * unit(v.env) : 1.f;
            R.gameSeGain = g_cfg.followGameVolume ? unit(v.master) * unit(v.se) : 1.f;
        } else {
            R.gameEnvGain = R.gameSeGain = 1.f;
        }
    }
    AudioSetAlertGain(g_cfg.volume * g_cfg.announcementVolume * R.gameSeGain, g_cfg.announcements);
    // weather alert: an incoming-call ring and a HUD panel when new weather becomes visible (not in test freeze mode,
    // so screenshot comparisons stay clean)
    if (R.wo.announce && g_cfg.announcements && !g_weather.Frozen()) {
        const wchar_t *place = nullptr, *body = nullptr;
        AlertText(R.wo.announceZone, R.wo.announceKind, &place, &body, R.wo.announcePhase,
                  &R.wo.look, R.wo.groundWet, R.wo.snowCover);
        HudShow(place, body);
        const AlertPhase ph = R.wo.announcePhase;
        const bool ringPhase = ph == AlertPhase::Approaching || ph == AlertPhase::Selected || ph == AlertPhase::Auto;
        const bool lifecyclePhase = ph == AlertPhase::Easing || ph == AlertPhase::Cleared;
        if (R.renderOk && (ringPhase || (lifecyclePhase && g_cfg.lifecycleAnnouncementSound)))
            AudioPlayAlert(g_cfg.volume * g_cfg.announcementVolume * R.gameSeGain);
        Log("announce: %s in %s phase=%d", EventKindName(R.wo.announceKind), ZoneName(R.wo.announceZone), (int)R.wo.announcePhase);
    }
    if (R.gs.cameraValid) {
        // mist floor: drops quickly to new low ground, rises only slowly (climbing a tower leaves the mist below)
        float ground = R.gs.playerValid ? R.gs.playerPos.y : R.gs.camPos.y - 1.6f;
        if (std::isfinite(ground)) {
            if (!R.mistInit || fabsf(ground - R.mistFloor) > 150.f) { R.mistFloor = ground; R.mistInit = true; }
            else R.mistFloor = approach(R.mistFloor, ground, dt, ground > R.mistFloor ? 60.f : 6.f);
        }
    }
    if (g_weather.Frozen()) {   // test mode: fixed wind displacement as well
        R.windOffX = R.wo.look.windX * 100.0;
        R.windOffZ = R.wo.look.windZ * 100.0;
    } else {
        R.windOffX += R.wo.look.windX * dt;
        R.windOffZ += R.wo.look.windZ * dt;
    }

    if (auto* s = Synth()) {
        if (R.wo.audioChanged) {
            s->setWeather(R.wo.audioType, R.wo.audioIntensity, R.wo.audioFade);
            if (!R.wo.audioQuiet)
                Log("audio -> %s intensity %.2f fade %.0fs", wxa::weatherName(R.wo.audioType), R.wo.audioIntensity, R.wo.audioFade);
        }
        s->setMasterGain(g_cfg.volume * R.gameEnvGain);
        s->setZoneGain(ZoneWeatherGain(R.wo.zone, g_cfg.zoneWeatherGain));
        s->setShelterDetailGain(g_cfg.shelterDetailVolume);
        // no sound for weather that is not on screen: the render path lost its injection point / depth / scene copy
        float duck = fmaxf(R.wo.audioDuck, R.renderOk ? 0.f : 1.f);
        s->setDuck(duck, duck > 0.5f ? 0.3f : 1.5f);
        s->setMuffle(1.f - R.openness, 1.0f);
        if (R.wo.thunderDelay >= 0.f) AudioScheduleThunder(R.wo.thunderDelay, R.wo.thunderDistance, R.wo.boltX, R.wo.boltZ);
    }
    {
        float4x4 iv;
        bool okv = R.gs.cameraValid && Invert(R.gs.view, &iv);   // row 0 of view->world = camera right
        AudioTick(dt, R.gs.camPos.x, R.gs.camPos.z, okv ? iv.m[0][0] : 0.f, okv ? iv.m[0][2] : 0.f);
    }
    UpdateFootsteps(dt);
    UpdateFootprints(dt);
#ifdef NIERWEATHER_DEVTOOLS
    DevTick(dt);
#endif

    // characters get soaked through the game's own wetness system while standing in the rain
    if (g_cfg.characterWetness && GameWetAvailable()) {
        R.wetTimer -= dt;
        bool raining = R.wo.look.rain > 0.15f && R.openness > 0.5f && !IsSuppressed(R.gs) && !IsPausedUI(R.gs);
        if (raining && R.wetTimer <= 0.f) {
            R.wetTimer = 2.0f;
            uint8_t level = R.wo.look.rain >= 0.5f ? 3 : 2;
            if (GameWetLocalCharacters(level) && (R.wetCalls++ % 30) == 0)
                Log("wet: soaking local characters (level %u, call #%d)", level, R.wetCalls);
        }
    }

    if (R.gs.worldLoaded && R.gs.cameraValid && R.gs.roomCount > 0) {
        if (!IsPausedUI(R.gs) && !IsSuppressed(R.gs)) ++R.framesInWorld;   // menus / cutscenes may not render the 3D pass
        if (R.framesInWorld == 600 && g_cfg.logFrameStructure) { R.logFramesLeft = 2; Log("---- frame structure (2 frames) ----"); }
        if (g_cfg.drawMode == DrawMode::Auto && !R.usePresentMode && R.framesInWorld == 900 && R.sceneFrames == 0) {
            R.usePresentMode = true;
            R.autoFallback = true;
            Log("render: HDR scene injection point not found - switching to Present mode (weather will draw over the HUD)");
        }
    }
    TrackRooms(now);
    if (now - R.lastStatusLog > 60.0) {
        R.lastStatusLog = now;
        char buf[256];
        Log("status: world=%d cam=%d pos=(%.0f %.0f %.0f) flags=%08x/%08x rooms=%d(%03x..) openness=%.2f ref=%.3f depth=%s mode=%s injected=%d earlyHalf=%d render=%s | %s",
            (int)R.gs.worldLoaded, (int)R.gs.cameraValid, R.gs.camPos.x, R.gs.camPos.y, R.gs.camPos.z, R.gs.sta0, R.gs.sta1,
            R.gs.roomCount, R.gs.roomCount ? R.gs.rooms[0].id : 0, R.openness, R.refLuma, R.linSRV ? "yes" : "no",
            R.usePresentMode ? "present" : "scene", R.sceneFrames, R.earlyHalfBinds, R.renderOk ? "ok" : "missing",
            g_weather.DescribeState(buf, sizeof(buf)));
        R.earlyHalfBinds = 0;
        Log("particles: vis=%.2f rain=%d snow=%d sand=%d", g_lastParticles.vis, g_lastParticles.rain, g_lastParticles.snow, g_lastParticles.sand);
        Log("player: valid=%d pos=(%.1f %.1f %.1f) | wet system %s, calls %d", (int)R.gs.playerValid, R.gs.playerPos.x, R.gs.playerPos.y, R.gs.playerPos.z, GameWetAvailable() ? "found" : "missing", R.wetCalls);
        if (R.gpuMsN) Log("gpu: weather pass avg %.3f ms, max %.3f ms over %d frames%s", R.gpuMsSum / R.gpuMsN, R.gpuMsMax, R.gpuMsN,
                          R.openMissed ? " (openness readback fell behind)" : "");
        R.openMissed = 0;
        R.gpuMsSum = 0; R.gpuMsN = 0; R.gpuMsMax = 0;
    }
}

static void ChooseLinearDepth(ID3D11Resource* res) {
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex))) return;
    if (tex == R.linTex) { tex->Release(); return; }
    SafeRelease(R.linSRV);
    SafeRelease(R.linCopy);
    SafeRelease(R.linTex);
    R.linTex = tex;
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    if (d.BindFlags & D3D11_BIND_SHADER_RESOURCE) {
        R.dev->CreateShaderResourceView(tex, nullptr, &R.linSRV);
    } else {
        D3D11_TEXTURE2D_DESC cd = d;
        cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        cd.MiscFlags = 0;
        if (SUCCEEDED(R.dev->CreateTexture2D(&cd, nullptr, &R.linCopy))) R.dev->CreateShaderResourceView(R.linCopy, nullptr, &R.linSRV);
    }
    Log("render: linear depth target %ux%u format %d bind 0x%x -> %s", d.Width, d.Height, (int)d.Format, d.BindFlags,
        R.linSRV ? (R.linCopy ? "copy" : "direct SRV") : "FAILED");
}

// Debug: log raw values of the linear depth target at a few screen points (centre, top, bottom, left, right).
static void ProbeLinearDepth() {
    static int probes = 0;
    if (!R.linTex || !g_cfg.logFrameStructure || probes >= 3) return;
    double now = NowSeconds();
    if (now - R.lastProbe < 5.0) return;
    R.lastProbe = now;
    if (!R.probeStaging) {
        D3D11_TEXTURE2D_DESC sd = {};
        sd.Width = 5; sd.Height = 1; sd.MipLevels = sd.ArraySize = 1;
        sd.Format = DXGI_FORMAT_R32_FLOAT; sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(R.dev->CreateTexture2D(&sd, nullptr, &R.probeStaging))) return;
    }
    D3D11_TEXTURE2D_DESC d;
    R.linTex->GetDesc(&d);
    UINT pts[5][2] = {{d.Width / 2, d.Height / 2}, {d.Width / 2, d.Height / 20}, {d.Width / 2, d.Height - d.Height / 20},
                      {d.Width / 20, d.Height / 2}, {d.Width - d.Width / 20, d.Height / 2}};
    t_inOurCode = true;
    for (int i = 0; i < 5; ++i) {
        D3D11_BOX b = {pts[i][0], pts[i][1], 0, pts[i][0] + 1, pts[i][1] + 1, 1};
        R.ctx->CopySubresourceRegion(R.probeStaging, 0, i, 0, 0, R.linTex, 0, &b);
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(R.ctx->Map(R.probeStaging, 0, D3D11_MAP_READ, 0, &m))) {
        const float* v = (const float*)m.pData;
        ++probes;
        Log("probe lin-depth: centre %.5g top %.5g bottom %.5g left %.5g right %.5g | near %.3f far %.1f P22 %.6f P32 %.6f rev %d",
            v[0], v[1], v[2], v[3], v[4], R.gs.nearZ, R.gs.farZ, R.gs.depthP22, R.gs.depthP32, (int)R.gs.reversedZ);
        R.ctx->Unmap(R.probeStaging, 0);
    }
    t_inOurCode = false;
}

static void EndFrame() {
    ClearPendingScene();   // a candidate never drawn this frame does not carry over
    CollectGpuTiming();
    if (R.linCand && R.linCandDraws > 50) ChooseLinearDepth(R.linCand);
    R.linCandDraws = 0;
    ProbeLinearDepth();
    // pick the depth buffer with the most draws this frame as the scene depth
    int best = -1;
    for (int i = 0; i < R.dsvCountN; ++i)
        if (R.dsvCounts[i].screenSized && (best < 0 || R.dsvCounts[i].draws > R.dsvCounts[best].draws)) best = i;
    if (best >= 0 && R.dsvCounts[best].draws > 50) ChooseDepth(R.dsvCounts[best].res);
    SafeRelease(R.linCand);
    for (int i = 0; i < R.dsvCountN; ++i) SafeRelease(R.dsvCounts[i].res);
    R.dsvCountN = 0;
    // after the Present-mode fallback had its chance to draw (a single skipped test-capture frame stays under the limit)
    const bool expected = R.wo.active && R.gs.cameraValid && !IsPausedUI(R.gs) && !IsSuppressed(R.gs);
    const bool ok = UpdateRenderHealth(expected, R.drewThisFrame, R.frameDt, &R.renderMissing);
    if (ok != R.renderOk) {
        R.renderOk = ok;
        if (ok) Log("render: weather drawing again - sound restored");
        else Log("render: weather not drawn for %.2f s (injection point / depth / scene copy) - sound ducked", R.renderMissing);
    }
    R.drewThisFrame = false;
    R.injectedThisFrame = false;
    R.sceneBoundThisFrame = false;
    R.sceneDrawnThisFrame = false;
    R.bindsThisFrame = R.sceneDrawsThisFrame = 0;
    if (R.logFramesLeft > 0) { Log("  [frame] draws=%d | PRESENT", R.logDrawsSinceBind); --R.logFramesLeft; DumpSlotCounters(R.ctx); }
    else if (g_cfg.countContextCalls && (R.openFrame % 300) == 5) DumpSlotCounters(R.ctx);
    R.logDrawsSinceBind = 0;
}

void RenderSetReflectionMemory(bool on) {
    R.envOff = !on;
    if (!on && R.envRTV && R.ctx) { const float clear[4] = {0, 0, 0, 0}; R.ctx->ClearRenderTargetView(R.envRTV, clear); }
    Log("render: reflection memory %s", on ? "on" : "off (cleared)");
}

void RenderResetReference() { R.resetRef = true; Log("render: brightness reference reset"); }

void RenderSetDebugView(int v) { R.debugView = v < 0 || v > 2 ? 0 : v; Log("debug view %d", R.debugView); }
void RenderLogStatus() {
    char state[512];
    Log("cmd: status %s | openness=%.3f raw=%.3f depth=%d scene=%d readbackPending=%d reflections=%d surfaceOcclusion=%d quality=%s density=%.2f memory=%d | particles last frame: density=%.2f vis=%.2f rain=%d snow=%d (layers %.0f) sand=%d",
        g_weather.DescribeState(state, sizeof state), R.openness, R.opennessRaw,
        R.linSRV != nullptr, !R.usePresentMode, R.openPending, (int)g_cfg.puddleReflections, (int)g_cfg.surfaceOcclusion,
        QualityPresetName(g_cfg.qualityPreset), g_cfg.particleDensity, (int)g_cfg.reflectionMemory,
        g_lastParticles.density, g_lastParticles.vis, g_lastParticles.rain, g_lastParticles.snow, g_lastParticles.snowLayers, g_lastParticles.sand);
}
void RenderStartGpuProfile(int samples) {
    R.profileLeft = samples < 30 ? 30 : (samples > 1800 ? 1800 : samples);
    R.profileN = 0; R.profileSum = 0; R.profileMax = 0; R.profileSkip = 4;
}
bool RenderGpuProfileFinished() { return R.profileLeft == 0; }

// Backbuffer formats the screenshot decoder understands. 8-bit and 10-bit are copied as-is; the 16-bit float scRGB
// backbuffer Special K uses for HDR is tone-mapped to SDR by clamping (1.0 = SDR white) and sRGB-encoding.
static bool ShotFormatSupported(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        case DXGI_FORMAT_R10G10B10A2_UNORM: case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        case DXGI_FORMAT_R16G16B16A16_FLOAT: return true;
        default: return false;
    }
}
static float HalfToFloat(uint16_t h) {
    const uint32_t sign = (uint32_t)(h & 0x8000) << 16;
    uint32_t e = (h >> 10) & 0x1F, m = h & 0x3FF, bits;
    if (e == 0) {
        if (m == 0) bits = sign;
        else { e = 127 - 14; while (!(m & 0x400)) { m <<= 1; --e; } m &= 0x3FF; bits = sign | (e << 23) | (m << 13); }
    } else if (e == 31) bits = sign | 0x7F800000u | (m << 13);
    else bits = sign | ((e + 112) << 23) | (m << 13);
    float f; memcpy(&f, &bits, 4);
    return f;
}
static uint8_t LinearToSrgb8(float v) {   // NaN and negatives -> 0, above 1 -> 255
    if (!(v > 0.f)) return 0;
    if (v >= 1.f) return 255;
    const float e = v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1.f / 2.4f) - 0.055f;
    return (uint8_t)(e * 255.f + 0.5f);
}
// One row of backbuffer pixels (format f, w pixels) to w 24-bit BGR pixels. Returns false for unsupported formats.
static bool DecodeBackbufferRow(DXGI_FORMAT f, const uint8_t* srcRow, UINT w, uint8_t* dst) {
    if (!ShotFormatSupported(f)) return false;
    for (UINT x = 0; x < w; ++x) {
        uint8_t r, g, b;
        if (f == DXGI_FORMAT_R16G16B16A16_FLOAT) {
            uint16_t h[4]; memcpy(h, srcRow + (size_t)x * 8, 8);
            r = LinearToSrgb8(HalfToFloat(h[0])); g = LinearToSrgb8(HalfToFloat(h[1])); b = LinearToSrgb8(HalfToFloat(h[2]));
        } else {
            uint32_t v; memcpy(&v, srcRow + (size_t)x * 4, 4);
            if (f == DXGI_FORMAT_R10G10B10A2_UNORM || f == DXGI_FORMAT_R10G10B10A2_TYPELESS) {
                r = (uint8_t)((v & 0x3FF) >> 2); g = (uint8_t)(((v >> 10) & 0x3FF) >> 2); b = (uint8_t)(((v >> 20) & 0x3FF) >> 2);
            } else if (f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_TYPELESS) {
                b = (uint8_t)v; g = (uint8_t)(v >> 8); r = (uint8_t)(v >> 16);
            } else {   // R8G8B8A8 family
                r = (uint8_t)v; g = (uint8_t)(v >> 8); b = (uint8_t)(v >> 16);
            }
        }
        dst[x * 3] = b; dst[x * 3 + 1] = g; dst[x * 3 + 2] = r;
    }
    return true;
}

// Test tool: the finished frame (HUD included) as a 24-bit BMP. Stalls for one readback; only on request.
static void CaptureBackbuffer(const std::wstring& path) {
    if (!R.backbuffer || R.bbDesc.SampleDesc.Count != 1) { Log("shot: no single-sample backbuffer"); return; }
    if (!ShotFormatSupported(R.bbDesc.Format)) { Log("shot: unsupported backbuffer format %d (8-bit, 10-bit and R16G16B16A16_FLOAT only)", (int)R.bbDesc.Format); return; }
    D3D11_TEXTURE2D_DESC d = R.bbDesc;
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    d.MipLevels = d.ArraySize = 1;
    ID3D11Texture2D* st = nullptr;
    if (FAILED(R.dev->CreateTexture2D(&d, nullptr, &st))) { Log("shot: staging texture failed"); return; }
    R.ctx->CopyResource(st, R.backbuffer);
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(R.ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) { st->Release(); Log("shot: map failed"); return; }
    UINT w = d.Width, h = d.Height, rowBytes = (w * 3 + 3) & ~3u;
    std::string img(rowBytes * h, '\0');
    for (UINT y = 0; y < h; ++y)
        DecodeBackbufferRow(d.Format, (const uint8_t*)m.pData + (size_t)y * m.RowPitch, w, (uint8_t*)&img[(size_t)(h - 1 - y) * rowBytes]);   // BMP rows go bottom-up
    R.ctx->Unmap(st, 0);
    st->Release();
    FILE* out = _wfopen(path.c_str(), L"wb");
    if (!out) { Log("shot: cannot write %ls", path.c_str()); return; }
    uint8_t hd[54] = {'B', 'M'};
    auto put32 = [&](int o, uint32_t v) { hd[o] = (uint8_t)v; hd[o + 1] = (uint8_t)(v >> 8); hd[o + 2] = (uint8_t)(v >> 16); hd[o + 3] = (uint8_t)(v >> 24); };
    put32(2, 54 + (uint32_t)img.size()); put32(10, 54); put32(14, 40); put32(18, w); put32(22, h);
    hd[26] = 1; hd[28] = 24; put32(34, (uint32_t)img.size());
    const bool headerWritten = fwrite(hd, 1, 54, out) == 54;
    const bool pixelsWritten = fwrite(img.data(), 1, img.size(), out) == img.size();
    const bool closed = fclose(out) == 0;
    if (!headerWritten || !pixelsWritten || !closed) {
        DeleteFileW(path.c_str());
        Log("shot: write failed %ls", path.c_str());
        return;
    }
    Log("shot: %ls (%ux%u)", path.c_str(), w, h);
}

// Weather alert panel, drawn over the finished frame (the game's HUD included).
static void DrawHud() {
    if (!HudActive() || !R.bbRTV || !R.ctx || R.bbDesc.SampleDesc.Count != 1) return;
    bool hidden = IsPausedUI(R.gs) || IsSuppressed(R.gs) || g_weather.Frozen();
    t_inOurCode = true;
    StateBackup sb;
    sb.Save(R.ctx);
    oOMSetRT(R.ctx, 1, &R.bbRTV, nullptr);
    D3D11_VIEWPORT vp = {0, 0, (float)R.bbDesc.Width, (float)R.bbDesc.Height, 0, 1};
    R.ctx->RSSetViewports(1, &vp);
    R.ctx->IASetInputLayout(nullptr);
    R.ctx->GSSetShader(nullptr, nullptr, 0);
    R.ctx->HSSetShader(nullptr, nullptr, 0);
    R.ctx->DSSetShader(nullptr, nullptr, 0);
    HudDraw(R.dev, R.ctx, R.bbDesc.Width, R.bbDesc.Height, R.frameDt, hidden);
    sb.Restore(R.ctx);
    t_inOurCode = false;
}

// The game's own window (visible, in this process, "NieR" in the title), or null if there is none yet.
static BOOL CALLBACK FindNierWindow(HWND h, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    wchar_t title[64];
    if (GetWindowTextW(h, title, 64) > 0 && wcsstr(title, L"NieR")) { *(HWND*)out = h; return FALSE; }
    return TRUE;
}

// Only the swap chain of the game's window is adopted: hosts such as NAMS (YoRHa Protocol) can draw overlays through
// swap chains of their own, and the first Present is not necessarily the game's.
static bool IsGameSwapChain(IDXGISwapChain* sc) {
    DXGI_SWAP_CHAIN_DESC d = {};
    if (FAILED(sc->GetDesc(&d)) || !d.OutputWindow) return false;
    HWND game = nullptr;
    EnumWindows(FindNierWindow, (LPARAM)&game);
    return !game || d.OutputWindow == game || GetAncestor(d.OutputWindow, GA_ROOT) == game;
}

static void OnPresent(IDXGISwapChain* sc) {
    if (!R.presentSeen) {
        R.presentSeen = true;
        Log("render: first Present seen (swapchain %p)", sc);
    }
    if (R.failed) return;
    if (!R.dev) {
        if (!IsGameSwapChain(sc)) {
            static IDXGISwapChain* lastSkipped = nullptr;
            if (sc != lastSkipped) { lastSkipped = sc; Log("render: ignoring swapchain %p (not the game window's)", sc); }
            return;
        }
        if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&R.dev))) {
            R.dev = nullptr;
            R.failed = true;
            // NAMS (YoRHa Protocol) can render the game with Direct3D 12; the weather needs Direct3D 11.
            Log("render: the game is not rendering with Direct3D 11 (NAMS / YoRHa Protocol graphics backend set to "
                "Direct3D 12?) - weather disabled. Set the graphics backend back to Direct3D 11 to use NieRWeather.");
            AudioShutdown();
            return;
        }
        R.dev->GetImmediateContext(&R.ctx);
        R.swap = sc;
        if (!CreatePipeline() || !HookContext(R.ctx)) { R.failed = true; Log("render: disabled"); return; }
        if (g_cfg.countContextCalls) { LogContextInterfaces(R.ctx); InstallSlotCounters(*(void***)R.ctx, 7, 114); }
        if (g_cfg.drawMode == DrawMode::Present) R.usePresentMode = true;
        if (g_cfg.debugView) R.debugView = g_cfg.debugView;
        R.cfgDebugView = g_cfg.debugView;
    }
    if (sc != R.swap) return;  // secondary swapchains (e.g. overlays)
    EnsureBackbuffer();
    FrameUpdate();
    if (!R.injectedThisFrame && R.usePresentMode) RenderWeather(R.bbRTV, R.backbuffer);
    DrawHud();
    std::wstring shot;
    bool skipNext = false;
#ifdef NIERWEATHER_DEVTOOLS
    if (DevTakeShot(&shot, &skipNext)) CaptureBackbuffer(shot);
#endif
    R.skipWeather = skipNext;   // test capture: only the very next frame
    EndFrame();
}

static HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST)) OnPresent(sc);
    return oPresent(sc, sync, flags);
}
static HRESULT STDMETHODCALLTYPE hkPresent1(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    if (!(flags & DXGI_PRESENT_TEST)) OnPresent(sc);
    return oPresent1(sc, sync, flags, p);
}
static HRESULT STDMETHODCALLTYPE hkResize(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) {
    if (sc == R.swap) {
        ReleaseSizeDependent();
        Log("render: ResizeBuffers %ux%u", w, h);
    }
    return oResize(sc, n, w, h, f, fl);
}

// ================================================================== install
static LRESULT CALLBACK DummyProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

bool RenderInstallHooks() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DummyProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    // Special K treats a window class starting with 'D' and containing "dummy" as a hook helper and leaves its swap
    // chain alone. With any other name it adopted this throwaway swap chain as the game's ("Game created a new
    // window?!"), switched its render device to ours and the game's device was removed (887a0005) two seconds later.
    wc.lpszClassName = kDummyWindowClass;
    const bool registered = RegisterClassW(&wc) != 0;
    if (!registered && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) { Log("render: RegisterClass failed (%lu)", GetLastError()); return false; }
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        Log("render: probe CreateWindow failed (%lu)", GetLastError());
        if (registered) UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }
    HMODULE d3d = nullptr;
    // Every exit below releases what was acquired: the window, its class and the d3d11.dll reference.
    auto release = [&]() {
        DestroyWindow(hwnd);
        if (registered) UnregisterClassW(wc.lpszClassName, wc.hInstance);
        if (d3d) FreeLibrary(d3d);
    };

    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    wcscat(sys, L"\\d3d11.dll");
    d3d = LoadLibraryW(sys);
    auto create = d3d ? (PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN)GetProcAddress(d3d, "D3D11CreateDeviceAndSwapChain") : nullptr;
    if (!create) { Log("render: system d3d11.dll unavailable"); release(); return false; }

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.Width = 64;
    sd.BufferDesc.Height = 64;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    if (FAILED(hr)) {
        hr = create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    }
    if (FAILED(hr)) { Log("render: dummy device failed 0x%08lx", hr); release(); return false; }

    void** vt = *(void***)sc;
    bool ok = PatchSlot(vt, nw_vt_swapchain_present(), (void*)hkPresent, (void**)&oPresent) &&
              PatchSlot(vt, nw_vt_swapchain_resizebuffers(), (void*)hkResize, (void**)&oResize);
    IDXGISwapChain1* sc1 = nullptr;
    if (ok && SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1))) {
        void** vt1 = *(void***)sc1;
        ok = PatchSlot(vt1, nw_vt_swapchain_present1(), (void*)hkPresent1, (void**)&oPresent1);
        sc1->Release();
    }
    ctx->Release();
    dev->Release();
    sc->Release();
    release();
    Log("render: swapchain hooks %s (Present slot %d, Present1 slot %d, ResizeBuffers slot %d)", ok ? "installed" : "FAILED",
        nw_vt_swapchain_present(), nw_vt_swapchain_present1(), nw_vt_swapchain_resizebuffers());
    return ok;
}

}  // namespace nw





