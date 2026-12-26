// Ronin @feature 26/12/2026 DX9: a blade in the rotors' map: r = how much of the sun it takes, by its own painted alpha; g = r x how far along
// the sun's way it is (blended alike, so g / r is the place of the rotors at that texel, however many overlap).
// Compile with: fxc /T ps_3_0 /Fo RotorMap.pso RotorMap_ps.hlsl

sampler2D g_Blade : register(s0);
float4 g_RotorStrength : register(c0);  // x = the factor on the blade's alpha

float4 main(float2 uv : TEXCOORD0, float along : TEXCOORD1) : COLOR0
{
    float cover = saturate(tex2D(g_Blade, uv).a * g_RotorStrength.x);
    return float4(cover, cover * along, 0.0f, cover);
}
