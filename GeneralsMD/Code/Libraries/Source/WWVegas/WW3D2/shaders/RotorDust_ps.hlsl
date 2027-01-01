// Ronin @feature 01/01/2027 DX9: dust along the ground (R3DDust): how much of the cloud the line of sight goes through before it meets the
// scene. Nothing is ever cut: where the cloud enters the ground there is less and less of it.
// Compile with: fxc /T ps_3_0 /Fo RotorDust.pso RotorDust_ps.hlsl

sampler2D g_SceneDepth : register(s0);	// POINT, CLAMP
sampler2D g_Smoke      : register(s1);	// four smoke pictures, 2 x 2
float4 g_Depth    : register(c0);		// x camera near, y far
float4 g_Screen   : register(c1);		// xy and zw: a place on the screen -> the depth's uv
float4 g_Sun      : register(c2);		// xyz towards the sun
float4 g_SunColor : register(c3);
float4 g_Ambient  : register(c4);

struct PS_IN
{
	float4 col    : COLOR0;
	float3 ray    : TEXCOORD0;
	float3 from   : TEXCOORD1;
	float3 clip   : TEXCOORD2;
	float4 turn   : TEXCOORD3;
	float3 up     : TEXCOORD4;
	float3 along  : TEXCOORD5;
	float3 across : TEXCOORD6;
};

float4 main(PS_IN i) : COLOR0
{
	// The ball and the line: where it enters, where it leaves, in steps of `ray`.
	float  dd = dot(i.ray, i.ray);
	float  tm = -dot(i.from, i.ray) / dd;
	float3 m  = i.from + i.ray * tm;			// the line's nearest point to the middle
	float  k  = 1.0f - dot(m, m);
	clip(k - 0.001f);
	float  len  = sqrt(dd);
	float  reach = sqrt(k);

	// The scene stops the line.
	float2 uv = i.clip.xy / i.clip.z * g_Screen.xy + g_Screen.zw;
	float  d  = tex2Dlod(g_SceneDepth, float4(uv, 0.0f, 0.0f)).r;
	float  e  = (g_Depth.x * g_Depth.y) / max(g_Depth.y - d * (g_Depth.y - g_Depth.x), 0.0001f);
	float  s1 = min(reach, (e / i.clip.z - tm) * len);
	float  s0 = -reach;
	clip(s1 - s0 - 0.001f);

	// The dust thins out from the middle as 1 - r squared; its sum along the line, 1 = through the whole middle.
	float  sum = (k * (s1 - s0) - (s1 * s1 * s1 - s0 * s0 * s0) / 3.0f) * 0.75f;

	// The smoke's picture, as seen from the eye on the ball, turned.
	float3 to = -normalize(i.from);
	float3 e1 = normalize(cross(float3(0.0f, 0.0f, 1.0f), to) + float3(0.0001f, 0.0f, 0.0f));
	float3 e2 = cross(to, e1);
	float2 q  = float2(dot(m, e1), -dot(m, e2));
	q = float2(q.x * i.turn.x - q.y * i.turn.y, q.x * i.turn.y + q.y * i.turn.x);
	float  pic  = floor(i.turn.z + 0.5f);		// whole again: between the corners it is off by a hair
	float2 cell = float2(fmod(pic, 2.0f), floor(pic * 0.5f));
	float4 smoke = tex2D(g_Smoke, (saturate(q * 0.5f + 0.5f) * 0.96f + 0.02f + cell) * 0.5f);

	// Finer wisps along the ring, running outward through the cloud: the same pictures, long across its way and narrow along it.
	float age  = i.turn.w;
	float2 run = float2(m.x * 0.70f - age * 0.9f, m.y * 0.35f) + i.turn.xy * 1.7f + pic * 0.37f;
	float2 runs = run * 2.3f + 0.41f;
	run  = abs(frac(run) * 2.0f - 1.0f) * 0.62f + 0.19f;
	runs = abs(frac(runs) * 2.0f - 1.0f) * 0.62f + 0.19f;
	float2 other = float2(cell.y, 1.0f - cell.x);
	float  fine = tex2D(g_Smoke, (run + other) * 0.5f).a * 0.65f + tex2D(g_Smoke, (runs + other.yx) * 0.5f).a * 0.35f;

	// It breaks up as it ages: the thin parts of the picture go first.
	float body = smoke.a * (0.235f + 1.615f * fine);
	body = saturate((body - age * 0.30f) / (1.0f - age * 0.30f));
	float a = i.col.a * saturate(1.0f - exp(-3.0f * sum * body));

	// Lit by the sun like a ball, softly; the picture's own shading on top.
	float3 p = m + normalize(i.ray) * s0;
	float3 n = normalize(i.along * p.x + i.across * p.y + i.up * (p.z + 0.35f));
	float  lit = saturate(dot(n, g_Sun.xyz) * 0.6f + 0.4f);
	float3 light = g_Ambient.rgb + g_SunColor.rgb * lit;
	return float4(i.col.rgb * light * (0.55f + 0.6f * smoke.g), a);
}
