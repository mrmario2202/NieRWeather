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
// Real dynamic-linkage bindings, including reuse from one to two PS instances.
static void checkShaderClasses() {
    HMODULE compiler=LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    g_compile=compiler ? (D3DCompileFn)GetProcAddress(compiler,"D3DCompile") : nullptr;
    using ReflectFn=HRESULT(WINAPI*)(LPCVOID,SIZE_T,REFIID,void**);
    auto reflect=compiler ? (ReflectFn)GetProcAddress(compiler,"D3DReflect") : nullptr;
    check(g_compile && reflect,"class-linkage compiler/reflection available");
    ID3D11ClassLinkage* linkage=nullptr;
    check(SUCCEEDED(R.dev->CreateClassLinkage(&linkage)),"create class linkage");
    const std::string types=R"HLSL(
interface IColour { float4 Value(); };
class ColourA : IColour { float4 Value() { return float4(.25,.5,.75,1); } };
class ColourB : IColour { float4 Value() { return float4(.75,.25,.5,1); } };
ColourA declaredA; ColourB declaredB;
)HLSL";
    auto pixel=[&](const char* tail,UINT expected,UINT* primary,UINT* secondary) {
        const std::string source=types+tail;
        auto* blob=Compile(source.c_str(),source.size(),"PS_Link","ps_5_0");
        check(blob!=nullptr,"compile real interface shader");
        ID3D11PixelShader* shader=nullptr;
        check(SUCCEEDED(R.dev->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),linkage,&shader)),
            "create interface pixel shader");
        ID3D11ShaderReflection* reflection=nullptr;
        check(SUCCEEDED(reflect(blob->GetBufferPointer(),blob->GetBufferSize(),IID_ID3D11ShaderReflection,
            (void**)&reflection)),"reflect interface slots");
        check(reflection->GetNumInterfaceSlots()==expected,"fixture has expected dynamic interface count");
        *primary=reflection->GetVariableByName("primary")->GetInterfaceSlot(0);
        if(secondary) *secondary=reflection->GetVariableByName("secondary")->GetInterfaceSlot(0);
        reflection->Release();blob->Release();return shader;
    };
    UINT oneSlot=0,firstSlot=0,secondSlot=0;
    auto* one=pixel("IColour primary; float4 PS_Link():SV_Target{return primary.Value();}",1,&oneSlot,nullptr);
    auto* two=pixel("IColour primary; IColour secondary; float4 PS_Link():SV_Target{return (primary.Value()+secondary.Value())*.5;}",
        2,&firstSlot,&secondSlot);
    check(oneSlot==0 && firstSlot<2 && secondSlot<2 && firstSlot!=secondSlot,"valid reflected class slots");
    ID3D11ClassInstance* a=nullptr;ID3D11ClassInstance* b=nullptr;
    check(SUCCEEDED(linkage->CreateClassInstance("ColourA",0,0,0,0,&a)) &&
        SUCCEEDED(linkage->CreateClassInstance("ColourB",0,0,0,0,&b)),"create actual stateless colour instances");
    StateBackup reused;
    auto roundTrip=[&](ID3D11PixelShader* shader,ID3D11ClassInstance** instances,UINT count) {
        R.ctx->PSSetShader(shader,instances,count);
        const ULONG aRefs=refs(a),bRefs=refs(b);
        reused.Save(R.ctx);
        R.ctx->PSSetShader(nullptr,nullptr,0);
        reused.Restore(R.ctx);
        ID3D11PixelShader* actual=nullptr;ID3D11ClassInstance* actualInstances[2]={};UINT actualCount=2;
        R.ctx->PSGetShader(&actual,actualInstances,&actualCount);
        check(actual==shader && actualCount==count,"restore linked shader and interface count");
        for(UINT i=0;i<count;++i) check(actualInstances[i]==instances[i],"restore actual class-instance identity/order");
        SafeRelease(actual);for(auto& instance:actualInstances)SafeRelease(instance);
        check(refs(a)==aRefs && refs(b)==bRefs,"backup releases its instance references after restore");
    };
    ID3D11ClassInstance* single[1]={a};roundTrip(one,single,1);
    ID3D11ClassInstance* pair[2]={};pair[firstSlot]=a;pair[secondSlot]=b;
    roundTrip(two,pair,2); // fails if a prior output count is reused as the next GetShader capacity
    // Verify behavior as well as binding identities: the restored PS must output the two class colours' mean.
    const char vsSource[]=R"HLSL(
float4 VS_Link(uint id:SV_VertexID):SV_Position {
float2 uv=float2((id<<1)&2,id&2);return float4(uv*float2(2,-2)+float2(-1,1),0,1);}
)HLSL";
    auto* vsCode=Compile(vsSource,sizeof(vsSource)-1,"VS_Link","vs_5_0");
    check(vsCode!=nullptr,"compile linkage fixture fullscreen VS");ID3D11VertexShader* vs=nullptr;
    check(SUCCEEDED(R.dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)),"create fixture VS");
    vsCode->Release();R.ctx->VSSetShader(vs,nullptr,0);
    R.ctx->IASetInputLayout(nullptr);R.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto* colour=texture(DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_BIND_RENDER_TARGET);
    ID3D11RenderTargetView* target=nullptr;
    check(SUCCEEDED(R.dev->CreateRenderTargetView(colour,nullptr,&target)),"create linkage output target");
    D3D11_VIEWPORT viewport={0,0,16,16,0,1};R.ctx->RSSetViewports(1,&viewport);
    D3D11_RASTERIZER_DESC rd={};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
    ID3D11RasterizerState* raster=nullptr;check(SUCCEEDED(R.dev->CreateRasterizerState(&rd,&raster)),"create fixture raster state");
    R.ctx->RSSetState(raster);R.ctx->OMSetRenderTargets(1,&target,nullptr);R.ctx->Draw(3,0);
    R.ctx->OMSetRenderTargets(0,nullptr,nullptr);
    D3D11_TEXTURE2D_DESC desc={};colour->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* read=nullptr;check(SUCCEEDED(R.dev->CreateTexture2D(&desc,nullptr,&read)),"create linkage output readback");
    R.ctx->CopyResource(read,colour);R.ctx->Flush();
    D3D11_MAPPED_SUBRESOURCE m={};HRESULT hr;ULONGLONG start=GetTickCount64();
    do {hr=R.ctx->Map(read,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        if(hr!=DXGI_ERROR_WAS_STILL_DRAWING)break;Sleep(1);
    }while(GetTickCount64()-start<10000);
    check(SUCCEEDED(hr),"read linkage output within 10 seconds");
    const float* p=(const float*)((const char*)m.pData+8*m.RowPitch)+8*4;
    const bool correct=fabsf(p[0]-.5f)<1e-5f && fabsf(p[1]-.375f)<1e-5f && fabsf(p[2]-.625f)<1e-5f && fabsf(p[3]-1)<1e-5f;
    R.ctx->Unmap(read,0);check(correct,"restored linkage shader produces the known colour");
    R.ctx->ClearState();read->Release();target->Release();colour->Release();raster->Release();vs->Release();
    a->Release();b->Release();one->Release();two->Release();linkage->Release();
    puts("PASS: real WARP class instances, one-to-two capture reuse, references and restored pixel colour");
}
// Special K adopts any swap chain whose window class it does not recognise as a hook helper; adopting our probe
// swap chain removed the game's device. SpecialKIgnoresWindowClass is OUR LOCAL MODEL of SK_Win32_IsDummyWindowClass's
// 'D...dummy' rule (copied from reading Special K's source), so these checks only prove the class name fits that model.
// They are not proof of Special K's behaviour; that is verified live by tools\check_specialk.ps1 (log: probe ignored).
static void checkLocalModelOfSpecialKDummyClass() {
    check(SpecialKIgnoresWindowClass(kDummyWindowClass), "[local model of SK rule] probe window class matches the ignored-class rule");
    check(!SpecialKIgnoresWindowClass(L"NieRWeatherDummy"), "[local model of SK rule] old probe class name does not match the rule");
    check(!SpecialKIgnoresWindowClass(L"NieR:Automata_MainWindow"), "[local model of SK rule] game window class is not a dummy");
    check(SpecialKIgnoresWindowClass(L"dxDUMMYwnd"), "[local model of SK rule] dummy match is case-insensitive");
}

// Screenshot decoding of the backbuffer formats (8-bit and 10-bit unchanged, scRGB half float to SDR, others rejected).
static void checkShotDecode() {
    uint8_t out[6];
    const uint32_t rgba[2] = {0xFF402010u, 0x00FFFFFFu};   // R=10 G=20 B=40 (little endian bytes R,G,B,A)
    check(DecodeBackbufferRow(DXGI_FORMAT_R8G8B8A8_UNORM, (const uint8_t*)rgba, 2, out) &&
          out[0] == 0x40 && out[1] == 0x20 && out[2] == 0x10 && out[3] == 0xFF && out[4] == 0xFF && out[5] == 0xFF, "RGBA8 decodes to BGR");
    check(DecodeBackbufferRow(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, (const uint8_t*)rgba, 1, out) &&
          out[0] == 0x10 && out[1] == 0x20 && out[2] == 0x40, "BGRA8 decodes to BGR");
    const uint32_t tenBit = 0x3FFu | (0x200u << 10) | (0x101u << 20) | (3u << 30);   // R=1023 G=512 B=257
    check(DecodeBackbufferRow(DXGI_FORMAT_R10G10B10A2_UNORM, (const uint8_t*)&tenBit, 1, out) &&
          out[2] == 255 && out[1] == 128 && out[0] == 64, "R10G10B10A2 keeps the top 8 bits");
    check(fabsf(HalfToFloat(0x3C00) - 1.f) == 0.f && HalfToFloat(0x4000) == 2.f && HalfToFloat(0xBC00) == -1.f &&
          HalfToFloat(0x0000) == 0.f && fabsf(HalfToFloat(0x3555) - 0.333251953f) < 1e-6f &&
          fabsf(HalfToFloat(0x0001) - 5.9604645e-8f) < 1e-12f && std::isinf(HalfToFloat(0x7C00)) && std::isnan(HalfToFloat(0x7E00)), "half float conversion (normal, denormal, inf, NaN)");
    // scRGB: 0 -> 0, 0.5 -> sRGB 188, 1.0 (SDR white) -> 255, >1 clamps to 255, negative / NaN -> 0, inf -> 255
    const uint16_t half[3][4] = {{0x0000, 0x3800, 0x3C00, 0x3C00}, {0x4000, 0xBC00, 0x7E00, 0x3C00}, {0x7C00, 0x2E66, 0x0001, 0x3C00}};   // 0x2E66 ~ 0.0999
    uint8_t px[9];
    check(DecodeBackbufferRow(DXGI_FORMAT_R16G16B16A16_FLOAT, (const uint8_t*)half[0], 1, px) && px[2] == 0 && px[1] == 188 && px[0] == 255, "scRGB 0 / 0.5 / 1.0 encode to 0 / 188 / 255");
    check(DecodeBackbufferRow(DXGI_FORMAT_R16G16B16A16_FLOAT, (const uint8_t*)half[1], 1, px) && px[2] == 255 && px[1] == 0 && px[0] == 0, "scRGB above 1 clamps, negative and NaN become 0");
    check(DecodeBackbufferRow(DXGI_FORMAT_R16G16B16A16_FLOAT, (const uint8_t*)half[2], 1, px) && px[2] == 255 && px[1] == 89 && px[0] == 0, "scRGB infinity clamps, 0.1 encodes to 89, denormal to 0");
    check(DecodeBackbufferRow(DXGI_FORMAT_R16G16B16A16_FLOAT, (const uint8_t*)half, 3, px), "multi-pixel half row decodes");
    check(px[3 + 2] == 255 && px[3 + 1] == 0 && px[3 + 0] == 0 && px[6 + 2] == 255, "pixel stride of 8 bytes is respected");
    check(!DecodeBackbufferRow(DXGI_FORMAT_R32G32B32A32_FLOAT, (const uint8_t*)half, 1, px) && !ShotFormatSupported(DXGI_FORMAT_R11G11B10_FLOAT) &&
          !ShotFormatSupported(DXGI_FORMAT_D32_FLOAT) && ShotFormatSupported(DXGI_FORMAT_R16G16B16A16_FLOAT), "unsupported backbuffer formats are rejected, not decoded as RGBA8");
    puts("PASS: screenshot decode (8-bit, 10-bit, half float scRGB to SDR, unsupported rejected)");
}

// Injection point, replayed from the City frame structure (log of 2026-11-21) plus the two ways the Resistance Camp
// lost the weather: a half-size pass between binding the HDR target and lighting it, and a float target bound with
// the scene depth but never drawn (T26 after bloom) taking over as the "scene" target.
static void checkInjectionPoint() {
    auto make = [](UINT w, UINT h, DXGI_FORMAT fmt, UINT bind) {
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = fmt; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = bind;
        ID3D11Texture2D* t = nullptr;
        check(SUCCEEDED(R.dev->CreateTexture2D(&d, nullptr, &t)), "create injection fixture texture");
        return t;
    };
    auto view = [](ID3D11Texture2D* t) {
        ID3D11RenderTargetView* v = nullptr;
        check(SUCCEEDED(R.dev->CreateRenderTargetView(t, nullptr, &v)), "create injection fixture view");
        return v;
    };
    const DXGI_FORMAT f16 = DXGI_FORMAT_R16G16B16A16_FLOAT;
    R.backbuffer = make(16, 16, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
    auto* depth = make(16, 16, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL);
    ChooseDepth(depth);
    ID3D11DepthStencilView* dsv = nullptr;
    check(SUCCEEDED(R.dev->CreateDepthStencilView(depth, nullptr, &dsv)), "create injection depth view");
    auto *scene = make(16, 16, f16, D3D11_BIND_RENDER_TARGET), *late = make(16, 16, f16, D3D11_BIND_RENDER_TARGET);
    auto *other = make(16, 16, f16, D3D11_BIND_RENDER_TARGET), *half = make(8, 8, f16, D3D11_BIND_RENDER_TARGET);
    auto *vScene = view(scene), *vLate = view(late), *vOther = view(other), *vHalf = view(half);
    R.wo = WeatherOutput{};   // inactive: RenderWeather returns before drawing, only the injection decision is tested
    const int framesBefore = R.sceneFrames;
    for (int frame = 0; frame < 2; ++frame) {
        OnBind(1, &vScene, dsv);                    // bound before shadows / lighting, no draws yet
        OnBind(1, &vHalf, nullptr); OnDraw();       // a half-size pass before the scene is lit
        check(!R.injectedThisFrame && R.sceneFrames == framesBefore + frame, "no injection before the scene received draws");
        check(R.earlyHalfBinds == frame + 1, "early half-size bind counted for the status line");
        OnBind(1, &vOther, nullptr); OnDraw();      // lighting passes (no scene depth)
        OnBind(1, &vScene, dsv); OnDraw(); OnDraw(); // forward geometry into the scene with its depth
        check(R.sceneTex == scene && R.sceneDrawnThisFrame && R.sceneDrawsThisFrame == 2, "drawn target committed as the scene");
        OnBind(1, &vOther, nullptr); OnDraw();
        OnBind(1, &vScene, dsv); OnDraw();
        OnBind(1, &vHalf, nullptr); OnDraw();       // bloom starts: inject here
        check(R.injectedThisFrame && R.sceneFrames == framesBefore + frame + 1, "exactly one injection, at the bloom bind");
        OnBind(1, &vHalf, nullptr); OnDraw();
        check(R.sceneFrames == framesBefore + frame + 1, "no second injection in a frame");
        OnBind(1, &vLate, dsv);                     // T26: float + scene depth, never drawn
        OnBind(1, &vOther, nullptr); OnDraw();
        check(R.sceneTex == scene && R.sceneRTV == vScene, "an undrawn float target never replaces the scene target");
        EndFrame();
        check(!R.sceneDrawnThisFrame && !R.injectedThisFrame && R.bindsThisFrame == 0, "per-frame injection state reset");
    }
    // a resize drops a pending candidate along with everything else
    OnBind(1, &vScene, dsv);
    check(R.pendSceneTex == scene, "candidate pending until drawn");
    ReleaseSizeDependent();
    check(!R.pendSceneTex && !R.sceneTex && !R.sceneRTV && !R.sceneDSV, "resize clears the scene target and candidate");
    R.earlyHalfBinds = 0;
    for (IUnknown* p : {(IUnknown*)vScene, (IUnknown*)vLate, (IUnknown*)vOther, (IUnknown*)vHalf, (IUnknown*)scene, (IUnknown*)late,
                        (IUnknown*)other, (IUnknown*)half, (IUnknown*)dsv, (IUnknown*)depth}) p->Release();

    // render health: sound ducks only after the weather has gone undrawn for a quarter second while it should show
    float missing = 0;
    check(UpdateRenderHealth(true, true, 1.f / 60, &missing) && missing == 0, "drawn frames are healthy");
    for (int i = 0; i < 5; ++i) check(UpdateRenderHealth(true, false, 1.f / 60, &missing), "a few missed frames (resize) pass");
    missing = 0;
    check(UpdateRenderHealth(true, false, 0.25f, &missing), "one long undrawn frame after a resize passes");
    for (int i = 0; i < 3; ++i) check(UpdateRenderHealth(true, false, 1.f / 60, &missing), "long frame + a few short misses pass");
    check(UpdateRenderHealth(true, true, 1.f / 60, &missing) && missing == 0, "drawing again resets");
    for (int i = 0; i < 60; ++i) UpdateRenderHealth(true, false, 1.f / 60, &missing);
    check(!UpdateRenderHealth(true, false, 1.f / 60, &missing), "a second without drawing ducks the sound");
    check(!UpdateRenderHealth(false, false, 1.f / 60, &missing), "menus / clear weather hold the verdict");
    check(UpdateRenderHealth(true, true, 1.f / 60, &missing), "the first drawn frame restores the sound");
    check(UpdateRenderHealth(false, false, 1.f / 60, &missing), "holding a healthy verdict");
    puts("PASS: injection after scene draws only, once per frame, undrawn targets ignored; render health gate");
}

int main() {
    checkLocalModelOfSpecialKDummyClass();
    checkShotDecode();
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
    checkInjectionPoint();
    checkShaderClasses();
    SafeRelease(R.ctx); SafeRelease(R.dev);
    puts("PASS: WARP resource lifetime, resize/replacement cleanup, OM UAV binding and append counter");
}
