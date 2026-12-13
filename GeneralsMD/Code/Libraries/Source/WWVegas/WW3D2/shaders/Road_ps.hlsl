// Ronin @feature 12/12/2026 DX9: the roads' own shader (R3DRoads) - what the 2003 road passes drew (the road texture x the
// ground's light x the cloud shadows x the light map, blended by the texture's alpha), plus the road texture's relief map
// (<name>_NRM beside it) lit by the sun as the terrain's bumps are: ambient + sun x N.L over the flat road's own, bump x 3.5.
//
// Compile with: fxc /T ps_3_0 /Fo Road.pso Road_ps.hlsl

sampler2D roadMap   : register(s0);	// the road texture, WRAP
sampler2D cloudMap  : register(s1);	// the ground's cloud shadows, WRAP
sampler2D lightMap  : register(s2);	// the ground's light map (the 2003 "noise"), WRAP
sampler2D reliefMap : register(s3);	// the road's _NRM: rgb = normal (x = +u, image right; y = +v, image down; z up), WRAP

float4 g_noise  : register(c215);	// x = cloud scale per world unit, yz = cloud drift, w = light map scale per world unit
float4 g_flags  : register(c216);	// x = clouds on, y = light map on, z = a relief map bound
float4 g_sunDir : register(c217);	// xyz = towards the sun, world
float4 g_sunCol : register(c218);	// rgb = the terrain sun's diffuse
float4 g_ambCol : register(c219);	// rgb = the terrain ambient

// Ronin @feature 12/12/2026 DX9: the terrain's own bump gain (terrainpermaterial_ps TERRAIN_BUMP_GAIN): one rule for every _NRM.
static const float ROAD_BUMP_GAIN = 3.5f;

float4 main(float4 col : COLOR0, float2 uv : TEXCOORD0, float3 world : TEXCOORD1) : COLOR0
{
	float4 t = tex2D(roadMap, uv);
	float3 c = t.rgb * col.rgb;

	if (g_flags.z > 0.5f)
	{
		float3 nt = tex2D(reliefMap, uv).rgb * 2.0f - 1.0f;
		// the strip's frame from the screen derivatives, as TreadRelief_ps: T, B are the true u, v directions whichever way N
		// came out; only N is turned to face up (turning the whole normal turned the tilt: grooves showed as ridges).
		float3 dpx = ddx(world);
		float3 dpy = ddy(world);
		float2 dux = ddx(uv);
		float2 duy = ddy(uv);
		float3 N = normalize(cross(dpx, dpy));
		float3 dp2perp = cross(dpy, N);
		float3 dp1perp = cross(N, dpx);
		float3 T = dp2perp * dux.x + dp1perp * duy.x;
		float3 B = dp2perp * dux.y + dp1perp * duy.y;
		float invLen = rsqrt(max(max(dot(T, T), dot(B, B)), 1e-20f));
		N *= (N.z < 0.0f) ? -1.0f : 1.0f;
		float3 nb = normalize(float3(nt.xy * ROAD_BUMP_GAIN, nt.z));
		float3 n = normalize(T * (invLen * nb.x) + B * (invLen * nb.y) + N * nb.z);

		float3 L = g_sunDir.xyz;
		float sunI = dot(g_sunCol.rgb, float3(0.299f, 0.587f, 0.114f));
		float ambI = dot(g_ambCol.rgb, float3(0.299f, 0.587f, 0.114f));
		c *= (ambI + sunI * saturate(dot(n, L))) / max(ambI + sunI * saturate(dot(N, L)), 0.05f);
	}

	if (g_flags.x > 0.5f)
		c *= tex2D(cloudMap, world.xy * g_noise.x + g_noise.yz).rgb;
	if (g_flags.y > 0.5f)
		c *= tex2D(lightMap, world.xy * g_noise.w).rgb;

	return float4(saturate(c), t.a * col.a);
}
