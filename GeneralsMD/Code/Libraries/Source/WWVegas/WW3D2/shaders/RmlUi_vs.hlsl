// Ronin @feature 25/12/2026 DX9: the RmlUi interface (RmlUiRenderInterface): screen pixels to clip space through the element's
// transform and the half-pixel projection, both in one matrix; colour and texture coordinates as they are.
//
// Compile with: fxc /T vs_3_0 /Fo RmlUi.vso RmlUi_vs.hlsl

float4x4 g_UiTransform : register(c252);	// TRANSPOSED on upload; high registers: other passes' constants stay theirs

struct VS_IN
{
	float3 pos : POSITION;
	float4 col : COLOR0;
	float2 uv  : TEXCOORD0;
};

struct VS_OUT
{
	float4 pos : POSITION;
	float4 col : COLOR0;
	float2 uv  : TEXCOORD0;
};

VS_OUT main(VS_IN i)
{
	VS_OUT o;
	o.pos = mul(float4(i.pos, 1.0f), g_UiTransform);
	o.col = i.col;
	o.uv  = i.uv;
	return o;
}
