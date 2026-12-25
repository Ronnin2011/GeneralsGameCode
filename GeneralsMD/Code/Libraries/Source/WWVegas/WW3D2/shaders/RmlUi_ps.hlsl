// Ronin @feature 25/12/2026 DX9: the RmlUi interface (RmlUiRenderInterface): the vertex colour, times its texture where it has
// one. Everything is premultiplied, blended ONE / INVSRCALPHA; an engine texture is straight alpha and is multiplied here.
//
// Compile with: fxc /T ps_3_0 /Fo RmlUi.pso RmlUi_ps.hlsl

float4    g_UiTexture : register(c222);	// x = 1: textured, y = 1: the texture is straight alpha
sampler2D g_Texture   : register(s0);

float4 main(float4 col : COLOR0, float2 uv : TEXCOORD0) : COLOR0
{
	float4 t = tex2D(g_Texture, uv);
	t.rgb *= (g_UiTexture.y > 0.5f) ? t.a : 1.0f;
	return (g_UiTexture.x > 0.5f) ? col * t : col;
}
