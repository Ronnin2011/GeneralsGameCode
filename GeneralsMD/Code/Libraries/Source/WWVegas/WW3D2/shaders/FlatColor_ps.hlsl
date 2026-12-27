// Ronin @feature 27/12/2026 DX9: one colour over whatever is drawn: the stencil shadows' shade over the screen (R3DStencilShadows).
// Compile with: fxc /T ps_3_0 /Fo FlatColor.pso FlatColor_ps.hlsl

float4 g_FlatColor : register(c223);	// high: other passes' constants stay theirs

struct PS_OUTPUT
{
	float4 color : COLOR0;
	float4 mark  : COLOR1;	// Ronin @bugfix 27/12/2026 DX9: where it drew, for TAA (R3DTaa::markHiddenColor); goes nowhere without a second target
};

PS_OUTPUT main()
{
	PS_OUTPUT o;
	o.color = g_FlatColor;
	o.mark  = float4(1.0f, 1.0f, 1.0f, 1.0f);
	return o;
}
