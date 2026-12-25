// Ronin @feature 25/12/2026 DX9: the lamp shadow maps, the pixel half: a caster's depth from its lamp as colour, 16 bits in two
// channels, for `lights view 4`. The lights read the depth buffer.
//
// Compile with: fxc /T ps_3_0 /Fo LampMap.pso LampMap_ps.hlsl

float4 g_LampCut : register(c221);	// x: the lamp's own object casts nothing nearer than this; 0 for every other caster

float4 main(float4 lamp : TEXCOORD0) : COLOR0
{
	clip(lamp.w - g_LampCut.x);
	float  v  = floor(saturate(lamp.z / lamp.w) * 65535.0f + 0.5f);
	float  hi = floor(v / 256.0f);
	float2 e  = float2(hi, v - hi * 256.0f) / 255.0f;
	return float4(e, e);
}
