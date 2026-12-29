// Ronin @feature 28/12/2026 DX12: Direct3D 9's fixed pipeline, which Direct3D 12 has not: transforms, lights, fog and texture coordinates
// in vs_main, the texture stages in ps_main. The constants are R3DDraw12.cpp's FixedVertex and FixedPixel.
// Built with STAGES 1, 2 or 4 or, for the ps.1.1 files in the game's archives, GAME; with and without TEST (alpha test) and CLIP (planes).
#include "Root12.hlsli"

#ifndef STAGES
#define STAGES 4
#endif

struct Light12
{
	float4	diffuse, specular, ambient;
	float4	position;		// in camera space; w = D3DLIGHTTYPE
	float4	direction;		// in camera space, away from the light; w = range
	float4	fade;			// the three attenuations; w = falloff
	float4	cone;			// cos(theta / 2), cos(phi / 2)
};

cbuffer FixedVertex : register(b0)
{
	row_major float4x4	g_World;
	row_major float4x4	g_WorldView;
	row_major float4x4	g_WorldViewProjection;		// transposed, as our own shaders get theirs
	row_major float4x4	g_NormalMatrix;
	row_major float4x4	g_TextureMatrix[8];
	uint4	g_Coordinate[8];		// source set, D3DTSS_TCI_* >> 16, values out (0 = no matrix), values in the vertex
	float4	g_Diffuse, g_Ambient, g_Specular, g_Emissive;		// the material; g_Emissive.w = power
	uint4	g_Source;				// D3DMCS_* of diffuse, specular, ambient, emissive
	uint4	g_Lighting;				// on, lights, normalize, local viewer
	uint4	g_Kind;					// screen coordinates, specular, fog mode, fog by range
	float4	g_SceneAmbient;
	float4	g_Fog;					// start, end, density
	float4	g_Window;				// screen coordinates to the clip space: scale, offset
	Light12	g_Light[8];
};

struct Vertex12
{
	float4	position : POSITION0;
	float3	normal : NORMAL0;
	float4	color0 : COLOR0;
	float4	color1 : COLOR1;
	float4	uv[8] : TEXCOORD0;
};

float4 sourceOf(uint source, float4 material, Vertex12 v)
{
	return source == 1 ? v.color0 : source == 2 ? v.color1 : material;
}

[RootSignature(ROOT12)]
void vs_main(Vertex12 v, out Between12 o
#ifdef CLIP
	, out float4 clip : SV_ClipDistance0
#endif
	)
{
	const float4 position = float4(v.position.xyz, 1.0);
	const float3 eye = mul(position, g_WorldView).xyz;
	float3 normal = mul(v.normal, (float3x3)g_NormalMatrix);
	if (g_Lighting.z != 0)
	{
		const float size = length(normal);
		normal = size > 0.0 ? normal / size : 0.0;
	}
	const float3 toEye = normalize(-eye);

	if (g_Kind.x != 0)
	{
		const float w = v.position.w != 0.0 ? 1.0 / v.position.w : 1.0;
		o.position = float4((v.position.xy * g_Window.xy + g_Window.zw) * w, v.position.z * w, w);
	}
	else
	{
		// The same four products as in our own shaders: a second pass over the same ground must land on the very same depth
		o.position = float4(dot(position, g_WorldViewProjection[0]), dot(position, g_WorldViewProjection[1]), dot(position, g_WorldViewProjection[2]), dot(position, g_WorldViewProjection[3]));
	}
#ifdef CLIP
	{
		const float4 world = mul(position, g_World);
		[unroll] for (uint i = 0; i < 4; ++i)
		{
			clip[i] = i < g_ClipPlanes ? dot(world, g_ClipPlane[i]) : 1.0;
		}
	}
#endif

	o.color0 = v.color0;
	o.color1 = v.color1;
	if (g_Lighting.x != 0 && g_Kind.x == 0)
	{
		float3 diffuse = 0.0, ambient = g_SceneAmbient.rgb, specular = 0.0;
		for (uint i = 0; i < g_Lighting.y; ++i)
		{
			const Light12 light = g_Light[i];
			float3 toLight = -light.direction.xyz;
			float amount = 1.0;
			if (light.position.w != 3.0)
			{
				const float3 way = light.position.xyz - eye;
				const float distance = length(way);
				toLight = distance > 0.0 ? way / distance : 0.0;
				amount = distance <= light.direction.w ? 1.0 / max(dot(light.fade.xyz, float3(1.0, distance, distance * distance)), 1e-12) : 0.0;
				if (light.position.w == 2.0)
				{
					const float rho = dot(-toLight, light.direction.xyz);
					amount *= rho > light.cone.x ? 1.0 : rho <= light.cone.y ? 0.0 : pow(saturate((rho - light.cone.y) / max(light.cone.x - light.cone.y, 1e-6)), light.fade.w);
				}
			}
			const float facing = dot(normal, toLight);
			ambient += light.ambient.rgb * amount;
			diffuse += light.diffuse.rgb * (max(facing, 0.0) * amount);
			if (g_Kind.y != 0 && facing > 0.0)
			{
				const float3 middle = normalize(toLight + (g_Lighting.w != 0 ? toEye : float3(0.0, 0.0, -1.0)));
				const float shine = dot(normal, middle);
				specular += shine > 0.0 ? light.specular.rgb * (pow(max(shine, 0.0), max(g_Emissive.w, 1e-4)) * amount) : 0.0;
			}
		}
		const float4 ofDiffuse = sourceOf(g_Source.x, g_Diffuse, v);
		o.color0 = saturate(float4(sourceOf(g_Source.w, float4(g_Emissive.rgb, 0.0), v).rgb + sourceOf(g_Source.z, g_Ambient, v).rgb * ambient + ofDiffuse.rgb * diffuse, ofDiffuse.a));
		o.color1 = saturate(float4(sourceOf(g_Source.y, g_Specular, v).rgb * specular, 0.0));
	}

	const float depth = g_Kind.w != 0 ? length(eye) : abs(eye.z);
	float fog = v.color1.a;		// without a mode it comes with the vertex
	if (g_Kind.x == 0)
	{
		fog = g_Kind.z == 3 ? (g_Fog.y - depth) / (g_Fog.y - g_Fog.x) : g_Kind.z == 1 ? exp(-depth * g_Fog.z) : g_Kind.z == 2 ? exp(-depth * g_Fog.z * depth * g_Fog.z) : fog;
	}
	o.fog = fog;		// cut to 0..1 at each pixel, as the card does with Direct3D 9

	const float3 bounced = reflect(-toEye, normal);
	float4 uv[8];
	[unroll] for (uint s = 0; s < 8; ++s)
	{
		const uint4 how = g_Coordinate[s];
		float4 from = v.uv[how.x & 7];
		uint values = how.w;
		if (how.y != 0)
		{
			const float edge = 2.0 * sqrt(max(dot(bounced + float3(0.0, 0.0, -1.0), bounced + float3(0.0, 0.0, -1.0)), 1e-12));
			from = how.y == 1 ? float4(normal, 1.0) : how.y == 2 ? float4(eye, 1.0) : how.y == 3 ? float4(bounced, 1.0) : float4(bounced.xy / edge + 0.5, 0.0, 1.0);
			values = 3;
		}
		if (how.z != 0)
		{
			from = values == 1 ? float4(from.x, 1.0, 0.0, 0.0) : values == 2 ? float4(from.xy, 1.0, 0.0) : values == 3 ? float4(from.xyz, 1.0) : from;
			from = mul(from, g_TextureMatrix[s]);
		}
		uv[s] = from;
	}
	o.uv0 = uv[0]; o.uv1 = uv[1]; o.uv2 = uv[2]; o.uv3 = uv[3]; o.uv4 = uv[4]; o.uv5 = uv[5]; o.uv6 = uv[6]; o.uv7 = uv[7];
	o.uv8 = o.uv9 = 0.0;
}

// ---- the texture stages

struct Stage12
{
	uint4	color;			// D3DTOP_*, then D3DTA_* 1, 2, 0
	uint4	alpha;
	uint4	more;			// 1 = the result goes to the spare register; the projected value (0 none, 3 or 4)
	float4	constant;
	float4	bump;			// D3DTSS_BUMPENVMAT00, 01, 10, 11
	float4	bumpLight;		// scale, offset
};

cbuffer FixedPixel : register(b0)
{
	uint4	g_Pixel;		// stages, specular, fog, a bit for each missing texture
	float4	g_Factor;
	float4	g_FogColor;
	Stage12	g_Stage[8];
};
Texture2D		g_Texture[8] : register(t0);
SamplerState	g_Sampler[8] : register(s0);

struct Registers12
{
	float4	diffuse, specular, current, spare, texel, constant;
};

float4 argument(uint which, Registers12 r)
{
	float4 value = r.current;
	[flatten] switch (which & 15)
	{
		case 0: value = r.diffuse; break;
		case 2: value = r.texel; break;
		case 3: value = g_Factor; break;
		case 4: value = r.specular; break;
		case 5: value = r.spare; break;
		case 6: value = r.constant; break;
	}
	value = (which & 16) != 0 ? 1.0 - value : value;
	return (which & 32) != 0 ? value.aaaa : value;
}

// one operation for the colour or, with all three as their alpha, for the alpha
float3 combine(uint operation, float4 a, float4 b, float4 c, Registers12 r)
{
	float3 result = a.rgb;
	[branch] switch (operation)
	{
		case 2: result = a.rgb; break;
		case 3: result = b.rgb; break;
		case 4: result = a.rgb * b.rgb; break;
		case 5: result = a.rgb * b.rgb * 2.0; break;
		case 6: result = a.rgb * b.rgb * 4.0; break;
		case 7: result = a.rgb + b.rgb; break;
		case 8: result = a.rgb + b.rgb - 0.5; break;
		case 9: result = (a.rgb + b.rgb - 0.5) * 2.0; break;
		case 10: result = a.rgb - b.rgb; break;
		case 11: result = a.rgb + b.rgb - a.rgb * b.rgb; break;
		case 12: result = lerp(b.rgb, a.rgb, r.diffuse.a); break;
		case 13: result = lerp(b.rgb, a.rgb, r.texel.a); break;
		case 14: result = lerp(b.rgb, a.rgb, g_Factor.a); break;
		case 15: result = a.rgb + b.rgb * (1.0 - r.texel.a); break;
		case 16: result = lerp(b.rgb, a.rgb, r.current.a); break;
		case 18: result = a.rgb + a.a * b.rgb; break;
		case 19: result = a.rgb * b.rgb + a.a; break;
		case 20: result = (1.0 - a.a) * b.rgb + a.rgb; break;
		case 21: result = (1.0 - a.rgb) * b.rgb + a.a; break;
		case 24: result = saturate(4.0 * dot(a.rgb - 0.5, b.rgb - 0.5)); break;
		case 25: result = c.rgb + a.rgb * b.rgb; break;
		case 26: result = lerp(b.rgb, a.rgb, c.rgb); break;
	}
	return saturate(result);
}

[RootSignature(ROOT12)]
float4 ps_main(Between12 i) : SV_Target
{
	const float4 coordinates[8] = { i.uv0, i.uv1, i.uv2, i.uv3, i.uv4, i.uv5, i.uv6, i.uv7 };
#ifdef GAME
	// GAME = the textures one of the game's own ps.1.1 files multiplies; 16 = the first two are blended by the vertex alpha. A missing
	// texture is white here, black in the later shader versions.
	const float4 light = saturate(i.color0);
	float4 all = light, texel[4];
	[unroll] for (uint t = 0; t < 4; ++t)
	{
		const float2 uv = coordinates[t].xy;
		texel[t] = ((GAME & ~g_Pixel.w) >> t) & 1 ? g_Texture[t].Sample(g_Sampler[t], g_Stage[t].more.y == 3 ? uv / coordinates[t].z : g_Stage[t].more.y == 4 ? uv / coordinates[t].w : uv) : 1.0;
	}
	all *= (GAME & 16) ? lerp(texel[0], texel[1], light.a) : texel[0] * texel[1];
	all *= texel[2] * texel[3];
#ifdef TEST
	if (alphaFails12(all.a))
	{
		discard;
	}
#endif
	return float4(g_Pixel.z != 0 ? lerp(g_FogColor.rgb, all.rgb, saturate(i.fog.x)) : all.rgb, all.a);
#else
	Registers12 r;
	r.diffuse = saturate(i.color0);
	r.specular = saturate(i.color1);
	r.current = r.diffuse;
	r.spare = 0.0;
	float2 bumped = 0.0;
	float shine = 1.0;
	[unroll] for (uint n = 0; n < STAGES; ++n)
	{
		if (n < g_Pixel.x)
		{
			const Stage12 stage = g_Stage[n];
			float2 uv = coordinates[n].xy;
			uv = stage.more.y == 3 ? uv / coordinates[n].z : stage.more.y == 4 ? uv / coordinates[n].w : uv;
			r.texel = g_Texture[n].Sample(g_Sampler[n], uv + bumped);
			r.texel.rgb *= shine;
			r.constant = stage.constant;
			bumped = 0.0;
			shine = 1.0;
			[branch] if (stage.color.x == 22 || stage.color.x == 23)
			{
				bumped = float2(dot(r.texel.rg, stage.bump.xz), dot(r.texel.rg, stage.bump.yw));
				shine = stage.color.x == 23 ? saturate(r.texel.b * stage.bumpLight.x + stage.bumpLight.y) : 1.0;
			}
			else
			{
				const float4 a = argument(stage.color.y, r), b = argument(stage.color.z, r), c = argument(stage.color.w, r);
				const float4 d = argument(stage.alpha.y, r).aaaa, e = argument(stage.alpha.z, r).aaaa, f = argument(stage.alpha.w, r).aaaa;
				float4 result;
				result.rgb = combine(stage.color.x, a, b, c, r);
				result.a = stage.color.x == 24 ? result.r : stage.alpha.x == 1 ? r.current.a : combine(stage.alpha.x, d, e, f, r).r;
				if (stage.more.x != 0)
				{
					r.spare = result;
				}
				else
				{
					r.current = result;
				}
			}
		}
	}
#ifdef TEST
	if (alphaFails12(r.current.a))
	{
		discard;
	}
#endif
	float3 color = r.current.rgb + (g_Pixel.y != 0 ? r.specular.rgb : 0.0);
	color = g_Pixel.z != 0 ? lerp(g_FogColor.rgb, saturate(color), saturate(i.fog.x)) : saturate(color);
	return float4(color, r.current.a);
#endif
}
