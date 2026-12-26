// Ronin @feature 25/12/2026 DX9: a screen texture as it is; the pass's blend does the rest. With ScreenQuad_vs.
//
// Compile with: fxc /T ps_3_0 /Fo ScreenCopy.pso ScreenCopy_ps.hlsl

sampler2D g_Screen : register(s0);

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    return tex2D(g_Screen, uv);
}
