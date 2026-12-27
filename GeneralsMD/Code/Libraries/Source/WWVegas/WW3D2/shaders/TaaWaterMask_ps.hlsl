// Ronin @bugfix 03/10/2026 DX9: TAA's water mask, copied into the velocity target. The water marks its own pixels while it
// draws (WaterSea_ps COLOR1, R3DTaa::beginWaterMask). docs/Water_Work.md §6, docs/AntiAliasing_Work.md.
//
// Compile with: fxc /T ps_3_0 /Fo TaaWaterMask.pso TaaWaterMask_ps.hlsl   (pairs with ScreenQuad.vso)

sampler2D g_Mask : register(s0);	// red: the water's marks, green: a hidden unit's colour; point sampled, 1:1 with the velocity target

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
	float4 m = tex2D(g_Mask, uv);
	clip(max(m.r, m.g) - 0.5f);
	// TaaVelMesh_ps's packing of zero velocity (2048 of 4095 a axis), and its kind 0.4 = reactive: the surface is still,
	// the camera's motion is the reprojection's.
	// Ronin @bugfix 27/12/2026 DX9: 0.06 = the colour of a unit behind a building (R3DTaa::markHiddenColor); TaaResolve_ps's hiddenKind.
	return float4(128.0f / 255.0f, 128.0f / 255.0f, 0.0f, (m.r > 0.5f) ? 0.4f : 0.06f);
}
