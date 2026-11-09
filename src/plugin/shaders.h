// NieRWeather - HLSL (compiled at runtime with d3dcompiler_47.dll, shader model 5.0).
#pragma once

namespace nw {

static const char kShaderSource[] = R"HLSL(
cbuffer Frame : register(b0)
{
    row_major float4x4 gViewProj;
    row_major float4x4 gInvViewProj;
    float4 gCamPosTime;      // xyz camera world pos, w time (s)
    float4 gScreen;          // target w, h, 1/w, 1/h
    float4 gDepthSize;       // depth w, h, 1/w, 1/h
    float4 gDepthParams;     // P22, P32, far view z, depth valid (0/1)
    float4 gFog;             // rgb fog colour, density (1/m)
    float4 gGrade;           // desat, exposure, fogSky, wet
    float4 gTint;            // rgb tint, lightning flash
    float4 gMisc;            // strength (event level * user), openness, debug view, far depth value (0 or 1)
    float4 gParticle;        // type (1 rain 2 snow 3 sand), amount, box size, streak
    float4 gWind;            // x, z wind (m/s), y fall speed, w particle count
};

Texture2D<float4> gScene : register(t0);
Texture2D<float>  gDepth : register(t1);
Texture2D<float4> gRef   : register(t2);   // x openness, y brightness reference (sky luminance in the target's space)

float RefLuma() { return max(gRef.Load(int3(0, 0, 0)).y, 1e-4); }
SamplerState gLinear : register(s0);

// ------------------------------------------------------------------ depth helpers
// gDepth is the game's linear depth target (R32_FLOAT, view distance / gDepthParams.y; 0 or >= 1 = sky / cleared).
float RawDepthAt(float2 uv)
{
    int2 p = int2(saturate(uv) * gDepthSize.xy);
    p = min(p, int2(gDepthSize.xy) - 1);
    return gDepth.Load(int3(p, 0));
}
float ViewZ(float v)
{
    return (v <= 0 || v >= 0.999) ? gDepthParams.z : v * gDepthParams.y;
}
bool IsSky(float v)
{
    return v <= 0 || v >= 0.999 || v * gDepthParams.y > gDepthParams.z * 0.9;
}
// ------------------------------------------------------------------ fullscreen
struct FsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FsOut VS_Fullscreen(uint id : SV_VertexID)
{
    FsOut o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t;
    o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float4 PS_Atmosphere(FsOut i) : SV_Target
{
    int2 px = int2(i.pos.xy);
    float3 scene = gScene.Load(int3(px, 0)).rgb;
    float strength = gMisc.x;
    float flash = gTint.w;

    float3 c = scene;
    // grade
    c = lerp(c, Luma(c).xxx, gGrade.x);
    c *= gTint.rgb * gGrade.y;

    float fog = 0;
    bool sky = true;
    if (gDepthParams.w > 0.5)
    {
        float d = RawDepthAt(i.uv);
        sky = IsSky(d);
        if (!sky)
        {
            float dist = ViewZ(d);
            fog = 1 - exp(-gFog.w * dist);
            // wet look: darker, slightly contrastier ground
            float wet = gGrade.w;
            c = lerp(c, c * c * 1.35, wet * 0.25) * (1 - 0.12 * wet);
        }
    }
    if (sky) fog = gGrade.z;

    float ref = RefLuma();
    // overcast: fog/cloud luminance ~half of the clear sky the game rendered
    float3 fogCol = gFog.rgb * (ref / 0.62) * 0.5 * gGrade.y * (1 + flash * (sky ? 2.0 : 0.5));
    c = lerp(c, fogCol, saturate(fog));
    c += flash * ref * (sky ? 0.5 : 0.08);

    float3 outc = lerp(scene, c, strength);
    return float4(outc, 1);
}

// sky openness: fraction of samples in the upper part of the screen that see open sky
float4 PS_Openness(FsOut i) : SV_Target
{
    float open = 0, n = 0, skyN = 0, skyL = 0, allL = 0;
    [loop] for (int y = 0; y < 8; ++y)
    [loop] for (int x = 0; x < 16; ++x)
    {
        float2 uv = float2((x + 0.5) / 16.0, 0.02 + (y + 0.5) / 8.0 * 0.45);
        int2 px = int2(uv * gScreen.xy);
        float l = Luma(gScene.Load(int3(px, 0)).rgb);
        float dv = RawDepthAt(uv);
        bool s = gDepthParams.w < 0.5 || IsSky(dv);
        bool farGeo = !s && ViewZ(dv) > 15.0;   // distant structures are not a roof over the camera
        open += (s || farGeo) ? 1 : 0;
        skyN += s ? 1 : 0;
        skyL += s ? l : 0;
        allL += l;
        n += 1;
    }
    float ref = skyN > 0.5 ? skyL / skyN : allL / n * 1.3;
    // "a bit of open air visible" counts as mostly open: an alley still gets rain
    return float4(saturate(open / n * 2.5), ref, allL / n, skyN / n);
}
float4 PS_DebugDepth(FsOut i) : SV_Target
{
    if (gDepthParams.w < 0.5) return float4(1, 0, 1, 1);
    float d = RawDepthAt(i.uv);
    if (IsSky(d)) return float4(0.2, 0.4, 1, 1);
    float z = ViewZ(d);
    float v = saturate(log2(max(z, 0.5)) / 10.0);
    return float4(v.xxx, 1);
}

float4 PS_DebugOpen(FsOut i) : SV_Target
{
    float3 scene = gScene.Load(int3(int2(i.pos.xy), 0)).rgb;
    float open = gMisc.y;
    float3 bar = (i.uv.y > 0.97) ? (i.uv.x < open ? float3(0, 1, 0) : float3(1, 0, 0)) : scene;
    return float4(bar, 1);
}

// ------------------------------------------------------------------ particles
float Hash(uint n)
{
    n = (n << 13U) ^ n;
    n = n * (n * n * 15731U + 789221U) + 1376312589U;
    return float(n & 0x7fffffffU) / float(0x7fffffff);
}

struct PartOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;     // x across (-1..1), y along (0..1)
    float viewZ : TEXCOORD1;
    float alpha : TEXCOORD2;
};

float4 Project(float3 w) { return mul(float4(w, 1), gViewProj); }

PartOut VS_Particles(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    PartOut o;
    float type = gParticle.x;
    float box = gParticle.z;
    float t = gCamPosTime.w;
    uint seed = iid * 4u + uint(type) * 7919u;
    float3 h = float3(Hash(seed), Hash(seed + 1u), Hash(seed + 2u));
    float h4 = Hash(seed + 3u);

    float3 vel;
    if (type < 1.5)        // rain
        vel = float3(gWind.x, -gWind.y, gWind.z) * (0.85 + 0.3 * h4);
    else if (type < 2.5)   // snow: slow, drifting, swaying
        vel = float3(gWind.x * 0.6, -gWind.y * (0.7 + 0.6 * h4), gWind.z * 0.6);
    else                   // sand: mostly horizontal, gusty
        vel = float3(gWind.x, -0.3 + 0.6 * (h4 - 0.5), gWind.z) * (0.7 + 0.6 * h4);

    float3 p = h * box + vel * t;
    if (type > 1.5 && type < 2.5)
        p.xz += float2(sin(t * (0.7 + h4) + h.x * 30), cos(t * (0.5 + h4) + h.z * 30)) * 0.6;
    float3 rel = p - gCamPosTime.xyz;
    rel -= box * floor(rel / box + 0.5);      // wrap into a box centred on the camera
    float3 w = gCamPosTime.xyz + rel;

    // fade near the box edges (hides wrapping) and very close to the camera
    float3 e = abs(rel) / (box * 0.5);
    float edge = saturate((1 - max(e.x, max(e.y, e.z))) * 4);
    float dist = length(rel);
    // sand streaks are fast and would smear across the lens, so they fade out further from the camera
    float nearFade = type > 2.5 ? saturate((dist - 2.5) / 3.0) : saturate((dist - 0.6) / 1.2);
    o.alpha = edge * nearFade;

    uint corner = vid % 6u;
    float2 q = float2((corner == 1 || corner == 2 || corner == 4) ? 1 : -1,
                      (corner == 2 || corner == 4 || corner == 5) ? 1 : 0);
    o.uv = q;

    float4 c0 = Project(w);
    float pxSize;
    float2 axis, perp;
    float4 c1;
    if (type < 1.5 || type > 2.5)
    {
        // streak along the motion vector
        float len = (type < 1.5 ? 0.045 : 0.022) * gParticle.w;
        c1 = Project(w - vel * len);
        float2 s0 = c0.xy / max(c0.w, 1e-3) * 0.5 * gScreen.xy;
        float2 s1 = c1.xy / max(c1.w, 1e-3) * 0.5 * gScreen.xy;
        float2 d = s1 - s0;
        float l = length(d);
        axis = l > 1e-3 ? d / l : float2(0, 1);
        if (l < 2) { c1.xy = c0.xy + axis * 2 * 2 / gScreen.xy * c0.w; }
        pxSize = type < 1.5 ? clamp(30.0 / max(c0.w, 0.1), 0.7, 2.2) : clamp(16.0 / max(c0.w, 0.1), 0.6, 1.4);
    }
    else
    {
        c1 = c0;
        axis = float2(0, 1);
        pxSize = clamp(180.0 / max(c0.w, 0.1), 1.5, 9.0) * (0.7 + 0.6 * h4);
    }
    perp = float2(-axis.y, axis.x);

    float4 c = (type > 1.5 && type < 2.5) ? c0 : lerp(c0, c1, q.y);
    float2 offs = perp * q.x * pxSize;
    if (type > 1.5 && type < 2.5) offs += axis * (q.y * 2 - 1) * pxSize;
    c.xy += offs * 2 * gScreen.zw * c.w;
    o.pos = c;
    o.viewZ = c.w;
    if (c0.w < 0.2) o.alpha = 0;   // behind / at the camera
    return o;
}

float4 PS_Particles(PartOut i) : SV_Target
{
    float type = gParticle.x;
    float a = i.alpha * gParticle.y;
    if (gDepthParams.w > 0.5)
    {
        float2 uv = i.pos.xy * gScreen.zw;
        float sceneZ = ViewZ(RawDepthAt(uv));
        a *= saturate((sceneZ - i.viewZ) / 0.6);   // soft depth test against the scene
    }
    float3 col;
    if (type < 1.5)
    {
        float across = 1 - abs(i.uv.x);
        float along = saturate(i.uv.y * 4) * saturate((1 - i.uv.y) * 2);
        a *= across * across * along * 0.32;
        col = lerp(float3(0.78, 0.82, 0.88), gFog.rgb, 0.35) * RefLuma() * 1.05 * gGrade.y * (1 + gTint.w * 2);
    }
    else if (type < 2.5)
    {
        float r = length(float2(i.uv.x, i.uv.y * 2 - 1));
        a *= saturate(1 - r) * saturate(1 - r) * 0.9;
        col = float3(0.95, 0.97, 1.0) * RefLuma() * 1.15;
    }
    else
    {
        float across = 1 - abs(i.uv.x);
        a *= across * saturate(i.uv.y * 3) * saturate((1 - i.uv.y) * 3) * 0.2;
        col = gFog.rgb * float3(1.0, 0.92, 0.80) * (RefLuma() / 0.62) * 0.75;
    }
    if (a <= 0.002) discard;
    return float4(col, a);
}
)HLSL";

}  // namespace nw
