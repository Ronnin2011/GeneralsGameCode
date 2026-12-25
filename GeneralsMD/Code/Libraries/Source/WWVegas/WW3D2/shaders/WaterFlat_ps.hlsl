// Ronin @feature 25/12/2026 DX9: the old water look's colours, as its two ps_1_1 shaders had them (WaterFlat_vs.hlsl).
//
// Compile with: fxc /T ps_3_0 /Fo WaterFlat.pso WaterFlat_ps.hlsl
// Two builds of this source: plain (standing water, the dam's mesh) and /D FLAT_RIVER (WaterFlatRiver.pso).

sampler2D s_FlatWater   : register(s0);	// the map's water texture
sampler2D s_FlatSparkle : register(s1);	// white highlights on black
sampler2D s_FlatNoise   : register(s2);	// what breaks them up
sampler2D s_FlatLast    : register(s3);	// the shroud (white without one); a river: its edge fade

struct PSInput
{
	float4 color    : COLOR0;
	float2 uv       : TEXCOORD0;
	float2 noiseUV  : TEXCOORD1;
	float2 shroudUV : TEXCOORD2;
	float2 edgeUV   : TEXCOORD3;
};

float4 main(PSInput input) : COLOR0
{
	const float4 water = tex2D(s_FlatWater, input.uv);
	const float3 glint = tex2D(s_FlatSparkle, input.uv).rgb * tex2D(s_FlatNoise, input.noiseUV).rgb;
#ifdef FLAT_RIVER
	// the shroud is in the vertex colour; the vertex alpha scales the highlights, not the water
	const float4 edge = tex2D(s_FlatLast, input.edgeUV);
	return float4(input.color.rgb * water.rgb + (glint + edge.rgb) * input.color.a, water.a * edge.a);
#else
	const float3 shroud = tex2D(s_FlatLast, input.shroudUV).rgb;
	return float4((input.color.rgb * water.rgb + glint) * shroud, input.color.a * water.a);
#endif
}
