/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the ground's textures and the sun's shade on it, drawn through the pass layer.
*/

// Ronin @feature 25/12/2026 DX9: the ground's draws, out of HeightMapRenderObjClass. See R3DTerrain.h, docs/PassLayer_Design.md.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WWMath/vector3.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/shader.h"
#include "WW3D2/texture.h"
#include "Common/GlobalData.h"
#include "W3DDevice/GameClient/BaseHeightMap.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/R3DLocalLights.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DShadowMap.h"
#include "W3DDevice/GameClient/R3DShadowMapState.h"
#include "W3DDevice/GameClient/R3DTerrain.h"
#include <cstring>

enum { SLOTS = WorldHeightMap::SPLAT_MAX_ACTIVE_MATERIALS, WEIGHT_PAGES = WorldHeightMap::MAX_S20_WEIGHT_ATLAS_PAGES, NORMAL_PAGES = 4 };

// terrainpermaterial_ps's sampler slots: the atlas page, the weights (4 materials a page), clouds, light map, the ground's slopes, the relief.
enum { SLOT_ATLAS = 0, SLOT_WEIGHTS = 1, SLOT_CLOUDS = 9, SLOT_LIGHTMAP = 10, SLOT_SLOPES = 11, SLOT_NORMALS = 12 };

// MUST match DEBUG_VIZ_MODE in terrainpermaterial_ps.hlsl: a debug view's pages must not add up. 0 = off.
static const Int SPLAT_VIZ_MODE = 0;

static R3DPass::Program	*s_splatProg = NULL, *s_shadeProg = NULL, *s_copyProg = NULL;
static Bool				s_triedSplat = FALSE, s_triedShade = FALSE;
static R3DPass::Uniform	*s_uWorldViewProj = NULL, *s_uControl = NULL, *s_uRegionA = NULL, *s_uRegionB = NULL, *s_uCount = NULL, *s_uNoise0 = NULL, *s_uNoise1 = NULL;
static R3DPass::Uniform	*s_uSlotOn = NULL, *s_uSlopeMap = NULL, *s_uNormalPrm = NULL, *s_uSunDir = NULL, *s_uSun = NULL, *s_uAmbient = NULL, *s_uEye = NULL, *s_uPom = NULL;
static R3DPass::Uniform	*s_uShadeVP = NULL, *s_uShadeSunVP = NULL, *s_uShadePrm = NULL, *s_uShadePrm2 = NULL, *s_uShadeTarget = NULL, *s_uShadePrevVP = NULL;
static R3DPass::Uniform	*s_uShadeView = NULL, *s_uShadeCurVP = NULL, *s_uShadeSunVPFar = NULL, *s_uShadeCascade = NULL, *s_uShadeFloor = NULL, *s_uShadeSunLevel = NULL;
// Ronin @feature 06/09/2026 DX9: §29j.13l. The camera the shade's record was last written with; the water mirror's never.
static float			s_prevViewProj[16];
static Bool				s_havePrevViewProj = FALSE;

// Ronin @feature 25/12/2026 DX9: solid; further atlas pages add to the first. The frame's alpha stays (the soft water edge).
static const R3DPass::State SPLAT_STATE = { FALSE, R3DPass::BLEND_ONE, R3DPass::BLEND_ZERO, TRUE, TRUE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f,
	R3DPass::CULL_CW, R3DPass::WRITE_RGB };
// The shade tests depth and writes none: a hidden tile drawn later must not overwrite a visible one's (§29j.13h).
static const R3DPass::State SHADE_STATE = { TRUE, R3DPass::BLEND_ZERO, R3DPass::BLEND_SRC_COLOR, TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f,
	R3DPass::CULL_CW, R3DPass::WRITE_RGB };
static const R3DPass::State COPY_STATE = { TRUE, R3DPass::BLEND_ZERO, R3DPass::BLEND_SRC_COLOR, FALSE, FALSE, R3DPass::CMP_ALWAYS, 0.0f, 0.0f,
	R3DPass::CULL_NONE, R3DPass::WRITE_RGB };

// @bugfix Ronin 11/05/2026 Splat S20 / Normal-map N3: trilinear everywhere, the atlas anisotropic too: no shimmer at a distance.
static const R3DPass::Sampler ATLAS_SAMPLER    = { R3DPass::FILTER_ANISOTROPIC, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_CLAMP, 4 };
static const R3DPass::Sampler PAGE_SAMPLER     = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler CLOUD_SAMPLER    = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_WRAP };
static const R3DPass::Sampler LIGHTMAP_SAMPLER = { R3DPass::FILTER_POINT, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_WRAP };
// LINEAR is what triggers hardware PCF on a depth texture (§29h-6).
static const R3DPass::Sampler MAP_SAMPLER      = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler COPY_SAMPLER     = { R3DPass::FILTER_POINT, R3DPass::FILTER_POINT, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };

Bool R3DTerrain::splatReady(void)
{
	if (!s_triedSplat && R3DPass::ready())
	{
		s_triedSplat = TRUE;
		s_splatProg = R3DPass::loadProgram("shaders\\terrainpermaterial_vs.vso", "shaders\\terrainpermaterial.pso", DX8_VERTEX_FORMAT);
		const R3DPass::UniformType V = R3DPass::UNIFORM_VEC4;
		s_uWorldViewProj = R3DPass::createUniform("g_SplatWVP", R3DPass::UNIFORM_MAT4, 1);
		s_uControl       = R3DPass::createUniform("g_SplatControl", V, 1);
		s_uRegionA       = R3DPass::createUniform("g_SplatRegionA", V, SLOTS);
		s_uRegionB       = R3DPass::createUniform("g_SplatRegionB", V, SLOTS);
		s_uCount         = R3DPass::createUniform("g_SplatCount", V, 1);
		s_uNoise0        = R3DPass::createUniform("g_SplatNoise0", V, 1);
		s_uNoise1        = R3DPass::createUniform("g_SplatNoise1", V, 1);
		s_uSlotOn        = R3DPass::createUniform("g_SplatSlotOn", V, SLOTS / 4);
		s_uSlopeMap      = R3DPass::createUniform("g_SplatSlopeMap", V, 1);
		s_uNormalPrm     = R3DPass::createUniform("g_SplatNormalPrm", V, 1);
		s_uSunDir        = R3DPass::createUniform("g_SplatSunDir", V, 1);
		s_uSun           = R3DPass::createUniform("g_SplatSun", V, 1);
		s_uAmbient       = R3DPass::createUniform("g_SplatAmbient", V, 1);
		s_uEye           = R3DPass::createUniform("g_SplatEye", V, 1);
		s_uPom           = R3DPass::createUniform("g_SplatPom", V, 1);
	}
	return (s_splatProg != NULL) ? TRUE : FALSE;
}

Bool R3DTerrain::shadeReady(void)
{
	if (!s_triedShade && R3DPass::ready())
	{
		s_triedShade = TRUE;
		s_shadeProg = R3DPass::loadProgram("shaders\\TerrainShadow.vso", "shaders\\TerrainShadow.pso", DX8_VERTEX_FORMAT);
		s_copyProg  = R3DPass::loadProgram("shaders\\ScreenQuad.vso", "shaders\\ScreenCopy.pso", D3DFVF_XYZ | D3DFVF_TEX1);
		const R3DPass::UniformType V = R3DPass::UNIFORM_VEC4, M = R3DPass::UNIFORM_MAT4;
		s_uShadeVP       = R3DPass::createUniform("g_TerrShadeVP", M, 1);
		s_uShadeSunVP    = R3DPass::createUniform("g_TerrShadeSunVP", M, 1);
		s_uShadePrm      = R3DPass::createUniform("g_TerrShadePrm", V, 1);
		s_uShadePrm2     = R3DPass::createUniform("g_TerrShadePrm2", V, 1);
		s_uShadeTarget   = R3DPass::createUniform("g_TerrShadeTarget", V, 1);
		s_uShadePrevVP   = R3DPass::createUniform("g_TerrShadePrevVP", M, 1);
		s_uShadeView     = R3DPass::createUniform("g_TerrShadeView", V, 1);
		s_uShadeCurVP    = R3DPass::createUniform("g_TerrShadeCurVP", M, 1);
		s_uShadeSunVPFar = R3DPass::createUniform("g_TerrShadeSunVPFar", M, 1);
		s_uShadeCascade  = R3DPass::createUniform("g_TerrShadeCascade", V, 1);
		s_uShadeFloor    = R3DPass::createUniform("g_TerrShadeFloor", V, 1);
		s_uShadeSunLevel = R3DPass::createUniform("g_TerrShadeSunLevel", V, 1);
	}
	return (s_shadeProg != NULL && s_copyProg != NULL) ? TRUE : FALSE;
}

static void drawTile(const R3DTerrain::Tiles &tiles, DX8VertexBufferClass *vertices)
{
	R3DPass::setBuffers(vertices, sizeof(VERTEX_FORMAT), tiles.indices);
	R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, 0, tiles.vertexCount, 0, tiles.triangleCount);
}

static void bind(Int slot, IDirect3DBaseTexture9 *texture, const R3DPass::Sampler &sampler)
{
	R3DPass::setTexture(slot, texture);
	if (texture != NULL)
		R3DPass::setSampler(slot, sampler);
}

// What all tiles and pages share: the weights, the clouds, the relief and the light of the map.
static void setSplatInputs(WorldHeightMap *map, const R3DTerrain::Textures &textures, const Vector3 &eye)
{
	for (Int p = 0; p < WEIGHT_PAGES; ++p)
		bind(SLOT_WEIGHTS + p, (p < map->getPerMaterialWeightAtlasPageCount()) ? R3DPass::stockTexture(map->getPerMaterialWeightAtlasPage(p)) : NULL, PAGE_SAMPLER);
	bind(SLOT_CLOUDS, R3DPass::stockTexture(textures.clouds), CLOUD_SAMPLER);
	bind(SLOT_LIGHTMAP, R3DPass::stockTexture(textures.lightMap), LIGHTMAP_SAMPLER);
	// @feature Ronin 10/05/2026 Normal-map N2: a relief page for each atlas page, laid out alike: the same region table finds both.
	const Int normalPages = map->getPerMaterialNormalAtlasPageCount();
	for (Int n = 0; n < NORMAL_PAGES; ++n)
		bind(SLOT_NORMALS + n, (n < normalPages) ? R3DPass::stockTexture(map->getPerMaterialNormalAtlasPage(n)) : NULL, PAGE_SAMPLER);

	const Int w = map->getPerMaterialWeightAtlasWidth();
	const Int h = map->getPerMaterialWeightAtlasHeight();
	const float texels = (float)map->getPrimaryBlendControlTexelsPerCell();
	const float border = (float)map->getBorderSizeInline();
	const float control[4] = { (w > 0) ? texels / ((float)w * MAP_XY_FACTOR) : 0.0f, (h > 0) ? texels / ((float)h * MAP_XY_FACTOR) : 0.0f,
							   -border * MAP_XY_FACTOR, -border * MAP_XY_FACTOR };
	R3DPass::setUniform(s_uControl, control, 1);

	// The clouds drift, the light map stays: world xy times one scale (as the stock renderer's noise passes).
	float scale = 0.0f, driftX = 0.0f, driftY = 0.0f;
	W3DShaderManager::getCloudMapState(&scale, &driftX, &driftY);
	const float noise0[4] = { scale, scale, driftX, driftY };
	const float noise1[4] = { scale, scale, (textures.clouds != NULL) ? 1.0f : 0.0f, (textures.lightMap != NULL) ? 1.0f : 0.0f };
	R3DPass::setUniform(s_uNoise0, noise0, 1);
	R3DPass::setUniform(s_uNoise1, noise1, 1);

	// @feature Ronin 11/05/2026 Normal-map N3: TOWARD the light: m_terrainLightPos is the way it travels.
	const Coord3D &travel = TheGlobalData->m_terrainLightPos[0];
	const RGBColor &sun = TheGlobalData->m_terrainDiffuse[0];
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0];
	const float sunDir[4]  = { -travel.x, -travel.y, -travel.z, 0.0f };
	const float sunCol[4]  = { sun.red, sun.green, sun.blue, 0.0f };
	const float ambient[4] = { amb.red, amb.green, amb.blue, 0.0f };
	const float eyePos[4]  = { eye.X, eye.Y, eye.Z, 0.0f };
	R3DPass::setUniform(s_uSunDir, sunDir, 1);
	R3DPass::setUniform(s_uSun, sunCol, 1);
	R3DPass::setUniform(s_uAmbient, ambient, 1);
	R3DPass::setUniform(s_uEye, eyePos, 1);

	// @feature Ronin 12/05/2026 Normal-map N6: POM: depth, where it fades, on. The relief pages' alpha is its height: none, no POM.
	const float pom[4] = { TheGlobalData->m_terrainPOMHeightScale, TheGlobalData->m_terrainPOMFadeStart, TheGlobalData->m_terrainPOMFadeEnd,
						   (TheGlobalData->m_useTerrainPOM && normalPages > 0) ? 1.0f : 0.0f };
	R3DPass::setUniform(s_uPom, pom, 1);

	// Ronin @feature 09/12/2026 DX9: the bumps lit on the ground's own slope - R3DLocalLights' ground normals; their mapping 0 = none.
	Int slopeW = 0, slopeH = 0;
	IDirect3DTexture9 *slopes = R3DLocalLights::groundNormalsForTerrain(&slopeW, &slopeH);
	const Bool on = (slopes != NULL && slopeW > 0 && slopeH > 0) ? TRUE : FALSE;
	const float slopeMap[4] = { on ? 1.0f / (MAP_XY_FACTOR * (float)slopeW) : 0.0f, on ? 1.0f / (MAP_XY_FACTOR * (float)slopeH) : 0.0f,
								on ? (border + 0.5f) / (float)slopeW : 0.0f, on ? (border + 0.5f) / (float)slopeH : 0.0f };
	R3DPass::setUniform(s_uSlopeMap, slopeMap, 1);
	bind(SLOT_SLOPES, slopes, MAP_SAMPLER);
}

void R3DTerrain::drawSplat(WorldHeightMap *map, const Textures &textures, const Tiles &tiles, const Vector3 &eye)
{
	if (map == NULL || tiles.indices == NULL || tiles.count <= 0 || !splatReady())
		return;
	const Int materials = map->getActiveMaterialCount();
	if (materials <= 0 || map->getPerMaterialWeightAtlasPageCount() <= 0)
		return;
	float worldViewProj[16];
	R3DPass::worldViewProjection(worldViewProj);
	if (!R3DPass::begin())
		return;
	R3DPass::setProgram(s_splatProg);
	R3DPass::setUniform(s_uWorldViewProj, worldViewProj, 1);
	R3DPass::State state = SPLAT_STATE;
	if (ShaderClass::Is_Backface_Culling_Inverted())		// the water mirror
		state.cull = R3DPass::CULL_CCW;
	const float count[4] = { (float)materials, 0.0f, 0.0f, 0.0f };

	// Ronin @perf 25/12/2026 DX9: a depth-only render: no colour, no materials, no further pages; the depth is the same.
	if (TheTerrainShadowPass.inDepthPass && (TheTerrainShadowPass.viewDepthPass || !TheShowShadowMapDebug))
	{
		const float none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		state.colorWrite = 0;
		R3DPass::setState(state);
		R3DPass::setUniform(s_uCount, none, 1);
		for (Int i = 0; i < tiles.count; ++i)
			if (tiles.list[i].vertices != NULL)
				drawTile(tiles, tiles.list[i].vertices);
		R3DPass::end();
		return;
	}

	setSplatInputs(map, textures, eye);
	R3DPass::setUniform(s_uCount, count, 1);
	const Int pages = (SPLAT_VIZ_MODE == 0 && map->getTerrainTexturePageCount() > 1) ? map->getTerrainTexturePageCount() : 1;
	Bool drewAny = FALSE;
	for (Int page = 0; page < pages; ++page)
	{
		IDirect3DTexture9 *atlas = R3DPass::stockTexture((pages > 1) ? map->getTerrainTexture(page) : textures.atlas);
		if (atlas == NULL)
			continue;
		const Bool adds = drewAny;
		state.blend = adds;
		state.dst = adds ? R3DPass::BLEND_ONE : R3DPass::BLEND_ZERO;
		state.depthWrite = adds ? FALSE : TRUE;
		R3DPass::setState(state);
		bind(SLOT_ATLAS, atlas, ATLAS_SAMPLER);
		// Relief pages there are, their strength, and (Ronin @bugfix 08/12/2026) this pass's page.
		const float normalPrm[4] = { (float)map->getPerMaterialNormalAtlasPageCount(), 1.0f, (float)page, 0.0f };
		R3DPass::setUniform(s_uNormalPrm, normalPrm, 1);

		for (Int i = 0; i < tiles.count; ++i)
		{
			const Tile &tile = tiles.list[i];
			if (tile.vertices == NULL)
				continue;
			// Ronin @bugfix 14/09/2026 DX9: §19e.3. Each tile its own channel table. On a further page a tile with none of its
			// materials adds nothing: skipped.
			float regionA[SLOTS * 4], regionB[SLOTS * 4], slotOn[SLOTS];
			if (map->buildSplatRegionTable(tile.materials, (pages > 1) ? page : -1, regionA, regionB, slotOn) <= 0 && adds)
				continue;
			for (Int s = 0; SPLAT_VIZ_MODE != 0 && s < SLOTS; ++s)
				slotOn[s] = (s < materials) ? 1.0f : 0.0f;
			R3DPass::setUniform(s_uRegionA, regionA, SLOTS);
			R3DPass::setUniform(s_uRegionB, regionB, SLOTS);
			R3DPass::setUniform(s_uSlotOn, slotOn, SLOTS / 4);
			drawTile(tiles, tile.vertices);
			drewAny = TRUE;
		}
	}
	R3DPass::end();
}

// The sun's maps, the light of the map and the cameras, as TerrainShadow_ps reads them. history = last frame's share, 0 = none.
static void setShadeInputs(const R3DPass::FrameInfo &frame, const float viewProj[16], float history)
{
	const TerrainShadowPassState &p = TheTerrainShadowPass;
	const float prm[4]    = { history, p.depthBias, p.texelOffset, p.texelOffset };
	// Ronin @feature 17/08/2026 DX9: §29h-6. The way the light TRAVELS, and one shadow texel in the world.
	const float prm2[4]   = { p.lightTravelDir[0], p.lightTravelDir[1], p.lightTravelDir[2], p.texelWorldSize };
	// Ronin @bugfix 05/09/2026 DX9: §29j.13h. The TARGET's size: VPOS counts in it; the 3D view is a part of it. Doc §9.14.
	const float target[4] = { 1.0f / (float)frame.width, 1.0f / (float)frame.height, (float)frame.width, (float)frame.height };
	const float view[4]   = { (float)frame.viewX, (float)frame.viewY, (float)frame.viewWidth, (float)frame.viewHeight };
	const float far4[4]   = { p.depthBiasFar, p.texelWorldSizeFar, p.cascadeCount, 0.0f };
	// Ronin @bugfix 20/10/2026 DX9: the map's terrain light now, as doTheLight builds the vertex colour: x = its ambient
	// (luminance), y = 1 / the sun's own diffuse. TerrainShadow_ps measures the sun's share of a vertex against them.
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0];
	const RGBColor &sun = TheGlobalData->m_terrainDiffuse[0];
	const Real ambLum = 0.299f * amb.red + 0.587f * amb.green + 0.114f * amb.blue;
	const Real sunLum = 0.299f * sun.red + 0.587f * sun.green + 0.114f * sun.blue;
	const float sunLevel[4] = { ambLum, 1.0f / ((sunLum > 0.05f) ? sunLum : 0.05f), 0.0f, 0.0f };
	R3DPass::setUniform(s_uShadeVP, viewProj, 1);
	R3DPass::setUniform(s_uShadeCurVP, viewProj, 1);
	R3DPass::setUniform(s_uShadePrevVP, s_havePrevViewProj ? s_prevViewProj : viewProj, 1);
	R3DPass::setUniform(s_uShadeSunVP, p.lightViewProjT, 1);
	R3DPass::setUniform(s_uShadeSunVPFar, p.lightViewProjFarT, 1);
	R3DPass::setUniform(s_uShadePrm, prm, 1);
	R3DPass::setUniform(s_uShadePrm2, prm2, 1);
	R3DPass::setUniform(s_uShadeTarget, target, 1);
	R3DPass::setUniform(s_uShadeView, view, 1);
	R3DPass::setUniform(s_uShadeCascade, far4, 1);
	R3DPass::setUniform(s_uShadeFloor, p.shadeColour, 1);
	R3DPass::setUniform(s_uShadeSunLevel, sunLevel, 1);
	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. fxc cannot branch around a texture read: the near map stands in for a far map or a
	// history there is none of. An empty mask reads black, "nothing moving here".
	bind(0, p.shadowTex, MAP_SAMPLER);
	bind(1, (p.accumPrev != NULL) ? p.accumPrev : p.shadowTex, MAP_SAMPLER);
	bind(2, (p.shadowTexFar != NULL) ? p.shadowTexFar : p.shadowTex, MAP_SAMPLER);
	bind(3, p.movingMaskNear, MAP_SAMPLER);
	bind(4, (p.movingMaskFar != NULL) ? p.movingMaskFar : p.movingMaskNear, MAP_SAMPLER);
}

// Ronin @feature 03/09/2026 DX9: §29j.13h. The record multiplied into the frame; where no ground drew it is white. Doc §8.
static void multiplyIntoFrame(IDirect3DTexture9 *record, const R3DPass::FrameInfo &frame)
{
	if (!R3DPass::setTarget(NULL))
		return;
	struct QuadVertex { float x, y, z, u, v; };
	const float hx = 1.0f / (float)frame.width, hy = 1.0f / (float)frame.height;	// half a pixel: texel centres on pixel centres (D3D9)
	const QuadVertex quad[4] = { { -1.0f - hx,  1.0f + hy, 0.0f, 0.0f, 0.0f }, { 1.0f - hx,  1.0f + hy, 0.0f, 1.0f, 0.0f },
								 { -1.0f - hx, -1.0f + hy, 0.0f, 0.0f, 1.0f }, { 1.0f - hx, -1.0f + hy, 0.0f, 1.0f, 1.0f } };
	R3DPass::setProgram(s_copyProg);
	R3DPass::setState(COPY_STATE);
	bind(0, record, COPY_SAMPLER);
	R3DPass::drawUP(R3DPass::PRIM_TRIANGLE_STRIP, 2, quad, sizeof(QuadVertex));
}

// Ronin @feature 14/08/2026 DX9: §29h. The sun's shadow maps over the ground, in a pass of its own: terrainpermaterial_ps has all 16
// samplers in use.
void R3DTerrain::drawShade(const Tiles &tiles)
{
	const TerrainShadowPassState &p = TheTerrainShadowPass;
	if (!p.enabled || p.shadowTex == NULL || !shadeReady())
		return;
	float viewProj[16];
	R3DPass::viewProjection(viewProj);
	R3DPass::FrameInfo frame;
	if (!R3DPass::frameInfo(frame) || !R3DPass::begin())
		return;

	// Ronin @feature 03/09/2026 DX9: §29j.13h. Drawn into a record of its own that the next frame blends with, then multiplied into the
	// frame. Not in the mirror (another camera), not under MSAA (a multisampled depth buffer beside a plain target): straight on.
	const Bool mirror = ShaderClass::Is_Backface_Culling_Inverted() ? TRUE : FALSE;
	IDirect3DTexture9 *record = (mirror || frame.multisampled) ? NULL : (IDirect3DTexture9 *)p.accumCur;
	if (record != NULL && !R3DPass::setTargetWithFrameDepth(record))
	{
		R3DPass::setTarget(NULL);
		R3DPass::setView(frame.viewX, frame.viewY, frame.viewWidth, frame.viewHeight);
		record = NULL;
	}
	R3DPass::State state = SHADE_STATE;
	if (mirror)
		state.cull = R3DPass::CULL_CCW;
	if (record != NULL)
	{
		// Ronin @bugfix 06/09/2026 DX9: §29j.13h. White first: where the ground no longer is, last frame's shade must go.
		R3DPass::setView(frame.viewX, frame.viewY, frame.viewWidth, frame.viewHeight);
		R3DPass::clear(0xFFFFFFFF);
		// Ronin @feature 13/09/2026 DX9: §29i.3. Alpha too: the memory of moving casters, for the next frame. The frame never gets it.
		state.blend = FALSE;
		state.colorWrite = R3DPass::WRITE_RGBA;
	}
	R3DPass::setProgram(s_shadeProg);
	R3DPass::setState(state);
	// Ronin @bugfix 20/09/2026 DX9: no record, no history: it would blend with a buffer nobody wrote.
	setShadeInputs(frame, viewProj, (record != NULL) ? p.accumWeight : 0.0f);
	for (Int i = 0; i < tiles.count; ++i)
		if (tiles.list[i].vertices != NULL)
			drawTile(tiles, tiles.list[i].vertices);
	if (record != NULL)
		multiplyIntoFrame(record, frame);
	R3DPass::end();
	if (!mirror)
	{
		memcpy(s_prevViewProj, viewProj, sizeof(s_prevViewProj));
		s_havePrevViewProj = TRUE;
	}
}

void R3DTerrain::shutdown(void)
{
	R3DPass::freeProgram(s_splatProg);
	R3DPass::freeProgram(s_shadeProg);
	R3DPass::freeProgram(s_copyProg);
	s_triedSplat = FALSE;
	s_triedShade = FALSE;
}
