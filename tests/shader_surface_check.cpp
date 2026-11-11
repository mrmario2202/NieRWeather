// Windowless integration check: actual renderer TU and built-in PS_Atmosphere on WARP.
#include "../src/plugin/render.cpp"
#include <vector>
#include <cstdlib>
using namespace nw;
static constexpr UINT N = 128;
struct Pixel { float r, g, b, a; };
static void check(bool ok, const char* what) {
    if (!ok) { fprintf(stderr, "FAIL: %s\n", what); exit(1); }
}
static ID3D11Texture2D* texture(DXGI_FORMAT format, UINT bind, const void* data, UINT pitch) {
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = d.Height = N; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = format; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = bind;
    D3D11_SUBRESOURCE_DATA s = {}; s.pSysMem = data; s.SysMemPitch = pitch;
    ID3D11Texture2D* t = nullptr;
    check(SUCCEEDED(R.dev->CreateTexture2D(&d, data ? &s : nullptr, &t)), "create texture");
    return t;
}
int main() {
    HMODULE dll = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create = dll ? (decltype(&D3D11CreateDevice))GetProcAddress(dll, "D3D11CreateDevice") : nullptr;
    check(create != nullptr, "D3D11 available");
    D3D_FEATURE_LEVEL level;
    check(SUCCEEDED(create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &R.dev, &level, &R.ctx)), "create WARP device");
    check(level >= D3D_FEATURE_LEVEL_11_0, "shader model 5 device");
    check(CreatePipeline(), "create actual renderer pipeline");
    // CreatePipeline may load a developer override. Always test the built-in production shader.
    check(BuildShaders(kShaderSource, sizeof(kShaderSource) - 1), "compile built-in shaders");
    std::vector<float> depth(N*N);
    std::vector<Pixel> scene(N*N, {0.5f,0.5f,0.5f,1}), ref(N*N, {1,1,1,1});
    std::vector<int> region(N*N);
    unsigned sheltered = 0, open = 0, roof = 0;
    for (UINT y=0; y<N; ++y) for (UINT x=0; x<N; ++x) {
        const UINT i=y*N+x;
        // Unnormalised RH camera ray (rx, ry, -1); parameter d is view distance, not ray length.
        float rx=(2*(x+0.5f)/N-1)/1.2f, ry=(1-2*(y+0.5f)/N)/1.2f;
        if (ry < 0) {
            float d=-2/ry, wx=d*rx, wz=5-d;
            depth[i]=d/10000;
            // Interior masks chosen from world geometry, independently of shader output.
            if (fabsf(wx)<0.5f && fabsf(wz)<0.5f) { region[i]=1; ++sheltered; }
            if (fabsf(wx)>3.5f && fabsf(wx)<4.5f && wz>-2 && wz<0) { region[i]=2; ++open; }
        } else if (ry > 0) {
            float d=2/ry, wx=d*rx, wz=5-d;
            if (fabsf(wx)<=2 && fabsf(wz)<=2) { depth[i]=d/10000; ++roof; }
        }
    }
    check(sheltered>=16 && open>=16 && roof>=64, "fixture has visible roof and independent floor regions");
    ID3D11Texture2D* inputs[] = {
        texture(DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_BIND_SHADER_RESOURCE,scene.data(),N*sizeof(Pixel)),
        texture(DXGI_FORMAT_R32_FLOAT,D3D11_BIND_SHADER_RESOURCE,depth.data(),N*sizeof(float)),
        texture(DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_BIND_SHADER_RESOURCE,ref.data(),N*sizeof(Pixel))};
    ID3D11ShaderResourceView* srv[3] = {};
    for (int i=0;i<3;++i) check(SUCCEEDED(R.dev->CreateShaderResourceView(inputs[i],nullptr,&srv[i])), "create input SRV");
    auto* target=texture(DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_BIND_RENDER_TARGET,nullptr,0);
    ID3D11RenderTargetView* rtv=nullptr;
    check(SUCCEEDED(R.dev->CreateRenderTargetView(target,nullptr,&rtv)), "create output RTV");
    D3D11_TEXTURE2D_DESC td; target->GetDesc(&td);
    td.Usage=D3D11_USAGE_STAGING; td.BindFlags=0; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging=nullptr;
    check(SUCCEEDED(R.dev->CreateTexture2D(&td,nullptr,&staging)), "create readback");
    FrameCB f = {};
    // Row-major matrices: view translation (0,-2,-5), RH projection, view * projection.
    float view[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,-2,-5,1};
    float proj[16]={1.2f,0,0,0, 0,1.2f,0,0, 0,0,-1.00001f,-1, 0,0,-.100001f,0};
    for (int r=0;r<4;++r) for (int c=0;c<4;++c)
        for (int k=0;k<4;++k) f.viewProj[r*4+c]+=view[r*4+k]*proj[k*4+c];
    f.invView[0]=f.invView[5]=f.invView[10]=f.invView[15]=1;
    f.invView[13]=2; f.invView[14]=5;
    f.camPosTime[1]=2; f.camPosTime[2]=5;
    f.screen[0]=f.screen[1]=f.depthSize[0]=f.depthSize[1]=float(N);
    f.screen[2]=f.screen[3]=f.depthSize[2]=f.depthSize[3]=1.f/N;
    f.depthParams[0]=1; f.depthParams[1]=10000; f.depthParams[2]=5000; f.depthParams[3]=1;
    f.proj[0]=f.proj[1]=1.2f;
    f.grade[1]=1; f.tint[0]=f.tint[1]=f.tint[2]=1;
    f.misc[0]=f.misc[1]=f.misc[3]=1;
    f.wet[0]=1; f.wet[3]=1; f.windOff[3]=1; // puddles, snow, fog, player exclusion off; SSR disabled
    D3D11_VIEWPORT vp={0,0,float(N),float(N),0,1};
    R.ctx->RSSetViewports(1,&vp); R.ctx->RSSetState(R.rsNoCull);
    R.ctx->IASetInputLayout(nullptr); R.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    R.ctx->OMSetDepthStencilState(R.dsOff,0); R.ctx->OMSetBlendState(R.blendOff,nullptr,~0u);
    R.ctx->VSSetShader(R.vsFull,nullptr,0); R.ctx->PSSetShader(R.psAtmos,nullptr,0);
    R.ctx->VSSetConstantBuffers(0,1,&R.cb); R.ctx->PSSetConstantBuffers(0,1,&R.cb);
    R.ctx->PSSetSamplers(0,1,&R.samp); R.ctx->PSSetShaderResources(0,3,srv);
    std::vector<Pixel> results[2];
    for (int pass=0;pass<2;++pass) {
        f.windOff[1]=float(pass);
        D3D11_MAPPED_SUBRESOURCE m;
        check(SUCCEEDED(R.ctx->Map(R.cb,0,D3D11_MAP_WRITE_DISCARD,0,&m)), "map constants");
        memcpy(m.pData,&f,sizeof(f)); R.ctx->Unmap(R.cb,0);
        R.ctx->OMSetRenderTargets(1,&rtv,nullptr); R.ctx->Draw(3,0);
        R.ctx->OMSetRenderTargets(0,nullptr,nullptr); R.ctx->CopyResource(staging,target);
        // Bounded asynchronous readback: do not hang indefinitely on a stalled device.
        R.ctx->Flush(); HRESULT hr=E_PENDING; ULONGLONG start=GetTickCount64();
        do { hr=R.ctx->Map(staging,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if (hr!=DXGI_ERROR_WAS_STILL_DRAWING) break;
            Sleep(1);
        } while (GetTickCount64()-start<10000);
        check(SUCCEEDED(hr), "readback within 10 seconds");
        results[pass].resize(N*N);
        for (UINT y=0;y<N;++y) memcpy(&results[pass][y*N],(char*)m.pData+y*m.RowPitch,N*sizeof(Pixel));
        R.ctx->Unmap(staging,0);
    }
    double delta=0; float maxOpen=0;
    for (UINT i=0;i<N*N;++i) {
        for (int p=0;p<2;++p) {
            const Pixel& v=results[p][i];
            check(std::isfinite(v.r)&&std::isfinite(v.g)&&std::isfinite(v.b)&&std::isfinite(v.a), "finite output everywhere");
        }
        if (!region[i]) continue;
        const Pixel& a=results[0][i]; const Pixel& b=results[1][i];
        check(a.r<0.4f && a.g<0.4f && a.b<0.4f, "flag-off floor is visibly wet");
        if (region[i]==1) {
            check(b.r-a.r>0.05f && b.g-a.g>0.05f && b.b-a.b>0.05f, "covered interior becomes less wet");
            delta+=b.r-a.r;
        } else {
            float diff=fmaxf(fabsf(b.r-a.r),fmaxf(fabsf(b.g-a.g),fabsf(b.b-a.b)));
            maxOpen=fmaxf(maxOpen,diff);
            check(diff<1e-5f, "open floor stable");
        }
    }
    printf("PASS: WARP SurfaceOcclusion; sheltered=%u open=%u roof=%u mean lift=%.6f open max delta=%.8f\n",
        sheltered,open,roof,delta/sheltered,maxOpen);
    R.ctx->ClearState(); R.ctx->Flush();
    for (int i=0;i<3;++i) { srv[i]->Release(); inputs[i]->Release(); }
    staging->Release(); rtv->Release(); target->Release();
    // Remaining renderer-owned pipeline objects are process-lifetime, as in the production TU.
    return 0;
}
