/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the heat shimmer - quads that bend the picture behind them.
*/

// Ronin @feature 27/12/2026 DX9: the heat shimmer (docs/PassLayer_Design.md). See R3DHeat.h.
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/shader.h"
#include "WW3D2/dx8fvf.h"
#include "WW3D2/sortingrenderer.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DHeat.h"
#include <math.h>
#include <vector>

static R3DPass::Program		*s_program = NULL;
static R3DPass::Uniform		*s_uProjection = NULL;
static R3DPass::Uniform		*s_uParams = NULL;
static R3DPass::Uniform		*s_uTexClamp = NULL;
static R3DPass::Texture		*s_noise = NULL;
static R3DPass::Texture		*s_frame = NULL;	// the picture behind the shimmer

enum { NOISE_SIZE = 256, DRAW_QUADS = 500 };		// quads a draw
static UnsignedShort		s_index[DRAW_QUADS * 12];
static VertexFormatXYZDUV2	s_vertex[DRAW_QUADS * 5];

static const R3DPass::State HEAT_STATE = {
	TRUE, R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_INV_SRC_ALPHA,
	TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_CW, R3DPass::WRITE_RGB };
static const R3DPass::Sampler FRAME_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler NOISE_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_WRAP };

// @feature Ronin 03/03/2026: Perlin noise made at startup, no file. Red bends sideways, green up and down.
// @tweak Ronin 06/03/2026: one low octave: smooth broad gradients; a second, finer one looked like TV static.
static void fillNoise(void)
{
	// Permutation table with fixed seed for deterministic results
	UnsignedByte perm[512];
	for (Int i = 0; i < 256; i++)
		perm[i] = (UnsignedByte)i;
	UnsignedInt seed = 0xDEADBEEF;
	for (Int i = 255; i > 0; i--)
	{
		seed = seed * 1664525u + 1013904223u;
		const Int j = (seed >> 16) % (i + 1);
		const UnsignedByte tmp = perm[i];
		perm[i] = perm[j];
		perm[j] = tmp;
	}
	for (Int i = 0; i < 256; i++)
		perm[256 + i] = perm[i];

	auto fade = [](float t) -> float { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
	auto lerp = [](float a, float b, float t) -> float { return a + t * (b - a); };
	auto grad = [](Int hash, float x, float y) -> float {
		const Int h = hash & 3;
		const float u = (h < 2) ? x : y;
		const float v = (h < 2) ? y : x;
		return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
		};
	auto perlin2D = [&](float x, float y) -> float {
		const Int xi = ((Int)floorf(x)) & 255;
		const Int yi = ((Int)floorf(y)) & 255;
		const float xf = x - floorf(x);
		const float yf = y - floorf(y);
		const float u = fade(xf);
		const float v = fade(yf);
		const Int aa = perm[perm[xi] + yi];
		const Int ab = perm[perm[xi] + yi + 1];
		const Int ba = perm[perm[xi + 1] + yi];
		const Int bb = perm[perm[xi + 1] + yi + 1];
		return lerp(
			lerp(grad(aa, xf, yf), grad(ba, xf - 1.0f, yf), u),
			lerp(grad(ab, xf, yf - 1.0f), grad(bb, xf - 1.0f, yf - 1.0f), u),
			v);
		};
	auto toByte = [](float n) -> UnsignedInt {
		const Int v = (Int)((n * 0.5f + 0.5f) * 255.0f);
		return (UnsignedInt)((v < 0) ? 0 : ((v > 255) ? 255 : v));
		};

	const float scale = 2.0f;
	std::vector<UnsignedInt> argb(NOISE_SIZE * NOISE_SIZE);
	for (Int y = 0; y < NOISE_SIZE; y++)
		for (Int x = 0; x < NOISE_SIZE; x++)
		{
			const float fx = (float)x / (float)NOISE_SIZE;
			const float fy = (float)y / (float)NOISE_SIZE;
			const UnsignedInt r = toByte(perlin2D(fx * scale, fy * scale));
			const UnsignedInt g = toByte(perlin2D(fx * scale + 37.0f, fy * scale + 17.0f));
			argb[y * NOISE_SIZE + x] = 0xFF000000 | (r << 16) | (g << 8) | g;
		}
	R3DPass::fillTexture(s_noise, NOISE_SIZE, NOISE_SIZE, &argb[0]);
}

void R3DHeat::acquireResources(void)
{
	if (s_program != NULL)
		return;
	s_program     = R3DPass::loadProgram("shaders\\distortion_vs.vso", "shaders\\distortion.pso", R3DPass::LAYOUT_XYZ_COLOR_UV2);
	s_uProjection = R3DPass::createUniform("g_Projection", R3DPass::UNIFORM_MAT4, 1);
	s_uParams     = R3DPass::createUniform("g_Params", R3DPass::UNIFORM_VEC4, 1);
	s_uTexClamp   = R3DPass::createUniform("g_TexClamp", R3DPass::UNIFORM_VEC4, 1);
	if (s_program == NULL)
		return;
	fillNoise();

	//quad of 4 triangles:
	//	0-----3
	//  |\   /|
	//  |  4  |
	//	|/   \|
	//  1-----2
	static const Int CORNER[12] = { 0, 4, 3, 3, 4, 2, 2, 4, 1, 1, 4, 0 };
	for (Int q = 0; q < DRAW_QUADS; ++q)
		for (Int k = 0; k < 12; ++k)
			s_index[q * 12 + k] = (UnsignedShort)(q * 5 + CORNER[k]);
}

void R3DHeat::releaseResources(void)
{
	R3DPass::freeProgram(s_program);
	R3DPass::freeTexture(s_noise);
	R3DPass::freeTexture(s_frame);
}

// @tweak Ronin 06/03/2026: the corners at a quarter of the middle's alpha, for a gentle edge.
static void putQuad(VertexFormatXYZDUV2 *v, const Smudge &smudge, float scrollU, float scrollV)
{
	const UnsignedInt middle = ((UnsignedInt)(Int)(smudge.m_opacity * 255.0f) << 24) | 0x00ffffff;
	UnsignedInt corner = (UnsignedInt)(smudge.m_opacity * 255.0f * 0.25f);
	if (corner > 255) corner = 255;
	corner = (corner << 24) | 0x00ffffff;
	for (Int i = 0; i < 5; ++i)
	{
		const Smudge::smudgeVertex &s = smudge.m_verts[i];
		v[i].x = s.pos.X;
		v[i].y = s.pos.Y;
		v[i].z = s.pos.Z;
		v[i].diffuse = (i == 4) ? middle : corner;
		v[i].u1 = s.uv.X;
		v[i].v1 = s.uv.Y;
		// @tweak Ronin 06/03/2026: a small part of the noise a quad: a smooth gradient, not its pattern.
		v[i].u2 = s.uv.X * 0.3f + scrollU;
		v[i].v2 = s.uv.Y * 0.3f + scrollV;
	}
}

void R3DHeat::draw(const SmudgeSetDeque &sets, Int count, Real clampU, Real clampV)
{
	if (count <= 0 || s_program == NULL || s_noise == NULL || ShaderClass::Is_Backface_Culling_Inverted())	// not in a mirror
		return;

	// Ronin @bugfix 27/12/2026 DX9: the smoke and fire waiting in the sorter are drawn first, so the copy holds them.
	SortingRendererClass::Flush();
	if (!R3DPass::copyFrame(s_frame))
		return;

	// @tweak Ronin 06/03/2026: hot air drifts up slowly.
	const float timeSeconds = WW3D::Get_Logic_Frame_Time_Seconds();
	static float s_scrollU = 0.0f, s_scrollV = 0.0f;
	s_scrollU += 0.005f * timeSeconds;
	s_scrollV += 0.008f * timeSeconds;
	s_scrollU -= (Int)s_scrollU;
	s_scrollV -= (Int)s_scrollV;

	float projection[16];
	R3DPass::projection(projection);
	if (!R3DPass::begin())
		return;
	R3DPass::setProgram(s_program);
	R3DPass::setState(HEAT_STATE);
	R3DPass::setSampler(0, FRAME_SAMPLER);
	R3DPass::setSampler(1, NOISE_SAMPLER);
	R3DPass::setTexture(0, s_frame);
	R3DPass::setTexture(1, s_noise);
	// @tweak Ronin 06/03/2026: 0.010 = about 6 pixels at most in the middle at 1080p, 2 at the corners.
	const float params[4] = { 0.010f, 0.0f, 0.0f, 0.0f };
	const float texClamp[4] = { clampU, clampV, 0.0f, 0.0f };
	R3DPass::setUniform(s_uProjection, projection, 1);
	R3DPass::setUniform(s_uParams, params, 1);
	R3DPass::setUniform(s_uTexClamp, texClamp, 1);

	Int quads = 0;
	for (SmudgeSetDeque::const_iterator set = sets.begin(); set != sets.end(); ++set)
	{
		const SmudgeDeque &list = (*set)->getUsedSmudgeList();
		for (SmudgeDeque::const_iterator it = list.begin(); it != list.end(); ++it)
		{
			if (!(*it)->m_draw)
				continue;
			putQuad(&s_vertex[quads * 5], **it, s_scrollU, s_scrollV);
			if (++quads == DRAW_QUADS)
			{
				R3DPass::drawIndexedUP(R3DPass::PRIM_TRIANGLE_LIST, quads * 5, quads * 4, s_index, s_vertex, sizeof(VertexFormatXYZDUV2));
				quads = 0;
			}
		}
	}
	if (quads > 0)
		R3DPass::drawIndexedUP(R3DPass::PRIM_TRIANGLE_LIST, quads * 5, quads * 4, s_index, s_vertex, sizeof(VertexFormatXYZDUV2));
	R3DPass::end();
}
