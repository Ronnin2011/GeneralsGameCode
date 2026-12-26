/// Ronin @feature 16/05/2026 DX9: sample the terrain cloud field on rigid instanced meshes.
// Ronin @bugfix 17/05/2026 DX9: gate the tex2D call behind the cloud-enabled flag.
// Ronin @diagnostic 22/05/2026 DX9: one-shot debug output modes for the cloud path.
// Ronin @feature 23/05/2026 DX9 R2: rigid normal mapping (phase 2).
//   * Upgraded to ps_3_0 so we can use ddx/ddy to reconstruct a tangent basis
//     directly from interpolated worldPos + uv0 (no authored tangents needed yet).
//   * Optional normal map on s2, controlled by g_NormalMapParams.x.
//   * Adds a per-pixel Lambert delta against the perturbed normal on top of the
//     existing VS Gouraud term, mirroring the terrain N3 approach documented in
//     docs/Terrain_Normal_Map_Design_NEW.md.
//   * Falls back to identical previous behavior when g_NormalMapParams.x == 0.
// Ronin @feature 07/06/2026 DX9: expand programmable rigid lighting from 2 to 4 directional lights.
//
// Compile with: fxc /T ps_3_0 /Fo RigidInstance.pso RigidInstance_ps.hlsl
// Ronin @feature 26/12/2026 DX9: and with /D CUTOUT=1 /Fo RigidInstanceCutout.pso - the alpha test is clip() in there: the pass layer has none.

sampler2D g_DiffuseSampler : register(s0);
sampler2D g_CloudSampler : register(s1);
sampler2D g_NormalSampler : register(s2);
// Ronin @feature 12/08/2026 DX9: §29 phase 2 — hardware depth shadow map, PCF free on sample.
sampler2D g_ShadowSampler : register(s3);
sampler2D g_ShadowSamplerFar : register(s4);  // §29i.3 step 2 — far cascade

float4 g_CloudParams : register(c0); // x = cloud enable
float4 g_DebugParams : register(c1);
float4 g_NormalMapParams : register(c2); // x = enable, y = intensity
float4 g_PS_Lights[8] : register(c3); // c3..c10: lights 0..3, the direction towards it then its colour
float4 g_PS_NumLights : register(c11); // x = number of lights (0..4)
float4x4 g_LightViewProj : register(c12); // c12..c15, TRANSPOSED like g_ViewProj (§29d)
float4 g_ShadowParams : register(c16); // x = enable, y = depth bias, zw = half-texel offset
float4 g_ShadowParams2 : register(c17); // xyz = direction light TRAVELS, w = texel size in world units
// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. Far cascade — matrix and its own bias/texel size.
float4x4 g_LightViewProjFar : register(c18); // c18..c21, TRANSPOSED
float4 g_CascadeParams : register(c22);  // x = far bias, y = far texel world size, z = cascade count

// Ronin @bugfix 19/09/2026 DX9: the shroud used to arrive as a SECOND fixed-function pass over this mesh, and which pixels
// it covered was decided by a depth compare (ZFUNC). That painted the transparent texels of alpha meshes black at the fog
// edge, and it only reached this path at all because the compare was loosened to LESSEQUAL. Sampled here it is per pixel,
// carries this mesh's own alpha, and needs no depth equality. zw == 0 means the map has no shroud.
sampler2D g_ShroudSampler : register(s5);
float4 g_ShroudMap : register(c23);  // xy = world offset, zw = 1/(cellSize * textureSize)
// Ronin @feature 10/10/2026 DX9: lighting part 3, step 2. What a sun shadow leaves on this map (rgb): its light without the sun over its
// light with it. w = how far to follow it; 0 = 0.45 on every map, as before.
float4 g_ShadeColour : register(c24);
// Ronin @feature 18/10/2026 DX9: 3b - the W3D specular switch, as the 2003 fixed-function path lit it (dx8instancing c25..c28):
// light 0's colour (2003: white) x the material's specular x (N.H)^shininess, after the texture. c26.w < 0: off.
float4 g_CameraPos  : register(c25);    // xyz = the camera in the world
float4 g_Specular   : register(c26);    // rgb = the material's specular, w = its shininess (< 0 = the switch is off)
float4 g_SpecLight  : register(c27);    // light 0, towards it (world)
float4 g_SpecColour : register(c28);    // light 0's colour - the sun's or the moon's
#ifdef CUTOUT
float4 g_AlphaLimit : register(c29);    // x = the least alpha that draws
#endif

struct PS_INPUT
{
    float4 diffuse : COLOR0;
    float2 uv0 : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float3 worldNormal : TEXCOORD2;
    float3 worldPos : TEXCOORD3;
};

// Ronin @feature 10/10/2026 DX9: lighting part 3. sunShade = what the sun's shadow left of this pixel (1 = it took nothing); main
// writes it to COLOR1 for R3DLocalLights, which binds a target there in the main pass.
float4 meshColour(PS_INPUT input, out float3 sunShade)
{
    sunShade = float3(1.0f, 1.0f, 1.0f);
    const int debugMode = (int) (g_DebugParams.x + 0.5f);

    float4 texel = tex2D(g_DiffuseSampler, input.uv0);
    float4 baseColor = texel * input.diffuse;
#ifdef CUTOUT
    clip(baseColor.a - g_AlphaLimit.x);     // nothing below changes the alpha
#endif

    // ---- Optional rigid normal mapping (R2) -----------------------------
    float3 lambertDelta = float3(0.0f, 0.0f, 0.0f);
    if (g_NormalMapParams.x > 0.0f)
    {
        float3 dPdx = ddx(input.worldPos);
        float3 dPdy = ddy(input.worldPos);
        float2 dUVdx = ddx(input.uv0);
        float2 dUVdy = ddy(input.uv0);

        float3 N = normalize(input.worldNormal);

        float3 dPdy_cross_N = cross(dPdy, N);
        float3 N_cross_dPdx = cross(N, dPdx);
        float3 T = dPdy_cross_N * dUVdx.x + N_cross_dPdx * dUVdy.x;
        float3 B = dPdy_cross_N * dUVdx.y + N_cross_dPdx * dUVdy.y;

        float tLenSq = dot(T, T);
        float bLenSq = dot(B, B);

        if (tLenSq > 1.0e-8f && bLenSq > 1.0e-8f)
        {
            float invMax = rsqrt(max(tLenSq, bLenSq));
            T *= invMax;
            B *= invMax;

            float3 nm = tex2D(g_NormalSampler, input.uv0).rgb * 2.0f - 1.0f;
            nm.xy *= g_NormalMapParams.y;
            float3 perturbedN = normalize(T * nm.x + B * nm.y + N * nm.z);

            float numLights = g_PS_NumLights.x;
            if (numLights > 0.0f)
            {
                float dN0 = saturate(dot(perturbedN, g_PS_Lights[0].xyz)) -
                            saturate(dot(N, g_PS_Lights[0].xyz));
                lambertDelta += dN0 * g_PS_Lights[1].rgb;
            }
            if (numLights > 1.0f)
            {
                float dN1 = saturate(dot(perturbedN, g_PS_Lights[2].xyz)) -
                            saturate(dot(N, g_PS_Lights[2].xyz));
                lambertDelta += dN1 * g_PS_Lights[3].rgb;
            }
            if (numLights > 2.0f)
            {
                float dN2 = saturate(dot(perturbedN, g_PS_Lights[4].xyz)) -
                            saturate(dot(N, g_PS_Lights[4].xyz));
                lambertDelta += dN2 * g_PS_Lights[5].rgb;
            }
            if (numLights > 3.0f)
            {
                float dN3 = saturate(dot(perturbedN, g_PS_Lights[6].xyz)) -
                            saturate(dot(N, g_PS_Lights[6].xyz));
                lambertDelta += dN3 * g_PS_Lights[7].rgb;
            }

            baseColor.rgb = saturate(baseColor.rgb + lambertDelta * texel.rgb);
        }
    }
    // ---------------------------------------------------------------------

    float3 cloudSample = float3(1.0f, 1.0f, 1.0f);
    if (g_CloudParams.x > 0.0f)
    {
        cloudSample = tex2D(g_CloudSampler, input.uv1).rgb;
    }

    if (debugMode == 1)
    {
        return input.diffuse;
    }
    if (debugMode == 2)
    {
        return baseColor;
    }
    if (debugMode == 3)
    {
        return float4(cloudSample, 1.0f);
    }
    if (debugMode == 4)
    {
        return float4(frac(input.uv1.x), frac(input.uv1.y), 0.0f, 1.0f);
    }

    float4 color = baseColor;
    if (g_CloudParams.x > 0.0f)
    {
        color.rgb *= cloudSample;
    }
    // Ronin @feature 18/10/2026 DX9: 3b - the specular switch's shine (see g_Specular); per pixel, and only where the sun reaches.
    float3 spec    = float3(0.0f, 0.0f, 0.0f);
    float  specLit = 1.0f;
    [branch]
    if (g_Specular.w >= 0.0f)
    {
        float3 Nsp = normalize(input.worldNormal);
        float3 Lsp = normalize(g_SpecLight.xyz + float3(0.0f, 0.0f, 1.0e-5f));
        float3 Vsp = normalize(g_CameraPos.xyz - input.worldPos);
        if (dot(Nsp, Lsp) > 0.0f)
            spec = g_Specular.rgb * g_SpecColour.rgb * pow(saturate(dot(Nsp, normalize(Lsp + Vsp))), max(g_Specular.w, 0.001f));
    }
    // Ronin @feature 12/08/2026 DX9: §29 phase 2 — ORTHO light, so w == 1 and the projective divide
    // is a no-op; tex2Dproj still performs the hardware depth compare + PCF.
    // Ronin @feature 17/08/2026 DX9: §29h-6. 3x3 PCF + normal-offset + N.L fade, identical maths to
    // TerrainShadow_ps but using the real vertex normal instead of a derivative one.
    if (g_ShadowParams.x > 0.0f)
    {
        float3 Ns      = normalize(input.worldNormal);
        float3 toLight = -g_ShadowParams2.xyz;
        float  ndotl   = dot(Ns, toLight);
        // Ronin @bugfix 18/08/2026 DX9: §29h-6. Same sign fix as TerrainShadow_ps — fade toward
        // SHADOWED, never toward lit. Set BACKFACE_SHADOW to 1.0 to disable the fade.
        const float BACKFACE_SHADOW = 0.35f;
        float  geo = lerp(BACKFACE_SHADOW, 1.0f, smoothstep(0.0f, 0.35f, ndotl));

        // Ronin @feature 09/09/2026 DX9: §29i.3 step 2. CASCADE SELECT from the UN-OFFSET position —
        // the normal offset below is scaled by that cascade's own texel size, so pick the cascade first.
        float4 selClip = mul(float4(input.worldPos, 1.0f), g_LightViewProj);
        float2 selUV   = selClip.xy * float2(0.5f, -0.5f) + 0.5f + g_ShadowParams.zw;
        // Ronin @bugfix 14/09/2026 DX9: §29i.3. Near only when SEAM_TEXELS inside the near map — at its edge the offset lookup and
        // the PCF left the map and read as lit: the bright seam. Same margin as TerrainShadow_ps.
        const float SEAM_TEXELS = 4.0f;
        float  seamUV  = g_ShadowParams.z * 2.0f * SEAM_TEXELS;
        bool   inNear  = (g_CascadeParams.z < 1.5f)
                         || (selUV.x >= seamUV && selUV.x <= 1.0f - seamUV && selUV.y >= seamUV && selUV.y <= 1.0f - seamUV);

        float texelWorld = inNear ? g_ShadowParams2.w : g_CascadeParams.y;

        const float NORMAL_OFFSET_TEXELS = 2.0f;
        float  slope     = sqrt(saturate(1.0f - ndotl * ndotl));
        float3 samplePos = input.worldPos + Ns * (texelWorld * NORMAL_OFFSET_TEXELS * slope);

        // Each cascade carries its OWN bias — a shared constant stripes the far split (doc §2).
        float4 clipN = mul(float4(samplePos, 1.0f), g_LightViewProj);
        float4 clipF = mul(float4(samplePos, 1.0f), g_LightViewProjFar);
        float2 uvN   = clipN.xy * float2(0.5f, -0.5f) + 0.5f + g_ShadowParams.zw;
        float2 uvF   = clipF.xy * float2(0.5f, -0.5f) + 0.5f + g_ShadowParams.zw;
        float2 shadowUV = inNear ? uvN : uvF;

        // Outside the fitted map = lit, or everything beyond it goes dark.
        if (shadowUV.x == saturate(shadowUV.x) && shadowUV.y == saturate(shadowUV.y))
        {
            float texelUV = g_ShadowParams.z * 2.0f;
            float depthN  = clipN.z - g_ShadowParams.y;
            float depthF  = clipF.z - g_CascadeParams.x;
            // fxc cannot branch around tex2Dproj (X3528), so both cascades are sampled — 18 taps.
            float sumN = 0.0f;
            float sumF = 0.0f;
            [unroll]
            for (int y = -1; y <= 1; ++y)
            {
                [unroll]
                for (int x = -1; x <= 1; ++x)
                {
                    float2 ofs = float2(x, y) * texelUV;
                    sumN += tex2Dproj(g_ShadowSampler,    float4(uvN + ofs, depthN, 1.0f)).r;
                    sumF += tex2Dproj(g_ShadowSamplerFar, float4(uvF + ofs, depthF, 1.0f)).r;
                }
            }
            // A surface turning away from the sun can only get DARKER — min(), not lerp().
            float lit = min((inNear ? sumN : sumF) * (1.0f / 9.0f), geo);
            specLit = lit;      // Ronin @feature 18/10/2026 DX9: 3b - no shine in the sun's shadow
            sunShade = lerp(lerp(float3(0.45f, 0.45f, 0.45f), g_ShadeColour.rgb, g_ShadeColour.w), float3(1.0f, 1.0f, 1.0f), lit);
            color.rgb *= sunShade;
        }
    }
    color.rgb += spec * specLit;        // Ronin @feature 18/10/2026 DX9: 3b - after the texture, as the fixed-function path added it

    // Ronin @bugfix 19/09/2026 DX9: shroud / fog of war, last — so it multiplies the finished surface exactly as the old
    // overlay pass multiplied the finished framebuffer. RGB only; alpha stays this mesh's own, like Trees_ps.
    if (g_ShroudMap.z > 0.0f)
    {
        float2 shroudUV = (input.worldPos.xy + g_ShroudMap.xy) * g_ShroudMap.zw;
        color.rgb *= tex2D(g_ShroudSampler, shroudUV).rgb;
    }

    return color;
}

struct PS_OUTPUT
{
    float4 color    : COLOR0;
    float4 sunShade : COLOR1;       // rgb = the sun's shade, a = 1; ignored unless a second target is bound
};

PS_OUTPUT main(PS_INPUT input)
{
    PS_OUTPUT o;
    float3 sunShade;
    o.color    = meshColour(input, sunShade);
    o.sunShade = float4(sunShade, 1.0f);
    return o;
}
