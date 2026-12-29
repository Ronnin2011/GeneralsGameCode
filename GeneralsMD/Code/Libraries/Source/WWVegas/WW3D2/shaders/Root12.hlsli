// Ronin @feature 28/12/2026 DX12: what every shader of the game's draws shares: the root signature, and what goes from the vertex to the
// pixel shader. Direct3D 12 links the two by place, not by name, so all of them use this one order.
#define TABLE1(n, side)	", DescriptorTable(SRV(t" #n ", flags=DATA_VOLATILE), visibility=SHADER_VISIBILITY_" #side ")"
#define TABLE2(n, side)	", DescriptorTable(Sampler(s" #n "), visibility=SHADER_VISIBILITY_" #side ")"
#define ROOT12 "RootFlags(ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT), CBV(b0, visibility=SHADER_VISIBILITY_VERTEX), CBV(b0, visibility=SHADER_VISIBILITY_PIXEL), CBV(b1)" \
	TABLE1(0, PIXEL) TABLE1(1, PIXEL) TABLE1(2, PIXEL) TABLE1(3, PIXEL) TABLE1(4, PIXEL) TABLE1(5, PIXEL) TABLE1(6, PIXEL) TABLE1(7, PIXEL) \
	TABLE1(8, PIXEL) TABLE1(9, PIXEL) TABLE1(10, PIXEL) TABLE1(11, PIXEL) TABLE1(12, PIXEL) TABLE1(13, PIXEL) TABLE1(14, PIXEL) TABLE1(15, PIXEL) \
	TABLE1(0, VERTEX) TABLE1(1, VERTEX) TABLE1(2, VERTEX) TABLE1(3, VERTEX) \
	TABLE2(0, PIXEL) TABLE2(1, PIXEL) TABLE2(2, PIXEL) TABLE2(3, PIXEL) TABLE2(4, PIXEL) TABLE2(5, PIXEL) TABLE2(6, PIXEL) TABLE2(7, PIXEL) \
	TABLE2(8, PIXEL) TABLE2(9, PIXEL) TABLE2(10, PIXEL) TABLE2(11, PIXEL) TABLE2(12, PIXEL) TABLE2(13, PIXEL) TABLE2(14, PIXEL) TABLE2(15, PIXEL) \
	TABLE2(0, VERTEX) TABLE2(1, VERTEX) TABLE2(2, VERTEX) TABLE2(3, VERTEX)

struct Between12
{
	float4	position : SV_Position;
	float4	color0 : COLOR0;
	float4	color1 : COLOR1;
	float4	uv0 : TEXCOORD0;
	float4	uv1 : TEXCOORD1;
	float4	uv2 : TEXCOORD2;
	float4	uv3 : TEXCOORD3;
	float4	uv4 : TEXCOORD4;
	float4	uv5 : TEXCOORD5;
	float4	uv6 : TEXCOORD6;
	float4	uv7 : TEXCOORD7;
	float4	uv8 : TEXCOORD8;
	float4	uv9 : TEXCOORD9;
	float4	fog : FOG0;
};

// Ronin @feature 28/12/2026 DX12: what Direct3D 9 does around any shader
cbuffer Around12 : register(b1)
{
	uint	g_AlphaFunc;		// D3DCMP_*, 0 = no alpha test
	uint	g_AlphaRef;			// 0..255
	uint	g_ClipPlanes;		// how many of the four are in use
	uint	g_Unused;
	float4	g_ClipPlane[4];		// in clip space for a vertex shader, in the world for the fixed pipeline
};

bool alphaFails12(float alpha)
{
	const uint a = (uint)(saturate(alpha) * 255.0 + 0.5);
	bool passes = true;
	[flatten] switch (g_AlphaFunc)
	{
		case 1: passes = false; break;
		case 2: passes = a < g_AlphaRef; break;
		case 3: passes = a == g_AlphaRef; break;
		case 4: passes = a <= g_AlphaRef; break;
		case 5: passes = a > g_AlphaRef; break;
		case 6: passes = a != g_AlphaRef; break;
		case 7: passes = a >= g_AlphaRef; break;
	}
	return !passes;
}
