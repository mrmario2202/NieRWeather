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
static ID3D11Texture2D* texture(DXGI_FORMAT format, UINT bind, const void* data, UINT pitch, UINT size = N) {
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = d.Height = size; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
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
    // Exercise the production memory update/blend, then its fallback composition.
    // Uniform scene and fallback colours make any double attenuation unambiguous.
    f.windOff[1]=f.windOff[3]=0;
    std::fill(depth.begin(),depth.end(),0.002f); // distant geometry (20 m)
    R.ctx->UpdateSubresource(inputs[1],0,nullptr,depth.data(),N*sizeof(float),0);
    const float zero[4]={};
    auto upload=[&]() { D3D11_MAPPED_SUBRESOURCE m;
        check(SUCCEEDED(R.ctx->Map(R.cb,0,D3D11_MAP_WRITE_DISCARD,0,&m)),"memory constants");
        memcpy(m.pData,&f,sizeof(f)); R.ctx->Unmap(R.cb,0); };
    auto read=[&](ID3D11Texture2D* source) {
        R.ctx->OMSetRenderTargets(0,nullptr,nullptr);
        R.ctx->CopyResource(staging,source); R.ctx->Flush();
        D3D11_MAPPED_SUBRESOURCE m; HRESULT hr; ULONGLONG start=GetTickCount64();
        do { hr=R.ctx->Map(staging,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if (hr!=DXGI_ERROR_WAS_STILL_DRAWING) break; Sleep(1);
        } while(GetTickCount64()-start<10000);
        check(SUCCEEDED(hr),"memory readback within 10 seconds");
        std::vector<Pixel> out(N*N);
        for(UINT y=0;y<N;++y) memcpy(&out[y*N],(char*)m.pData+y*m.RowPitch,N*sizeof(Pixel));
        R.ctx->Unmap(staging,0); return out;
    };
    auto update=[&](int frames) {
        upload(); R.ctx->OMSetRenderTargets(1,&rtv,nullptr);
        R.ctx->OMSetBlendState(R.blendEnv,nullptr,~0u); R.ctx->PSSetShader(R.psEnv,nullptr,0);
        for(int i=0;i<frames;++i) R.ctx->Draw(3,0);
        return read(target);
    };
    R.ctx->ClearRenderTargetView(rtv,zero);
    auto first=update(1);
    unsigned seen=0,unseen=0;
    for(auto p:first) {
        check(std::isfinite(p.r)&&std::isfinite(p.a),"finite remembered pixels");
        if(p.a>0.01f) { ++seen; check(fabsf(p.a-.12f)<1e-5f && fabsf(p.r-.06f)<1e-5f,"first observation stores premultiplied colour"); }
        else { ++unseen; check(p.r==0 && p.a==0,"unseen directions stay empty"); }
    }
    check(seen>100 && unseen>100,"fixture includes observed and hidden directions");
    // Copy the actual first-observation texture to an SRV, then call the same
    // fallback function used by PS_Atmosphere, avoiding unrelated puddle noise.
    auto* memory=texture(DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_BIND_SHADER_RESOURCE,nullptr,0);
    R.ctx->CopyResource(memory,target);
    ID3D11ShaderResourceView* memorySRV=nullptr;
    check(SUCCEEDED(R.dev->CreateShaderResourceView(memory,nullptr,&memorySRV)),"memory SRV");
    std::string probe=std::string(kShaderSource)+
        "\nfloat4 PS_MemoryProbe(FsOut i):SV_Target { return float4(ReflectionFallback(EnvDir(i.uv),float3(.5,.5,.5)),1); }\n";
    auto* code=Compile(probe.c_str(),probe.size(),"PS_MemoryProbe","ps_5_0");
    check(code!=nullptr,"compile production fallback probe");
    ID3D11PixelShader* probePS=nullptr;
    check(SUCCEEDED(R.dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&probePS)),"fallback probe shader");
    code->Release();
    auto probeFallback=[&](Pixel expected=Pixel{.5f,.5f,.5f,1}) {
        upload(); R.ctx->PSSetShaderResources(3,1,&memorySRV);
        R.ctx->OMSetRenderTargets(1,&rtv,nullptr);
        R.ctx->OMSetBlendState(R.blendOff,nullptr,~0u); R.ctx->PSSetShader(probePS,nullptr,0); R.ctx->Draw(3,0);
        auto out=read(target); ID3D11ShaderResourceView* none=nullptr; R.ctx->PSSetShaderResources(3,1,&none);
        for(auto p:out) check(fabsf(p.r-expected.r)<1e-4f && fabsf(p.g-expected.g)<1e-4f && fabsf(p.b-expected.b)<1e-4f,
            "fallback retains matching scene brightness at any confidence");
    };
    probeFallback();
    // A conspicuous stored light must not affect the sky-only quality setting.
    std::vector<Pixel> bright(N*N,{4,2,1,1});
    R.ctx->UpdateSubresource(memory,0,nullptr,bright.data(),N*sizeof(Pixel),0);
    f.windOff[3]=1; probeFallback(); f.windOff[3]=0;
    R.ctx->ClearRenderTargetView(rtv,zero);
    auto settled=update(20);
    for(UINT i=0;i<N*N;++i) if(first[i].a>.01f) {
        check(settled[i].a>.92f && fabsf(settled[i].r/settled[i].a-.5f)<1e-4f,"confidence converges without colour drift");
    }
    // Nearby subjects cannot overwrite surroundings. Existing memory survives rejection.
    std::fill(depth.begin(),depth.end(),0.0003f);
    R.ctx->UpdateSubresource(inputs[1],0,nullptr,depth.data(),N*sizeof(float),0);
    auto retained=update(1);
    check(memcmp(retained.data(),settled.data(),N*N*sizeof(Pixel))==0,"nearby geometry leaves memory unchanged");
    R.ctx->ClearRenderTargetView(rtv,zero); auto rejected=update(1);
    for(auto p:rejected) check(p.a==0,"nearby subjects excluded from empty memory");
    std::fill(depth.begin(),depth.end(),0.f); // sky is accepted despite cleared depth
    R.ctx->UpdateSubresource(inputs[1],0,nullptr,depth.data(),N*sizeof(float),0);
    auto sky=update(1); unsigned skySeen=0;
    for(auto p:sky) if(p.a>.01f) ++skySeen;
    check(skySeen==seen,"sky directions remembered");
    // Use the actual RGBA16F production cache and blend state, not just float32.
    // Uniform premultiplied colour must keep its hue while confidence halves in 20 s.
    check(R.envRTV && R.blendEnvFade && R.psEnvFade,"production fade resources available");
    const float remembered[4]={.5f,.25f,.125f,1};
    R.ctx->ClearRenderTargetView(R.envRTV,remembered);
    D3D11_VIEWPORT envViewport={0,0,256,256,0,1}; R.ctx->RSSetViewports(1,&envViewport);
    R.ctx->OMSetRenderTargets(1,&R.envRTV,nullptr);
    oDraw=[](ID3D11DeviceContext* c,UINT n,UINT first)->void {c->Draw(n,first);};
    for(int i=0;i<40;++i) DrawReflectionDecay(.5f);
    R.ctx->OMSetRenderTargets(0,nullptr,nullptr);
    D3D11_TEXTURE2D_DESC ed; R.envTex->GetDesc(&ed);
    ed.Usage=D3D11_USAGE_STAGING; ed.BindFlags=0; ed.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* halfRead=nullptr;
    check(SUCCEEDED(R.dev->CreateTexture2D(&ed,nullptr,&halfRead)),"half-precision readback");
    R.ctx->CopyResource(halfRead,R.envTex); R.ctx->Flush();
    D3D11_MAPPED_SUBRESOURCE hm; HRESULT hhr; ULONGLONG hstart=GetTickCount64();
    do {hhr=R.ctx->Map(halfRead,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&hm);
        if(hhr!=DXGI_ERROR_WAS_STILL_DRAWING)break; Sleep(1);
    }while(GetTickCount64()-hstart<10000);
    check(SUCCEEDED(hhr),"half-precision readback within 10 seconds");
    auto half=[](uint16_t bits){int e=(bits>>10)&31; float m=(float)(bits&1023);
        return (bits&0x8000?-1.f:1.f)*(e?std::ldexp(1.f+m/1024.f,e-15):std::ldexp(m,-24));};
    for(UINT y=0;y<256;y+=31)for(UINT x=0;x<256;x+=31){
        auto* p=(const uint16_t*)((const char*)hm.pData+y*hm.RowPitch)+x*4;
        float a=half(p[3]); check(fabsf(a-.5f)<.01f,"FP16 history confidence halves in about 20 seconds");
        check(fabsf(half(p[0])/a-.5f)<.005f && fabsf(half(p[1])/a-.25f)<.005f && fabsf(half(p[2])/a-.125f)<.005f,
            "FP16 decay preserves remembered colour and premultiplication");
    }
    R.ctx->Unmap(halfRead,0); halfRead->Release();
    // Half the confidence must mean halfway to the CURRENT sky, without a trust boost.
    std::fill(bright.begin(),bright.end(),Pixel{.25f,.125f,.0625f,.5f});
    R.ctx->UpdateSubresource(memory,0,nullptr,bright.data(),N*sizeof(Pixel),0);
    R.ctx->RSSetViewports(1,&vp);
    probeFallback(Pixel{.5f,.375f,.3125f,1});
    printf("PASS: WARP reflection memory; seen=%u hidden=%u; confidence, colour, sky-only and near rejection\n",seen,unseen);
    puts("PASS: actual RGBA16F cache decay, 20-second half-life and stable colour");
    // Actual atmosphere composition with a 128px output and independent 128/64px depth.
    // Both depths describe the same analytical y=0 plane (no roof). The old 1-output-pixel
    // stencil selects a repeated texel at half resolution, losing the floor's upward normal.
    f.windOff[1]=0; f.windOff[3]=1;
    f.wet[0]=1; f.wet[1]=f.wet[2]=0;
    f.snow[0]=f.snow[1]=0;
    R.ctx->OMSetBlendState(R.blendOff,nullptr,~0u);
    R.ctx->PSSetShader(R.psAtmos,nullptr,0);
    auto floorDepth=[](UINT size) {
        std::vector<float> values(size*size,0);
        for(UINT y=0;y<size;++y) for(UINT x=0;x<size;++x) {
            const float ry=(1-2*(y+.5f)/size)/1.2f;
            if(ry<0) values[y*size+x]=(-2/ry)/10000;
        }
        return values;
    };
    ID3D11Texture2D* floorTex[2]={}; ID3D11ShaderResourceView* floorSRV[2]={};
    for(int k=0;k<2;++k) {
        UINT size=N/(k+1); auto values=floorDepth(size);
        floorTex[k]=texture(DXGI_FORMAT_R32_FLOAT,D3D11_BIND_SHADER_RESOURCE,values.data(),size*sizeof(float),size);
        check(SUCCEEDED(R.dev->CreateShaderResourceView(floorTex[k],nullptr,&floorSRV[k])),"scaled floor depth SRV");
    }
    for(int surface=0;surface<2;++surface) {
        f.snow[0]=surface ? 1.f : 0.f; f.wet[0]=surface ? 0.f : 1.f;
        std::vector<Pixel> output[2];
        for(int k=0;k<2;++k) {
            const float size=float(N/(k+1));
            f.depthSize[0]=f.depthSize[1]=size; f.depthSize[2]=f.depthSize[3]=1.f/size;
            ID3D11ShaderResourceView* scaledSRV[3]={srv[0],floorSRV[k],srv[2]};
            R.ctx->PSSetShaderResources(0,3,scaledSRV);
            upload(); R.ctx->OMSetRenderTargets(1,&rtv,nullptr); R.ctx->Draw(3,0);
            output[k]=read(target);
            for(auto p:output[k]) check(std::isfinite(p.r)&&std::isfinite(p.g)&&std::isfinite(p.b)&&std::isfinite(p.a),
                "scaled surface output finite including image/depth boundaries");
        }
        double difference=0, signal=0; unsigned count=0;
        // Independent interior mask: floor well below the horizon, distant from image edges.
        for(UINT y=90;y<116;++y) for(UINT x=20;x<108;++x) {
            const Pixel& a=output[0][y*N+x]; const Pixel& b=output[1][y*N+x];
            difference+=(fabsf(a.r-b.r)+fabsf(a.g-b.g)+fabsf(a.b-b.b))/3;
            signal+=(fabsf(a.r-.5f)+fabsf(a.g-.5f)+fabsf(a.b-.5f))/3; ++count;
        }
        check(signal/count>.015,"full-resolution fixture visibly exercises wet/snow surface");
        printf("scaled %s surface mean RGB difference %.6f (reference signal %.6f)\n",
            surface ? "snow" : "wet",difference/count,signal/count);
        check(difference/count<(surface ? .025 : .005),"half-depth interior wet/snow agrees with full-depth floor reference");
        // Floor touches left/right/bottom boundaries: check one-sided normals preserve the effect there.
        for(UINT x: {0u,N-1}) {
            const Pixel& edge=output[1][(N-2)*N+x];
            check(fabsf(edge.r-.5f)+fabsf(edge.g-.5f)+fabsf(edge.b-.5f)>.02f,
                "scaled-depth boundary retains finite visible surface effect");
        }
    }
    ID3D11ShaderResourceView* noInputs[3]={}; R.ctx->PSSetShaderResources(0,3,noInputs);
    for(int k=0;k<2;++k){floorSRV[k]->Release();floorTex[k]->Release();}
    puts("PASS: full/half-depth wet and snow composition, finite borders and bounded interior differences");
    probePS->Release(); memorySRV->Release(); memory->Release();
    R.ctx->ClearState(); R.ctx->Flush();
    for (int i=0;i<3;++i) { srv[i]->Release(); inputs[i]->Release(); }
    staging->Release(); rtv->Release(); target->Release();
    // Remaining renderer-owned pipeline objects are process-lifetime, as in the production TU.
    return 0;
}
