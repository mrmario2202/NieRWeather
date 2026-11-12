// Offline before/after fixture for layered snowfall (ticket D2), rendered on WARP without the game.
// "Before" is the v0.6.0 shader (tests/fixtures/shaders_v060.h, passed as argv[1]);
// "after" is the current built-in shader. Both draw the real snow particle pass over a synthetic scene with a
// linear depth target: sky, a ground ramp, a wall at 6 m and a pillar 1 m from the camera.
#include "../src/plugin/render.cpp"
#include <vector>
#include <cstdlib>
#include <cmath>
using namespace nw;

static constexpr UINT W = 1280, H = 720;
static constexpr int kCount = 7200;            // 9000 * amount 0.8: the City Ruins snow default
struct Px { float r, g, b, a; };
static void check(bool ok, const char* what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); exit(1); } }

static const char kProbe[] = R"HLSL(
cbuffer SnowProbe : register(b1) { float4 gBand; };   // x..y view-distance band
// Counts flakes and sums their on-screen half size: a flake covers ~(2s)^2 pixels, so 1/(4s^2) per fragment
// adds up to one per flake regardless of its size.
float4 PS_SnowProbe(PartOut i) : SV_Target
{
    float s = 1.0 / max(abs(ddx(i.uv.x)), 1e-4);      // uv.x spans -1..1 across the quad
    if (i.alpha * gParticle.y < 0.01 || i.viewZ < gBand.x || i.viewZ >= gBand.y) discard;
    float w = 1.0 / (4.0 * s * s);
    return float4(w, w * s, 0, 0);
}
)HLSL";

struct Set { ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11PixelShader* probe = nullptr; };
static Set build(std::string src) {
    src += kProbe;
    Set s;
    auto make = [&](const char* entry, bool vs, void** out) {
        ID3DBlob* b = Compile(src.c_str(), src.size(), entry, vs ? "vs_5_0" : "ps_5_0");
        check(b != nullptr, entry);
        HRESULT hr = vs ? R.dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, (ID3D11VertexShader**)out)
                        : R.dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, (ID3D11PixelShader**)out);
        b->Release();
        check(SUCCEEDED(hr), entry);
    };
    make("VS_Particles", true, (void**)&s.vs);
    make("PS_Particles", false, (void**)&s.ps);
    make("PS_SnowProbe", false, (void**)&s.probe);
    return s;
}
static std::string baselineSource(const char* path) {
    FILE* f = fopen(path, "rb");
    check(f != nullptr, "open baseline shaders.h (run tools/check_snow_layers.ps1)");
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
static void writeBmp(const char* path, const std::vector<Px>& img) {
    const UINT row = (W * 3 + 3) & ~3u, size = 54 + row * H;
    std::vector<unsigned char> f(size, 0);
    auto put32 = [&](int o, UINT v) { for (int k = 0; k < 4; ++k) f[o + k] = (unsigned char)(v >> (8 * k)); };
    f[0] = 'B'; f[1] = 'M'; put32(2, size); put32(10, 54); put32(14, 40); put32(18, W); put32(22, H);
    f[26] = 1; f[28] = 24; put32(34, row * H);
    auto enc = [](float v) { v = v < 0 ? 0 : (v > 1 ? 1 : v); return (unsigned char)(powf(v, 1 / 2.2f) * 255 + 0.5f); };
    for (UINT y = 0; y < H; ++y) for (UINT x = 0; x < W; ++x) {
        const Px& p = img[(H - 1 - y) * W + x];
        unsigned char* o = &f[54 + y * row + x * 3];
        o[0] = enc(p.b); o[1] = enc(p.g); o[2] = enc(p.r);
    }
    FILE* out = fopen(path, "wb");
    check(out && fwrite(f.data(), 1, size, out) == size, "write bmp");
    fclose(out);
}

int main(int argc, char** argv) {
    check(argc >= 3, "usage: snow_layers_check <baseline shaders.h> <output dir>");
    HMODULE dll = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create = dll ? (decltype(&D3D11CreateDevice))GetProcAddress(dll, "D3D11CreateDevice") : nullptr;
    check(create != nullptr, "D3D11 available");
    D3D_FEATURE_LEVEL level;
    check(SUCCEEDED(create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &R.dev, &level, &R.ctx)),
        "create WARP device");
    check(CreatePipeline(), "create actual renderer pipeline");
    Set before = build(baselineSource(argv[1]));
    Set after = build(std::string(kShaderSource, sizeof(kShaderSource) - 1));

    // ---- synthetic scene + linear depth (view distance / 10000, 0 = sky)
    const float P11 = 1.732f, P00 = P11 * H / W;
    std::vector<float> depth(W * H);
    std::vector<Px> scene(W * H), ref(W * H, {0, 0.6f, 0, 1});
    std::vector<int> region(W * H, 0);   // 1 open sky, 2 wall at 6 m, 3 pillar at 1 m
    for (UINT y = 0; y < H; ++y) for (UINT x = 0; x < W; ++x) {
        const UINT i = y * W + x;
        const float ry = (1 - 2 * (y + .5f) / H) / P11;
        float z = 0; Px c = {0.42f, 0.45f, 0.50f, 1};
        if (x >= 0.72f * W && x < 0.84f * W) { z = 1.0f; c = {0.10f, 0.10f, 0.11f, 1}; if (y > .1f * H && y < .9f * H) region[i] = 3; }
        else if (x >= 0.06f * W && x < 0.26f * W && y > 0.25f * H) { z = 6.0f; c = {0.16f, 0.16f, 0.17f, 1}; if (y > .3f * H) region[i] = 2; }
        else if (ry < 0) { z = fminf(2 / -ry, 4000.f); float g = 0.20f + 0.10f * fminf(z / 80, 1.f); c = {g, g, g * 1.05f, 1}; }
        else if (y < 0.4f * H && x > 0.30f * W && x < 0.68f * W) region[i] = 1;
        depth[i] = z / 10000; scene[i] = c;
    }
    ID3D11Texture2D* sceneTex = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, scene.data(), W * sizeof(Px));
    ID3D11Texture2D* depthTex = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, depth.data(), W * sizeof(float));
    ID3D11Texture2D* refTex = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, ref.data(), W * sizeof(Px));
    std::vector<float> sky(W * H, 0.f);
    ID3D11Texture2D* skyTex = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, sky.data(), W * sizeof(float));
    ID3D11ShaderResourceView *sceneSRV, *depthSRV, *refSRV, *skySRV;
    check(SUCCEEDED(R.dev->CreateShaderResourceView(sceneTex, nullptr, &sceneSRV)) &&
          SUCCEEDED(R.dev->CreateShaderResourceView(depthTex, nullptr, &depthSRV)) &&
          SUCCEEDED(R.dev->CreateShaderResourceView(refTex, nullptr, &refSRV)) &&
          SUCCEEDED(R.dev->CreateShaderResourceView(skyTex, nullptr, &skySRV)), "input SRVs");
    ID3D11Texture2D* target = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET, nullptr, 0);
    ID3D11RenderTargetView* rtv;
    check(SUCCEEDED(R.dev->CreateRenderTargetView(target, nullptr, &rtv)), "target RTV");
    D3D11_TEXTURE2D_DESC td; target->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging; check(SUCCEEDED(R.dev->CreateTexture2D(&td, nullptr, &staging)), "staging");
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].BlendEnable = TRUE; bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].SrcBlendAlpha = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    ID3D11BlendState* blendAdd; check(SUCCEEDED(R.dev->CreateBlendState(&bd, &blendAdd)), "additive blend");
    D3D11_BUFFER_DESC cbd = {}; cbd.ByteWidth = 16; cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Buffer* bandCB; check(SUCCEEDED(R.dev->CreateBuffer(&cbd, nullptr, &bandCB)), "probe constants");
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
    f.fog[0] = .80f; f.fog[1] = .84f; f.fog[2] = .90f; f.fog[3] = .0055f;   // City Ruins snow look
    f.grade[1] = 1; f.misc[0] = 1;
    f.windOff[0] = 0.8f * 100; f.windOff[2] = 0.3f * 100;

    auto read = [&]() {
        R.ctx->OMSetRenderTargets(0, nullptr, nullptr);
        R.ctx->CopyResource(staging, target); R.ctx->Flush();
        D3D11_MAPPED_SUBRESOURCE m; HRESULT hr; ULONGLONG start = GetTickCount64();
        do { hr = R.ctx->Map(staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
             if (hr != DXGI_ERROR_WAS_STILL_DRAWING) break; Sleep(1);
        } while (GetTickCount64() - start < 20000);
        check(SUCCEEDED(hr), "readback within 20 seconds");
        std::vector<Px> out(W * H);
        for (UINT y = 0; y < H; ++y) memcpy(&out[y * W], (char*)m.pData + y * m.RowPitch, W * sizeof(Px));
        R.ctx->Unmap(staging, 0);
        return out;
    };
    // One particle draw exactly as render.cpp issues it (alpha blend over the scene, depth via the linear target).
    UINT64 lastPS = 0;
    auto draw = [&](const Set& s, float type, float amount, float layers, int count, ID3D11ShaderResourceView* dsrv,
                    bool probe = false, float band0 = 0, float band1 = 0) {
        f.particle[0] = type; f.particle[1] = amount; f.particle[2] = type == 1 ? 28.f : 26.f; f.particle[3] = layers;
        f.wind[0] = 0.8f; f.wind[1] = type == 1 ? 9.5f : 1.3f; f.wind[2] = 0.3f; f.wind[3] = (float)count;
        D3D11_MAPPED_SUBRESOURCE m;
        check(SUCCEEDED(R.ctx->Map(R.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)), "map frame");
        memcpy(m.pData, &f, sizeof(f)); R.ctx->Unmap(R.cb, 0);
        float band[4] = {band0, band1, 0, 0};
        check(SUCCEEDED(R.ctx->Map(bandCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)), "map band");
        memcpy(m.pData, band, sizeof(band)); R.ctx->Unmap(bandCB, 0);
        if (probe) { const float zero[4] = {}; R.ctx->ClearRenderTargetView(rtv, zero); }
        else R.ctx->CopyResource(target, sceneTex);
        D3D11_VIEWPORT vp = {0, 0, float(W), float(H), 0, 1};
        R.ctx->RSSetViewports(1, &vp); R.ctx->RSSetState(R.rsNoCull);
        R.ctx->IASetInputLayout(nullptr); R.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        R.ctx->OMSetDepthStencilState(R.dsOff, 0);
        R.ctx->OMSetBlendState(probe ? blendAdd : R.blendAlpha, nullptr, ~0u);
        R.ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ID3D11ShaderResourceView* srv[3] = {sceneSRV, dsrv, refSRV};
        R.ctx->VSSetShaderResources(0, 3, srv); R.ctx->PSSetShaderResources(0, 3, srv);
        ID3D11Buffer* cbs[2] = {R.cb, bandCB};
        R.ctx->VSSetConstantBuffers(0, 1, cbs); R.ctx->PSSetConstantBuffers(0, 2, cbs);
        R.ctx->PSSetSamplers(0, 1, &R.samp);
        R.ctx->VSSetShader(s.vs, nullptr, 0); R.ctx->PSSetShader(probe ? s.probe : s.ps, nullptr, 0);
        R.ctx->Begin(stats);
        R.ctx->DrawInstanced(6, count, 0, 0);
        R.ctx->End(stats);
        auto out = read();
        D3D11_QUERY_DATA_PIPELINE_STATISTICS st = {};
        while (R.ctx->GetData(stats, &st, sizeof(st), 0) == S_FALSE) Sleep(1);
        lastPS = st.PSInvocations;
        return out;
    };
    auto contribution = [&](const std::vector<Px>& img, int reg) {
        double s = 0; unsigned n = 0;
        // Snow coverage (blended alpha): added luminance over (flake luminance - background luminance), so a dark
        // wall and the bright sky are compared fairly.
        const double flake = (0.2126 * .95 + 0.7152 * .97 + 0.0722 * 1.0) * 0.6 * 1.15;
        for (UINT i = 0; i < W * H; ++i) if (reg < 0 || region[i] == reg) {
            const double bg = 0.2126 * scene[i].r + 0.7152 * scene[i].g + 0.0722 * scene[i].b;
            s += (0.2126 * (img[i].r - scene[i].r) + 0.7152 * (img[i].g - scene[i].g) + 0.0722 * (img[i].b - scene[i].b)) / (flake - bg);
            ++n;
        }
        return s / n;
    };
    struct Band { double flakes, size; };
    auto bandStats = [&](const Set& s, float layers, float z0, float z1) {
        auto img = draw(s, 2, 0.8f, layers, kCount, skySRV, true, z0, z1);
        double n = 0, sz = 0;
        for (auto& p : img) { n += p.r; sz += p.g; }
        return Band{n, n > 0.5 ? sz / n : 0};
    };

    // ---- before / after images and the main comparison
    auto old = draw(before, 2, 0.8f, 3, kCount, depthSRV); const UINT64 psOld = lastPS;
    auto neu = draw(after, 2, 0.8f, 3, kCount, depthSRV); const UINT64 psNew = lastPS;
    std::string dir = argv[2];
    writeBmp((dir + "\\snow_layers_before.bmp").c_str(), old);
    writeBmp((dir + "\\snow_layers_after.bmp").c_str(), neu);
    for (auto& p : neu) check(std::isfinite(p.r) && std::isfinite(p.g) && std::isfinite(p.b), "finite output");

    const double cOld = contribution(old, -1), cNew = contribution(neu, -1);
    printf("mean snow coverage: before %.5f after %.5f (ratio %.2f); PS invocations before %llu after %llu (ratio %.2f)\n",
        cOld, cNew, cNew / cOld, (unsigned long long)psOld, (unsigned long long)psNew, double(psNew) / double(psOld));
    check(cNew > 0.5 * cOld && cNew < 1.1 * cOld, "default look stays as subtle as before (0.5..1.1x coverage)");
    check(psNew <= psOld, "layered snow shades no more pixels than the old single layer");

    // ---- apparent flake size by distance band (flakes counted with an unoccluded probe)
    const float bands[4] = {0.6f, 4.f, 12.f, 60.f};
    Band bo[3], bn[3];
    for (int k = 0; k < 3; ++k) { bo[k] = bandStats(before, 3, bands[k], bands[k + 1]); bn[k] = bandStats(after, 3, bands[k], bands[k + 1]); }
    for (int k = 0; k < 3; ++k)
        printf("band %4.1f-%4.1f m: before %6.0f flakes mean half-size %5.2f px | after %6.0f flakes mean half-size %5.2f px\n",
            bands[k], bands[k + 1], bo[k].flakes, bo[k].size, bn[k].flakes, bn[k].size);
    check(bn[0].size > 1.4 * bn[1].size && bn[1].size > 2.0 * bn[2].size, "after: near flakes clearly larger than mid, mid than far");
    check(bo[0].size < 1.5 * bo[1].size, "before: flakes were clamped to nearly one size (the flat look being fixed)");
    check(bn[2].flakes > 2 * bo[2].flakes, "after: a far fine layer exists beyond the old 26 m box");

    // ---- occlusion against the linear depth target
    const double open = contribution(neu, 1), wall = contribution(neu, 2), pillar = contribution(neu, 3);
    printf("after: coverage open sky %.5f, wall at 6 m %.5f, pillar at 1 m %.6f\n", open, wall, pillar);
    check(pillar < 0.05 * open, "flakes behind 1 m geometry are occluded");
    check(wall < 0.8 * open && wall > 0.05 * open, "6 m wall hides the far layer but keeps the near ones in front");

    // ---- intensity drives every layer; zero intensity contributes nothing
    auto zero = draw(after, 2, 0.f, 3, kCount, depthSRV);
    check(memcmp(zero.data(), scene.data(), W * H * sizeof(Px)) == 0, "zero intensity leaves the scene untouched");
    auto half = draw(after, 2, 0.4f, 3, kCount / 2, depthSRV);
    const double cHalf = contribution(half, -1);
    check(cHalf > 0.1 * cNew && cHalf < 0.5 * cNew, "half intensity (amount and count) gives clearly less snow");

    // ---- deterministic for a fixed time
    auto again = draw(after, 2, 0.8f, 3, kCount, depthSRV);
    check(memcmp(again.data(), neu.data(), W * H * sizeof(Px)) == 0, "deterministic at fixed time");

    // ---- quality: 1 / 2 / 3 layers
    // Same mapping as render.cpp: ParticleDensity scales the instance count and amount, and picks the layer count.
    const float dens[3] = {0.5f, 0.75f, 1.0f};
    double cq[3]; UINT64 pq[3];
    for (int l = 0; l < 3; ++l) {
        const float a = 0.8f * dens[l];
        cq[l] = contribution(draw(after, 2, fminf(1.f, a), SnowLayers(dens[l]), (int)(9000 * fminf(a, 2.f)), depthSRV), -1);
        pq[l] = lastPS;
    }
    printf("ParticleDensity 0.5/0.75/1.0 (Low/Medium/High): coverage %.5f %.5f %.5f; PS invocations %llu %llu %llu\n",
        cq[0], cq[1], cq[2], (unsigned long long)pq[0], (unsigned long long)pq[1], (unsigned long long)pq[2]);
    check(cq[0] <= cq[1] && cq[1] <= cq[2], "coverage Low <= Medium <= High");
    check(bandStats(after, 1, 25.f, 60.f).flakes < 1 && bandStats(after, 2, 25.f, 60.f).flakes > 100, "far layer only from 2 layers on");
    const Band near2 = bandStats(after, 2, 0.6f, 4.f);
    printf("0.6-4 m band: 2 layers %.0f flakes %.2f px, 3 layers %.0f flakes %.2f px\n", near2.flakes, near2.size, bn[0].flakes, bn[0].size);
    check(bn[0].flakes > 2 * near2.flakes && bn[0].size > near2.size, "near large-flake layer only at 3 layers");
    check(cq[0] > 0.2 * cOld && cq[1] > 0.3 * cOld, "Low/Medium keep visible snow");
    check(SnowLayers(0.5f) == 1 && SnowLayers(0.75f) == 2 && SnowLayers(1.f) == 3 && SnowLayers(2.f) == 3, "presets map to layer counts");

    // ---- rain is untouched
    auto rainOld = draw(before, 1, 0.8f, 1.f, 12800, depthSRV);
    auto rainNew = draw(after, 1, 0.8f, 1.f, 12800, depthSRV);
    check(memcmp(rainOld.data(), rainNew.data(), W * H * sizeof(Px)) == 0, "rain output identical to v0.6.0");
    puts("PASS: layered snow before/after, flake size by depth, occlusion, intensity, determinism, quality, rain unchanged");
    return 0;
}
