// Ronin @feature 12/12/2026 DX9: the roads' own shader (R3DRoads) - what the 2003 road passes drew (the road texture x the
// ground's light x the cloud shadows x the light map, blended by the texture's alpha), plus the road texture's relief map
// (<name>_NRM beside it) lit by the sun as the terrain's bumps are: ambient + sun x N.L over the flat road's own, bump x 3.5.
//
// Compile with: fxc /T ps_3_0 /Fo Road.pso Road_ps.hlsl

sampler2D roadMap   : register(s0);	// the road texture, WRAP
sampler2D cloudMap  : register(s1);	// the ground's cloud shadows, WRAP
sampler2D lightMap  : register(s2);	// the ground's light map (the 2003 "noise"), WRAP
sampler2D reliefMap : register(s3);	// the road's _NRM: rgb = normal (x = +u, image right; y = +v, image down; z up), a = height, WRAP

float4 g_noise  : register(c215);	// x = cloud scale per world unit, yz = cloud drift, w = light map scale per world unit
float4 g_flags  : register(c216);	// x = clouds on, y = light map on, z = a relief map bound, w = v per u on a straight (R3DRoads)
float4 g_sunDir : register(c217);	// xyz = towards the sun, world
float4 g_sunCol : register(c218);	// rgb = the terrain sun's diffuse
float4 g_ambCol : register(c219);	// rgb = the terrain ambient
// Ronin @feature 13/12/2026 DX9: POM - x = the relief's full height (alpha 1) as a share of the texture's width (R3DRoads),
// y / z = fade start / end (world units, the terrain's), w = on (UseTerrainPOM); c221 xyz = the camera, world.
float4 g_pom    : register(c220);
float4 g_eye    : register(c221);
float4 g_frames : register(c223);	// Ronin @bugfix 13/12/2026 DX9: x = the vertices' across directions bound (R3DRoads stream 1)

// Ronin @feature 12/12/2026 DX9: the terrain's own bump gain (terrainpermaterial_ps TERRAIN_BUMP_GAIN): one rule for every _NRM.
static const float ROAD_BUMP_GAIN = 3.5f;

float4 main(float4 col : COLOR0, float2 uv : TEXCOORD0, float3 world : TEXCOORD1, float2 frameIn : TEXCOORD2) : COLOR0
{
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
	// Ronin @bugfix 13/12/2026 DX9: directions only, u = v turned in the plane - a bend's two triangles stretch u apart (up to
	// 21x), so |T| broke POM and the bump into steps; v spans the width evenly. vDense = v per u on a straight (rails overlay 8).
	float3 dirV = normalize(B + 1e-20f);
	float3 dirU = normalize(cross(N, dirV));
	dirU *= (dot(dirU, T) < 0.0f) ? -1.0f : 1.0f;
	float vDense = max(g_flags.w, 1.0f);
	N *= (N.z < 0.0f) ? -1.0f : 1.0f;

	// Ronin @feature 13/12/2026 DX9: POM with the road's mesh as the ground (alpha 0) - the ray enters at the relief's top (alpha
	// 1) toward the camera and comes down, so ballast, sleepers and rails stand up out of the road and its edges stay on the terrain.
	float2 uvP = uv;
	if (g_pom.w > 0.5f && g_flags.z > 0.5f)
	{
		float3 V = world - g_eye.xyz;
		float dist = length(V);
		V /= max(dist, 1e-4f);
		float vz = -V.z;
		float fade = saturate((g_pom.z - dist) / max(g_pom.z - g_pom.y, 1.0f));
		if (fade > 0.001f && vz > 0.1f)
		{
			// Ronin @bugfix 13/12/2026 DX9: in plan, relief standing up - a road's uv is laid by x, y (W3DRoadBuffer), so the
			// plan gradients hold across a piece; each triangle's own tilt (N) stepped the rails where the ground bends.
			float det = dpx.x * dpy.y - dpx.y * dpy.x;
			det = (det < 0.0f) ? min(det, -1e-12f) : max(det, 1e-12f);
			float2 gUp = float2(dpy.y * dux.x - dpx.y * duy.x, dpx.x * duy.x - dpy.x * dux.x) / det;
			float2 gVp = float2(dpy.y * dux.y - dpx.y * duy.y, dpx.x * duy.y - dpy.x * dux.y) / det;
			float2 dirVp = normalize(gVp + 1e-20f);
			// Ronin @bugfix 13/12/2026 DX9: the vertices' across direction, turning smoothly round a bend (the triangle's own turns
			// per 5-degree piece: the rails stepped); signed by the triangle's.
			float frl = dot(frameIn, frameIn);
			if (g_frames.x > 0.5f && frl > 0.25f)
				dirVp = frameIn * (rsqrt(frl) * ((dot(frameIn, gVp) < 0.0f) ? -1.0f : 1.0f));
			float2 dirUp = float2(-dirVp.y, dirVp.x);
			dirUp *= (dot(dirUp, gUp) < 0.0f) ? -1.0f : 1.0f;
			// uv run from the top down to the ground: the relief's height in u (g_pom.x), v as dense as g_flags.w says
			float2 full = float2(dot(dirUp, V.xy), dot(dirVp, V.xy) * vDense) * (g_pom.x / vz) * fade;

			const int kSteps = 16;
			float2 stepUV = full / kSteps;
			float2 prevUV = uv - full, currUV = uv - full;
			float prevRay = 1.0f, currRay = 1.0f;
			float h = tex2Dgrad(reliefMap, currUV, dux, duy).a;
			bool searching = true;
			[loop]
			for (int i = 0; i < kSteps; ++i)
			{
				if (searching)
				{
					if (h >= currRay)
						searching = false;
					else
					{
						prevUV = currUV; prevRay = currRay;
						currUV += stepUV; currRay -= 1.0f / kSteps;
						h = tex2Dgrad(reliefMap, currUV, dux, duy).a;
					}
				}
			}
			[loop]
			for (int j = 0; j < 4; ++j)
			{
				float2 midUV = 0.5f * (prevUV + currUV);
				float midRay = 0.5f * (prevRay + currRay);
				float midH = tex2Dgrad(reliefMap, midUV, dux, duy).a;
				if (midH < midRay) { prevUV = midUV; prevRay = midRay; }
				else { currUV = midUV; currRay = midRay; }
			}
			uvP = currUV;
		}
	}

	float4 t = tex2Dgrad(roadMap, uvP, dux, duy);
	float3 c = t.rgb * col.rgb;

	if (g_flags.z > 0.5f)
	{
		float3 nt = tex2Dgrad(reliefMap, uvP, dux, duy).rgb * 2.0f - 1.0f;
		float3 nb = normalize(float3(nt.xy * ROAD_BUMP_GAIN, nt.z));
		float3 n = normalize(dirU * (nb.x / vDense) + dirV * nb.y + N * nb.z);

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
