// Ronin @feature 27/12/2026 DX9: the pixel half of a depth-only draw: vs_3_0 asks for one; the pass writes no colour.
// Compile with: fxc /T ps_3_0 /Fo DepthOnly.pso DepthOnly_ps.hlsl

float4 main() : COLOR0
{
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}
