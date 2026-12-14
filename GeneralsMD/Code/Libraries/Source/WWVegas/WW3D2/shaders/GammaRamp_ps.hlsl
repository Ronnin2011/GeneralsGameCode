// Ronin @feature 14/12/2026 DX9: GO's brightness pass (d3d8to9_gamma.cpp) in SM3 - the frame through the gamma ramp, a
// 256x1 texture, one lookup per channel. With ScreenQuad_vs; both are embedded in dx8wrapper.cpp (GammaPassShaders.h):
//   fxc /T ps_3_0 /Vn GammaRampPS /Fh GammaRampPS.h GammaRamp_ps.hlsl
//   fxc /T vs_3_0 /Vn GammaQuadVS /Fh GammaQuadVS.h ScreenQuad_vs.hlsl

sampler2D Scene : register(s0);
sampler2D Ramp  : register(s1);

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    // 8-bit value i lands on the ramp texel i's centre
    float3 c = tex2D(Scene, uv).rgb * (255.0 / 256.0) + (0.5 / 256.0);
    return float4(tex2D(Ramp, float2(c.r, 0.5)).r, tex2D(Ramp, float2(c.g, 0.5)).g, tex2D(Ramp, float2(c.b, 0.5)).b, 1.0);
}
