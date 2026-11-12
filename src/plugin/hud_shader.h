// NieRWeather - HLSL for the weather alert panel (compiled at runtime, shader model 5.0).
#pragma once

namespace nw {

static const char kHudShaderSource[] = R"HLSL(
cbuffer Hud : register(b0)
{
    float4 gRect;   // panel in NDC: left, top, right, bottom
    float4 gAnim;   // x opacity, y reveal (0..1 across the panel)
};
Texture2D<float4> gPanel : register(t0);
SamplerState gPoint : register(s0);

struct HudOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float2 anim : TEXCOORD1; };

HudOut VS_Hud(uint id : SV_VertexID)
{
    float2 t = float2(id & 1, id >> 1);   // triangle strip: (0,0) (1,0) (0,1) (1,1)
    HudOut o;
    o.pos = float4(lerp(gRect.x, gRect.z, t.x), lerp(gRect.y, gRect.w, t.y), 0, 1);
    o.uv = t;
    o.anim = gAnim.xy;
    return o;
}

float4 PS_Hud(HudOut i) : SV_Target
{
    if (i.uv.x > i.anim.y) discard;                       // revealed left to right
    float3 c = gPanel.Sample(gPoint, i.uv).rgb;
    float edge = saturate(1 - abs(i.uv.x - i.anim.y) * 60) * step(i.anim.y, 0.999);
    c = lerp(c, float3(1, 1, 0.96), edge * 0.7);          // bright scan line at the reveal edge
    // The game draws its own UI panels well below the backbuffer's full range (measured live: the beige menu page
    // ~130/255 luminance where the unscaled card was ~195). The card is drawn straight into the finished backbuffer
    // (no tonemap or bloom after it), so match the native level with one gain on the final colour.
    // Opaque like the menu page: any alpha below 1 would let the scene tint the card.
    c *= 0.64;
    return float4(c, i.anim.x);
}
)HLSL";

}  // namespace nw
