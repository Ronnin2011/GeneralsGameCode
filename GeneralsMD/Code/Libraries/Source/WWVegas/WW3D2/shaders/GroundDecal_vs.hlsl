// Ronin @feature 27/12/2026 DX9: pictures laid on the ground (R3DDecals) - ability rings, target marks, selection marks, blob shadows:
// their world vertices to clip space, the colour and the UV as they are.
//
// Compile with: fxc /T vs_3_0 /Fo GroundDecal.vso GroundDecal_vs.hlsl

float4x4 g_ViewProj : register(c248);	// TRANSPOSED on upload; high registers: other passes' constants stay theirs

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
	o.pos = mul(float4(i.pos, 1.0f), g_ViewProj);
	o.col = i.col;
	o.uv  = i.uv;
	return o;
}
