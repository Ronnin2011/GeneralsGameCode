// Ronin @feature 27/12/2026 DX9: a flake of snow or a drop of rain (R3DSnow): a quad round its place, its size in pixels what a graphics card
// gives a point sprite: the view's height x size / distance, between two limits. With ScreenCopy_ps.
// Compile with: fxc /T vs_3_0 /Fo Snow.vso Snow_vs.hlsl

float4 g_SnowPixel : register(c229);	// xy = a pixel in clip space at w 1. High registers: other passes' constants stay theirs
float4 g_SnowEye   : register(c230);	// xyz = the camera
float4 g_SnowSize  : register(c231);	// x = pixels at distance 1, y / z = the smallest and the largest
float4x4 g_SnowClip : register(c232);	// world -> clip, TRANSPOSED on upload

struct VS_INPUT
{
	float2 corner : TEXCOORD0;		// 0..1, the texture's too
	float3 place  : POSITION;		// one for each flake
};

struct VS_OUTPUT
{
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VS_OUTPUT main(VS_INPUT input)
{
	VS_OUTPUT o;
	o.pos = mul(float4(input.place, 1.0f), g_SnowClip);
	const float size = clamp(g_SnowSize.x / max(length(input.place - g_SnowEye.xyz), 1.0e-4f), g_SnowSize.y, g_SnowSize.z);
	o.pos.xy += (input.corner - 0.5f) * size * g_SnowPixel.xy * o.pos.w;
	o.uv = input.corner;
	return o;
}
