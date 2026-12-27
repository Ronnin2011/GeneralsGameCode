// Ronin @feature 27/12/2026 DX9: one colour over whatever is drawn: the stencil shadows' shade over the screen (R3DStencilShadows).
// Compile with: fxc /T ps_3_0 /Fo FlatColor.pso FlatColor_ps.hlsl

float4 g_FlatColor : register(c223);	// high: other passes' constants stay theirs

float4 main() : COLOR0
{
	return g_FlatColor;
}
