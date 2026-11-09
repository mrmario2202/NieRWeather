// Stand-in for the game's renderer, used only by weather_harness.exe.
// Mirrors the conventions found in the real NieR:Automata shaders:
//   SceneBuffer @ b0 (View, Proj, ViewProjection, ViewInverse; clip.k = dot(world, row k)),
//   linear depth g_ZTexture read at PS t13 with g_CameraParam (b13): viewZ = z * y + x,
//   UI vertex shaders bind a 144-byte cbUIParam at VS b1.

cbuffer SceneBuffer : register(b0)
{
    float4 g_View[4];
    float4 g_Proj[4];
    float4 g_ViewProjection[4];
    float4 g_ViewInverseMatrix[4];
};
cbuffer CamParam_HPixel_Buffer : register(b13) { float4 g_CameraParam; float4 g_CameraVec; };
cbuffer cbUIParam : register(b1)
{
    float4 g_WorldMatrix[4];
    float4 g_Color0;
    float4 g_Color1;
    float4 g_DispRate;
    float4 g_DisplaySize;
    float4 g_FreeParam;
};

Texture2D<float4> g_BaseTexture : register(t0);
Texture2D<float>  g_ZTexture    : register(t13);
SamplerState      g_Samp        : register(s0);

float4 Clip(float3 w)
{
    float4 p = float4(w, 1);
    return float4(dot(p, g_ViewProjection[0]), dot(p, g_ViewProjection[1]), dot(p, g_ViewProjection[2]), dot(p, g_ViewProjection[3]));
}

struct SceneV { float3 pos : POSITION; float3 nrm : NORMAL; float3 col : COLOR; };
struct SceneP { float4 pos : SV_Position; float3 nrm : NORMAL; float3 col : COLOR; float3 wp : TEXCOORD0; };
struct SceneOut { float4 color : SV_Target0; float linZ : SV_Target1; };

SceneP VS_Scene(SceneV v)
{
    SceneP o;
    o.pos = Clip(v.pos);
    o.nrm = v.nrm; o.col = v.col; o.wp = v.pos;
    return o;
}
SceneOut PS_Scene(SceneP i)
{
    float3 L = normalize(float3(0.4, 0.8, -0.3));
    float  d = saturate(dot(normalize(i.nrm), L));
    float  checker = ((int(floor(i.wp.x)) + int(floor(i.wp.z))) & 1) ? 0.9 : 1.0;
    SceneOut o;
    o.color = float4(i.col * (0.25 + 0.9 * d) * checker, 1);
    o.linZ  = saturate((i.pos.w - g_CameraParam.x) / g_CameraParam.y);
    return o;
}

struct FsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FsOut VS_Fs(uint vid : SV_VertexID)
{
    FsOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 1, 1);
    o.uv = uv;
    return o;
}
SceneOut PS_Sky(FsOut i)
{
    SceneOut o;
    o.color = float4(lerp(float3(0.75, 0.82, 0.95), float3(0.25, 0.45, 0.85), saturate(1.0 - i.uv.y * 1.6)) * 1.4, 1);
    o.linZ = 1.0;
    return o;
}
// "effect" particle that soft-fades against g_ZTexture exactly like autoshadereff PS 1cc34336
float4 PS_Effect(SceneP i) : SV_Target
{
    uint w, h; g_ZTexture.GetDimensions(w, h);
    float z = g_ZTexture.Load(int3(int2(i.pos.xy), 0)) * g_CameraParam.y + g_CameraParam.x;
    float soft = saturate((z - i.pos.w) * 0.5);
    return float4(i.col * soft, 0);   // additive
}
float4 PS_Tonemap(FsOut i) : SV_Target
{
    float3 c = g_BaseTexture.SampleLevel(g_Samp, i.uv, 0).rgb;
    c = c / (1.0 + c);
    return float4(pow(c, 1.0 / 2.2), 1);
}
struct UiV { float4 pos : SV_Position; };
UiV VS_UI(uint vid : SV_VertexID)
{
    float2 q = float2(vid & 1, (vid >> 1) & 1);
    float2 px = g_FreeParam.xy + q * g_FreeParam.zw;          // rect in pixels
    UiV o;
    o.pos = float4(px / g_DisplaySize.xy * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float4 PS_UI(UiV i) : SV_Target { return float4(0.85, 0.82, 0.70, 1); }
