// Ronin @feature 28/12/2026 DX12: IDirect3DDevice9::StretchRect where the size or the format changes
#define ROOT "RootConstants(num32BitConstants=6, b0), DescriptorTable(SRV(t0), visibility=SHADER_VISIBILITY_PIXEL), StaticSampler(s0, filter=FILTER_MIN_MAG_LINEAR_MIP_POINT, addressU=TEXTURE_ADDRESS_CLAMP, addressV=TEXTURE_ADDRESS_CLAMP), StaticSampler(s1, filter=FILTER_MIN_MAG_MIP_POINT, addressU=TEXTURE_ADDRESS_CLAMP, addressV=TEXTURE_ADDRESS_CLAMP)"

cbuffer Copy : register(b0)
{
	float2	g_Scale;		// the source rectangle, in parts of its level
	float2	g_Offset;
	float	g_Level;
	float	g_Smooth;
};
Texture2D		g_Source : register(t0);
SamplerState	g_Linear : register(s0);
SamplerState	g_Point : register(s1);

[RootSignature(ROOT)]
void vs_main(uint id : SV_VertexID, out float4 position : SV_Position, out float2 uv : TEXCOORD0)
{
	const float2 corner = float2((id << 1) & 2, id & 2);
	uv = corner * g_Scale + g_Offset;
	position = float4(corner * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

[RootSignature(ROOT)]
float4 ps_main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
	return g_Smooth != 0.0 ? g_Source.SampleLevel(g_Linear, uv, g_Level) : g_Source.SampleLevel(g_Point, uv, g_Level);
}
