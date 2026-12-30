/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the stencil shadows - the shadows of units and buildings while the sun's shadow map is off - and the colour of units
**	behind buildings.
*/

// Ronin @feature 27/12/2026 DX9: the stencil shadows' draws (docs/PassLayer_Design.md). See R3DStencilShadows.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WWMath/matrix3d.h"
#include "WWMath/vector3.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DStencilShadows.h"
#include "W3DDevice/GameClient/R3DTaa.h"

static R3DPass::Program		*s_volume = NULL;		// position alone, no colour: the sun map's
static R3DPass::Program		*s_fill = NULL;
static R3DPass::Uniform		*s_uClip = NULL;
static R3DPass::Uniform		*s_uColor = NULL;
static float				s_view[16];
static float				s_projection[16];
static const void			*s_vertices = NULL;		// the stock buffers bound now
static const void			*s_indices = NULL;

// Where nothing solid is in front, both faces, no colour: the stencil alone.
static const R3DPass::State VOLUME_STATE = {
	FALSE, R3DPass::BLEND_ONE, R3DPass::BLEND_ZERO,
	TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_NONE, 0 };
// The picture times the colour, wherever the stencil lets it.
static const R3DPass::State FILL_STATE = {
	TRUE, R3DPass::BLEND_DEST_COLOR, R3DPass::BLEND_ZERO,
	FALSE, FALSE, R3DPass::CMP_ALWAYS, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB };
// Ronin @feature 27/12/2026 DX9: a hidden unit's colour over the picture; which channels it may write stays the frame's.
static const R3DPass::State HIDDEN_STATE = {
	TRUE, R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_INV_SRC_ALPHA,
	FALSE, FALSE, R3DPass::CMP_ALWAYS, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB, TRUE };
// The stencil alone.
static const R3DPass::State PACK_STATE = {
	FALSE, R3DPass::BLEND_ONE, R3DPass::BLEND_ZERO,
	FALSE, FALSE, R3DPass::CMP_ALWAYS, 0.0f, 0.0f, R3DPass::CULL_NONE, 0 };

enum { OCCLUDER = 0x80 };		// the bit of a building that may hide units; the ones below it say whose unit is behind it

void R3DStencilShadows::acquireResources(void)
{
	if (s_volume == NULL)
		s_volume = R3DPass::loadProgram("shaders\\DepthOnly.vso", "shaders\\DepthOnly.pso", R3DPass::LAYOUT_XYZ);
	if (s_fill == NULL)
		s_fill = R3DPass::loadProgram("shaders\\ScreenQuad.vso", "shaders\\FlatColor.pso", R3DPass::LAYOUT_XYZ_UV);
	s_uClip  = R3DPass::createUniform("g_DepthClip", R3DPass::UNIFORM_MAT4, 1);
	s_uColor = R3DPass::createUniform("g_FlatColor", R3DPass::UNIFORM_VEC4, 1);
}

void R3DStencilShadows::releaseResources(void)
{
	R3DPass::freeProgram(s_volume);
	R3DPass::freeProgram(s_fill);
}

Bool R3DStencilShadows::beginVolumes(UnsignedInt occluderBits)
{
	if (s_volume == NULL || s_fill == NULL || !R3DPass::ready())
		return FALSE;
	R3DPass::view(s_view);
	R3DPass::projection(s_projection);
	if (!R3DPass::begin())
		return FALSE;
	R3DPass::setProgram(s_volume);
	R3DPass::setState(VOLUME_STATE);
	// Ronin @feature 27/12/2026 DX9: a face turned to the camera counts up, one turned away down. Not over a unit seen through a
	// building: more bits than the building's own. With that bit alone in use, the bit itself says so.
	const R3DPass::Stencil count = {
		(occluderBits == 0x80808080) ? R3DPass::CMP_NOT_EQUAL : R3DPass::CMP_GREATER_EQUAL, OCCLUDER, occluderBits & 0xff, ~occluderBits & 0xff,
		R3DPass::STENCIL_DOWN, R3DPass::STENCIL_UP, R3DPass::STENCIL_KEEP };
	R3DPass::setStencil(count);
	s_vertices = NULL;
	s_indices = NULL;
	return TRUE;
}

// Ronin @feature 27/12/2026 DX9: the volume's own space to clip space, laid out as the program reads it: projection x view x world.
static void setWorld(const Matrix3D &world)
{
	float eye[3][4], clip[4][4];		// both end in 0 0 0 1
	for (Int row = 0; row < 3; ++row)
	{
		const float *v = &s_view[row*4];
		for (Int column = 0; column < 4; ++column)
			eye[row][column] = v[0] * world[0][column] + v[1] * world[1][column] + v[2] * world[2][column];
		eye[row][3] += v[3];
	}
	for (Int row = 0; row < 4; ++row)
	{
		const float *p = &s_projection[row*4];
		for (Int column = 0; column < 4; ++column)
			clip[row][column] = p[0] * eye[0][column] + p[1] * eye[1][column] + p[2] * eye[2][column];
		clip[row][3] += p[3];
	}
	R3DPass::setUniform(s_uClip, &clip[0][0], 1);
}

void R3DStencilShadows::drawVolume(const Matrix3D &world, DX8VertexBufferClass *vertices, Int firstVertex, Int vertexCount,
	DX8IndexBufferClass *indices, Int firstIndex, Int triangles)
{
	if (vertices != s_vertices || indices != s_indices)
	{
		R3DPass::setBuffers(vertices, sizeof(Vector3), indices);
		s_vertices = vertices;
		s_indices = indices;
	}
	setWorld(world);
	R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, firstVertex, vertexCount, firstIndex, triangles);
}

void R3DStencilShadows::drawVolume(const Matrix3D &world, const Vector3 *vertices, Int vertexCount, const UnsignedShort *indices, Int triangles)
{
	setWorld(world);
	R3DPass::drawIndexedUP(R3DPass::PRIM_TRIANGLE_LIST, vertexCount, triangles, indices, vertices, sizeof(Vector3));
	s_vertices = NULL;		// a draw from memory leaves no buffers bound
	s_indices = NULL;
}

void R3DStencilShadows::endVolumes(void)
{
	R3DPass::end();
}

// Ronin @feature 27/12/2026 DX9: one colour (ARGB) over the whole view, wherever the stencil lets it. A pass of its own.
static void fillView(const R3DPass::State &state, const R3DPass::Stencil &stencil, UnsignedInt color, Bool tellTaa)
{
	if (s_fill == NULL || !R3DPass::begin())
		return;
	R3DPass::FrameInfo frame;
	if (R3DPass::frameInfo(frame) && frame.viewWidth > 0 && frame.viewHeight > 0)
	{
		const float rgba[4] = { ((color >> 16) & 0xff) / 255.0f, ((color >> 8) & 0xff) / 255.0f, (color & 0xff) / 255.0f, (color >> 24) / 255.0f };
		const float dx = 1.0f / (float)frame.viewWidth, dy = 1.0f / (float)frame.viewHeight;	// D3D9 pixel centres
		const float quad[4][5] = {
			{ -1.0f - dx,  1.0f + dy, 0.0f, 0.0f, 0.0f }, {  1.0f - dx,  1.0f + dy, 0.0f, 1.0f, 0.0f },
			{ -1.0f - dx, -1.0f + dy, 0.0f, 0.0f, 1.0f }, {  1.0f - dx, -1.0f + dy, 0.0f, 1.0f, 1.0f } };
		R3DPass::setProgram(s_fill);
		R3DPass::setState(state);
		R3DPass::setStencil(stencil);
		R3DPass::setUniform(s_uColor, rgba, 1);
		if (tellTaa)
			R3DTaa::markHiddenColor();	// Ronin @bugfix 27/12/2026 DX9: else the colour trailed over the still building as its unit moved on
		R3DPass::drawUP(R3DPass::PRIM_TRIANGLE_STRIP, 2, quad, sizeof(quad[0]));
	}
	R3DPass::end();
}

void R3DStencilShadows::darken(UnsignedInt occluderBits, UnsignedInt color)
{
	const R3DPass::Stencil shaded = {		// 1 or more in the bits that count
		R3DPass::CMP_LESS_EQUAL, 1, ~occluderBits & 0xff, 0, R3DPass::STENCIL_KEEP, R3DPass::STENCIL_KEEP, R3DPass::STENCIL_KEEP };
	fillView(FILL_STATE, shaded, color, FALSE);
}

void R3DStencilShadows::colorHidden(UnsignedInt stencilBits, UnsignedInt color)
{
	const R3DPass::Stencil hidden = {
		R3DPass::CMP_EQUAL, stencilBits & 0xff, 0xff, 0, R3DPass::STENCIL_KEEP, R3DPass::STENCIL_KEEP, R3DPass::STENCIL_KEEP };
	fillView(HIDDEN_STATE, hidden, color, TRUE);
}

void R3DStencilShadows::packHidden(UnsignedInt occluderBits)
{
	const R3DPass::Stencil pack = {		// more bits than the building's own: a unit behind it
		R3DPass::CMP_LESS, OCCLUDER, occluderBits & 0xff, 0xff, R3DPass::STENCIL_REPLACE, R3DPass::STENCIL_REPLACE, R3DPass::STENCIL_ZERO };
	fillView(PACK_STATE, pack, 0, FALSE);
}
