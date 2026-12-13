// Ronin @feature 12/12/2026 DX9: the roads' own shader (R3DRoads) - the road strips W3DRoadBuffer fills (XYZ, DIFFUSE, UV1),
// to clip space; the vertex light, UV and world position to the pixel shader.
//
// Compile with: fxc /T vs_3_0 /Fo Road.vso Road_vs.hlsl

float4x4 g_WorldViewProj : register(c240);	// TRANSPOSED on upload; high registers: other passes' constants stay theirs

struct VS_IN
{
	float3 pos : POSITION;
	float4 col : COLOR0;		// the ground's light at the vertex (rgb), the road's own fade (a)
	float2 uv  : TEXCOORD0;	// u along the road, v across
	float2 frame : TEXCOORD1;	// Ronin @bugfix 13/12/2026 DX9: the vertex's across direction in plan (R3DRoads stream 1)
};

struct VS_OUT
{
	float4 pos   : POSITION;
	float4 col   : COLOR0;
	float2 uv    : TEXCOORD0;
	float3 world : TEXCOORD1;
	float2 frame : TEXCOORD2;
};

VS_OUT main(VS_IN i)
{
	VS_OUT o;
	o.pos   = mul(float4(i.pos, 1.0f), g_WorldViewProj);
	o.col   = i.col;
	o.uv    = i.uv;
	o.frame = i.frame;
	o.world = i.pos;	// the road buffer is in world space (drawn with the terrain's identity transform)
	return o;
}
