/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: pictures laid on the ground - ability rings, target and selection marks, blob shadows.
*/

// Ronin @feature 27/12/2026 DX9: pictures laid on the ground (docs/PassLayer_Design.md). See R3DDecals.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WW3D2/shader.h"
#include "WW3D2/texture.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DDecals.h"

static R3DPass::Program		*s_program = NULL;
static R3DPass::Uniform		*s_uViewProj = NULL;
static R3DDecals::Vertex	s_vertices[R3DDecals::MAX_VERTICES];
static UnsignedShort		s_indices[R3DDecals::MAX_INDICES];

// Over the ground, under what stands on it: depth tested, never written; colour only, not alpha. By R3DDecals::Kind.
static const R3DPass::State DECAL_STATE[3] = {
	{ TRUE, R3DPass::BLEND_ZERO, R3DPass::BLEND_SRC_COLOR,
	  TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_CW, R3DPass::WRITE_RGB },
	{ TRUE, R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_INV_SRC_ALPHA,
	  TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_CW, R3DPass::WRITE_RGB },
	{ TRUE, R3DPass::BLEND_ONE, R3DPass::BLEND_ONE,
	  TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_CW, R3DPass::WRITE_RGB } };

void R3DDecals::acquireResources(void)
{
	if (s_program != NULL)
		return;
	s_program   = R3DPass::loadProgram("shaders\\GroundDecal.vso", "shaders\\GroundDecal.pso", D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
	s_uViewProj = R3DPass::createUniform("g_ViewProj", R3DPass::UNIFORM_MAT4, 1);
}

void R3DDecals::releaseResources(void)
{
	R3DPass::freeProgram(s_program);
}

R3DDecals::Vertex *R3DDecals::vertices(void)
{
	return s_vertices;
}

UnsignedShort *R3DDecals::indices(void)
{
	return s_indices;
}

void R3DDecals::draw(TextureClass *texture, Kind kind, Int vertexCount, Int triangles)
{
	if (s_program == NULL || texture == NULL || vertexCount <= 0 || triangles <= 0)
		return;
	float viewProj[16];
	R3DPass::viewProjection(viewProj);
	IDirect3DTexture9 *picture = R3DPass::stockTexture(texture);
	if (!R3DPass::begin())
		return;
	R3DPass::State state = DECAL_STATE[kind];
	if (ShaderClass::Is_Backface_Culling_Inverted())		// the water mirror
		state.cull = R3DPass::CULL_CCW;
	R3DPass::setProgram(s_program);
	R3DPass::setState(state);
	R3DPass::setSampler(0, texture->Get_Filter());
	R3DPass::setTexture(0, picture);
	R3DPass::setUniform(s_uViewProj, viewProj, 1);
	R3DPass::drawIndexedUP(R3DPass::PRIM_TRIANGLE_LIST, vertexCount, triangles, s_indices, s_vertices, sizeof(Vertex));
	R3DPass::end();
}
