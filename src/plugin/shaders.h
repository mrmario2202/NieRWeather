// NieRWeather - HLSL (compiled at runtime with d3dcompiler_47.dll, shader model 5.0).
#pragma once

namespace nw {

static const char kShaderSource[] = R"HLSL(
cbuffer Frame : register(b0)
{
    row_major float4x4 gViewProj;
    row_major float4x4 gInvView;      // view -> world
    float4 gCamPosTime;      // xyz camera world pos, w time (s)
    float4 gScreen;          // target w, h, 1/w, 1/h
    float4 gDepthSize;       // depth w, h, 1/w, 1/h
    float4 gDepthParams;     // P22, P32, far view z, depth valid (0/1)
    float4 gFog;             // rgb fog colour, density (1/m)
    float4 gGrade;           // desat, exposure, fogSky, wet
    float4 gTint;            // rgb tint, lightning flash
    float4 gMisc;            // strength (event level * user), openness, debug view, far depth value (0 or 1)
    float4 gParticle;        // type (1 rain 2 snow 3 sand), amount, box size, streak (snow: depth layer count 1..3)
    float4 gWind;            // x, z wind (m/s), y fall speed, w particle count
    float4 gProj;            // P00, P11, P20, P21 of the game's projection (view pos from depth)
    float4 gWet;             // x surface wetness, y puddle level, z ripple strength, w openness
    float4 gPlayer;          // xyz followed character position (feet), w valid
    float4 gBolt0;           // xyz lightning bolt base, w intensity
    float4 gBolt1;           // x seed, y distance
    float4 gSnow;            // x snow cover, y melting, w test freeze (per-frame brightness reference)
    float4 gWindOff;         // xz wind displacement; y precise surface roof checks, w disable screen-space reflections
    float4 gMist;            // x ground height the mist settles on, y falloff with height (1/m, 0 = even fog), z even share,
                             // w cloud deck contrast (0 = flat overcast)
    float4 gPrintBounds;     // xz min / max of the live footprints
    float4 gPrintGroup[4];   // the same per group of 12 consecutive prints
    float4 gSteps[8];        // footfalls in puddles: xyz, w = seconds since (< 0 = none)
    float4 gPrintPos[48];    // footprint xyz
    float4 gPrintDir[48];    // xy heading, z strength
};

Texture2D<float4> gScene : register(t0);
Texture2D<float>  gDepth : register(t1);
Texture2D<float4> gEnv   : register(t3);   // remembered surroundings: upper hemisphere (paraboloid), a = how much seen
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

// ------------------------------------------------------------------ wet ground
float Hash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}
// integer hash: stable at any world coordinate (the float Hash21 degrades into stripes for large inputs)
float HashU(int2 c, int salt)
{
    uint h = (uint)c.x * 0x8da6b343u ^ (uint)c.y * 0xd8163841u ^ (uint)salt * 0xcb1ab31fu;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return (h >> 8) * (1.0 / 16777216.0);
}
float ValueNoise(float2 p)
{
    float2 i = floor(p), f = frac(p);
    float2 u = f * f * (3 - 2 * f);
    float a = Hash21(i), b = Hash21(i + float2(1, 0)), c = Hash21(i + float2(0, 1)), d = Hash21(i + float2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}
float PuddleNoise(float2 xz)
{
    // large soft blobs with ragged edges, anchored to the world
    float n = ValueNoise(xz * 0.11) * 0.62 + ValueNoise(xz * 0.31 + 17.1) * 0.26 + ValueNoise(xz * 1.3 + 3.7) * 0.12;
    return n;
}

// screen pixel -> world position, using the game's linear depth and projection (right-handed, view looks down -z)
float3 WorldPosAt(int2 spx)
{
    spx = clamp(spx, int2(0, 0), int2(gScreen.xy) - 1);
    float2 uv = (spx + 0.5) * gScreen.zw;
    float d = ViewZ(RawDepthAt(uv));
    float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    float3 vp = float3(d * (ndc.x + gProj.z) / gProj.x, d * (ndc.y + gProj.w) / gProj.y, -d);
    return mul(float4(vp, 1), gInvView).xyz;
}

float3 WorldPosUV(float2 uv, float d)
{
    float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    float3 vp = float3(d * (ndc.x + gProj.z) / gProj.x, d * (ndc.y + gProj.w) / gProj.y, -d);
    return mul(float4(vp, 1), gInvView).xyz;
}

// Is the point h metres above ground point p hidden by a visible, roughly horizontal surface right above p (a deck,
// roof, awning, canopy)? Vertical things (poles, trunks, walls) and the followed character don't count.
// Returns 0..1 (soft towards the edge of the cover), -1 if that height is off screen.
float CoverAt(float3 p, float h)
{
    float3 q = p + float3(0, h, 0);
    float4 cp = mul(float4(q, 1), gViewProj);
    if (cp.w <= 0.1) return -1;
    float2 uv = float2(cp.x / cp.w * 0.5 + 0.5, 0.5 - cp.y / cp.w * 0.5);
    if (any(uv < 0) || any(uv > 1)) return -1;
    float sv = RawDepthAt(uv);
    if (IsSky(sv)) return 0;
    float sz = ViewZ(sv);
    if (sz > cp.w + 0.3) return 0;                            // the point is in front of what's there: open air
    float3 s = WorldPosUV(uv, sz);
    float r = length(s.xz - p.xz), reach = 0.5 + 0.12 * h;
    if (s.y < p.y + 0.6 || r > reach) return 0;               // not overhead
    if (gPlayer.w > 0.5 && length(s.xz - gPlayer.xz) < 1.0 && s.y < gPlayer.y + 2.5) return 0;   // 2B / Pod
    float3 sx = WorldPosUV(uv + float2(2 * gScreen.z, 0), ViewZ(RawDepthAt(uv + float2(2 * gScreen.z, 0))));
    float3 sy = WorldPosUV(uv + float2(0, 2 * gScreen.w), ViewZ(RawDepthAt(uv + float2(0, 2 * gScreen.w))));
    float3 n = normalize(cross(sy - s, sx - s));
    if (abs(n.y) < 0.55) return 0;                            // only near-horizontal surfaces shelter the ground
    return saturate((reach - r) / 0.3);
}
// 1 = open sky above ground point p, 0 = under cover. Used for rain splashes (per splash, cheap); per pixel for
// puddles / snow it cost ~0.5 ms with spikes, so those rely on the camera's sky openness instead. Walks up the vertical above p; a hit only counts when the cover
// has some extent (3 of 4 neighbouring columns 0.6 m away are covered too), so thin rails and wires don't make dry
// strips. Only sees cover that is on screen; off-screen cover leaves the ground wet.
float SkyOpenAbove(float3 p)
{
    const float hs[7] = {1.0, 1.8, 2.8, 4.2, 6.0, 8.5, 12.0};
    [loop] for (int k = 0; k < 7; ++k)
    {
        float c = CoverAt(p, hs[k]);
        if (c < 0) break;
        if (c < 0.01) continue;
        float nb = 0;
        nb += CoverAt(p + float3(0.6, 0, 0), hs[k]) > 0.01 ? 1 : 0;
        nb += CoverAt(p - float3(0.6, 0, 0), hs[k]) > 0.01 ? 1 : 0;
        nb += CoverAt(p + float3(0, 0, 0.6), hs[k]) > 0.01 ? 1 : 0;
        nb += CoverAt(p - float3(0, 0, 0.6), hs[k]) > 0.01 ? 1 : 0;
        if (nb >= 3) return 1 - c;
    }
    return 1;
}

// expanding rain rings on puddles: returns the surface slope (d height / d x, d height / d z)
float2 RippleSlope(float2 xz, float t)
{
    const float cellSize = 0.55;
    float2 slope = 0;
    float2 cell = floor(xz / cellSize);
    [unroll] for (int j = -1; j <= 1; ++j)
    [unroll] for (int k = -1; k <= 1; ++k)
    {
        float2 cid = cell + float2(k, j);
        float h = Hash21(cid);
        float2 centre = (cid + float2(Hash21(cid + 17.3), Hash21(cid + 41.7))) * cellSize;
        float phase = frac(t * (0.9 + 0.5 * h) + h * 7.0);
        float r = phase * 0.42;
        float2 dv = xz - centre;
        float dist = length(dv);
        float x = dist - r;
        float env = exp(-x * x * 900.0) * (1 - phase) * (1 - phase);
        slope += (dv / max(dist, 1e-3)) * cos(x * 70.0) * env;
    }
    return slope;
}

// short screen-space reflection march against the linear depth, refined by bisection; returns hit colour, w = confidence
float SsrDiff(float3 p, out float2 uv, out bool sky)
{
    float4 cp = mul(float4(p, 1), gViewProj);
    uv = float2(cp.x / cp.w * 0.5 + 0.5, 0.5 - cp.y / cp.w * 0.5);
    float sv = RawDepthAt(uv);
    sky = IsSky(sv);
    return cp.w - ViewZ(sv);   // > 0: ray point is behind the visible surface
}
float4 TraceReflection(float3 wp, float3 dir)
{
    float stepLen = 0.12;
    float3 prev = wp + dir * 0.08;
    float3 p = prev;
    [loop] for (int s = 0; s < 32; ++s)
    {
        prev = p;
        p += dir * stepLen;
        float4 cp = mul(float4(p, 1), gViewProj);
        if (cp.w <= 0.05) break;
        float2 uv = float2(cp.x / cp.w * 0.5 + 0.5, 0.5 - cp.y / cp.w * 0.5);
        if (any(uv < 0) || any(uv > 1)) break;
        float sv = RawDepthAt(uv);
        float diff = cp.w - ViewZ(sv);
        if (diff > 0 && diff < stepLen * 2.5 + 0.25 && !IsSky(sv))
        {
            // bisection between the last point in front of the surface and this one
            float3 lo = prev, hi = p;
            bool sk;
            [unroll] for (int b = 0; b < 5; ++b)
            {
                float3 mid = (lo + hi) * 0.5;
                if (SsrDiff(mid, uv, sk) > 0) hi = mid; else lo = mid;
            }
            SsrDiff(hi, uv, sk);
            float2 e = saturate(min(uv, 1 - uv) * 8);   // fade towards the screen edges
            float conf = e.x * e.y * (1 - s / 32.0);
            return float4(gScene.Load(int3(int2(saturate(uv) * gScreen.xy), 0)).rgb, conf);
        }
        stepLen *= 1.16;
    }
    return 0;
}
// snow glitter: tiny ice facets, each with its own tilt. A facet flares only when it mirrors the bright sky
// towards the camera, so the sparkles are sharp points that wink on and off as the view moves.
float SnowGlitter(float3 p, float3 toCam, float dist)
{
    if (dist > 28) return 0;
    const float cell = 0.05;
    int2 c = int2(floor(p.xz / cell));
    if (HashU(c, 1) > 0.35) return 0;                                   // not every cell holds a facet
    float2 at = (c + 0.2 + 0.6 * float2(HashU(c, 2), HashU(c, 3))) * cell;
    float a = HashU(c, 4) * 6.2831853, tilt = 0.55 * sqrt(HashU(c, 5));
    float3 fn = float3(sin(tilt) * cos(a), cos(tilt), sin(tilt) * sin(a));
    float t = gCamPosTime.w;
    float3 L = normalize(float3(0.35 + 0.06 * sin(t * 0.7), 1.0, 0.25 + 0.06 * cos(t * 0.53)));   // bright overcast sky
    float3 H = normalize(normalize(toCam) + L);
    float spec = pow(saturate(dot(fn, H)), 600.0);
    // a point about one pixel wide (world size of a pixel grows with distance)
    float pix = dist * 2.0 / (gProj.y * gScreen.y);
    float r = max(0.004, pix * 0.75);
    float2 d = p.xz - at;
    float pt = exp(-dot(d, d) / (r * r));
    float fade = saturate((28 - dist) / 10);
    return spec * pt * fade * 14.0;
}
// Fog that settles near the ground: density ~ exp(-height above the mist floor * falloff). Returns the average density
// factor along the view ray from the camera to a point (exact for the exponential profile; heights are clamped so a
// camera deep in a valley doesn't explode it).
float MistFactor(float yc, float yp)
{
    float f = gMist.y;
    float a = clamp((yc - gMist.x) * f, -1.0, 8.0), b = clamp((yp - gMist.x) * f, -1.0, 8.0);
    float avg = abs(b - a) > 1e-3 ? (exp(-a) - exp(-b)) / (b - a) : exp(-a);
    return lerp(avg, 1.0, saturate(gMist.z));
}
// footprints pressed into the snow: boot-sized hollows along the walking direction with a faint ring of kicked-up
// snow around them. x = hollow (0..1), y = disturbed ring (0..1)
float2 FootprintMask(float3 p)
{
    if (any(p.xz < gPrintBounds.xy) || any(p.xz > gPrintBounds.zw)) return 0;
    float2 m = 0;
    [loop] for (int g = 0; g < 4; ++g)
    {
        float4 gb = gPrintGroup[g];
        if (any(p.xz < gb.xy) || any(p.xz > gb.zw)) continue;
        [loop] for (int j = 0; j < 12; ++j)
        {
            int k = g * 12 + j;
            float4 a = gPrintPos[k], b = gPrintDir[k];
            float2 d = p.xz - a.xz;
            if (b.z <= 0.001 || dot(d, d) > 0.16 || abs(p.y - a.y) > 0.4) continue;
            float u = dot(d, b.xy), v = dot(d, float2(-b.y, b.x));   // along / across the heading
            float w = 0.058 + 0.016 * saturate(u / 0.15 + 0.5);          // wider at the toe than the heel
            float e = (u * u) / (0.16 * 0.16) + (v * v) / (w * w);
            m.x = max(m.x, smoothstep(1.0, 0.55, e) * b.z);
            m.y = max(m.y, smoothstep(2.6, 1.0, e) * b.z);
        }
    }
    return m;
}
// Cloud deck for overcast skies: layered noise on a plane ~800 m up, drifting with the wind (faster than the ground
// wind). Returns a brightness factor for the overcast colour: gaps a little brighter, dense clumps darker.
float CloudShade(float2 uv)
{
    float k = gMist.w;
    if (k <= 0.001) return 1;
    float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    float3 vdir = float3((ndc.x + gProj.z) / gProj.x, (ndc.y + gProj.w) / gProj.y, -1);
    float3 d = normalize(mul(float4(vdir, 0), gInvView).xyz);
    if (d.y < 0.005) return 1;
    float2 q = (d.xz / d.y * 800.0 + gCamPosTime.xz + gWindOff.xz * 4.0) / 650.0;
    float n = ValueNoise(q) * 0.5 + ValueNoise(q * 2.03 + 5.1) * 0.25 + ValueNoise(q * 4.1 + 11.7) * 0.15 +
              ValueNoise(q * 8.3 + 3.3) * 0.1;
    float shade = lerp(1.2, 0.42, smoothstep(0.3, 0.72, n));
    float horizon = smoothstep(0.03, 0.35, d.y);   // towards the horizon the deck blurs into one grey
    return lerp(1, shade, saturate(k) * horizon);
}
// ---- remembered surroundings for reflections
// Upward directions on a paraboloid: a 256 x 256 texture covers the whole sky dome. It fills in from what the camera
// sees (only things further than 6 m: 2B and nearby props don't belong in "the surroundings") and is read when a puddle
// reflection points somewhere off screen, so the park's lights keep shining in puddles after they leave the view.
float3 EnvDir(float2 uv)
{
    float2 p = uv * 2 - 1;
    float r2 = dot(p, p);
    return float3(2 * p.x, 1 - r2, 2 * p.y) / (1 + r2);
}
float2 EnvUV(float3 d)
{
    d = normalize(float3(d.x, max(d.y, 0.0), d.z));
    return d.xz / (1 + d.y) * 0.5 + 0.5;
}
float3 ReflectionFallback(float3 direction, float3 overcast)
{
    if (gWindOff.w > 0.5) return overcast; // sky-only quality setting
    float4 env = gEnv.SampleLevel(gLinear, EnvUV(direction), 0);
    // The update blend stores premultiplied colour and accumulated coverage.
    // Recover colour before using coverage as confidence, rather than darkening it twice.
    return lerp(overcast, env.rgb / max(env.a, 1e-4), saturate(env.a));
}
// Constant output: the fade blend state multiplies all destination channels by retention.
float4 PS_EnvFade(FsOut i) : SV_Target { return 0; }
float4 PS_EnvUpdate(FsOut i) : SV_Target
{
    float2 p = i.uv * 2 - 1;
    if (dot(p, p) > 1) discard;
    float3 d = EnvDir(i.uv);
    float4 c = mul(float4(gCamPosTime.xyz + d * 2000.0, 1), gViewProj);
    if (c.w <= 0) discard;
    float2 s = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
    if (any(s < 0.01) || any(s > 0.99)) discard;
    float dv = RawDepthAt(s);
    bool sky = gDepthParams.w < 0.5 || IsSky(dv);
    float dist = ViewZ(dv);
    if (!sky && dist < 6.0) discard;
    // store it the way the weather makes it look (graded, fogged, overcast sky) so reflections match the scene
    float3 col = gScene.SampleLevel(gLinear, s, 0).rgb;
    col = lerp(col, Luma(col).xxx, gGrade.x) * gTint.rgb * gGrade.y;
    float3 overcast = gFog.rgb * (RefLuma() / 0.62) * 0.5 * gGrade.y;
    float fog = sky ? gGrade.z : 1 - exp(-gFog.w * dist);
    col = lerp(col, overcast, saturate(fog));
    return float4(col, 0.12);   // blended in over ~a dozen frames (alpha accumulates "seen")
}
float4 PS_Atmosphere(FsOut i) : SV_Target
{
    int2 px = int2(i.pos.xy);
    float3 scene = gScene.Load(int3(px, 0)).rgb;
    float strength = gMisc.x;
    float flash = gTint.w;
    float ref = RefLuma();
    // overcast: fog/cloud luminance ~half of the clear sky the game rendered
    float3 overcast = gFog.rgb * (ref / 0.62) * 0.5 * gGrade.y;

    float3 c = scene;
    // grade
    c = lerp(c, Luma(c).xxx, gGrade.x);
    c *= gTint.rgb * gGrade.y;

    float fog = 0;
    bool sky = gDepthParams.w > 0.5;   // without depth there is no sky / ground split: only a light haze below
    if (gDepthParams.w > 0.5)
    {
        float d = RawDepthAt(i.uv);
        sky = IsSky(d);
        if (!sky)
        {
            float dist = ViewZ(d);
            float3 pw = WorldPosAt(px);
            fog = 1 - exp(-gFog.w * dist * MistFactor(gCamPosTime.y, pw.y));

            // ---- wet surfaces, puddles, ripples
            if ((gWet.x > 0.002 && dist < 90) || (gSnow.x > 0.002 && dist < 160))
            {
                float3 p = pw;
                // One depth texel can cover several output pixels in Present/upscaled modes.
                // A one-output-pixel stencil then chooses repeated depth and reconstructs a
                // camera-facing normal. Span at least one depth texel; matching sizes keep step=1.
                int2 ds = max(int2(1, 1), int2(ceil(gScreen.xy / max(gDepthSize.xy, 1.0))));
                float3 pxp = WorldPosAt(px + int2(ds.x, 0)), pxn = WorldPosAt(px - int2(ds.x, 0));
                float3 pyp = WorldPosAt(px + int2(0, ds.y)), pyn = WorldPosAt(px - int2(0, ds.y));
                float3 dxp = pxp - p, dxn = p - pxn, dyp = pyp - p, dyn = p - pyn;
                // Use a full one-sided derivative at screen edges, not a clamped zero/partial step.
                if (px.x < ds.x) dxn = dxp;
                if (px.x + ds.x >= gScreen.x) dxp = dxn;
                if (px.y < ds.y) dyn = dyp;
                if (px.y + ds.y >= gScreen.y) dyp = dyn;
                // Prefer the neighbour on the same surface to avoid smearing across depth edges.
                float3 dx = length(dxp) < length(dxn) ? dxp : dxn;
                float3 dy = length(dyp) < length(dyn) ? dyp : dyn;
                float3 n = cross(dy, dx);
                n *= rsqrt(max(dot(n, n), 1e-20));
                float3 toCam = gCamPosTime.xyz - p;
                if (dot(n, toCam) < 0) n = -n;
                // Opposite-neighbour normals agree on smooth ground, disagree on grass/rubble.
                float3 n2 = cross(dyn, dxn), n3 = cross(dyp, dxp);
                n2 *= rsqrt(max(dot(n2, n2), 1e-20));
                n3 *= rsqrt(max(dot(n3, n3), 1e-20));
                float flat = saturate((abs(dot(n2, n3)) - 0.94) / 0.05);

                float up = saturate((n.y - 0.80) / 0.15);
                float distFade = saturate(1 - (dist - 45) / 45);
                float surfaceOpen = gWindOff.y > 0.5 ? SkyOpenAbove(p) : 1;
                float wetSurf = gWet.x * lerp(0.3, 1.0, up) * distFade * surfaceOpen;

                // puddles: grow from the noise peaks as puddle level rises
                float thr = lerp(1.02, 0.56, gWet.y);
                float nz = PuddleNoise(p.xz);
                float pudBase = up * flat * distFade * step(0.01, gWet.y) * surfaceOpen;
                float pud = smoothstep(thr, thr + 0.09, nz) * pudBase * step(gSnow.x, 0.02);
                float rim = smoothstep(thr - 0.07, thr, nz) * pudBase * (1 - pud);   // damp ground around puddles

                // ---- light snow cover: whitens up-facing surfaces, patchy at first, filling in as it builds up
                if (gSnow.x > 0.002)
                {
                    float upS = saturate((n.y - 0.55) / 0.3);
                    float onPlayer = (gPlayer.w > 0.5 && length(p.xz - gPlayer.xz) < 0.55 && p.y > gPlayer.y + 0.45) ? 0 : 1;   // her body, not the ground
                    float fadeS = saturate(1 - (dist - 110) / 50);
                    float patch = ValueNoise(p.xz * 0.45) * 0.6 + ValueNoise(p.xz * 2.1 + 9.1) * 0.4;
                    float thrS = lerp(1.15, -0.05, gSnow.x);           // cover 0 -> nothing, 1 -> almost everything
                    float snowAmt = smoothstep(thrS, thrS + 0.18, patch) * upS * onPlayer * fadeS * surfaceOpen;
                    // melting: thinner, greyer slush
                    // Snow keeps the lighting of the ground it lies on: shadows stay (cool and blue), slopes are a
                    // little darker, and a fine grain stops it being one flat white.
                    float lit = smoothstep(0.03, 0.40, Luma(scene) / RefLuma());
                    float3 snowCol = float3(0.88, 0.92, 0.98) * RefLuma() * (gSnow.y > 0.5 ? 0.50 : 0.62) * gGrade.y;
                    snowCol *= lerp(float3(0.50, 0.56, 0.68), float3(1, 1, 1), lit);
                    snowCol *= (0.80 + 0.20 * n.y) * (0.93 + 0.14 * ValueNoise(p.xz * 5.0 + 31.7));
                    // faint sparkle on fresh snow, stable in the world but view-dependent
                    snowCol += SnowGlitter(p, toCam, dist) * RefLuma() * (1 - gSnow.y);
                    // footprints: compacted, shadowed snow in the print, a little ground showing through
                    float2 fp = dist < 40 ? FootprintMask(p) : 0;
                    snowCol *= (1 - 0.3 * fp.x) * (1 - 0.07 * fp.y * (1 - fp.x));   // shaded hollow, scuffed edge
                    snowAmt *= 1 - 0.18 * fp.x;
                    c = lerp(c, snowCol, snowAmt * (gSnow.y > 0.5 ? 0.75 : 0.95));
                    wetSurf *= 1 - snowAmt;   // no wet sheen / puddles under snow
                }

                // wet albedo: darker, more saturated
                c = lerp(c, c * 0.62, wetSurf * 0.8);
                c = lerp(c, c * 0.55, pud);
                c = lerp(c, c * 0.8, rim);

                // wet sheen: soft, rough reflection of the overcast sky only (no mirror)
                {
                    float3 V0 = normalize(toCam);
                    float f0 = 0.02 + 0.98 * pow(1 - saturate(dot(n, V0)), 5);
                    c = lerp(c, overcast, saturate(f0 * wetSurf * up * 0.22));
                }
                float reflAmt = pud;
                if (reflAmt > 0.01)
                {
                    float3 N = float3(0, 1, 0);
                    if (pud > 0.01 && gWet.z > 0.001)
                    {
                        float2 sl = RippleSlope(p.xz, gCamPosTime.w) * gWet.z * 0.35;
                        N = normalize(float3(-sl.x, 1, -sl.y));
                    }
                    float3 V = normalize(toCam);
                    float ndv = saturate(dot(N, V));
                    float fres = 0.02 + 0.98 * pow(1 - ndv, 5);
                    float3 R = reflect(-V, N);
                    float4 hit = 0;
                    if (gWindOff.w < 0.5) hit = TraceReflection(p, R);
                    // off screen: what the camera saw earlier in that direction, else the overcast sky
                    float3 miss = ReflectionFallback(R, overcast);
                    float3 refl = lerp(miss * (1 + flash * 2.0), hit.rgb, hit.w);
                    c = lerp(c, refl, saturate(fres * reflAmt * 0.9));
                }
            }
        }
    }
    if (gDepthParams.w < 0.5) fog = gGrade.z * 0.2;
    else if (sky) fog = gGrade.z;

    float3 fogCol = overcast * (1 + flash * (sky ? 0.7 : 0.35));
    if (sky) fogCol *= CloudShade(i.uv);
    c = lerp(c, fogCol, saturate(fog));
    c += flash * ref * (sky ? 0.15 : 0.05);

    float3 outc = lerp(scene, c, strength);
    return float4(outc, gScene.Load(int3(px, 0)).a);   // keep whatever the engine stores in alpha
}
// sky openness: fraction of samples in the upper part of the screen that see open sky
float4 PS_Openness(FsOut i) : SV_Target
{
    // t2 = last frame's result. The brightness reference is persistent: it only learns from open sky and
    // eases towards it, so pointing the camera at dark buildings / the ground no longer darkens the weather.
    float prevRef = gRef.Load(int3(0, 0, 0)).y;
    bool havePrev = prevRef > 1e-5 && prevRef < 1e4;
    float4 prev = gRef.Load(int3(0, 0, 0));
    float prevOpen = prev.w > 0.5 ? prev.x : 1.0;
    float open = 0, n = 0, skyN = 0, skyL = 0, allL = 0, allN = 0;
    [loop] for (int y = 0; y < 8; ++y)
    [loop] for (int x = 0; x < 16; ++x)
    {
        float2 uv = float2((x + 0.5) / 16.0, 0.02 + (y + 0.5) / 8.0 * 0.45);
        int2 px = int2(uv * gScreen.xy);
        float l = Luma(gScene.Load(int3(px, 0)).rgb);
        allL += l; allN += 1;
        // world direction of this sample's view ray: rays aimed at the ground say nothing about a roof
        float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
        float3 vdir = float3((ndc.x + gProj.z) / gProj.x, (ndc.y + gProj.w) / gProj.y, -1);
        float3 wdir = normalize(mul(float4(vdir, 0), gInvView).xyz);
        if (wdir.y < 0.12) continue;
        float dv = RawDepthAt(uv);
        bool s = gDepthParams.w < 0.5 || IsSky(dv);
        bool farGeo = !s && ViewZ(dv) > 15.0;   // distant structures are not a roof over the camera
        open += (s || farGeo) ? 1 : 0;
        skyN += s ? 1 : 0;
        skyL += s ? (havePrev ? min(l, prevRef * 3.0) : l) : 0;   // the sun / lightning shouldn't yank it up
        n += 1;
    }
    float ref;
    if (skyN >= 6) {
        float target = skyL / skyN;
        ref = havePrev ? lerp(prevRef, target, 0.03) : target;   // ~0.5 s at 60 fps
    } else {
        // not enough sky in view: keep what we had; only bootstrap from the scene if we have nothing yet
        ref = havePrev ? prevRef : allL / max(allN, 1) * 1.3;
    }
    // too few upward rays (camera looking down): keep the previous openness
    float openness = n >= 12 ? saturate(open / n * 2.5) : prevOpen;
    if (gSnow.w > 0.5) {
        // test freeze mode: from this frame alone (no learned history, no sky-sample threshold) so the same view
        // always gives the same brightness for screenshot comparisons
        ref = allL / max(allN, 1) * 1.3;
        openness = n >= 12 ? saturate(open / n * 2.5) : 1;
    }
    return float4(openness, ref, allL / max(allN, 1), 1);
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
    float age : TEXCOORD3;     // splash: 0..1 through its short life
    float seed : TEXCOORD4;    // splash: per-splash random
};

float4 Project(float3 w) { return mul(float4(w, 1), gViewProj); }

// rain splashes: each instance repeatedly picks a random visible ground point and plays a ~0.25 s crown there
PartOut VS_Splash(uint vid, uint iid)
{
    PartOut o = (PartOut)0;
    float t = gCamPosTime.w;
    float life = 0.20 + 0.10 * Hash(iid * 7u + 3u);
    float tt = t / life + Hash(iid * 13u + 5u) * 50.0;
    uint slot = (uint)floor(tt);
    float age = frac(tt);
    uint s = iid * 92821u + slot * 68917u;
    float2 uv = float2(Hash(s), lerp(0.30, 1.0, Hash(s + 1u)));   // the ground is mostly in the lower part of the view
    int2 spx = int2(uv * gScreen.xy);
    float dv = RawDepthAt(uv);
    float dist = ViewZ(dv);
    bool ok = gDepthParams.w > 0.5 && !IsSky(dv) && dist < 35.0 && dist > 1.0;

    float3 p = WorldPosAt(spx);
    float3 pr = WorldPosAt(spx + int2(2, 0)), pd = WorldPosAt(spx + int2(0, 2));
    float3 n = normalize(cross(pd - p, pr - p));
    if (n.y < 0) n = -n;
    ok = ok && n.y > 0.8 && length(pr - p) < 0.5 && length(pd - p) < 0.5;   // flat ground, not an edge
    // not on the player character (arms, skirt...): reject points inside a cylinder around them above foot level
    if (gPlayer.w > 0.5 && length(p.xz - gPlayer.xz) < 0.7 && p.y > gPlayer.y + 0.12) ok = false;
    if (ok && SkyOpenAbove(p) < 0.5) ok = false;   // no rain lands under cover

    uint corner = vid % 6u;
    float2 q = float2((corner == 1 || corner == 2 || corner == 4) ? 1 : -1,
                      (corner == 2 || corner == 4 || corner == 5) ? 1 : 0);
    float3 toCam = gCamPosTime.xyz - p;
    float3 right = normalize(cross(float3(0, 1, 0), toCam));
    float scale = 0.8 + 0.5 * Hash(s + 2u);
    float3 w = p + toCam * (0.06 / max(length(toCam), 0.1))      // nudge towards the camera so it isn't buried
             + right * q.x * 0.13 * scale + float3(0, 1, 0) * (q.y * 0.16 - 0.02) * scale;
    float4 c = Project(w);
    o.pos = c;
    o.viewZ = c.w;
    o.uv = q;
    o.age = age;
    o.seed = Hash(s + 3u);
    o.alpha = ok ? saturate((35.0 - dist) / 10.0) : 0;
    if (!ok) o.pos = float4(0, 0, -1, 1);   // cull
    return o;
}

// lightning bolt: a random-walk channel from the cloud base down towards the horizon, plus two branches.
// instance 0..21 = main channel segments, 22..30 = branch A, 31..39 = branch B. Drawn as camera-facing ribbons.
float3 BoltJitter(float seed, float j)
{
    float3 o = float3(0, 0, 0);
    [loop] for (int k = 1; k <= 24; ++k)
    {
        if (k > j) continue;
        float h1 = frac(sin(seed * 12.9898 + k * 78.233) * 43758.5453);
        float h2 = frac(sin(seed * 39.3468 + k * 11.135) * 24634.6345);
        o += float3(h1 * 2 - 1, 0, h2 * 2 - 1);
    }
    return o;
}
float3 BoltPoint(int chain, float j, float seed)
{
    float dist = gBolt1.y;
    float top = gBolt0.y + 0.35 * dist + 120.0;      // cloud base, scaled with distance so it sits high in view
    float bottom = gBolt0.y - 60.0;
    float3 base = float3(gBolt0.x, top, gBolt0.z);
    float L = top - bottom;
    float step = L / 22.0;
    float3 result = base + float3(0, -step * j, 0) + BoltJitter(seed, j) * step * 0.95;
    if (chain != 0)
    {
        // branches leave the main channel at a random segment and head sideways and down
        float startJ = chain == 1 ? 5 + floor(frac(seed * 3.7) * 5) : 11 + floor(frac(seed * 5.3) * 5);
        float3 start = base + float3(0, -step * startJ, 0) + BoltJitter(seed, startJ) * step * 0.95;
        float ang = frac(seed * (chain == 1 ? 7.1 : 9.7)) * 6.2831853;
        float3 dir = normalize(float3(cos(ang) * 0.9, -1.0, sin(ang) * 0.9));
        float bs = step * 0.75;
        result = start + dir * bs * j + BoltJitter(seed + chain * 17.0, j) * bs * 0.9;
    }
    return result;
}
PartOut VS_Bolt(uint vid, uint iid)
{
    PartOut o = (PartOut)0;
    int chain = iid < 22u ? 0 : (iid < 31u ? 1 : 2);
    float j = chain == 0 ? (float)iid : (chain == 1 ? (float)(iid - 22u) : (float)(iid - 31u));
    float seed = gBolt1.x;
    float3 p0 = BoltPoint(chain, j, seed), p1 = BoltPoint(chain, j + 1, seed);
    float dist = gBolt1.y;
    float width = (chain == 0 ? 0.0028 : 0.0016) * dist;      // ~constant apparent thickness (a few pixels)
    if (chain != 0) width *= 1.0 - j / 10.0;                  // branches taper
    uint corner = vid % 6u;
    float2 q = float2((corner == 1 || corner == 2 || corner == 4) ? 1 : -1,
                      (corner == 2 || corner == 4 || corner == 5) ? 1 : 0);
    float3 axis = p1 - p0;
    float3 side = normalize(cross(axis, gCamPosTime.xyz - p0)) * width * 0.5;
    float3 w = lerp(p0, p1, q.y) + side * q.x * 3.0;            // 3x wide quad: core + glow falloff in the PS
    o.pos = Project(w);
    o.viewZ = o.pos.w;
    o.uv = q;
    o.alpha = chain == 0 ? 1.0 : 0.65;
    o.seed = chain;
    return o;
}

// splashes kicked up where the followed character's feet land in puddles: 3 staggered crowns per footfall
PartOut VS_StepSplash(uint vid, uint iid)
{
    PartOut o = (PartOut)0;
    uint k = iid / 3u, j = iid % 3u;
    float4 st = gSteps[k];
    uint s = (uint)(abs(st.x) * 97.0 + abs(st.z) * 131.0) * 3u + j;   // stable per footfall
    float life = 0.30 + 0.10 * Hash(s + 11u);
    float age = (st.w - 0.04 * j) / life;
    bool ok = st.w >= 0 && age > 0 && age < 1;
    float2 off = (float2(Hash(s + 1u), Hash(s + 2u)) * 2 - 1) * 0.13;
    float3 p = st.xyz + float3(off.x, 0.0, off.y);
    uint corner = vid % 6u;
    float2 q = float2((corner == 1 || corner == 2 || corner == 4) ? 1 : -1,
                      (corner == 2 || corner == 4 || corner == 5) ? 1 : 0);
    float3 toCam = gCamPosTime.xyz - p;
    float3 right = normalize(cross(float3(0, 1, 0), toCam));
    float scale = (j == 0 ? 2.6 : 1.6) * (0.9 + 0.3 * Hash(s + 3u));   // a foot throws water further than a drop
    float3 w = p + toCam * (0.06 / max(length(toCam), 0.1))
             + right * q.x * 0.13 * scale + float3(0, 1, 0) * (q.y * 0.16 - 0.02) * scale;
    float4 c = Project(w);
    o.pos = ok ? c : float4(0, 0, -1, 1);
    o.viewZ = c.w;
    o.uv = q;
    o.age = saturate(age);
    o.seed = Hash(s + 4u);
    o.alpha = ok ? 0.9 : 0;
    return o;
}

PartOut VS_Particles(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    if (gParticle.x > 5.5) return VS_StepSplash(vid, iid);
    if (gParticle.x > 4.5) return VS_Bolt(vid, iid);
    if (gParticle.x > 3.5) return VS_Splash(vid, iid);
    PartOut o;
    float type = gParticle.x;
    float box = gParticle.z;
    float t = gCamPosTime.w;
    uint seed = iid * 4u + uint(type) * 7919u;
    float3 h = float3(Hash(seed), Hash(seed + 1u), Hash(seed + 2u));
    float h4 = Hash(seed + 3u);

    // vel = current velocity (streak direction); disp = displacement so far, using the integrated wind so a
    // changing wind (gusts, fades) bends the paths instead of teleporting every particle
    // Snow depth layers, all in this one draw: 0 near (large, soft, slow), 1 mid, 2 far (fine, dense, fogged).
    // gParticle.w = layer count for snow (1 mid only, 2 + far, 3 + near). The layer comes from a stable per-instance
    // hash, so when the count swells or fades every layer thins evenly.
    bool isSnow = type > 1.5 && type < 2.5;
    int layer = 1;
    if (isSnow && gParticle.w > 1.5)
    {
        float hl = Hash(iid * 2654435761u + 977u);
        layer = hl < 0.38 ? 2 : ((gParticle.w > 2.5 && hl > 0.88) ? 0 : 1);
    }
    if (layer != 1) box = layer == 0 ? 9.0 : 60.0;

    float3 vel, disp;
    float2 wo = gWindOff.xz;
    if (type < 1.5)        // rain
    {
        float k = 0.85 + 0.3 * h4;
        vel = float3(gWind.x, -gWind.y, gWind.z) * k;
        disp = float3(wo.x, -gWind.y * t, wo.y) * k;
    }
    else if (type < 2.5)   // snow: slow, drifting, swaying
    {
        float k = (0.7 + 0.6 * h4) * (layer == 0 ? 0.7 : (layer == 2 ? 1.15 : 1.0));
        float drift = layer == 0 ? 0.45 : (layer == 2 ? 0.8 : 0.6);
        vel = float3(gWind.x * drift, -gWind.y * k, gWind.z * drift);
        disp = float3(wo.x * drift, -gWind.y * k * t, wo.y * drift);
    }
    else                   // sand: mostly horizontal, gusty
    {
        float k = 0.7 + 0.6 * h4;
        float vy = -0.3 + 0.6 * (h4 - 0.5);
        vel = float3(gWind.x, vy, gWind.z) * k;
        disp = float3(wo.x, vy * t, wo.y) * k;
    }

    float3 p = h * box + disp;
    if (isSnow)
        p.xz += float2(sin(t * (0.7 + h4) + h.x * 30), cos(t * (0.5 + h4) + h.z * 30))
              * (layer == 0 ? 0.3 : (layer == 2 ? 1.0 : 0.6));
    float3 rel = p - gCamPosTime.xyz;
    rel -= box * floor(rel / box + 0.5);      // wrap into a box centred on the camera
    float3 w = gCamPosTime.xyz + rel;

    // fade near the box edges (hides wrapping) and very close to the camera
    float3 e = abs(rel) / (box * 0.5);
    float edge = saturate((1 - max(e.x, max(e.y, e.z))) * 4);
    float dist = length(rel);
    // sand streaks are fast and would smear across the lens, so they fade out further from the camera
    float nearFade = type > 2.5 ? saturate((dist - 1.5) / 2.0) : saturate((dist - 0.6) / 1.2);
    o.alpha = edge * nearFade;
    // far snow fills in behind the mid layer and thins into the fog with distance
    if (layer == 2) o.alpha *= saturate((dist - 9.0) / 5.0) * exp(-dist * (gFog.w + 0.01));

    uint corner = vid % 6u;
    float2 q = float2((corner == 1 || corner == 2 || corner == 4) ? 1 : -1,
                      (corner == 2 || corner == 4 || corner == 5) ? 1 : 0);
    o.uv = q;
    o.age = 0;
    o.seed = layer;   // snow: depth layer for the flake profile

    float4 c0 = Project(w);
    float pxSize;
    float2 axis, perp;
    float4 c1;
    if (type < 1.5 || type > 2.5)
    {
        // streak along the motion vector
        float len = (type < 1.5 ? 0.045 : 0.040) * gParticle.w;
        c1 = Project(w - vel * len);
        float2 s0 = c0.xy / max(c0.w, 1e-3) * 0.5 * gScreen.xy;
        float2 s1 = c1.xy / max(c1.w, 1e-3) * 0.5 * gScreen.xy;
        float2 d = s1 - s0;
        float l = length(d);
        axis = l > 1e-3 ? d / l : float2(0, 1);
        if (l < 2) { c1.xy = c0.xy + axis * 2 * 2 / gScreen.xy * c0.w; }
        pxSize = type < 1.5 ? clamp(30.0 / max(c0.w, 0.1), 0.7, 2.2) : clamp(30.0 / max(c0.w, 0.1), 1.0, 2.6);
    }
    else
    {
        c1 = c0;
        axis = float2(0, 1);
        // perspective size per layer (the old single layer clamped almost every flake to the same 9 px)
        float z = max(c0.w, 0.1);
        pxSize = layer == 0 ? clamp(40.0 / z, 6.0, 18.0) * (0.8 + 0.4 * h4)
               : layer == 2 ? clamp(26.0 / z, 1.4, 2.2) * (0.8 + 0.4 * h4)
               :              clamp(80.0 / z, 2.2, 9.0) * (0.7 + 0.6 * h4);
    }
    perp = float2(-axis.y, axis.x);

    float4 c = (type > 1.5 && type < 2.5) ? c0 : lerp(c0, c1, q.y);
    float2 offs = perp * q.x * pxSize;
    if (type > 1.5 && type < 2.5) offs += axis * (q.y * 2 - 1) * pxSize;
    c.xy += offs * 2 * gScreen.zw * c.w;
    o.pos = c;
    o.viewZ = c.w;
    // behind / at the camera; a streak tail crossing the near plane would stretch across the screen
    if (min(c0.w, c1.w) < 0.2) { o.alpha = 0; o.pos = float4(0, 0, -1, 1); }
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
        float soft = type > 3.5 ? 0.05 : 0.6;     // splashes sit right on the ground
        a *= saturate((sceneZ - i.viewZ + (type > 3.5 ? 0.03 : 0.0)) / soft);   // soft depth test against the scene
    }
    float3 col;
    if (type > 4.5 && type < 5.5)
    {
        // lightning: very bright core with a soft halo; intensity follows the strike flicker
        float x = abs(i.uv.x) * 3.0;                 // core at |x| < 1
        float core = saturate(1.2 - x);
        float halo = exp(-x * x * 2.5) * 0.10;
        float sv = RawDepthAt(i.pos.xy * gScreen.zw);
        float vis = (gDepthParams.w < 0.5 || IsSky(sv)) ? 1 : saturate((ViewZ(sv) - i.viewZ) / 5.0);
        a = i.alpha * gBolt0.w * saturate(core + halo) * vis;
        col = float3(0.82, 0.86, 1.0) * RefLuma() * (2.2 + 7.0 * core);
        return float4(col, saturate(a));
    }
    else if (type > 3.5)
    {
        // crown: a thin rim that rises and collapses, plus 3-5 droplets thrown out on random parabolas
        float age = i.age;
        float2 q = i.uv;            // x -1..1 across, y 0..1 up
        float sd = i.seed;
        // rim: two short walls at the expanding radius, height rises then falls
        float r = 0.15 + age * 0.55;
        float rimH = 0.32 * sin(saturate(age * 1.6) * 3.14159);
        float flare = r + q.y * 0.9;   // crown walls lean outwards as they rise
        float wall = exp(-pow(abs(q.x) - flare, 2) * 900.0) * saturate(1 - q.y / max(rimH, 1e-3)) * step(q.y, rimH);
        float base = exp(-q.y * q.y * 400.0) * saturate(1 - abs(q.x) / (r + 0.05)) * (1 - age) * 0.5;
        float aD = 0;
        int nDrops = 3 + (int)(sd * 2.99);
        [unroll] for (int k = 0; k < 5; ++k)
        {
            if (k >= nDrops) break;
            float h1 = frac(sd * 13.7 + k * 0.618), h2 = frac(sd * 7.3 + k * 0.414), h3 = frac(sd * 3.1 + k * 0.732);
            float vx = (h1 * 2 - 1) * 1.1;
            float vy = 1.3 + 1.6 * h2;
            float ag = age * (0.85 + 0.3 * h3);
            float2 dp = float2(vx * ag, vy * ag - 4.6 * ag * ag);
            float2 vel = normalize(float2(vx, vy - 9.2 * ag) + 1e-4);
            float2 d = q - dp;
            float along = dot(d, vel), across = dot(d, float2(-vel.y, vel.x));
            aD += exp(-(along * along * 260.0 + across * across * 2600.0)) * step(0.0, dp.y);
        }
        a *= saturate(aD * 0.85 + wall * 0.3 + base * 0.7) * (1 - age * age) * 0.65;
        col = lerp(float3(0.82, 0.85, 0.9), gFog.rgb, 0.35) * RefLuma() * 0.95 * gGrade.y;
    }    else if (type < 1.5)
    {
        float across = 1 - abs(i.uv.x);
        float along = saturate(i.uv.y * 4) * saturate((1 - i.uv.y) * 2);
        a *= across * across * along * 0.32;
        col = lerp(float3(0.78, 0.82, 0.88), gFog.rgb, 0.35) * RefLuma() * 1.05 * gGrade.y * (1 + gTint.w * 2);
    }
    else if (type < 2.5)
    {
        // i.seed = depth layer: near flakes are out of focus (broad, faint), far ones fine points
        float r = length(float2(i.uv.x, i.uv.y * 2 - 1));
        float f = saturate(1 - r);
        a *= i.seed < 0.5 ? f * 0.55 : (i.seed > 1.5 ? saturate(1.25 * (1 - r * r)) : f * f * 0.9);
        col = float3(0.95, 0.97, 1.0) * RefLuma() * 1.15;
    }
    else
    {
        // sand: the grain colour must differ from what lies behind it after the atmosphere pass, which paints the
        // same sandy haze (a haze-coloured grain is invisible). gScene is the pre-atmosphere copy, so rebuild the
        // fogged background here: darker grit over bright haze / sunlit sand, lighter grit over shadowed walls.
        float across = 1 - abs(i.uv.x);
        a *= across * saturate(i.uv.y * 3) * saturate((1 - i.uv.y) * 3) * 0.6;
        float3 haze = gFog.rgb * (RefLuma() / 0.62) * 0.5 * gGrade.y;
        int2 spx = int2(i.pos.xy);
        float3 raw = gScene.Load(int3(spx, 0)).rgb;
        float3 bg = lerp(raw, Luma(raw).xxx, gGrade.x) * gTint.rgb * gGrade.y;
        float dv = RawDepthAt(i.pos.xy * gScreen.zw);
        float fogA = gDepthParams.w < 0.5 ? gGrade.z * 0.2
                   : (IsSky(dv) ? gGrade.z : 1 - exp(-gFog.w * ViewZ(dv) * MistFactor(gCamPosTime.y, WorldPosAt(spx).y)));
        bg = lerp(raw, lerp(bg, haze, saturate(fogA)), gMisc.x);
        float r = Luma(bg) / max(Luma(haze), 1e-4);
        col = haze * float3(1.0, 0.88, 0.70) * lerp(1.7, 0.42, smoothstep(0.35, 0.6, r));
    }
    if (a <= 0.002) discard;
    return float4(col, a);
}
)HLSL";

}  // namespace nw
