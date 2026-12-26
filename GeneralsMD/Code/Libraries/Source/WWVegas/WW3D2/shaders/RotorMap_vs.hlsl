// Ronin @feature 26/12/2026 DX9: the helicopters' rotors drawn into a light-space map of their own: see-through blades, seen from the sun.
// Compile with: fxc /T vs_3_0 /Fo RotorMap.vso RotorMap_vs.hlsl

float4x4 g_RotorSun : register(c0);     // world -> the sun map's clip, transposed (c0..c3)
float4 g_RotorAlong : register(c4);     // xyz = the way the sun's light travels, w = minus a point's distance along it: a small number for blades and ground

struct VS_INPUT
{
    float3 pos : POSITION;
    float2 uv  : TEXCOORD0;
};

struct VS_OUTPUT
{
    float4 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float  along : TEXCOORD1;
};

VS_OUTPUT main(VS_INPUT input)
{
    VS_OUTPUT o;
    o.pos   = mul(float4(input.pos, 1.0f), g_RotorSun);
    o.pos.z = 0.5f;                     // no depth buffer here: a rotor above the map's near end still casts
    o.uv    = input.uv;
    o.along = dot(input.pos, g_RotorAlong.xyz) + g_RotorAlong.w;
    return o;
}
