// Ronin @feature 26/12/2026 DX9: the rotors' shadows over the finished picture. First what they take at each pixel, from the scene depth and
// their own map, blended with the frames before (a turning blade becomes a soft shade); then that multiplied into the frame.
// Compile with: fxc /T ps_3_0 /Fo RotorShade.pso RotorShade_ps.hlsl   (pairs with ScreenQuad.vso)

sampler2D g_SceneDepth  : register(s0);     // POINT, CLAMP
sampler2D g_RotorMap    : register(s1);     // RotorMap_ps's, LINEAR, CLAMP
sampler2D g_SunShade    : register(s2);     // every pixel's sun shade (LocalLight_ps view 8), POINT, CLAMP
sampler2D g_RotorRecord : register(s3);     // last frame's record; this frame's when it is multiplied in. LINEAR, CLAMP

float4 g_Camera    : register(c0);          // x = camera near, y = camera far
float4 g_ViewPlane : register(c1);          // x = view-plane min X, y = view-plane max Y, z = width, w = height, at depth 1
float4 g_Viewport  : register(c2);          // xy = 3D viewport min, zw = its size - both 0..1 of the render target
float4 g_Jitter    : register(c3);          // xy = how far TAA shifted this frame on screen, in viewport widths and heights
float4x4 g_RotorSun : register(c4);         // view space -> the rotors' map's clip (c4..c7)
float4x4 g_RotorWas : register(c8);         // view space -> last frame's clip (c8..c11)
float4 g_RotorAlong : register(c12);        // view space -> how far along the sun's way
float4 g_RotorPrm   : register(c13);        // x = the share of the last frame kept, y = half a texel of the map, z = 1: multiply the record in, w = 1: the map holds rotors
float4 g_RotorFloor : register(c14);        // rgb = what a sun shadow leaves on this map

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    if (g_RotorPrm.z > 0.5f)
        return float4(1.0f - tex2Dlod(g_RotorRecord, float4(uv, 0.0f, 0.0f)).r * (1.0f - g_RotorFloor.rgb), 1.0f);

    float d = tex2Dlod(g_SceneDepth, float4(uv, 0.0f, 0.0f)).r;
    float n = g_Camera.x, f = g_Camera.y;
    float e = (n * f) / max(f - d * (f - n), 0.0001f);
    // The depth belongs to the point TAA's jitter moved to this pixel: its ray is the unshifted one.
    float2 s = (uv - g_Viewport.xy) / g_Viewport.zw - g_Jitter.xy;
    float4 P = float4((g_ViewPlane.x + s.x * g_ViewPlane.z) * e, (g_ViewPlane.y - s.y * g_ViewPlane.w) * e, -e, 1.0f);

    float4 sun   = mul(P, g_RotorSun);
    float2 mapUV = sun.xy * float2(0.5f, -0.5f) + 0.5f + g_RotorPrm.y;
    float2 rotor = tex2Dlod(g_RotorMap, float4(mapUV, 0.0f, 0.0f)).rg;
    rotor *= (mapUV.x == saturate(mapUV.x) && mapUV.y == saturate(mapUV.y)) ? g_RotorPrm.w : 0.0f;
    // Only what is well below the rotor: not the helicopter's own hull, not a cliff between it and the sun.
    float below = dot(P, g_RotorAlong) - rotor.g / max(rotor.r, 0.001f);
    float cover = rotor.r * smoothstep(8.0f, 16.0f, below);
    // Only what the sun reaches: in a shadow, or on a face turned away (0.35 there), a blade takes nothing.
    float shade = tex2Dlod(g_SunShade, float4(uv, 0.0f, 0.0f)).g;
    float lit   = saturate((shade - g_RotorFloor.g) / max(1.0f - g_RotorFloor.g, 0.001f));
    float now   = (d > 0.99999f) ? 0.0f : cover * saturate((lit - 0.35f) / 0.65f);

    float4 was  = mul(P, g_RotorWas);
    float2 wasS = (was.xy / was.w) * float2(0.5f, -0.5f) + 0.5f;
    float  known = (was.w > 0.0f && wasS.x == saturate(wasS.x) && wasS.y == saturate(wasS.y)) ? g_RotorPrm.x : 0.0f;
    float  last  = tex2Dlod(g_RotorRecord, float4(uv + (wasS - s) * g_Viewport.zw, 0.0f, 0.0f)).r;
    return float4(lerp(now, last, known), 0.0f, 0.0f, 1.0f);
}
