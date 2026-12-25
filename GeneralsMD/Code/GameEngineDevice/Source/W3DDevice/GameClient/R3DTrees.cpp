/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the map's trees, drawn through the pass layer.
*/

// Ronin @feature 25/12/2026 DX9: the trees' draw, out of W3DTreeBuffer::drawTrees. See R3DTrees.h, docs/PassLayer_Design.md.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WWMath/vector3.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8fvf.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/shader.h"
#include "WW3D2/texture.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/R3DLocalLights.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DShadowMap.h"
#include "W3DDevice/GameClient/R3DShadowMapState.h"
#include "W3DDevice/GameClient/R3DTrees.h"
#include <cstring>

static R3DPass::Program	*s_prog = NULL;
static Bool				s_triedShaders = FALSE;
static R3DPass::Uniform	*s_uWorldViewProj = NULL, *s_uSway = NULL, *s_uShroudOfs = NULL, *s_uShroudScale = NULL, *s_uCloudUV = NULL;
static R3DPass::Uniform	*s_uShroudOn = NULL, *s_uCloudOn = NULL, *s_uSunVP = NULL, *s_uSunPrm = NULL, *s_uSunPrm2 = NULL, *s_uSunVPFar = NULL;
static R3DPass::Uniform	*s_uCascadePrm = NULL, *s_uShadeColour = NULL, *s_uPrevVP = NULL, *s_uTargetPrm = NULL, *s_uViewRect = NULL;
// Ronin @feature 07/09/2026 DX9: §29j.13n. The camera the trees' shade record was last written with.
static float			s_prevViewProj[16];
static Bool				s_havePrevViewProj = FALSE;

// Ronin @feature 25/12/2026 DX9: solid, both faces; the cut-out edge is clip() in Trees_ps.
static const R3DPass::State TREE_STATE = { FALSE, R3DPass::BLEND_ONE, R3DPass::BLEND_ZERO, TRUE, TRUE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f,
	R3DPass::CULL_NONE, R3DPass::WRITE_RGB };
static const R3DPass::Sampler CLOUD_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_WRAP };
// LINEAR is what triggers hardware PCF on a depth texture (§29h-6).
static const R3DPass::Sampler MAP_SAMPLER   = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };

static void ensureShaders(void)
{
	if (s_triedShaders)
		return;
	s_triedShaders = TRUE;
	s_prog = R3DPass::loadProgram("shaders\\Trees.vso", "shaders\\Trees.pso", DX8_FVF_XYZNDUV1);
	const R3DPass::UniformType V = R3DPass::UNIFORM_VEC4, M = R3DPass::UNIFORM_MAT4;
	s_uWorldViewProj = R3DPass::createUniform("g_TreeWVP", M, 1);
	s_uSway          = R3DPass::createUniform("g_TreeSway", V, 1 + R3DTrees::SWAY_TYPES);
	s_uShroudOfs     = R3DPass::createUniform("g_TreeShroudOfs", V, 1);
	s_uShroudScale   = R3DPass::createUniform("g_TreeShroudScale", V, 1);
	s_uCloudUV       = R3DPass::createUniform("g_TreeCloudUV", V, 1);
	s_uShroudOn      = R3DPass::createUniform("g_TreeShroudOn", V, 1);
	s_uCloudOn       = R3DPass::createUniform("g_TreeCloudOn", V, 1);
	s_uSunVP         = R3DPass::createUniform("g_TreeSunVP", M, 1);
	s_uSunPrm        = R3DPass::createUniform("g_TreeSunPrm", V, 1);
	s_uSunPrm2       = R3DPass::createUniform("g_TreeSunPrm2", V, 1);
	s_uSunVPFar      = R3DPass::createUniform("g_TreeSunVPFar", M, 1);
	s_uCascadePrm    = R3DPass::createUniform("g_TreeCascadePrm", V, 1);
	s_uShadeColour   = R3DPass::createUniform("g_TreeShadeColour", V, 1);
	s_uPrevVP        = R3DPass::createUniform("g_TreePrevVP", M, 1);
	s_uTargetPrm     = R3DPass::createUniform("g_TreeTargetPrm", V, 1);
	s_uViewRect      = R3DPass::createUniform("g_TreeViewRect", V, 1);
}

// Ronin @feature 25/12/2026 DX9: a stock texture on a slot with its own filter; loaded first when a device reset let it go.
static Bool bindStock(Int slot, TextureClass *texture)
{
	if (texture != NULL && !texture->Is_Initialized())
		texture->Init();
	IDirect3DBaseTexture9 *d3d = (texture != NULL) ? texture->Peek_D3D_Base_Texture() : NULL;
	R3DPass::setTexture(slot, d3d);
	if (d3d != NULL)
		R3DPass::setSampler(slot, texture->Get_Filter());
	return (d3d != NULL) ? TRUE : FALSE;
}

// The fog of war and the clouds: where the vertex shader projects them, and whether there are any.
static void setShroudAndClouds(TextureClass *clouds)
{
	float ofs[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, scale[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
	W3DShaderManager::getShroudMapState(&ofs[0], &ofs[1], &scale[0], &scale[1]);
	// Ronin @feature 25/08/2026 DX9: §29i.4 stage 2. Gated: no shroud means an empty slot, and its sample is black.
	const float shroudOn[4] = { bindStock(1, W3DShaderManager::getShroudTexture()) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	R3DPass::setUniform(s_uShroudOfs, ofs, 1);
	R3DPass::setUniform(s_uShroudScale, scale, 1);
	R3DPass::setUniform(s_uShroudOn, shroudOn, 1);

	// Ronin @feature 25/08/2026 DX9: Stage 4. Same layout as rigid's c14, so trees and rigid palms sample the same field.
	IDirect3DBaseTexture9 *cloudTex = (clouds != NULL) ? clouds->Peek_D3D_Base_Texture() : NULL;
	float cloudUV[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	if (cloudTex != NULL)
		W3DShaderManager::getCloudMapState(&cloudUV[1], &cloudUV[2], &cloudUV[3]);
	const float cloudOn[4] = { (cloudTex != NULL) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	R3DPass::setUniform(s_uCloudUV, cloudUV, 1);
	R3DPass::setUniform(s_uCloudOn, cloudOn, 1);
	R3DPass::setTexture(2, cloudTex);
	R3DPass::setSampler(2, CLOUD_SAMPLER);
}

// Ronin @feature 25/08/2026 DX9: §29i.4 stage 3. The sun's shadow maps. OFF in the depth pass: the map IS the target there (§29i.5).
static void setSunShadow(Bool on)
{
	const TerrainShadowPassState &p = TheTerrainShadowPass;
	const float prm[4]     = { on ? 1.0f : 0.0f, p.depthBias, p.texelOffset, p.texelOffset };
	const float prm2[4]    = { p.lightTravelDir[0], p.lightTravelDir[1], p.lightTravelDir[2], p.texelWorldSize };
	const float cascade[4] = { p.depthBiasFar, p.texelWorldSizeFar, p.cascadeCount, 0.0f };
	R3DPass::setUniform(s_uSunPrm, prm, 1);
	R3DPass::setUniform(s_uSunPrm2, prm2, 1);
	R3DPass::setUniform(s_uSunVP, p.lightViewProjT, 1);
	R3DPass::setUniform(s_uSunVPFar, p.lightViewProjFarT, 1);
	R3DPass::setUniform(s_uCascadePrm, cascade, 1);
	// Ronin @feature 11/10/2026 DX9: what a sun shadow leaves on this map, as terrain and meshes follow it.
	R3DPass::setUniform(s_uShadeColour, p.shadeColour, 1);
	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. s5 gets the near map as a stand-in at count 1: fxc cannot branch
	// around tex2Dproj, so it is sampled either way.
	R3DPass::setTexture(3, on ? p.shadowTex : NULL);
	R3DPass::setTexture(5, on ? ((p.shadowTexFar != NULL) ? p.shadowTexFar : p.shadowTex) : NULL);
	R3DPass::setSampler(3, MAP_SAMPLER);
	R3DPass::setSampler(5, MAP_SAMPLER);
}

// Ronin @feature 07/09/2026 DX9: §29j.13n. The trees' shade record: this frame's beside the frame, last frame's read back.
// Ronin @bugfix 07/10/2026 DX9: never on a multisampled frame: a single-sampled target beside it makes every tree draw invalid.
static void setShadeRecord(Bool wanted, const R3DPass::FrameInfo &frame, const float viewProj[16])
{
	IDirect3DTexture9 *record = (IDirect3DTexture9 *)TheTerrainShadowPass.treeAccumCur;
	UnsignedInt w = 0, h = 0;
	// Alpha 0 is the validity mask: "no canopy wrote here".
	const Bool on = (wanted && !frame.multisampled && R3DPass::textureSize(record, &w, &h) && w == frame.width && h == frame.height &&
					 R3DPass::fillTargetTexture(record, 0x00FFFFFF) && R3DPass::setSecondTargetTexture(record, R3DPass::WRITE_RGBA)) ? TRUE : FALSE;
	// Ronin @bugfix 01/10/2026 DX9: without the record (the water mirror) the history weighs nothing: the mirror's leaves popped.
	const float target[4] = { 1.0f / (float)frame.width, 1.0f / (float)frame.height, on ? TheTerrainShadowPass.accumWeight : 0.0f, 0.0f };
	const float view[4]   = { (float)frame.viewX, (float)frame.viewY, (float)frame.viewWidth, (float)frame.viewHeight };
	R3DPass::setUniform(s_uTargetPrm, target, 1);
	R3DPass::setUniform(s_uViewRect, view, 1);
	R3DPass::setUniform(s_uPrevVP, (on && s_havePrevViewProj) ? s_prevViewProj : viewProj, 1);
	R3DPass::setTexture(4, on ? TheTerrainShadowPass.treeAccumPrev : NULL);
	R3DPass::setSampler(4, MAP_SAMPLER);
	if (!on)
		return;
	memcpy(s_prevViewProj, viewProj, sizeof(s_prevViewProj));
	s_havePrevViewProj = TRUE;
	R3DLocalLights::noteTreeShade();	// Ronin @feature 12/10/2026 DX9: HDR: the record is this frame's
}

void R3DTrees::draw(TextureClass *atlas, TextureClass *clouds, const Vector3 *sway, Int swayTypes, DX8VertexBufferClass *const *vertices,
					DX8IndexBufferClass *const *indices, const Int *vertexCounts, const Int *indexCounts, Int buffers)
{
	if (!R3DPass::ready() || atlas == NULL || buffers <= 0 || indexCounts[0] == 0)
		return;
	ensureShaders();
	float worldViewProj[16], viewProj[16];
	R3DPass::worldViewProjection(worldViewProj);
	R3DPass::viewProjection(viewProj);
	R3DPass::FrameInfo frame;
	if (s_prog == NULL || !R3DPass::frameInfo(frame) || !R3DPass::begin())
		return;

	const Bool lightPass = TheTerrainShadowPass.inDepthPass;
	const Bool mirror    = ShaderClass::Is_Backface_Culling_Inverted() ? TRUE : FALSE;
	const Bool shadowOn  = (TheTerrainShadowPass.shadowTex != NULL && !lightPass) ? TRUE : FALSE;
	R3DPass::setProgram(s_prog);
	R3DPass::State state = TREE_STATE;
	if (lightPass && !TheShowShadowMapDebug)
		state.colorWrite = 0;	// the map needs depth alone
	R3DPass::setState(state);

	float table[1 + SWAY_TYPES][4];
	memset(table, 0, sizeof(table));
	for (Int i = 0; i < swayTypes && i < SWAY_TYPES; ++i)
	{
		table[1 + i][0] = sway[i].X;
		table[1 + i][1] = sway[i].Y;
		table[1 + i][2] = sway[i].Z;
	}
	R3DPass::setUniform(s_uWorldViewProj, worldViewProj, 1);
	R3DPass::setUniform(s_uSway, &table[0][0], 1 + SWAY_TYPES);
	bindStock(0, atlas);
	setShroudAndClouds(clouds);
	setSunShadow(shadowOn);
	setShadeRecord(shadowOn && !mirror, frame, viewProj);

	for (Int b = 0; b < buffers && indexCounts[b] != 0; ++b)
	{
		if (vertices[b] == NULL || indices[b] == NULL)
			continue;
		R3DPass::setBuffers(vertices[b], sizeof(VertexFormatXYZNDUV1), indices[b]);
		R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, 0, vertexCounts[b], 0, indexCounts[b] / 3);
	}
	R3DPass::end();
}

void R3DTrees::shutdown(void)
{
	R3DPass::freeProgram(s_prog);
	s_triedShaders = FALSE;
}
