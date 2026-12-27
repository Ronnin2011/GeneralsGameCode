// Ronin @feature 27/12/2026 DX9: pictures laid on the ground (R3DDecals) - the picture times its colour; how it goes over the
// ground (multiplied, by its alpha, added) is the draw's blend.
//
// Compile with: fxc /T ps_3_0 /Fo GroundDecal.pso GroundDecal_ps.hlsl

sampler2D g_picture : register(s0);

float4 main(float4 col : COLOR0, float2 uv : TEXCOORD0) : COLOR0
{
	return tex2D(g_picture, uv) * col;
}
