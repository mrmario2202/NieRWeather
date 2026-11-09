// NieR:Automata weather overlay shaders (SM 5.0, compiled at runtime with D3DCompile).
//
// Conventions taken from the game's own shaders (data000.cpk -> shader*.dat, verified by disassembly):
//   * cbuffer SceneBuffer (game register b0, 256 bytes): g_View @0, g_Proj @64, g_ViewProjection @128,
//     g_ViewInverseMatrix @192. Game VS do  clip.k = dp4(world, cb0[8+k])  -> we keep raw float4 rows.
//     Camera world position = (cb0[12].w, cb0[13].w, cb0[14].w).
//   * g_ZTexture (game PS slot t13) is a LINEAR depth texture: viewZ = z * g_CameraParam.y + g_CameraParam.x
//     (g_CameraParam = CamParam_HPixel_Buffer b13 offset 0); it is compared against SV_Position.w.
//
// Our resources (bound by the plugin, never the game's slots directly):
//   b0 = copy of the game's SceneBuffer (raw 256 bytes)
//   b1 = WeatherParams
//   t0 = linear depth (game g_ZTexture SRV, or our own linearised copy)
//   t1 = copy of the render target we draw into (with mips) -> used for tint/refraction, never the RT itself
//   s0 = linear clamp sampler

cbuffer SceneBufferCopy : register(b0)
{
    float4 g_ViewRows[4];      // view.k  = dot(world, g_ViewRows[k])
    float4 g_ProjRows[4];      // clip.k  = dot(view,  g_ProjRows[k])
    float4 g_ViewProjRows[4];  // clip.k  = dot(world, g_ViewProjRows[k])
    float4 g_ViewInvRows[4];   // world.k = dot(view,  g_ViewInvRows[k])
};

cbuffer WeatherParams : register(b1)
{
    float4 w_Time;        // x = time (s), y = frame dt, z = intensity 0..1 (fade), w = random seed
    float4 w_Viewport;    // x,y = viewport top-left (px), z,w = viewport size (px)
    float4 w_DepthParams; // x,y = unused (CamParam comes from b2); z = 1 linear tex / 0 hardware depth; w = raw "sky" threshold
    float4 w_DepthSize;   // xy = depth texture size, zw = 1/size
    float4 w_Volume;      // xyz = particle box size (m) around camera, w = unused
    float4 w_Wind;        // xyz = particle velocity (m/s, includes fall speed), w = streak exposure time (s)
    float4 w_Shape;       // x = streak/flake world width (m), y = min streak length (px), z = soft-depth range (m), w = near fade start (m)
    float4 w_Color;       // rgb = tint, a = opacity
    float4 w_Fog;         // x = density (1/m), y = height base (m), z = height falloff (1/m), w = max opacity
    float4 w_Shelter;     // x = enabled, y = step (m), z = max thickness (m), w = step count
    float4 w_Mode;        // x = 0 rain / 1 snow / 2 sand grit, y = 1 if target is PQ (ST.2084) encoded, z = 1 if matrices valid, w = exposure/brightness scale
    float4 w_Misc;        // x = scene-copy mip count, y = up axis (1 = +Y), z,w = unused
};

// GPU copy of the game's CamParam_HPixel_Buffer (PS b13, 32 bytes) taken in the same frame (no CPU readback).
cbuffer CamParamCopy : register(b2)
{
    float4 g_CameraParamCopy;   // viewZ = linearZ * y + x   (verified in autoshadereff PS 1cc34336)
    float4 g_CameraVecCopy;
};

Texture2D<float>  g_LinearZ   : register(t0);
Texture2D<float4> g_SceneCopy : register(t1);
SamplerState      g_Linear    : register(s0);

// ------------------------------------------------------------------------------------------------ helpers
uint PcgHash(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
float3 Hash3(uint n)
{
    uint a = PcgHash(n), b = PcgHash(a ^ 0x9E3779B9u), c = PcgHash(b ^ 0x85EBCA6Bu);
    return float3(a, b, c) * (1.0 / 4294967295.0);
}
float Hash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}
float ValueNoise(float2 p)
{
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = Hash21(i), b = Hash21(i + float2(1, 0)), c = Hash21(i + float2(0, 1)), d = Hash21(i + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}
float Fbm(float2 p)
{
    float s = 0.0, a = 0.5;
    [unroll] for (int i = 0; i < 4; ++i) { s += a * ValueNoise(p); p = p * 2.03 + 17.1; a *= 0.5; }
    return s;
}
float Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float4 ToClip(float3 w)
{
    float4 p = float4(w, 1.0);
    return float4(dot(p, g_ViewProjRows[0]), dot(p, g_ViewProjRows[1]), dot(p, g_ViewProjRows[2]), dot(p, g_ViewProjRows[3]));
}
float3 CameraPos() { return float3(g_ViewInvRows[0].w, g_ViewInvRows[1].w, g_ViewInvRows[2].w); }
// clip.w = s * view.z with s = +1 (LH, game convention) or -1 (RH). ndcZ = s*P22 + P23 / clip.w
float ProjS() { return (g_ProjRows[3].z < 0.0) ? -1.0 : 1.0; }
float ProjA() { return g_ProjRows[2].z * ProjS(); }
float ProjB() { return g_ProjRows[2].w; }
// Perspective guard: the game re-uses SceneBuffer for 2D/UI passes (orthographic, row3 = 0,0,0,1).
bool  MatricesUsable() { return w_Mode.z > 0.5 && abs(g_ProjRows[3].w) < 0.01 && abs(g_ProjRows[3].z) > 0.5; }

// viewport uv (0..1, y down) -> view-space distance of the opaque scene
float SceneRawZ(float2 uv)
{
    int2 p = int2(saturate(uv) * w_DepthSize.xy);
    p = min(p, int2(w_DepthSize.xy) - 1);
    return g_LinearZ.Load(int3(p, 0));
}
bool IsSkyRaw(float z) { return (w_DepthParams.z > 0.5) ? (z >= w_DepthParams.w) : false; }
float SceneViewZ(float2 uv)
{
    float z = SceneRawZ(uv);
    if (w_DepthParams.z > 0.5)
        return z * g_CameraParamCopy.y + g_CameraParamCopy.x;  // game's linear g_ZTexture
    // hardware depth: ndcZ = A + B / dist with dist = clip.w; works for LH/RH and standard/reversed Z
    return ProjB() / max(abs(z - ProjA()), 1e-7);
}

// ST.2084 (PQ) helpers - only used when we must draw into a PQ-encoded target.
float3 PQ_Decode(float3 e)   // -> linear, 1.0 = 10000 nits
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float3 p = pow(saturate(e), 1.0 / m2);
    return pow(max(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);
}
float3 PQ_Encode(float3 l)
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float3 p = pow(saturate(l), m1);
    return pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
}
float3 ToWorkSpace(float3 c)   { return (w_Mode.y > 0.5) ? PQ_Decode(c) * 125.0 : c; }  // 80 nits = 1.0
float3 FromWorkSpace(float3 c) { return (w_Mode.y > 0.5) ? PQ_Encode(c / 125.0) : c; }

float3 SceneAverage()
{
    return ToWorkSpace(g_SceneCopy.SampleLevel(g_Linear, float2(0.5, 0.5), max(w_Misc.x - 1.0, 0.0)).rgb);
}

// Screen-space "is there something solid right above this point" test (heuristic roof detection).
// Marches upward in world space and checks whether the march point is hidden by geometry that is only
// slightly in front of it (=> the point is inside/under a solid that is visible on screen).
float Sheltered(float3 p)
{
    if (w_Shelter.x < 0.5) return 0.0;
    int steps = (int)w_Shelter.w;
    float3 up = (w_Misc.y > 0.5) ? float3(0, 1, 0) : float3(0, 0, 1);
    [loop] for (int k = 1; k <= steps; ++k)
    {
        float4 c = ToClip(p + up * (k * w_Shelter.y));
        if (c.w < 0.2) continue;
        float2 ndc = c.xy / c.w;
        if (any(abs(ndc) > 1.0)) continue;
        float sz = SceneViewZ(float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5));
        float diff = c.w - sz;
        if (diff > 0.15 && diff < w_Shelter.z) return 1.0;
    }
    return 0.0;
}

// ------------------------------------------------------------------------------------------------ particles
struct PrecipVSOut
{
    float4 pos   : SV_Position;
    float2 uv    : TEXCOORD0;   // x: across (-1..1), y: along (0..1) or radial for flakes
    float  alpha : TEXCOORD1;
    float  viewZ : TEXCOORD2;
};

static const float2 kQuad[6] = { float2(-1, 0), float2(1, 0), float2(-1, 1), float2(-1, 1), float2(1, 0), float2(1, 1) };

PrecipVSOut VS_Precip(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    PrecipVSOut o = (PrecipVSOut)0;
    o.pos = float4(2, 2, 2, 1);   // default: outside clip volume -> culled

    if (!MatricesUsable()) return o;
    float3 B   = w_Volume.xyz;
    float3 C   = CameraPos();
    float3 rnd = Hash3(iid + asuint(w_Time.w) * 65599u);
    float  t   = w_Time.x;
    int    mode = (int)w_Mode.x;

    float3 vel = w_Wind.xyz * lerp(0.85, 1.15, rnd.x);
    // world-anchored positions that wrap around the camera: moving the camera does not drag the rain along
    float3 local = frac(rnd + (vel * t - C) / B) * B - 0.5 * B;
    if (mode == 1)  // snow: lazy sway
        local.xz += 0.35 * float2(sin(t * 1.3 + rnd.y * 40.0), cos(t * 1.1 + rnd.z * 40.0));
    float3 p0 = C + local;

    // fade at the borders of the wrap box (hides popping) and close to the camera
    float edge = saturate((0.5 * min(B.x, B.z) - length(local.xz)) / (0.15 * min(B.x, B.z)))
               * saturate((0.5 * B.y - abs(local.y)) / (0.1 * B.y));
    float4 c0 = ToClip(p0);
    if (c0.w < 0.05 || edge <= 0.0) return o;
    float nearFade = saturate((c0.w - w_Shape.w) / max(w_Shape.w, 0.01));

    float sheltered = Sheltered(p0);
    if (sheltered > 0.5) return o;

    float2 pxScale = w_Viewport.zw * 0.5;                  // NDC -> pixels
    float  focalPx = abs(g_ProjRows[0].x) * pxScale.x;     // pixels per (world unit / depth)
    float  physW   = w_Shape.x * focalPx / c0.w;           // physical width in px
    float  widthPx = max(physW, 1.0);
    float  alpha   = edge * nearFade * saturate(physW / widthPx * 1.5);
    float2 q       = kQuad[vid];

    if (mode == 1)
    {
        // snow flake: screen-aligned square billboard
        float2 s0 = c0.xy / c0.w;
        float2 offs = float2(q.x, q.y * 2.0 - 1.0) * widthPx / pxScale;
        o.pos   = float4((s0 + offs) * c0.w, c0.z, c0.w);
        o.uv    = float2(q.x, q.y * 2.0 - 1.0);
        o.alpha = alpha;
        o.viewZ = c0.w;
        return o;
    }

    // rain / sand: streak from head (p0) to tail (p0 - vel * exposure)
    float3 p1 = p0 - vel * w_Wind.w;
    float4 c1 = ToClip(p1);
    if (c1.w < 0.05) return o;
    float2 s0 = c0.xy / c0.w, s1 = c1.xy / c1.w;
    float2 d   = (s1 - s0) * pxScale;
    float  len = length(d);
    float2 dir = (len > 1e-3) ? d / len : float2(0.0, -1.0);
    if (len < w_Shape.y) { s1 = s0 + dir * w_Shape.y / pxScale; }
    float2 nrm  = float2(-dir.y, dir.x);
    float2 sN   = lerp(s0, s1, q.y) + nrm * (q.x * widthPx) / pxScale;
    float  w    = lerp(c0.w, c1.w, q.y);
    float  zndc = lerp(c0.z / c0.w, c1.z / c1.w, q.y);
    o.pos   = float4(sN * w, zndc * w, w);
    o.uv    = q;
    o.alpha = alpha;
    o.viewZ = w;
    return o;
}

float4 PS_Precip(PrecipVSOut i) : SV_Target
{
    float2 uv     = (i.pos.xy - w_Viewport.xy) / w_Viewport.zw;
    float  sceneZ = SceneViewZ(uv);
    float  soft   = saturate((sceneZ - i.viewZ) / w_Shape.z);   // manual depth test + soft intersection
    if (soft <= 0.0) discard;

    int   mode  = (int)w_Mode.x;
    float shape;
    if (mode == 1) shape = saturate(1.0 - dot(i.uv, i.uv)); // round flake
    else           shape = (1.0 - i.uv.x * i.uv.x) * smoothstep(0.0, 0.15, i.uv.y) * (1.0 - i.uv.y * 0.6);

    float a = shape * i.alpha * soft * w_Color.a * w_Time.z;
    if (a < 1.0 / 512.0) discard;

    float3 avg = SceneAverage();
    float3 col;
    if (mode == 0)
    {
        // rain: refracted, slightly brightened background + a little ambient -> follows the scene's lighting
        float3 bg = ToWorkSpace(g_SceneCopy.SampleLevel(g_Linear, uv + float2(0.004, -0.010), 2.0).rgb);
        col = bg * 1.25 + avg * 0.35 + w_Color.rgb * Luma(avg) * 0.15;
    }
    else if (mode == 1)
        col = w_Color.rgb * (Luma(avg) * 1.8 + 0.03);    // diffuse flake lit by the average scene light
    else
        col = w_Color.rgb * (Luma(avg) * 1.3 + 0.02);    // sand grit
    // distance haze toward the average scene colour
    col = lerp(col, avg, saturate(i.viewZ / 150.0) * 0.6) * w_Mode.w;
    col = FromWorkSpace(col);
    return float4(col * a, a);   // premultiplied alpha: blend ONE / INV_SRC_ALPHA
}

// ------------------------------------------------------------------------------------------------ fullscreen
struct FsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FsOut VS_Fullscreen(uint vid : SV_VertexID)
{
    FsOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv  = uv;
    return o;
}

float3 ViewRayWorld(float2 uv, out float3 cam)
{
    // view-space ray with z = 1, then rotate to world with the inverse view (rows .xyz)
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float3 v = float3(ndc.x / g_ProjRows[0].x, ndc.y / g_ProjRows[1].y, ProjS());   // clip.w == 1
    cam = CameraPos();
    return float3(dot(v, g_ViewInvRows[0].xyz), dot(v, g_ViewInvRows[1].xyz), dot(v, g_ViewInvRows[2].xyz));
}

// Atmosphere layer: x = 2 sand haze, 3 mist (height fog), 4 overcast grade.  (w_Mode.x reused)
float4 PS_Atmosphere(FsOut i) : SV_Target
{
    float2 uv     = (i.pos.xy - w_Viewport.xy) / w_Viewport.zw;
    float  sceneZ = SceneViewZ(uv);
    bool   sky    = IsSkyRaw(SceneRawZ(uv));
    float3 bg     = ToWorkSpace(g_SceneCopy.SampleLevel(g_Linear, uv, 0).rgb);
    float3 avg    = SceneAverage();
    float  t      = w_Time.x;
    int    mode   = (int)w_Mode.x;
    float  a      = 0.0;
    float3 col    = bg;

    if (mode == 2)          // sandstorm haze
    {
        float n = Fbm(uv * float2(4.0, 2.0) + float2(t * 0.35, t * 0.05)) * 0.6 + Fbm(uv * 11.0 + float2(t * 1.3, 0.0)) * 0.4;
        a   = (1.0 - exp(-w_Fog.x * min(sceneZ, 400.0))) * lerp(0.6, 1.25, n);
        col = w_Color.rgb * (Luma(avg) * 1.1 + 0.02);
    }
    else if (mode == 3)     // mist: exponential height fog (needs matrices), depth-only fallback otherwise
    {
        float height = 1.0;
        if (MatricesUsable())
        {
            float3 cam; float3 ray = ViewRayWorld(uv, cam);
            float  y = (cam + ray * min(sceneZ, 500.0)).y;
            height = exp(-max(y - w_Fog.y, 0.0) * w_Fog.z);
        }
        float n = Fbm(uv * 3.0 + float2(t * 0.02, t * 0.013));
        a   = (1.0 - exp(-w_Fog.x * min(sceneZ, 500.0))) * height * lerp(0.75, 1.15, n);
        col = lerp(avg, w_Color.rgb * Luma(avg) * 1.2, 0.5);
    }
    else                    // overcast grade: desaturate/darken, stronger on sky pixels
    {
        float l = Luma(bg);
        col = lerp(bg, l.xxx * w_Color.rgb, 0.65) * 0.82;
        a   = sky ? 0.85 : 0.35;
    }
    a = saturate(a) * w_Fog.w * w_Time.z;
    col = FromWorkSpace(col * w_Mode.w);
    return float4(col * a, a);
}

static const float kLayerZ[3]   = { 2.5, 7.0, 18.0 };   // assumed layer distances (m)
static const float kLayerScl[3] = { 1.0, 2.2, 4.5 };
static const float kLayerSpd[3] = { 2.6, 1.9, 1.3 };

// Fallback when no camera matrices are available: three screen-space streak layers at assumed distances,
// each depth-tested against the scene depth (only needs the linear depth texture).
float4 PS_ScreenSpaceRain(FsOut i) : SV_Target
{
    float2 uv     = (i.pos.xy - w_Viewport.xy) / w_Viewport.zw;
    float  sceneZ = SceneViewZ(uv);
    float  t      = w_Time.x;
    float  aspect = w_Viewport.z / w_Viewport.w;
    float  accum  = 0.0;

    [unroll] for (int L = 0; L < 3; ++L)
    {
        float2 p = float2(uv.x * aspect, uv.y) * kLayerScl[L];
        p.y -= t * kLayerSpd[L];
        p.x += p.y * (w_Wind.x * 0.03);                 // slant with wind
        float2 grid = float2(28.0, 3.0);
        float2 cell = floor(p * grid);
        float2 f    = frac(p * grid);
        float  h0   = Hash21(cell + L * 31.7);
        float  h1   = Hash21(cell + L * 31.7 + 7.3);
        float  h2   = Hash21(cell + L * 31.7 + 3.1);
        float  present = step(h0, 0.55);
        float  x0   = 0.2 + 0.6 * h1;
        float  wpx  = (0.06 + 0.04 * (2 - L)) ;          // relative width inside the cell
        float  line = saturate(1.0 - abs(f.x - x0) / wpx);
        float  y0   = h2 * 0.5;
        float  seg  = smoothstep(y0, y0 + 0.1, f.y) * (1.0 - smoothstep(y0 + 0.35, y0 + 0.5, f.y));
        float  vis  = saturate((sceneZ - kLayerZ[L]) / 1.5);
        accum += present * line * seg * vis * (0.55 - 0.12 * L);
    }
    float a = saturate(accum) * w_Color.a * w_Time.z;
    float3 bg = ToWorkSpace(g_SceneCopy.SampleLevel(g_Linear, uv + float2(0.0, -0.01), 2.0).rgb);
    float3 col = FromWorkSpace((bg * 1.3 + SceneAverage() * 0.3) * w_Mode.w);
    return float4(col * a, a);
}

// Optional: build a linear-depth texture from a hardware depth SRV when g_ZTexture cannot be captured.
float PS_LinearizeDepth(FsOut i) : SV_Target
{
    float z = g_LinearZ.Load(int3(int2(i.pos.xy), 0));
    float viewZ = ProjB() / max(abs(z - ProjA()), 1e-7);
    return (viewZ - g_CameraParamCopy.x) / max(g_CameraParamCopy.y, 1e-6);
}
