// Ronin @feature 25/12/2026 DX9: the old water look (Improved Water off), standing water and rivers, and the dam's water mesh:
// it was fixed-function vertices under ps_1_1. Drawn by W3DWater.cpp beginFlat. docs/Water_Work.md.
//
// Compile with: fxc /T vs_3_0 /Fo WaterFlat.vso WaterFlat_vs.hlsl

float4 g_FlatWVP[4] : register(c0);	// object -> clip: one dp4 per clip component
float4 g_FlatMap[4] : register(c4);	// object -> uv, one row each: the noise's u and v, the shroud's u and v

struct VSInput
{
	float4 pos    : POSITION0;
	float4 color  : COLOR0;
	float2 uv     : TEXCOORD0;	// the water texture's and the sparkles'
	float2 edgeUV : TEXCOORD1;	// a river's edge fade
};

struct VSOutput
{
	float4 pos      : POSITION0;
	float4 color    : COLOR0;
	float2 uv       : TEXCOORD0;
	float2 noiseUV  : TEXCOORD1;
	float2 shroudUV : TEXCOORD2;
	float2 edgeUV   : TEXCOORD3;
};

VSOutput main(VSInput input)
{
	VSOutput output;
	output.pos.x = dot(input.pos, g_FlatWVP[0]);
	output.pos.y = dot(input.pos, g_FlatWVP[1]);
	output.pos.z = dot(input.pos, g_FlatWVP[2]);
	output.pos.w = dot(input.pos, g_FlatWVP[3]);
	output.color    = input.color;
	output.uv       = input.uv;
	output.noiseUV  = float2(dot(input.pos, g_FlatMap[0]), dot(input.pos, g_FlatMap[1]));
	output.shroudUV = float2(dot(input.pos, g_FlatMap[2]), dot(input.pos, g_FlatMap[3]));
	output.edgeUV   = input.edgeUV;
	return output;
}
