/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the flakes of snow and the drops of rain, on the pass layer.
*/

// Ronin @feature 27/12/2026 DX9: snow and rain (docs/PassLayer_Design.md). See R3DSnow.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WWMath/vector3.h"
#include "WW3D2/texture.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DSnow.h"

enum { RING_FLAKES = 8 * R3DSnow::MAX_FLAKES };

static R3DPass::Program	*s_program = NULL;
static R3DPass::Layout	*s_layout = NULL;
static R3DPass::Buffer	*s_corners = NULL;		// one quad, the same for every flake
static R3DPass::Buffer	*s_indices = NULL;
static R3DPass::Buffer	*s_ring = NULL;			// the flakes' places
static R3DPass::Uniform	*s_uClip = NULL;
static R3DPass::Uniform	*s_uEye = NULL;
static R3DPass::Uniform	*s_uSize = NULL;
static R3DPass::Uniform	*s_uPixel = NULL;
static Bool				s_missing = FALSE;
static Int				s_offset = 0;
static Int				s_count = 0;

// Blended over the scene, hidden by it, no depth of its own; the colour write stays the frame's: its alpha is the soft water edge's.
static const R3DPass::State SNOW_STATE = {
	TRUE, R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_INV_SRC_ALPHA,
	TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGBA, TRUE };

Bool R3DSnow::ready(void)
{
	return (s_program != NULL && R3DPass::ready()) ? TRUE : FALSE;
}

Bool R3DSnow::acquireResources(void)
{
	if (s_program != NULL)
		return TRUE;
	if (s_missing || !R3DPass::ready())
		return FALSE;
	const float corners[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 1.0f } };
	const Int indices[6] = { 0, 1, 2, 2, 1, 3 };
	const R3DPass::LayoutElement elements[2] = {
		{ 0, 0, R3DPass::ELEMENT_FLOAT2, R3DPass::USAGE_TEXCOORD, 0 },
		{ 1, 0, R3DPass::ELEMENT_FLOAT3, R3DPass::USAGE_POSITION, 0 } };
	s_program = R3DPass::loadProgram("shaders\\Snow.vso", "shaders\\ScreenCopy.pso", D3DFVF_XYZ | D3DFVF_TEX1);
	s_layout = R3DPass::createLayout(elements, 2);
	s_corners = R3DPass::createVertexBuffer(corners, sizeof(corners));
	s_indices = R3DPass::createIndexBuffer(indices, 6);
	s_ring = R3DPass::createInstanceBuffer(RING_FLAKES * sizeof(Vector3));
	s_uClip = R3DPass::createUniform("g_SnowClip", R3DPass::UNIFORM_MAT4, 1);
	s_uEye = R3DPass::createUniform("g_SnowEye", R3DPass::UNIFORM_VEC4, 1);
	s_uSize = R3DPass::createUniform("g_SnowSize", R3DPass::UNIFORM_VEC4, 1);
	s_uPixel = R3DPass::createUniform("g_SnowPixel", R3DPass::UNIFORM_VEC4, 1);
	if (s_program != NULL && s_layout != NULL && s_corners != NULL && s_indices != NULL && s_ring != NULL)
		return TRUE;
	releaseResources();
	s_missing = TRUE;
	return FALSE;
}

void R3DSnow::releaseResources(void)
{
	R3DPass::freeProgram(s_program);
	R3DPass::freeLayout(s_layout);
	R3DPass::freeBuffer(s_corners);
	R3DPass::freeBuffer(s_indices);
	R3DPass::freeBuffer(s_ring);
	s_missing = FALSE;
}

Bool R3DSnow::begin(TextureClass *texture, Real size, Real minPixels, Real maxPixels)
{
	R3DPass::FrameInfo frame;
	IDirect3DTexture9 *picture = R3DPass::stockTexture(texture);
	if (!ready() || picture == NULL || !R3DPass::frameInfo(frame) || frame.viewWidth == 0 || frame.viewHeight == 0)
		return FALSE;
	float clip[16], eye[4];
	R3DPass::viewProjection(clip);
	R3DPass::eyePosition(eye);
	const float sizes[4] = { size * (float)frame.viewHeight, minPixels, maxPixels, 0.0f };
	const float pixel[4] = { 2.0f / (float)frame.viewWidth, -2.0f / (float)frame.viewHeight, 0.0f, 0.0f };
	if (!R3DPass::begin())
		return FALSE;
	R3DPass::setProgram(s_program);
	R3DPass::setLayout(s_layout);
	R3DPass::setState(SNOW_STATE);
	R3DPass::setUniform(s_uClip, clip, 1);
	R3DPass::setUniform(s_uEye, eye, 1);
	R3DPass::setUniform(s_uSize, sizes, 1);
	R3DPass::setUniform(s_uPixel, pixel, 1);
	R3DPass::setSampler(0, texture->Get_Filter());
	R3DPass::setTexture(0, picture);
	R3DPass::setBuffers(s_corners, sizeof(float) * 2, s_indices);
	return TRUE;
}

Vector3 *R3DSnow::open(Int count)
{
	s_count = count;
	return (Vector3 *)R3DPass::openInstances(s_ring, sizeof(Vector3), count, &s_offset);
}

void R3DSnow::draw(void)
{
	R3DPass::closeInstances(s_ring);
	R3DPass::setInstances(s_ring, s_offset, sizeof(Vector3), s_count);
	R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, 0, 4, 0, 2);
}

void R3DSnow::end(void)
{
	R3DPass::end();
}
