// Ronin @feature 27/12/2026 DX9: geometry drawn for its depth alone, into a depth buffer: the sun map's still casters (R3DShadowMap).
// Compile with: fxc /T vs_3_0 /Fo DepthOnly.vso DepthOnly_vs.hlsl

float4x4 g_DepthClip : register(c0);    // the vertices' space -> the map's clip space, transposed

float4 main(float3 pos : POSITION) : POSITION
{
    return mul(float4(pos, 1.0f), g_DepthClip);
}
