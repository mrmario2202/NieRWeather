// Offline before/after check that sandstorm grains can be seen, rendered on WARP without the game.
// "Before" is the v0.6.0 shader (tests/fixtures/shaders_v060.h, passed as argv[1]; the sand path was unchanged up to
// 0.9.0), "after" the current built-in shader. Both draw the real sand particle pass, exactly as render.cpp issues it,
// over a synthetic Desert sandstorm frame that the atmosphere pass has already fogged: sky, sunlit sand (near and far)
// and a shadowed wall at 8 m. Visible = the share of pixels whose luminance changes by more than 4%.
#include "../src/plugin/render.cpp"
#include <vector>
#include <cstdlib>
#include <cmath>
using namespace nw;

static constexpr UINT W = 2048, H = 1280;            // the live backbuffer size
struct Px { float r, g, b, a; };
static void check(bool ok, const char* what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); exit(1); } }
static float lum(const Px& p) { return 0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b; }

struct Set { ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; };
static Set build(const std::string& src) {
    Set s;
    ID3DBlob* b = Compile(src.c_str(), src.size(), "VS_Particles", "vs_5_0");
    check(b != nullptr, "compile VS_Particles");
    check(SUCCEEDED(R.dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s.vs)), "create VS"); b->Release();
    b = Compile(src.c_str(), src.size(), "PS_Particles", "ps_5_0");
    check(b != nullptr, "compile PS_Particles");
    check(SUCCEEDED(R.dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s.ps)), "create PS"); b->Release();
    return s;
}
static std::string baselineSource(const char* path) {
    FILE* f = fopen(path, "rb");
    check(f != nullptr, "open baseline shaders.h (run tools/check_sand_visibility.ps1)");
    std::string text; char buf[8192]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    size_t a = text.find("R\"HLSL("), b = text.find(")HLSL\"");
    check(a != std::string::npos && b != std::string::npos && b > a, "baseline HLSL block");
    return text.substr(a + 7, b - a - 7);
}
static ID3D11Texture2D* texture(DXGI_FORMAT fmt, UINT bind, const void* data, UINT pitch) {
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = W; d.Height = H; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = fmt; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = bind;
    D3D11_SUBRESOURCE_DATA s = {}; s.pSysMem = data; s.SysMemPitch = pitch;
    ID3D11Texture2D* t = nullptr;
    check(SUCCEEDED(R.dev->CreateTexture2D(&d, data ? &s : nullptr, &t)), "create texture");
    return t;
}

int main(int argc, char** argv) {
    check(argc >= 2, "usage: sand_visibility_check <baseline shaders.h>");
    HMODULE dll = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create = dll ? (decltype(&D3D11CreateDevice))GetProcAddress(dll, "D3D11CreateDevice") : nullptr;
    check(create != nullptr, "D3D11 available");
    D3D_FEATURE_LEVEL level;
    check(SUCCEEDED(create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &R.dev, &level, &R.ctx)),
        "create WARP device");
    check(CreatePipeline(), "create actual renderer pipeline");
    Set before = build(baselineSource(argv[1]));
    Set after = build(std::string(kShaderSource, sizeof(kShaderSource) - 1));

    // ---- synthetic Desert sandstorm (zones.cpp DesertSandstorm), before and after the atmosphere grade + fog
    const float P11 = 1.6f, P00 = P11 * H / W;
    const float ref = 0.6f, fogD = 0.014f, fogSky = 0.95f, expo = 0.88f, desat = 0.15f;
    const float fog[3] = {0.78f, 0.58f, 0.36f}, tint[3] = {1.06f, 0.95f, 0.82f};
    const Px haze = {fog[0] * ref / .62f * .5f * expo, fog[1] * ref / .62f * .5f * expo, fog[2] * ref / .62f * .5f * expo, 1};
    std::vector<float> depth(W * H);
    std::vector<Px> pre(W * H), post(W * H), refv(W * H, {1, ref, 0, 1});
    std::vector<int> region(W * H, 0);   // 1 sky, 2 near ground (< 40 m), 3 far ground, 4 shadowed wall at 8 m
    for (UINT y = 0; y < H; ++y) for (UINT x = 0; x < W; ++x) {
        const UINT i = y * W + x;
        const float ry = (1 - 2 * (y + .5f) / H) / P11;
        float z = 0; Px c = {0.50f, 0.61f, 0.75f, 1}; int reg = 1;
        if (x >= 0.62f * W && x < 0.80f * W && y > 0.2f * H) { z = 8; c = {0.10f, 0.085f, 0.07f, 1}; reg = 4; }
        else if (ry < 0) { z = fminf(2 / -ry, 4000.f); c = {0.62f, 0.50f, 0.34f, 1}; reg = z < 40 ? 2 : 3; }
        depth[i] = z / 10000; pre[i] = c; region[i] = reg;
        const float l = lum(c);
        const Px g = {(c.r + (l - c.r) * desat) * tint[0] * expo, (c.g + (l - c.g) * desat) * tint[1] * expo,
                      (c.b + (l - c.b) * desat) * tint[2] * expo, 1};
        const float fa = z == 0 ? fogSky : 1 - expf(-fogD * z);
        post[i] = {g.r + (haze.r - g.r) * fa, g.g + (haze.g - g.g) * fa, g.b + (haze.b - g.b) * fa, 1};
    }
    ID3D11Texture2D* preT = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, pre.data(), W * sizeof(Px));
    ID3D11Texture2D* postT = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, post.data(), W * sizeof(Px));
    ID3D11Texture2D* depT = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, depth.data(), W * sizeof(float));
    ID3D11Texture2D* refT = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, refv.data(), W * sizeof(Px));
    ID3D11ShaderResourceView *preS, *depS, *refS;
    check(SUCCEEDED(R.dev->CreateShaderResourceView(preT, nullptr, &preS)) && SUCCEEDED(R.dev->CreateShaderResourceView(depT, nullptr, &depS)) &&
          SUCCEEDED(R.dev->CreateShaderResourceView(refT, nullptr, &refS)), "input SRVs");
    ID3D11Texture2D* target = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET, nullptr, 0);
    ID3D11RenderTargetView* rtv;
    check(SUCCEEDED(R.dev->CreateRenderTargetView(target, nullptr, &rtv)), "target RTV");
    D3D11_TEXTURE2D_DESC td; target->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging; check(SUCCEEDED(R.dev->CreateTexture2D(&td, nullptr, &staging)), "staging");
    D3D11_QUERY_DESC qd = {D3D11_QUERY_PIPELINE_STATISTICS, 0};
    ID3D11Query* stats; check(SUCCEEDED(R.dev->CreateQuery(&qd, &stats)), "pipeline statistics query");

    FrameCB f = {};
    float view[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,-2,0,1};
    float proj[16] = {P00,0,0,0, 0,P11,0,0, 0,0,-1.00001f,-1, 0,0,-.100001f,0};
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) f.viewProj[r*4+c] += view[r*4+k] * proj[k*4+c];
    f.invView[0] = f.invView[5] = f.invView[10] = f.invView[15] = 1; f.invView[13] = 2;
    f.camPosTime[1] = 2; f.camPosTime[3] = 100;
    f.screen[0] = f.depthSize[0] = W; f.screen[1] = f.depthSize[1] = H;
    f.screen[2] = f.depthSize[2] = 1.f / W; f.screen[3] = f.depthSize[3] = 1.f / H;
    f.depthParams[0] = 1; f.depthParams[1] = 10000; f.depthParams[2] = 5000; f.depthParams[3] = 1;
    f.proj[0] = P00; f.proj[1] = P11;
    f.fog[0] = fog[0]; f.fog[1] = fog[1]; f.fog[2] = fog[2]; f.fog[3] = fogD;
    f.grade[0] = desat; f.grade[1] = expo; f.grade[2] = fogSky;
    f.tint[0] = tint[0]; f.tint[1] = tint[1]; f.tint[2] = tint[2];
    f.misc[0] = 1;
    // live Desert minute: sand 0.9 * swell 0.7 at ParticleDensity 1 -> amount 0.63, 15000 * 0.63 instances
    const float amount = 0.63f; const int count = 9450;

    UINT64 lastPS = 0;
    auto draw = [&](const Set& s, float a, int n, float wx, float wz) {
        f.particle[0] = 3; f.particle[1] = a; f.particle[2] = 34; f.particle[3] = 1;
        f.wind[0] = wx; f.wind[1] = 0; f.wind[2] = wz; f.wind[3] = (float)n;
        f.windOff[0] = wx * 100; f.windOff[2] = wz * 100;
        D3D11_MAPPED_SUBRESOURCE m;
        check(SUCCEEDED(R.ctx->Map(R.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)), "map frame");
        memcpy(m.pData, &f, sizeof(f)); R.ctx->Unmap(R.cb, 0);
        R.ctx->CopyResource(target, postT);
        D3D11_VIEWPORT vp = {0, 0, float(W), float(H), 0, 1};
        R.ctx->RSSetViewports(1, &vp); R.ctx->RSSetState(R.rsNoCull);
        R.ctx->IASetInputLayout(nullptr); R.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        R.ctx->OMSetDepthStencilState(R.dsOff, 0); R.ctx->OMSetBlendState(R.blendAlpha, nullptr, ~0u);
        R.ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ID3D11ShaderResourceView* srv[3] = {preS, depS, refS};   // t0 = the pre-atmosphere scene copy, as in render.cpp
        R.ctx->VSSetShaderResources(0, 3, srv); R.ctx->PSSetShaderResources(0, 3, srv);
        R.ctx->VSSetConstantBuffers(0, 1, &R.cb); R.ctx->PSSetConstantBuffers(0, 1, &R.cb);
        R.ctx->PSSetSamplers(0, 1, &R.samp);
        R.ctx->VSSetShader(s.vs, nullptr, 0); R.ctx->PSSetShader(s.ps, nullptr, 0);
        R.ctx->Begin(stats); R.ctx->DrawInstanced(6, n, 0, 0); R.ctx->End(stats);
        R.ctx->OMSetRenderTargets(0, nullptr, nullptr);
        R.ctx->CopyResource(staging, target); R.ctx->Flush();
        D3D11_MAPPED_SUBRESOURCE mm; HRESULT hr; ULONGLONG start = GetTickCount64();
        do { hr = R.ctx->Map(staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mm);
             if (hr != DXGI_ERROR_WAS_STILL_DRAWING) break; Sleep(1);
        } while (GetTickCount64() - start < 30000);
        check(SUCCEEDED(hr), "readback within 30 seconds");
        std::vector<Px> out(W * H);
        for (UINT y = 0; y < H; ++y) memcpy(&out[y * W], (char*)mm.pData + y * mm.RowPitch, W * sizeof(Px));
        R.ctx->Unmap(staging, 0);
        D3D11_QUERY_DATA_PIPELINE_STATISTICS st = {};
        while (R.ctx->GetData(stats, &st, sizeof(st), 0) == S_FALSE) Sleep(1);
        lastPS = st.PSInvocations;
        return out;
    };
    // share (%) of a region's pixels whose luminance changes by more than 4%
    auto visible = [&](const std::vector<Px>& img, int reg) {
        size_t n = 0, v = 0;
        for (UINT i = 0; i < W * H; ++i) if (region[i] == reg) {
            const float b = lum(post[i]);
            ++n; if (fabsf(lum(img[i]) - b) / fmaxf(b, 1e-4f) > 0.04f) ++v;
        }
        return 100.0 * v / n;
    };
    for (auto& p : post) check(std::isfinite(p.r), "finite fixture");

    struct Res { double sky, nearG, farG, wall; UINT64 ps; };
    auto measure = [&](const Set& s, float wx, float wz) {
        auto img = draw(s, amount, count, wx, wz);
        for (auto& p : img) check(std::isfinite(p.r) && std::isfinite(p.g) && std::isfinite(p.b), "finite output");
        return Res{visible(img, 1), visible(img, 2), visible(img, 3), visible(img, 4), lastPS};
    };
    const Res bo = measure(before, 14, 4), an = measure(after, 14, 4);   // wind across the view (Desert look)
    const Res bd = measure(before, 0, 14), ad = measure(after, 0, 14);   // wind along the view: streaks foreshorten
    auto print = [](const char* name, const Res& r) {
        printf("%-28s sky %6.2f%%  near ground %6.2f%%  far ground %6.2f%%  shadow wall %6.2f%%  PS %llu\n", name,
               r.sky, r.nearG, r.farG, r.wall, (unsigned long long)r.ps);
    };
    print("before, wind across view:", bo); print("after,  wind across view:", an);
    print("before, wind along view:", bd); print("after,  wind along view:", ad);
    check(bo.sky < 1.0 && bo.nearG < 0.5 && bo.farG < 1.0, "fixture reproduces the bug: 0.9.0 sand is almost invisible");
    check(an.sky > 2.0 && an.farG > 2.0 && an.nearG > 1.0, "sand grains visible over the sky, near and far sunlit sand");
    check(an.wall > bo.wall, "sand still shows over shadowed geometry");
    check(ad.sky > 1.5 && ad.farG > 1.5 && ad.nearG > 0.5 && ad.sky > 3 * bd.sky, "visible when the wind blows along the view");
    check(an.ps < 650000 && ad.ps < 650000, "fill cost bounded (< 25% of a 2048x1280 screen)");

    auto zero = draw(after, 0.f, count, 14, 4);
    check(memcmp(zero.data(), post.data(), W * H * sizeof(Px)) == 0, "zero amount leaves the scene untouched");
    auto again = draw(after, amount, count, 14, 4);
    auto first = draw(after, amount, count, 14, 4);
    check(memcmp(again.data(), first.data(), W * H * sizeof(Px)) == 0, "deterministic at fixed time");
    puts("PASS: sandstorm grains visible (sky, near/far ground, along the wind), bounded cost, zero amount, determinism");
    return 0;
}
