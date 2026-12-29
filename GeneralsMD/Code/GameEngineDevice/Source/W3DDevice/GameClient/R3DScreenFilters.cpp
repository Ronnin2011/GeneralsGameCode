/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the screen filters that mission scripts switch on - the black-and-white camera.
*/

// Ronin @feature 27/12/2026 DX9: the screen filters (docs/PassLayer_Design.md). See R3DScreenFilters.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DScreenFilters.h"

static R3DPass::Program		*s_gray = NULL;
static R3DPass::Uniform		*s_uGray = NULL;
static R3DPass::Texture		*s_frame = NULL;		// the picture without the filter

// Over the whole view, colour only: the frame's alpha is the soft water edge's.
static const R3DPass::State FILTER_STATE = {
	FALSE, R3DPass::BLEND_ONE, R3DPass::BLEND_ZERO,
	FALSE, FALSE, R3DPass::CMP_ALWAYS, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB };
static const R3DPass::Sampler FRAME_SAMPLER = { R3DPass::FILTER_POINT, R3DPass::FILTER_POINT, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };

Bool R3DScreenFilters::acquireResources(void)
{
	if (s_gray == NULL)
		s_gray = R3DPass::loadProgram("shaders\\ScreenQuad.vso", "shaders\\ScreenGray.pso", D3DFVF_XYZ | D3DFVF_TEX1);
	s_uGray = R3DPass::createUniform("g_Gray", R3DPass::UNIFORM_VEC4, 1);
	return (s_gray != NULL) ? TRUE : FALSE;
}

void R3DScreenFilters::releaseResources(void)
{
	R3DPass::freeProgram(s_gray);
	R3DPass::freeTexture(s_frame);
}

Bool R3DScreenFilters::drawGray(const float tint[3], Real amount, Int x, Int y, Int width, Int height)
{
	if (s_gray == NULL || !R3DPass::ready())
		return FALSE;
	if (amount <= 0.0f || width <= 0 || height <= 0)
		return TRUE;
	R3DPass::FrameInfo frame;
	if (!R3DPass::frameInfo(frame) || !R3DPass::copyFrame(s_frame) || !R3DPass::begin())
		return FALSE;
	const float gray[4] = { tint[0], tint[1], tint[2], amount };
	const float dx = 1.0f / (float)width, dy = 1.0f / (float)height;		// D3D9 pixel centres
	const float u0 = (float)x / (float)frame.width,  u1 = (float)(x + width) / (float)frame.width;
	const float v0 = (float)y / (float)frame.height, v1 = (float)(y + height) / (float)frame.height;
	const float quad[4][5] = {
		{ -1.0f - dx,  1.0f + dy, 0.0f, u0, v0 }, {  1.0f - dx,  1.0f + dy, 0.0f, u1, v0 },
		{ -1.0f - dx, -1.0f + dy, 0.0f, u0, v1 }, {  1.0f - dx, -1.0f + dy, 0.0f, u1, v1 } };
	R3DPass::setView(x, y, width, height);
	R3DPass::setProgram(s_gray);
	R3DPass::setState(FILTER_STATE);
	R3DPass::setUniform(s_uGray, gray, 1);
	R3DPass::setSampler(0, FRAME_SAMPLER);
	R3DPass::setTexture(0, s_frame);
	R3DPass::drawUP(R3DPass::PRIM_TRIANGLE_STRIP, 2, quad, sizeof(quad[0]));
	R3DPass::end();
	return TRUE;
}
