// Ronin @feature 27/12/2026 DX9: the black-and-white camera of mission scripts (R3DScreenFilters): the 2003 monochrome.pso. With ScreenQuad_vs.
// Compile with: fxc /T ps_3_0 /Fo ScreenGray.pso ScreenGray_ps.hlsl

sampler2D g_Screen : register(s0);
float4 g_Gray : register(c223);		// rgb = the tint, a = how much of it. High: other passes' constants stay theirs

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
	const float3 color = tex2D(g_Screen, uv).rgb;
	const float3 gray = dot(color, float3(0.3f, 0.59f, 0.11f)) * g_Gray.rgb;
	return float4(lerp(color, gray, g_Gray.a), 1.0f);
}
