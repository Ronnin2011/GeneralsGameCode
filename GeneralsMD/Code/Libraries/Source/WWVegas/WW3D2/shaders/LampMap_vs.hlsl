// Ronin @feature 25/12/2026 DX9: the lamp shadow maps (R3DLocalLights drawLampMaps): a caster's vertex into its lamp's clip space,
// which also goes to the pixel half.
//
// Compile with: fxc /T vs_3_0 /Fo LampMap.vso LampMap_vs.hlsl

float4x4 g_LampCaster : register(c236);	// TRANSPOSED on upload; high registers: the mesh renderer's constants stay its own

struct VS_OUT
{
	float4 pos  : POSITION;
	float4 lamp : TEXCOORD0;
};

VS_OUT main(float3 pos : POSITION)
{
	VS_OUT o;
	o.lamp = mul(float4(pos, 1.0f), g_LampCaster);
	o.pos  = o.lamp;
	return o;
}
