// Ronin @feature 01/01/2027 DX9: dust along the ground (R3DDust). A cloud is an ellipsoid; the line of sight is handed on in the cloud's own
// space, where it is a ball of radius 1.
// Compile with: fxc /T vs_3_0 /Fo RotorDust.vso RotorDust_vs.hlsl

float4x4 g_ViewProj : register(c248);	// TRANSPOSED on upload
float4   g_Eye      : register(c252);	// the camera's place

struct VS_IN
{
	float3 pos    : POSITION;
	float4 col    : COLOR0;
	float4 middle : TEXCOORD0;		// xyz the cloud's middle, w the turn of its picture
	float4 along  : TEXCOORD1;		// xyz its way / half length, w its half height
	float4 across : TEXCOORD2;		// xyz sideways / half width, w which picture (0..3) + its age (0..0.99)
};

struct VS_OUT
{
	float4 pos    : POSITION;
	float4 col    : COLOR0;
	float3 ray    : TEXCOORD0;		// in the cloud's space: from the eye to this corner's depth
	float3 from   : TEXCOORD1;		// the eye
	float3 clip   : TEXCOORD2;		// xy place on the screen x w, z = w, the depth of this point
	float4 turn   : TEXCOORD3;		// xy cos and sin of the turn, zw picture and age
	float3 up     : TEXCOORD4;		// the cloud's up / half height, in the world
	float3 along  : TEXCOORD5;
	float3 across : TEXCOORD6;
};

VS_OUT main(VS_IN i)
{
	VS_OUT o;
	o.pos = mul(float4(i.pos, 1.0f), g_ViewProj);
	float3 up   = normalize(cross(i.along.xyz, i.across.xyz)) / i.along.w;
	float3 from = g_Eye.xyz - i.middle.xyz;
	float3 ray  = i.pos - g_Eye.xyz;
	o.from   = float3(dot(from, i.along.xyz), dot(from, i.across.xyz), dot(from, up));
	o.ray    = float3(dot(ray, i.along.xyz), dot(ray, i.across.xyz), dot(ray, up));
	o.clip   = o.pos.xyw;
	o.col    = i.col;
	sincos(i.middle.w, o.turn.y, o.turn.x);
	o.turn.z = floor(i.across.w);
	o.turn.w = frac(i.across.w);
	o.up     = normalize(up);
	o.along  = normalize(i.along.xyz);
	o.across = normalize(i.across.xyz);
	return o;
}
