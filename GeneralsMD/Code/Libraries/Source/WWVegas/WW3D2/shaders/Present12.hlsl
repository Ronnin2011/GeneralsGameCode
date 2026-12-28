// Ronin @feature 28/12/2026 DX12: the last pass: the game's picture on the window, with the brightness setting (DX8Wrapper::Set_Gamma)
#define ROOT "RootConstants(num32BitConstants=8, b0), DescriptorTable(SRV(t0), visibility=SHADER_VISIBILITY_PIXEL), StaticSampler(s0, filter=FILTER_MIN_MAG_LINEAR_MIP_POINT, addressU=TEXTURE_ADDRESS_CLAMP, addressV=TEXTURE_ADDRESS_CLAMP)"

cbuffer Present : register(b0)
{
	float	g_InvGamma;
	float	g_Bright;
	float	g_Contrast;
	float	g_Limit;
	float	g_Apply;		// 0 = the picture as it is
};
Texture2D		g_Picture : register(t0);
SamplerState	g_Smooth : register(s0);

[RootSignature(ROOT)]
void vs_main(uint id : SV_VertexID, out float4 position : SV_Position, out float2 uv : TEXCOORD0)
{
	uv = float2((id << 1) & 2, id & 2);
	position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

[RootSignature(ROOT)]
float4 ps_main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
	float3 color = g_Picture.Sample(g_Smooth, uv).rgb;
	if (g_Apply != 0.0)
	{
		// the 256 steps of the 2003 ramp, in = i / 256
		float3 x = saturate(color * (255.0 / 256.0) - g_Limit);
		color = saturate(g_Contrast * (x > 0.0 ? pow(max(x, 1e-6), g_InvGamma) : 0.0) + g_Bright);
	}
	return float4(color, 1.0);
}
