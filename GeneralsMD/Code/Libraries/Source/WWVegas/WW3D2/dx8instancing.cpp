/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// Ronin @feature 18/02/2026 DX9: Hardware instancing for rigid mesh batching

#include <d3d9.h>
#include <vector>      // Ronin @feature 26/12/2026 DX9: the see-through casters
#include <algorithm>   // Ronin @perf §16 DX9: std::stable_sort over the single-rigid draw-order index array

#include "dx8instancing.h"
#include "dx8wrapper.h"
#include "dx8polygonrenderer.h"
#include "dx8fvf.h"
#include "dx8caps.h"

#include "Common/GlobalData.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/R3DPass.h"	// Ronin @feature 26/12/2026 DX9
#include "W3DDevice/GameClient/R3DShadowMapState.h"	// Ronin @feature 26/12/2026 DX9: is this a depth-only pass
#include "assetmgr.h"
#include "vertmaterial.h"
#include "ww3d.h"   // Ronin @diagnostic 21/06/2026: WW3D::Get_Frame_Count for the per-frame SR counter
#include "statistics.h" // Ronin @diagnostic 02/08/2026: Record_Instanced_Draw (this path bypasses DX8Wrapper)
#include "mesh.h"      // Ronin @perf 07/11/2026 DX9: the additive parts - the mesh, its model's arrays and the shadow pass flag
#include "meshmdl.h"
#include "texture.h"


// Global instance
DX8InstanceManagerClass TheDX8InstanceManager;

// Ronin @feature 23/05/2026 DX9 R2/R3: resolver lives in dx8renderer.cpp.
extern TextureClass* Get_Normal_Map_For_Diffuse_Texture(TextureClass* diffuseTexture);

// Ronin @feature 07/06/2026 DX9: Per-instance lighting payload: the light environment's
// ambient + up to 4 directional lights.
void DX8InstanceManagerClass::Extract_Instance_Lighting(LightEnvironmentClass* lightEnv, InstanceData& inst)
{
	memset(inst.ambient, 0, sizeof(inst.ambient));
	memset(inst.lightDir0, 0, sizeof(inst.lightDir0));
	memset(inst.lightDiffuse0, 0, sizeof(inst.lightDiffuse0));
	memset(inst.lightDir1, 0, sizeof(inst.lightDir1));
	memset(inst.lightDiffuse1, 0, sizeof(inst.lightDiffuse1));
	memset(inst.lightDir2, 0, sizeof(inst.lightDir2));
	memset(inst.lightDiffuse2, 0, sizeof(inst.lightDiffuse2));
	memset(inst.lightDir3, 0, sizeof(inst.lightDir3));
	memset(inst.lightDiffuse3, 0, sizeof(inst.lightDiffuse3));

	if (lightEnv == nullptr) {
		return;
	}

	const Vector3& amb = lightEnv->Get_Equivalent_Ambient();
	inst.ambient[0] = amb.X;
	inst.ambient[1] = amb.Y;
	inst.ambient[2] = amb.Z;

	float* dirs[4] = { inst.lightDir0, inst.lightDir1, inst.lightDir2, inst.lightDir3 };
	float* difs[4] = { inst.lightDiffuse0, inst.lightDiffuse1, inst.lightDiffuse2, inst.lightDiffuse3 };

	const int count = lightEnv->Get_Light_Count();
	int n = 0;
	for (int i = 0; i < count && n < 4; ++i, ++n) {
		const Vector3& d = lightEnv->Get_Light_Direction(i);
		const Vector3& c = lightEnv->Get_Light_Diffuse(i);
		dirs[n][0] = d.X; dirs[n][1] = d.Y; dirs[n][2] = d.Z; dirs[n][3] = 0.0f;
		difs[n][0] = c.X; difs[n][1] = c.Y; difs[n][2] = c.Z; difs[n][3] = 0.0f;
	}

	inst.ambient[3] = (float)n; // numLights
}


namespace
{
 static TextureClass* s_rigidCloudTexture = nullptr;

	// Ronin @bugfix 08/06/2026 DX9: Release the cached rigid cloud texture ref when
	// instancing resources are torn down. The cache intentionally keeps the asset alive
	// across draws, but it must not pin the texture for the rest of the process.
	static void Release_Instance_Texture_Caches()
	{
		if (s_rigidCloudTexture != nullptr) {
			s_rigidCloudTexture->Release_Ref();
			s_rigidCloudTexture = nullptr;
		}
	}

	// Ronin @feature 26/12/2026 DX9: the unit shaders' constants for the pass layer, by their names in RigidInstance.hlsl, RigidInstance_ps.hlsl and
	// ReflectiveRigid_ps.hlsl.
	static R3DPass::Uniform* Vec4_Uniform(const char* name, int count = 1) { return R3DPass::createUniform(name, R3DPass::UNIFORM_VEC4, count); }
	static R3DPass::Uniform* Mat4_Uniform(const char* name) { return R3DPass::createUniform(name, R3DPass::UNIFORM_MAT4, 1); }
	struct RigidUniforms
	{
		// the vertex shader's; the cloud is the pixel shaders' too
		R3DPass::Uniform* viewProj = Mat4_Uniform("g_ViewProj");
		R3DPass::Uniform* matDiffuse = Vec4_Uniform("g_MatDiffuse");
		R3DPass::Uniform* matEmissive = Vec4_Uniform("g_MatEmissive");
		R3DPass::Uniform* matAmbient = Vec4_Uniform("g_MatAmbient");
		R3DPass::Uniform* flags = Vec4_Uniform("g_Flags");
		R3DPass::Uniform* matSources = Vec4_Uniform("g_MatSrcFlags");
		R3DPass::Uniform* cloud = Vec4_Uniform("g_CloudParams");
		R3DPass::Uniform* texGen = Vec4_Uniform("g_TexGenParams");
		R3DPass::Uniform* texRow0 = Vec4_Uniform("g_TexMatrixRow0");
		R3DPass::Uniform* texRow1 = Vec4_Uniform("g_TexMatrixRow1");
		// a mesh's pixels: its normal map and lights, the sun's shadow, the fog of war, the specular switch, the cut-outs' limit
		R3DPass::Uniform* normalMap = Vec4_Uniform("g_NormalMapParams");
		R3DPass::Uniform* lights = Vec4_Uniform("g_PS_Lights", 8);
		R3DPass::Uniform* numLights = Vec4_Uniform("g_PS_NumLights");
		R3DPass::Uniform* lightViewProj = Mat4_Uniform("g_LightViewProj");
		R3DPass::Uniform* shadowParams = Vec4_Uniform("g_ShadowParams");
		R3DPass::Uniform* shadowParams2 = Vec4_Uniform("g_ShadowParams2");
		R3DPass::Uniform* lightViewProjFar = Mat4_Uniform("g_LightViewProjFar");
		R3DPass::Uniform* cascades = Vec4_Uniform("g_CascadeParams");
		R3DPass::Uniform* shroud = Vec4_Uniform("g_ShroudMap");
		R3DPass::Uniform* shadeColour = Vec4_Uniform("g_ShadeColour");
		R3DPass::Uniform* camera = Vec4_Uniform("g_CameraPos");
		R3DPass::Uniform* specular = Vec4_Uniform("g_Specular");
		R3DPass::Uniform* specLight = Vec4_Uniform("g_SpecLight");
		R3DPass::Uniform* specColour = Vec4_Uniform("g_SpecColour");
		R3DPass::Uniform* alphaLimit = Vec4_Uniform("g_AlphaLimit");
		// a shiny panel's: the view, the sky, the ground, last frame, the frame before it, a faded one's body
		R3DPass::Uniform* view = Mat4_Uniform("g_View");
		R3DPass::Uniform* skyMode = Vec4_Uniform("g_SkyMode");
		R3DPass::Uniform* groundUV = Vec4_Uniform("g_GroundUV");
		R3DPass::Uniform* reflKnobs = Vec4_Uniform("g_ReflKnobs");
		R3DPass::Uniform* groundLit = Vec4_Uniform("g_GroundLit");
		R3DPass::Uniform* groundZ = Vec4_Uniform("g_GroundZ");
		R3DPass::Uniform* prevViewProj = Mat4_Uniform("g_PrevViewProj");
		R3DPass::Uniform* prevView = Vec4_Uniform("g_PrevView");
		R3DPass::Uniform* ssr = Vec4_Uniform("g_Ssr");
		R3DPass::Uniform* olderViewProj = Mat4_Uniform("g_OlderViewProj");
		R3DPass::Uniform* olderView = Vec4_Uniform("g_OlderView");
		R3DPass::Uniform* reflMark = Vec4_Uniform("g_ReflMark");
		R3DPass::Uniform* reflVel = Vec4_Uniform("g_ReflVel");
		R3DPass::Uniform* body = Vec4_Uniform("g_Body");
		R3DPass::Uniform* bodyLightScale = Vec4_Uniform("g_BodyLightScale");
		R3DPass::Uniform* bodyLightAdd = Vec4_Uniform("g_BodyLightAdd");
	};

	static const RigidUniforms& Rigid_Uniforms()
	{
		static const RigidUniforms u = RigidUniforms();
		return u;
	}

	// Ronin @feature 26/12/2026 DX9: a material as VertexMaterialClass::Apply sets it, from the material itself; without one white and unlit, as Apply_Null.
	static void Set_Material_Uniforms(VertexMaterialClass* material, bool hasVertexColor)
	{
		const RigidUniforms& u = Rigid_Uniforms();
		Vector3 diffuse(1.0f, 1.0f, 1.0f), emissive(0.0f, 0.0f, 0.0f), ambient(1.0f, 1.0f, 1.0f);
		float opacity = 1.0f;
		float flags[4] = { 0.0f, hasVertexColor ? 1.0f : 0.0f, 0.0f, 0.0f };
		float sources[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		if (material != nullptr) {
			material->Get_Diffuse(&diffuse);
			material->Get_Emissive(&emissive);
			material->Get_Ambient(&ambient);
			opacity = material->Get_Opacity();
			flags[0] = (material->Get_Lighting() && !WW3D::Is_Coloring_Enabled()) ? 1.0f : 0.0f;
			sources[0] = (material->Get_Diffuse_Color_Source() != VertexMaterialClass::MATERIAL) ? 1.0f : 0.0f;
			sources[1] = (material->Get_Ambient_Color_Source() != VertexMaterialClass::MATERIAL) ? 1.0f : 0.0f;
			sources[2] = (material->Get_Emissive_Color_Source() != VertexMaterialClass::MATERIAL) ? 1.0f : 0.0f;
		}
		const float matDiffuse[4]  = { diffuse.X, diffuse.Y, diffuse.Z, opacity };
		const float matEmissive[4] = { emissive.X, emissive.Y, emissive.Z, 0.0f };
		const float matAmbient[4]  = { ambient.X, ambient.Y, ambient.Z, 0.0f };
		R3DPass::setUniform(u.matDiffuse, matDiffuse, 1);
		R3DPass::setUniform(u.matEmissive, matEmissive, 1);
		R3DPass::setUniform(u.matAmbient, matAmbient, 1);
		R3DPass::setUniform(u.flags, flags, 1);
		R3DPass::setUniform(u.matSources, sources, 1);
	}

	// Ronin @feature 26/12/2026 DX9: a W3D shader's blend, depth and cull as the pass layer's state, its colour where the frame's goes (RGB).
	static R3DPass::State Pass_State(const ShaderClass& shader)
	{
		// shader.cpp's tables; the last source factor is 2003's: the frame's colour under ONE_MINUS_SRC_ALPHA's name
		static const R3DPass::Blend SRC[] = { R3DPass::BLEND_ZERO, R3DPass::BLEND_ONE, R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_DEST_COLOR };
		static const R3DPass::Blend DST[] = { R3DPass::BLEND_ZERO, R3DPass::BLEND_ONE, R3DPass::BLEND_SRC_COLOR, R3DPass::BLEND_INV_SRC_COLOR,
			R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_INV_SRC_ALPHA };
		static const R3DPass::Compare DEPTH[] = { R3DPass::CMP_NEVER, R3DPass::CMP_LESS, R3DPass::CMP_EQUAL, R3DPass::CMP_LESS_EQUAL,
			R3DPass::CMP_GREATER, R3DPass::CMP_NOT_EQUAL, R3DPass::CMP_GREATER_EQUAL, R3DPass::CMP_ALWAYS };
		static_assert(ARRAY_SIZE(SRC) == ShaderClass::SRCBLEND_MAX && ARRAY_SIZE(DST) == ShaderClass::DSTBLEND_MAX, "Incorrect array size");
		R3DPass::State s;
		s.src = SRC[shader.Get_Src_Blend_Func()];
		s.dst = DST[shader.Get_Dst_Blend_Func()];
		if (shader.Get_Color_Mask() != ShaderClass::COLOR_WRITE_ENABLE) {	// its depth alone, as ShaderClass::Apply
			s.src = R3DPass::BLEND_ZERO;
			s.dst = R3DPass::BLEND_ONE;
		}
		s.blend = (s.src != R3DPass::BLEND_ONE || s.dst != R3DPass::BLEND_ZERO) ? TRUE : FALSE;
		s.depthTest = TRUE;
		s.depthWrite = (shader.Get_Depth_Mask() == ShaderClass::DEPTH_WRITE_ENABLE) ? TRUE : FALSE;
		s.depthFunc = DEPTH[shader.Get_Depth_Compare()];
		s.depthBias = 0.0f;
		s.slopeBias = 0.0f;
		s.cull = (shader.Get_Cull_Mode() == ShaderClass::CULL_MODE_DISABLE) ? R3DPass::CULL_NONE :
			(ShaderClass::Is_Backface_Culling_Inverted() ? R3DPass::CULL_CCW : R3DPass::CULL_CW);
		s.colorWrite = R3DPass::WRITE_RGB;
		s.frameOwn = FALSE;
		return s;
	}

	static TextureClass* Get_Valid_Rigid_Cloud_Texture()
	{
		if (s_rigidCloudTexture == nullptr) {
			WW3DAssetManager* am = WW3DAssetManager::Get_Instance();
			if (am != nullptr) {
				TextureClass* candidate = am->Get_Texture("TSCloudMed.tga", MIP_LEVELS_ALL);
				if (candidate != nullptr) {
					candidate->Init();
					if (!candidate->Is_Missing_Texture() && candidate->Peek_D3D_Texture() != nullptr) {
						s_rigidCloudTexture = candidate;
					}
					else {
						candidate->Release_Ref();
					}
				}
			}
		}

		// Ronin @bugfix 08/10/2026 DX9: the cached one is invalidated by a device reset like any other; Init() reloads it.
		if (s_rigidCloudTexture != nullptr) {
			s_rigidCloudTexture->Init();
		}
		return s_rigidCloudTexture;
	}
}

// ----------------------------------------------------------------------------

DX8InstanceManagerClass::DX8InstanceManagerClass()
	: m_available(false)
	, m_enabled(true)
	, m_instanceRing(nullptr)
	, m_instanceLayoutCount(0)
	, m_additiveProgram(nullptr)
	, m_rotorProgram(nullptr)
	, m_pendingSingleRigidCount(0)
	, m_srFVF(0)
	, m_srSkinBatch(false)
	, m_instancedRecords(0)
	, m_instancedDrawCalls(0)
	, m_instancedMeshes(0)
	, m_instancedIndividualDraws(0)
	, m_instancedNormalMapped(0)
	, m_instancedNormalMappedMerged(0)
	, m_instancedLightBreaks(0)
	, m_instancedFlushes(0)
	, m_reflectiveDraws(0)
	, m_lastFrameInstancedRecords(0)
	, m_lastFrameInstancedDrawCalls(0)
	, m_lastFrameInstancedMeshes(0)
	, m_lastFrameInstancedIndividualDraws(0)
	, m_lastFrameInstancedNormalMapped(0)
	, m_lastFrameInstancedNormalMappedMerged(0)
	, m_lastFrameInstancedLightBreaks(0)
	, m_lastFrameInstancedFlushes(0)
	, m_lastFrameReflectiveDraws(0)
	, m_instancedStatsFrame(0)
	, m_pendingAdditiveCount(0)
	, m_additiveParts(true)
	, m_additivePartsCount(0)
	, m_additiveDraws(0)
	, m_lastFrameAdditiveParts(0)
	, m_lastFrameAdditiveDraws(0)
{
	memset(m_instanceLayouts, 0, sizeof(m_instanceLayouts));
	memset(m_rigidPrograms, 0, sizeof(m_rigidPrograms));
}

// ----------------------------------------------------------------------------

void DX8InstanceManagerClass::Release_Resources()
{
  Release_Instance_Texture_Caches();

	R3DPass::freeProgram(m_additiveProgram);	// Ronin @feature 26/12/2026 DX9: the pass layer's, the ring before a device reset
	R3DPass::freeProgram(m_rotorProgram);
	for (int v = 0; v < 2; ++v) {
		for (int p = 0; p < RIGID_PROGRAMS; ++p) {
			R3DPass::freeProgram(m_rigidPrograms[v][p]);
		}
	}
	R3DPass::freeBuffer(m_instanceRing);
	for (unsigned i = 0; i < m_instanceLayoutCount; ++i) {
		R3DPass::freeLayout(m_instanceLayouts[i].layout);
	}
	m_instanceLayoutCount = 0;
	m_pendingAdditiveCount = 0;
}

// ----------------------------------------------------------------------------

bool DX8InstanceManagerClass::Load_Instance_Shader()
{
	// Ronin @feature 26/12/2026 DX9: the batch's programs on the pass layer: without and with a colour in the vertices x a solid mesh, a cut-out,
	// a reflection, a faded panel. The last two may be missing: those panels then stay with the stock renderer.
	static const char* const VERTEX_FILES[2] = { "shaders\\RigidInstance_NoColor.vso", "shaders\\RigidInstance.vso" };
	static const char* const PIXEL_FILES[RIGID_PROGRAMS] = { "shaders\\RigidInstance.pso", "shaders\\RigidInstanceCutout.pso",
		"shaders\\ReflectiveRigid.pso", "shaders\\ReflectiveRigidBody.pso" };
	for (int v = 0; v < 2; ++v) {
		for (int p = 0; p < RIGID_PROGRAMS; ++p) {
			m_rigidPrograms[v][p] = R3DPass::loadProgram(VERTEX_FILES[v], PIXEL_FILES[p], (v == 0) ? DX8_FVF_XYZNUV1 : DX8_FVF_XYZNDUV1);
			if (m_rigidPrograms[v][p] == nullptr && (p == RIGID_SOLID || p == RIGID_CUTOUT)) {
				WWDEBUG_SAY(("DX8InstanceManager: Failed loading %s or %s", VERTEX_FILES[v], PIXEL_FILES[p]));
				return false;
			}
		}
	}

	// Ronin @perf 07/11/2026 DX9: the additive parts' PS. Non-fatal: without it they stay in the sorting pool.
	m_additiveProgram = R3DPass::loadProgram("shaders\\RigidInstance.vso", "shaders\\AdditivePart.pso", dynamic_fvf_type);
	if (m_additiveProgram == nullptr) {
		WWDEBUG_SAY(("DX8InstanceManager: AdditivePart.pso not loaded; additive parts stay in the sorting pool"));
	}

	// Ronin @feature 26/12/2026 DX9: without it the rotors cast no shadow.
	m_rotorProgram = R3DPass::loadProgram("shaders\\RotorMap.vso", "shaders\\RotorMap.pso", D3DFVF_XYZ | D3DFVF_TEX1);

	return true;
}

// ----------------------------------------------------------------------------

// Ronin @diagnostic 21/06/2026 DX9: [SR] counters, drawn on screen because we A/B in RELEASE.
// Ronin @cleanup 01/08/2026 §16: g_SR_PerfMode removed with the legacy inline path. g_SR_DrawCount is
// bumped only by Collect_Single_Rigid, so [SR] draws/frame == [INST] recs; reflective counts separately.
static unsigned g_SR_DrawCount      = 0;          // accumulating during the current frame
static unsigned g_SR_LastFrameCount = 0;          // total from the last COMPLETED frame (for the HUD)
static unsigned g_SR_LastFrame      = 0xFFFFFFFFu;
// Ronin @diagnostic 13/11/2026 DX9: true once the panel rolls the [SR] and [INST] counters, once per frame (Roll_Stats_Now).
static bool     s_statsRolledOutside = false;

// Ronin @feature 12/08/2026 DX9: §29 phase 2 — shadow map pushed down from R3DShadowMap.
static IDirect3DBaseTexture9* s_shadowMapTex   = nullptr;
static float                  s_shadowLightVP[16] = { 0 };
static float                  s_shadowTexelOfs  = 0.0f;
static float                  s_shadowDepthBias = 0.0f;
// Ronin @feature 17/08/2026 DX9: §29h-6. The receiver needs the sun direction (N.L fade) and the world
// size of one shadow texel (normal-offset bias). Both are fit-dependent, so they ride down the same
// channel as the matrix rather than being re-derived on this side.
static float                  s_shadowLightDir[3] = { 0.0f, 0.0f, -1.0f };
static float                  s_shadowTexelWorld  = 0.0f;
// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. FAR cascade state, same channel.
static IDirect3DBaseTexture9* s_shadowMapTexFar     = nullptr;
static float                  s_shadowLightVPFar[16] = { 0 };
static float                  s_shadowDepthBiasFar   = 0.0f;
static float                  s_shadowTexelWorldFar  = 0.0f;
// Ronin @feature 10/10/2026 DX9: lighting part 3, step 2. See Set_Shadow_Shade. w stays 0 until it is called: the old 0.45.
static float                  s_shadowShade[4]       = { 0.45f, 0.45f, 0.45f, 0.0f };
// Ronin @feature 12/10/2026 DX9: lighting step 5. See Set_Sky_Reflection. NULL / 0 until it is called: the art's picture.
static IDirect3DCubeTexture9* s_skyCube              = nullptr;
static float                  s_skyReflectMode       = 0.0f;
// Ronin @feature 18/10/2026 DX9: reflections of the ground. See Set_Reflection_Ground. NULL / 0 until it is called: as before.
static IDirect3DTexture9*     s_reflGround           = nullptr;
static float                  s_reflGroundC[16]      = { 0 };
// Ronin @feature 18/10/2026 DX9: screen-space reflections. See Set_Screen_Reflection. NULL / 0 until it is called: off.
static IDirect3DTexture9*     s_ssrColour            = nullptr;
static IDirect3DTexture9*     s_ssrDepth             = nullptr;
static float                  s_ssrC[24]             = { 0 };
static IDirect3DTexture9*     s_ssrOlder             = nullptr;	// the frame before last, for TAA's change mark
static float                  s_ssrOlderC[24]        = { 0 };

void DX8InstanceManagerClass::Set_Shadow_Map(IDirect3DBaseTexture9* tex, const float* lightViewProjT,
                                             float texelOffset, float depthBias,
                                             const float* lightTravelDir, float texelWorldSize)
{
	s_shadowMapTex     = tex;
	s_shadowTexelOfs   = texelOffset;
	s_shadowDepthBias  = depthBias;
	s_shadowTexelWorld = texelWorldSize;
	if (lightViewProjT != nullptr)
		memcpy(s_shadowLightVP, lightViewProjT, sizeof(float) * 16);
	if (lightTravelDir != nullptr)
		memcpy(s_shadowLightDir, lightTravelDir, sizeof(float) * 3);
}

// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. FAR cascade. Separate from Set_Shadow_Map so the
// unbind call in the depth pass and every other caller keep working unchanged.
void DX8InstanceManagerClass::Set_Shadow_Map_Far(IDirect3DBaseTexture9* tex, const float* lightViewProjT,
                                                 float depthBias, float texelWorldSize)
{
	s_shadowMapTexFar     = tex;
	s_shadowDepthBiasFar  = depthBias;
	s_shadowTexelWorldFar = texelWorldSize;
	if (lightViewProjT != nullptr)
		memcpy(s_shadowLightVPFar, lightViewProjT, sizeof(float) * 16);
}

// Ronin @feature 10/10/2026 DX9: lighting part 3 - set by R3DLocalLights, called round Flush_Single_Rigid's draws.
DX8InstanceManagerClass::SunShadeHookFunc DX8InstanceManagerClass::s_SunShadeBegin = nullptr;
DX8InstanceManagerClass::SunShadeHookFunc DX8InstanceManagerClass::s_SunShadeEnd = nullptr;
// Ronin @feature 18/10/2026 DX9: the reflections' change mask - R3DTaa's, set by R3DLocalLights, round the batch's reflections.
DX8InstanceManagerClass::ReflectMaskBeginFunc DX8InstanceManagerClass::s_ReflectMaskBegin = nullptr;
DX8InstanceManagerClass::SunShadeHookFunc DX8InstanceManagerClass::s_ReflectMaskEnd = nullptr;
// Ronin @perf 14/11/2026 DX9: the faded objects' pass, depth first - their records may sort (Build_Single_Rigid_Order).
bool DX8InstanceManagerClass::s_FadedOrderFree = false;

void DX8InstanceManagerClass::Set_Shadow_Shade(const float* rgbw)
{
	if (rgbw != nullptr)
		memcpy(s_shadowShade, rgbw, sizeof(float) * 4);
}

// Ronin @feature 12/10/2026 DX9: lighting step 5 - pushed down by R3DLocalLights each frame. The new cube is taken before the old
// one is let go, so the same cube passed twice stays alive.
void DX8InstanceManagerClass::Set_Sky_Reflection(IDirect3DCubeTexture9* cube, float mode)
{
	if (cube != nullptr)
		cube->AddRef();
	if (s_skyCube != nullptr)
		s_skyCube->Release();
	s_skyCube = cube;
	s_skyReflectMode = mode;
}

// Ronin @feature 18/10/2026 DX9: reflections of the ground - pushed down by R3DLocalLights each frame, as the cube is: the ground
// map (held the same way) and its four constants (c61..c64 in ReflectiveRigid_ps) - its uv, the knobs, its level light and height.
void DX8InstanceManagerClass::Set_Reflection_Ground(IDirect3DTexture9* groundMap, const float* c12to15)
{
	if (groundMap != nullptr)
		groundMap->AddRef();
	if (s_reflGround != nullptr)
		s_reflGround->Release();
	s_reflGround = groundMap;
	if (c12to15 != nullptr)
		memcpy(s_reflGroundC, c12to15, sizeof(s_reflGroundC));
	else
		memset(s_reflGroundC, 0, sizeof(s_reflGroundC));
}

// Ronin @feature 18/10/2026 DX9: screen-space reflections - pushed down by R3DLocalLights every frame: TAA's last frame (borrowed
// for the frame) and six constants (c76..c81) - its view-projection, where its 3D view sits, the march's settings; the frame before.
void DX8InstanceManagerClass::Set_Screen_Reflection(IDirect3DTexture9* prevColour, IDirect3DTexture9* prevDepth, const float* c16to21,
                                                    IDirect3DTexture9* olderColour, const float* c69to74)
{
	s_ssrColour = prevColour;
	s_ssrDepth  = prevDepth;
	if (c16to21 != nullptr && prevColour != nullptr && prevDepth != nullptr)
		memcpy(s_ssrC, c16to21, sizeof(s_ssrC));
	else
		memset(s_ssrC, 0, sizeof(s_ssrC));
	// Ronin @feature 18/10/2026 DX9: c69..c74 even without the older picture: they carry the mark's settings (c74.y = 0: none).
	s_ssrOlder = (prevColour != nullptr) ? olderColour : nullptr;
	if (c69to74 != nullptr && prevColour != nullptr)
		memcpy(s_ssrOlderC, c69to74, sizeof(s_ssrOlderC));
	else
		memset(s_ssrOlderC, 0, sizeof(s_ssrOlderC));
}

// Ronin @perf 13/11/2026 DX9: a faded panel's body light: the reflection's through the two passes' materials (scale x it + add).
static void Panel_Body_Light(VertexMaterialClass* envMaterial, VertexMaterialClass* bodyMaterial, float scale[4], float add[4])
{
	Vector3 dif0(1.0f, 1.0f, 1.0f), dif1(1.0f, 1.0f, 1.0f), emi0(0.0f, 0.0f, 0.0f), emi1(0.0f, 0.0f, 0.0f);
	if (envMaterial != nullptr) {
		envMaterial->Get_Diffuse(&dif0);
		envMaterial->Get_Emissive(&emi0);
	}
	if (bodyMaterial != nullptr) {
		bodyMaterial->Get_Diffuse(&dif1);
		bodyMaterial->Get_Emissive(&emi1);
	}
	const float d0[3] = { dif0.X, dif0.Y, dif0.Z };
	const float d1[3] = { dif1.X, dif1.Y, dif1.Z };
	const float e0[3] = { emi0.X, emi0.Y, emi0.Z };
	const float e1[3] = { emi1.X, emi1.Y, emi1.Z };
	scale[3] = 0.0f;
	add[3] = 0.0f;
	for (int ch = 0; ch < 3; ++ch) {
		scale[ch] = (d0[ch] > 0.001f) ? d1[ch] / d0[ch] : 1.0f;
		add[ch] = e1[ch] - scale[ch] * e0[ch];
	}
}

// Ronin @diagnostic 26/06/2026 DX9 P2: how many category flushes per frame (=> avg batch size).
// Many tiny flushes => per-category pipeline re-setup is the cost; few big ones => it's per-mesh.
static unsigned g_SR_FlushCount          = 0;
static unsigned g_SR_LastFrameFlushCount = 0;

// Accessors for the on-screen readout in W3DDisplay.cpp (kept OUT of the debug-stats system).
unsigned DX8_Get_Single_Rigid_Last_Frame_Draw_Count()  { return g_SR_LastFrameCount; }
unsigned DX8_Get_Single_Rigid_Last_Frame_Flush_Count() { return g_SR_LastFrameFlushCount; }

// Ronin @perf 07/11/2026 DX9: a sorted mesh whose one pass is additive and writes no depth (a rocket's flame, a muzzle flash) is
// collected here instead of going to the sorting pool. False = not such a part, or the switch is off: the caller pools it.
bool DX8InstanceManagerClass::Collect_Additive_Part(
	DX8PolygonRendererClass* renderer,
	MeshClass* mesh,
	LightEnvironmentClass* lightEnv,
	VertexMaterialClass* material,
	TextureClass* texture,
	const ShaderClass& shader,
	const Matrix3D& worldTransform)
{
	if (!m_additiveParts || !Is_Enabled() || m_additiveProgram == nullptr || m_instanceRing == nullptr)
		return false;
	if (renderer == nullptr || mesh == nullptr || lightEnv == nullptr || material == nullptr || texture == nullptr)
		return false;
	if (MeshClass::s_InShadowDepthPass || renderer->Is_Strip() || m_pendingAdditiveCount >= MAX_PENDING_ADDITIVE)
		return false;

	// What AdditivePart_ps reproduces: ONE or SRC_ALPHA onto ONE, no depth write, no alpha test, one texture times the lit colour.
	const ShaderClass::SrcBlendFuncType src = shader.Get_Src_Blend_Func();
	if (shader.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ONE ||
		(src != ShaderClass::SRCBLEND_ONE && src != ShaderClass::SRCBLEND_SRC_ALPHA) ||
		shader.Get_Depth_Mask() != ShaderClass::DEPTH_WRITE_DISABLE ||
		shader.Get_Alpha_Test() != ShaderClass::ALPHATEST_DISABLE ||
		shader.Get_Texturing() != ShaderClass::TEXTURING_ENABLE ||
		shader.Get_Primary_Gradient() != ShaderClass::GRADIENT_MODULATE ||
		shader.Get_Secondary_Gradient() != ShaderClass::SECONDARY_GRADIENT_DISABLE ||
		shader.Get_Post_Detail_Color_Func() != ShaderClass::DETAILCOLOR_DISABLE ||
		shader.Get_Post_Detail_Alpha_Func() != ShaderClass::DETAILALPHA_DISABLE) {
		return false;
	}

	// The geometry is the model's own arrays, copied as the container copied them: one pass, one UV set, no vertex colours,
	// no UV animation, and this renderer draws every triangle of it.
	MeshModelClass* model = mesh->Peek_Model();
	if (model == nullptr || model->Get_Flag(MeshGeometryClass::SKIN) || model->Get_Pass_Count() != 1 ||
		model->Get_UV_Array_Count() != 1 || model->Get_Color_Array(0, false) != nullptr ||
		model->Get_Color_Array(1, false) != nullptr || material->Peek_Mapper(0) != nullptr ||
		renderer->Get_Index_Count() != (unsigned)model->Get_Polygon_Count() * 3) {
		return false;
	}

	Roll_Instancing_Stats_Frame();
	PendingAdditivePart& part = m_pendingAdditive[m_pendingAdditiveCount++];
	memcpy(part.inst.row0, (const float*)&worldTransform[0], sizeof(part.inst.row0));
	memcpy(part.inst.row1, (const float*)&worldTransform[1], sizeof(part.inst.row1));
	memcpy(part.inst.row2, (const float*)&worldTransform[2], sizeof(part.inst.row2));
	Extract_Instance_Lighting(lightEnv, part.inst);
	part.model = model;
	part.texture = texture;
	part.material = material;
	part.shader = shader;
	++m_additivePartsCount;
	return true;
}

// Ronin @perf 07/11/2026 DX9: the collected additive parts, one instanced draw per model / texture / material / shader. Called at the
// end of SortingRendererClass::Flush, after the camera is back: on top of everything the pool drew, as the switch's look says.
void DX8InstanceManagerClass::Flush_Additive_Parts()
{
	const unsigned count = m_pendingAdditiveCount;
	m_pendingAdditiveCount = 0;
	// Ronin @feature 26/12/2026 DX9: a depth-only pass (the MSAA depth prepass) gets nothing from a flame: it writes no depth.
	if (count == 0 || TheTerrainShadowPass.inDepthPass)
		return;

	const R3DPass::Layout* layout = Get_Instance_Layout(dynamic_fvf_type);
	if (layout == nullptr || m_additiveProgram == nullptr || m_instanceRing == nullptr)
		return;
	Roll_Instancing_Stats_Frame();

	// Groups: records that share model, texture, material and shader ride one draw.
	struct PartLess {
		const PendingAdditivePart* p;
		bool operator()(unsigned a, unsigned b) const {
			if (p[a].model != p[b].model) return p[a].model < p[b].model;
			if (p[a].texture != p[b].texture) return p[a].texture < p[b].texture;
			if (p[a].material != p[b].material) return p[a].material < p[b].material;
			return p[a].shader.Get_Bits() < p[b].shader.Get_Bits();
		}
	};
	for (unsigned i = 0; i < count; ++i)
		m_additiveOrder[i] = i;
	const PartLess less = { m_pendingAdditive };
	std::sort(m_additiveOrder, m_additiveOrder + count, less);

	// Every group's model goes into one dynamic VB / IB, once.
	enum { MAX_GROUPS = 256 };
	unsigned groupStart[MAX_GROUPS];
	unsigned groupEnd[MAX_GROUPS];
	unsigned groupVertex[MAX_GROUPS];
	unsigned groupIndex[MAX_GROUPS];
	unsigned groups = 0, totalVerts = 0, totalIndices = 0;
	for (unsigned i = 0; i < count && groups < MAX_GROUPS; ) {
		unsigned end = i + 1;
		while (end < count && !less(m_additiveOrder[i], m_additiveOrder[end]))
			++end;
		MeshModelClass* model = m_pendingAdditive[m_additiveOrder[i]].model;
		const unsigned verts = (unsigned)model->Get_Vertex_Count();
		const unsigned indices = (unsigned)model->Get_Polygon_Count() * 3;
		if (totalVerts + verts > 60000 || totalIndices + indices > 60000)
			break;		// far past anything shipped; the rest are skipped this pass
		groupStart[groups] = i;
		groupEnd[groups] = end;
		groupVertex[groups] = totalVerts;
		groupIndex[groups] = totalIndices;
		totalVerts += verts;
		totalIndices += indices;
		++groups;
		i = end;
	}
	if (groups == 0)
		return;

	DynamicVBAccessClass vbAccess(BUFFER_TYPE_DYNAMIC_DX8, dynamic_fvf_type, (unsigned short)totalVerts);
	DynamicIBAccessClass ibAccess(BUFFER_TYPE_DYNAMIC_DX8, (unsigned short)totalIndices);
	{
		DynamicVBAccessClass::WriteLockClass vbLock(&vbAccess);
		DynamicIBAccessClass::WriteLockClass ibLock(&ibAccess);
		VertexFormatXYZNDUV2* v = vbLock.Get_Formatted_Vertex_Array();
		unsigned short* ix = ibLock.Get_Index_Array();
		for (unsigned g = 0; g < groups; ++g) {
			MeshModelClass* model = m_pendingAdditive[m_additiveOrder[groupStart[g]]].model;
			const Vector3* pos = model->Get_Vertex_Array();
			const Vector3* nrm = model->Get_Vertex_Normal_Array();
			const Vector2* uv = model->Get_UV_Array_By_Index(0);
			const TriIndex* tri = model->Get_Polygon_Array();
			const int verts = model->Get_Vertex_Count();
			for (int i = 0; i < verts; ++i, ++v) {
				v->x = pos[i].X; v->y = pos[i].Y; v->z = pos[i].Z;
				v->nx = (nrm != nullptr) ? nrm[i].X : 0.0f;
				v->ny = (nrm != nullptr) ? nrm[i].Y : 0.0f;
				v->nz = (nrm != nullptr) ? nrm[i].Z : 1.0f;
				v->diffuse = 0xFFFFFFFF;
				v->u1 = (uv != nullptr) ? uv[i].U : 0.0f;
				v->v1 = (uv != nullptr) ? uv[i].V : 0.0f;
				v->u2 = 0.0f; v->v2 = 0.0f;
			}
			const int polys = model->Get_Polygon_Count();
			for (int p = 0; p < polys; ++p) {
				*ix++ = (unsigned short)tri[p].I;
				*ix++ = (unsigned short)tri[p].J;
				*ix++ = (unsigned short)tri[p].K;
			}
		}
	}
	// Ronin @feature 26/12/2026 DX9: on the pass layer.
	const RigidUniforms& u = Rigid_Uniforms();
	const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	float viewProj[16];
	R3DPass::viewProjection(viewProj);
	if (!R3DPass::begin())
		return;
	R3DPass::setProgram(m_additiveProgram);
	R3DPass::setLayout(layout);
	R3DPass::setBuffers(vbAccess, ibAccess);
	R3DPass::setUniform(u.viewProj, viewProj, 1);
	R3DPass::setUniform(u.cloud, zero, 1);	// no cloud projection
	R3DPass::setUniform(u.texGen, zero, 1);	// no texgen
	R3DPass::setUniform(u.texRow0, zero, 1);
	R3DPass::setUniform(u.texRow1, zero, 1);

	for (unsigned g = 0; g < groups; ++g) {
		const PendingAdditivePart& first = m_pendingAdditive[m_additiveOrder[groupStart[g]]];
		const int instances = (int)(groupEnd[g] - groupStart[g]);

		// This group's records, one after another in the ring.
		int offset = 0;
		InstanceData* out = (InstanceData*)R3DPass::openInstances(m_instanceRing, sizeof(InstanceData), instances, &offset);
		if (out == nullptr)
			continue;
		for (int r = 0; r < instances; ++r)
			out[r] = m_pendingAdditive[m_additiveOrder[groupStart[g] + r]].inst;
		R3DPass::closeInstances(m_instanceRing);

		R3DPass::setState(Pass_State(first.shader));
		Set_Material_Uniforms(first.material, true);
		R3DPass::setSampler(0, first.texture->Get_Filter());
		R3DPass::setTexture(0, R3DPass::stockTexture(first.texture));
		R3DPass::setInstances(m_instanceRing, offset, sizeof(InstanceData), instances);
		R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, (int)groupVertex[g], first.model->Get_Vertex_Count(), (int)groupIndex[g], first.model->Get_Polygon_Count());
		++m_additiveDraws;
	}
	R3DPass::end();
}

// Ronin @feature 26/12/2026 DX9: the see-through casters of the depth pass being drawn: their corners in the world, by texture.
struct SeeThroughVertex { Vector3 pos; Vector2 uv; };
struct SeeThroughGroup { TextureClass* texture; std::vector<SeeThroughVertex> verts; std::vector<unsigned short> indices; };
static std::vector<SeeThroughGroup> s_casterGroups;

// Ronin @feature 26/12/2026 DX9: 2003's rule (W3DShadowGeometry::initFromHLOD): see-through casts only where its model says so. Of all shipped
// models that is the rotors, drawn in one pass; a part of a mesh (another renderer has the rest) is left out.
void DX8InstanceManagerClass::Collect_See_Through_Caster(DX8PolygonRendererClass* renderer, MeshClass* mesh)
{
	MeshModelClass* model = (mesh != nullptr) ? mesh->Peek_Model() : nullptr;
	if (m_rotorProgram == nullptr || renderer == nullptr || model == nullptr || !model->Get_Flag(MeshGeometryClass::CAST_SHADOW) ||
		model->Get_Flag(MeshGeometryClass::SKIN) || model->Get_Pass_Count() != 1 ||
		renderer->Get_Index_Count() != (unsigned)model->Get_Polygon_Count() * 3) {
		return;
	}
	TextureClass* texture = model->Peek_Single_Texture(0, 0);
	const Vector2* uv = model->Get_UV_Array_By_Index(0);
	const int verts = model->Get_Vertex_Count();
	if (texture == nullptr || uv == nullptr) {
		return;
	}
	size_t g = 0;
	while (g < s_casterGroups.size() && (s_casterGroups[g].texture != texture || s_casterGroups[g].verts.size() + verts > 65535)) {	// 16-bit indices
		++g;
	}
	if (g == s_casterGroups.size()) {
		s_casterGroups.push_back(SeeThroughGroup());
		s_casterGroups[g].texture = texture;
	}
	SeeThroughGroup& group = s_casterGroups[g];
	const size_t base = group.verts.size();
	const Matrix3D& world = mesh->Get_Transform();
	const Vector3* pos = model->Get_Vertex_Array();
	const TriIndex* tri = model->Get_Polygon_Array();
	group.verts.resize(base + verts);
	for (int i = 0; i < verts; ++i) {
		Matrix3D::Transform_Vector(world, pos[i], &group.verts[base + i].pos);
		group.verts[base + i].uv = uv[i];
	}
	for (int p = 0; p < model->Get_Polygon_Count(); ++p) {
		group.indices.push_back((unsigned short)(base + tri[p].I));
		group.indices.push_back((unsigned short)(base + tri[p].J));
		group.indices.push_back((unsigned short)(base + tri[p].K));
	}
}

void DX8InstanceManagerClass::Forget_See_Through_Casters()
{
	s_casterGroups.clear();		// their textures are the models': valid for the pass alone
}

// Ronin @feature 26/12/2026 DX9: over one another, not added up: two blades take no more than all of the sun. Both sides: a blade is a flat sheet.
bool DX8InstanceManagerClass::Draw_See_Through_Casters(IDirect3DTexture9* target, const float sunViewProj[16], const float along[4], float strength)
{
	bool drawn = false;
	if (!s_casterGroups.empty() && m_rotorProgram != nullptr && R3DPass::begin()) {
		if (R3DPass::setTargetTexture(target)) {
			static const R3DPass::State OVER = { TRUE, R3DPass::BLEND_ONE, R3DPass::BLEND_INV_SRC_ALPHA, FALSE, FALSE, R3DPass::CMP_ALWAYS, 0.0f, 0.0f,
				R3DPass::CULL_NONE, R3DPass::WRITE_RGBA };
			static const R3DPass::Sampler BLADE = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_WRAP };
			static R3DPass::Uniform* const sun = Mat4_Uniform("g_RotorSun");
			static R3DPass::Uniform* const way = Vec4_Uniform("g_RotorAlong");
			static R3DPass::Uniform* const factor = Vec4_Uniform("g_RotorStrength");
			const float strengths[4] = { strength, 0.0f, 0.0f, 0.0f };
			R3DPass::setState(OVER);		// before the clear: the depth pass has colour writes off
			R3DPass::clear(0);
			R3DPass::setProgram(m_rotorProgram);
			R3DPass::setUniform(sun, sunViewProj, 1);
			R3DPass::setUniform(way, along, 1);
			R3DPass::setUniform(factor, strengths, 1);
			R3DPass::setSampler(0, BLADE);
			for (size_t g = 0; g < s_casterGroups.size(); ++g) {
				const SeeThroughGroup& group = s_casterGroups[g];
				R3DPass::setTexture(0, R3DPass::stockTexture(group.texture));
				R3DPass::drawIndexedUP(R3DPass::PRIM_TRIANGLE_LIST, (Int)group.verts.size(), (Int)(group.indices.size() / 3), &group.indices[0],
					&group.verts[0], sizeof(SeeThroughVertex));
			}
			drawn = true;
		}
		R3DPass::end();
	}
	Forget_See_Through_Casters();
	return drawn;
}

// Ronin @bugfix 26/12/2026 DX9: the batch in the middle of a category: what the stock renderer had bound goes back, for the meshes it draws itself.
void DX8InstanceManagerClass::Flush_In_Category()
{
	RenderStateStruct was;
	DX8Wrapper::Get_Render_State(was);
	Flush_Single_Rigid();
	DX8Wrapper::Set_Render_State(was);
	DX8Wrapper::BindLayoutFVF(was.currentFVF, "Flush_In_Category");
}

// Ronin @perf 24/06/2026 DX9 P1: defer one eligible single-rigid mesh into the per-category batch.
// Mirrors Add_Instance, but also remembers the geometry + per-mesh texgen and the category-constant
// material/diffuse/FVF so Flush_Single_Rigid can set the programmable pipeline exactly once.
bool DX8InstanceManagerClass::Collect_Single_Rigid(
	DX8PolygonRendererClass* renderer,
	DWORD geometryFVF,
	LightEnvironmentClass* lightEnv,
	VertexMaterialClass* material,
	TextureClass* diffuseTexture,
	const Matrix3D& worldTransform,
	const RigidTexGen& texGen,
	const ShaderClass& shader,
	int baseVertex)
{

	// Ronin @bugfix 31/07/2026 §16 DX9: strips can NEVER be collected -- Flush_Single_Rigid draws every
	// record with Render_Instanced (D3DPT_TRIANGLELIST, index_count/3), which is wrong for strip indices.
	// CHOKEPOINT guard: the BLENDED overlay branch reaches here without consulting
	// allowProgrammableRigidFallback (it can't -- overlays are multi-pass and that gate requires
	// Get_Pass_Count()==1), so the gate's !Is_Strip() term cannot cover this path. Returning false makes
	// the caller fall through to legacy FFP, which handles strips correctly.
	if (renderer == nullptr || renderer->Is_Strip()) {
		return false;
	}

	// If the per-category batch is full, flush what we have to make room (same category state).
	if (m_pendingSingleRigidCount >= MAX_PENDING_SINGLE_RIGID) {
		Flush_In_Category();
	}

	PendingSingleRigid& rec = m_pendingSingleRigid[m_pendingSingleRigidCount];
	memcpy(rec.inst.row0, (const float*)&worldTransform[0], sizeof(rec.inst.row0));
	memcpy(rec.inst.row1, (const float*)&worldTransform[1], sizeof(rec.inst.row1));
	memcpy(rec.inst.row2, (const float*)&worldTransform[2], sizeof(rec.inst.row2));
	rec.lightEnv = lightEnv;
	rec.renderer = renderer;
	rec.texGen   = texGen;
	rec.diffuse  = diffuseTexture; // per-record: a container flush spans many texture-categories
	rec.material = material;
	rec.shader   = m_collectFadeOn ? m_collectFadeShader : shader;	// per-record render state (blend/z/alpha-test/cull)
	rec.fade     = m_collectFadeOn ? m_collectFade : 0.0f;	// Ronin @feature 12/11/2026 DX9: a faded mesh (Set_Collect_Fade)
	rec.shroud   = (lightEnv == nullptr) || !lightEnv->Is_Fog_Dimmed();	// Ronin @bugfix 08/10/2026 DX9: see the flush
	rec.baseVertex = baseVertex;	// Ronin @feature 05/11/2026 DX9: drawn from there (Render_Instanced)
	rec.kind         = 0;	// Ronin @perf 13/11/2026 DX9: a rigid mesh; Collect_Reflective_Rigid marks a reflective panel
	rec.bodyTexture  = nullptr;
	rec.bodyMaterial = nullptr;
	m_pendingSingleRigidCount++;

	// Container-constant: every mesh in a DX8RigidFVFCategoryContainer shares one FVF (one decl/VB).
	m_srFVF = geometryFVF;
	// Ronin @bugfix 05/11/2026 DX9: a skin container's batch - its layout has a colour channel no skin fills (container-constant too).
	m_srSkinBatch = (renderer->Get_Mesh_Model_Class() != nullptr) && renderer->Get_Mesh_Model_Class()->Get_Flag(MeshGeometryClass::SKIN);

	// Keep the on-screen [SR] readout accurate now that meshes route through Collect, not Draw.
	{
		const unsigned f = WW3D::Get_Frame_Count();
		if (!s_statsRolledOutside && f != g_SR_LastFrame) {	// Ronin @diagnostic 13/11/2026 DX9: unless the panel rolls them (Roll_Stats_Now)
			g_SR_LastFrameCount = g_SR_DrawCount;
			g_SR_LastFrameFlushCount = g_SR_FlushCount;
			g_SR_LastFrame = f;
			g_SR_DrawCount = 0;
			g_SR_FlushCount = 0;
		}
		++g_SR_DrawCount;
	}

	return true;
}

// Ronin @perf 13/11/2026 DX9: a reflective panel's reflection pass into this batch (drawn with ReflectiveRigid.pso), or, while Set_Collect_Fade
// is on, with its body (ReflectiveRigidBody.pso; none for a one-pass mesh). False = the stock renderer's.
// Ronin @feature 26/12/2026 DX9: drawNow: the batch with it on the spot, for a panel whose next pass may draw outside the batch.
bool DX8InstanceManagerClass::Collect_Reflective_Rigid(
	DX8PolygonRendererClass* renderer,
	DWORD geometryFVF,
	LightEnvironmentClass* lightEnv,
	VertexMaterialClass* material,
	TextureClass* envTexture,
	const Matrix3D& worldTransform,
	const ShaderClass& shader,
	TextureClass* bodyTexture,
	VertexMaterialClass* bodyMaterial,
	bool drawNow)
{
	const R3DPass::Program* const* programs = m_rigidPrograms[((geometryFVF & D3DFVF_DIFFUSE) != 0) ? 1 : 0];
	if (programs[RIGID_REFLECTION] == nullptr || (m_collectFadeOn && programs[RIGID_FADED_PANEL] == nullptr)) {
		return false;
	}
	const RigidTexGen noTexGen = {};	// the reflection's coordinates come from its pixel shader
	if (!Collect_Single_Rigid(renderer, geometryFVF, lightEnv, material, envTexture, worldTransform, noTexGen, shader)) {
		return false;
	}
	PendingSingleRigid& rec = m_pendingSingleRigid[m_pendingSingleRigidCount - 1];
	rec.kind         = m_collectFadeOn ? 2 : 1;
	rec.bodyTexture  = m_collectFadeOn ? bodyTexture : nullptr;
	rec.bodyMaterial = m_collectFadeOn ? bodyMaterial : nullptr;
	if (drawNow) {
		Flush_In_Category();
	}
	return true;
}

// Ronin @perf 30/07/2026 §16 DX9: opaque == the single-rigid gate's blend contract. Anything else in the
// pending array is a blended diffuse overlay (ENABLE_BLENDED_RIGID collects those here too) and acts as a
// SORT BARRIER below, so alpha compositing order stays byte-for-byte what it is today.
static inline bool Single_Rigid_Shader_Is_Opaque(const ShaderClass& shader)
{
	return shader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE &&
		shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ZERO;
}

// Ronin @perf §16 DX9: total order on the merge key, so records that can share ONE instanced draw end up
// adjacent. Decreasing significance: render state -> material -> diffuse -> geometry -> texGen.
// Deliberately does NOT consider lighting: per-instance lights ride stream 1 (VS side), and the per-DRAW
// PS light set only ever BREAKS a run (Single_Rigid_Records_Merge), it never reorders records.
bool DX8InstanceManagerClass::Single_Rigid_Order_Less(const PendingSingleRigid& a, const PendingSingleRigid& b)
{
	// Ronin @perf 13/11/2026 DX9: the pixel shader first - a rigid mesh, a reflection, a faded panel (Collect_Reflective_Rigid).
	if (a.kind != b.kind) return a.kind < b.kind;

	// Render state (blend/z/alpha-test/cull) — the most expensive swap in the flush, so it sorts first.
	const unsigned aBits = a.shader.Get_Bits();
	const unsigned bBits = b.shader.Get_Bits();
	if (aBits != bBits) return aBits < bBits;

	// VS material constants (c7..c13).
	if (a.material != b.material) return a.material < b.material;

	// s0 diffuse — and through it the optional <diffuse>_NRM bound on s2.
	if (a.diffuse != b.diffuse) return a.diffuse < b.diffuse;

	// Geometry: the same 6 fields the old Polygon_Renderers_Are_Equivalent compared, expressed as an
	// ordering. Two DIFFERENT renderers with identical fields ARE the same geometry (meshes registered
	// into one container VB/IB) and must compare equal here, or they could never merge.
	DX8PolygonRendererClass* ra = a.renderer;
	DX8PolygonRendererClass* rb = b.renderer;
	if (ra != rb) {
		if (ra->Get_Vertex_Offset()      != rb->Get_Vertex_Offset())      return ra->Get_Vertex_Offset()      < rb->Get_Vertex_Offset();
		if (ra->Get_Index_Offset()       != rb->Get_Index_Offset())       return ra->Get_Index_Offset()       < rb->Get_Index_Offset();
		if (ra->Get_Index_Count()        != rb->Get_Index_Count())        return ra->Get_Index_Count()        < rb->Get_Index_Count();
		if (ra->Get_Min_Vertex_Index()   != rb->Get_Min_Vertex_Index())   return ra->Get_Min_Vertex_Index()   < rb->Get_Min_Vertex_Index();
		if (ra->Get_Vertex_Index_Range() != rb->Get_Vertex_Index_Range()) return ra->Get_Vertex_Index_Range() < rb->Get_Vertex_Index_Range();
		if (ra->Is_Strip()               != rb->Is_Strip())               return (int)ra->Is_Strip() < (int)rb->Is_Strip();
	}
	// Ronin @feature 05/11/2026 DX9: two soldiers of one model share a renderer but not their vertices - never one draw.
	if (a.baseVertex != b.baseVertex) return a.baseVertex < b.baseVertex;

	// texGen is per-MESH, not per-category: live scrolling treads carry their own customUVOffset, so they
	// land in separate runs and draw individually (correct, and better than the old instancing, which
	// excluded material-override meshes wholesale). Rows compare as raw bytes — exact-equality consistent
	// and immune to a NaN breaking the strict weak ordering std::sort requires.
	if (a.texGen.enabled != b.texGen.enabled)       return (int)a.texGen.enabled < (int)b.texGen.enabled;
	if (a.texGen.sourceMode != b.texGen.sourceMode) return a.texGen.sourceMode < b.texGen.sourceMode;
	int cmp = memcmp(a.texGen.row0, b.texGen.row0, sizeof(a.texGen.row0));
	if (cmp != 0) return cmp < 0;
	cmp = memcmp(a.texGen.row1, b.texGen.row1, sizeof(a.texGen.row1));
	if (cmp != 0) return cmp < 0;

	// Ronin @bugfix 08/10/2026 DX9: the shroud switch (c23). Last in the key: a ghost object's records never share a draw with lit ones.
	if (a.shroud != b.shroud) return (int)a.shroud < (int)b.shroud;

	// Ronin @feature 12/11/2026 DX9: faded records share a draw with faded ones only; the fade rides the instance. Only an alpha-tested
	// one keys on its value (the test's reference is set per fade): stealth pulses each unit on its own phase, so fades rarely match.
	if ((a.fade > 0.0f) != (b.fade > 0.0f)) return (int)(a.fade > 0.0f) < (int)(b.fade > 0.0f);
	if (a.fade != b.fade && a.shader.Get_Alpha_Test() == ShaderClass::ALPHATEST_ENABLE) return a.fade < b.fade;

	// Ronin @perf 13/11/2026 DX9: a faded panel's body - its texture, and its material for the light scale.
	if (a.bodyTexture != b.bodyTexture) return a.bodyTexture < b.bodyTexture;
	if (a.bodyMaterial != b.bodyMaterial) return a.bodyMaterial < b.bodyMaterial;

	return false; // equal on the whole merge key -> these two can share one instanced draw
}

// Ronin @perf 30/07/2026 §16 DX9: can these two records ride ONE instanced draw? Equality is DERIVED from
// the sort comparator so the two can't drift apart. requireLightMatch applies only to normal-mapped runs:
// the PS reads its lights from per-DRAW constants c3..c11, so they may merge only on identical payloads.
// Rationale: InstancingMergePlan.md §11a / §11c.1.
bool DX8InstanceManagerClass::Single_Rigid_Records_Merge(
	const PendingSingleRigid& a, const PendingSingleRigid& b, bool requireLightMatch)
{
	if (Single_Rigid_Order_Less(a, b) || Single_Rigid_Order_Less(b, a)) {
		return false;
	}

	if (requireLightMatch) {
		// ambient (rgb + numLights in .w) + 4x (direction, diffuse): one contiguous block in InstanceData.
		// Ronin @feature 12/11/2026 DX9: less light 0's w - the record's fade, read per instance; the pixel shader reads only xyz.
		const size_t ambientAndDir0 = sizeof(a.inst.ambient) + 3 * sizeof(float);
		const size_t restOfLights =
			sizeof(a.inst.lightDiffuse0) +
			sizeof(a.inst.lightDir1) + sizeof(a.inst.lightDiffuse1) + sizeof(a.inst.lightDir2) +
			sizeof(a.inst.lightDiffuse2) + sizeof(a.inst.lightDir3) + sizeof(a.inst.lightDiffuse3);
		if (memcmp(&a.inst.ambient, &b.inst.ambient, ambientAndDir0) != 0 ||
			memcmp(&a.inst.lightDiffuse0, &b.inst.lightDiffuse0, restOfLights) != 0) {
			return false;
		}
	}

	return true;
}

// Ronin @perf §16 DX9: build the draw order for one flush. Opaque records are sorted into merge runs; a
// BLENDED record keeps its exact collection position and nothing sorts across it, so alpha compositing
// order is unchanged from today. O(N log N) over a compact array (~hundreds of entries per container) —
// NOT a pointer-chasing list walk. That distinction is the whole point of the merge: the old bucket pass
// paid a second cache-missing traversal of render_task_head for the same information.
//
// Ronin @bugfix 02/08/2026 DX9: stable_sort — deterministic order for records tying on the full merge
// key. Did NOT fix the §19e.2 shimmer (that was volumetric shadows, §20); kept as correct on its own.
void DX8InstanceManagerClass::Build_Single_Rigid_Order(unsigned count)
{
	for (unsigned k = 0; k < count; ++k) {
		m_srOrder[k] = k;
	}

	const PendingSingleRigid* recs = m_pendingSingleRigid;

	unsigned i = 0;
	while (i < count) {
		if (!Single_Rigid_Shader_Is_Opaque(recs[i].shader)) {
			// Ronin @perf 14/11/2026 DX9: a barrier, drawn where it was collected - but in the faded pass (s_FadedOrderFree) a run of one texture's
			// blended records sorts like an opaque run: their depth is already down, so the order changes no pixel.
			unsigned j = i + 1;
			while (s_FadedOrderFree && j < count && !Single_Rigid_Shader_Is_Opaque(recs[j].shader) &&
				recs[j].kind == recs[i].kind && recs[j].shader.Get_Bits() == recs[i].shader.Get_Bits() &&
				recs[j].diffuse == recs[i].diffuse && recs[j].bodyTexture == recs[i].bodyTexture) {
				++j;
			}
			if ((j - i) > 1) {
				std::stable_sort(m_srOrder + i, m_srOrder + j,
					[recs](unsigned lhs, unsigned rhs) { return Single_Rigid_Order_Less(recs[lhs], recs[rhs]); });
			}
			i = j;
			continue;
		}
		unsigned j = i + 1;
		while (j < count && Single_Rigid_Shader_Is_Opaque(recs[j].shader)) {
			++j;
		}
		if ((j - i) > 1) {
			std::stable_sort(m_srOrder + i, m_srOrder + j,
				[recs](unsigned lhs, unsigned rhs) { return Single_Rigid_Order_Less(recs[lhs], recs[rhs]); });
		}
		i = j;
	}
}

// Ronin @feature 26/12/2026 DX9: how the batch samples: a picture that repeats, a map smooth or as it is, the sky's cube.
static const R3DPass::Sampler PICTURE_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_WRAP };
// Ronin @bugfix 26/12/2026 DX9: a faded panel's body on s13, which the stock filters do not know: as they read a picture on stage 0, 16x.
static const R3DPass::Sampler BODY_SAMPLER = { R3DPass::FILTER_ANISOTROPIC, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_WRAP, 16 };
static const R3DPass::Sampler MAP_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler POINT_SAMPLER = { R3DPass::FILTER_POINT, R3DPass::FILTER_POINT, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler CUBE_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_CLAMP };

// Ronin @feature 26/12/2026 DX9: what holds for a whole batch: the camera, the clouds, the sun's shadow map, the fog of war - whose
// four values come back in shroud, all 0 without one: a ghost object goes without it.
static void Set_Batch_Uniforms(const float viewProj[16], const float camera[4], bool clouds, float shroud[4])
{
	const RigidUniforms& u = Rigid_Uniforms();
	const float off[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	R3DPass::setUniform(u.viewProj, viewProj, 1);
	R3DPass::setUniform(u.camera, camera, 1);	// Ronin @feature 18/10/2026 DX9: 3b - for the W3D specular switch

	TextureClass* cloudTex = clouds ? Get_Valid_Rigid_Cloud_Texture() : nullptr;
	float cloud[4] = { (cloudTex != nullptr) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	if (cloudTex != nullptr) {
		W3DShaderManager::getCloudMapState(&cloud[1], &cloud[2], &cloud[3]);
		R3DPass::setSampler(1, PICTURE_SAMPLER);
	}
	R3DPass::setUniform(u.cloud, cloud, 1);
	R3DPass::setTexture(1, R3DPass::stockTexture(cloudTex));

	// Ronin @feature 12/08/2026 DX9: §29 phase 2 — shadow map on s3, once per flush (batch-invariant).
	// LINEAR filtering is what triggers hardware PCF on an NVIDIA depth texture.
	if (s_shadowMapTex != nullptr) {
		const float params[4] = { 1.0f, s_shadowDepthBias, s_shadowTexelOfs, s_shadowTexelOfs };
		// Ronin @feature 17/08/2026 DX9: §29h-6. c17 = sun travel direction + texel world size, for the
		// receiver's N.L fade and normal-offset bias.
		const float sun[4] = { s_shadowLightDir[0], s_shadowLightDir[1], s_shadowLightDir[2], s_shadowTexelWorld };
		const float cascades[4] = { s_shadowDepthBiasFar, s_shadowTexelWorldFar, (s_shadowMapTexFar != nullptr) ? 2.0f : 1.0f, 0.0f };
		R3DPass::setUniform(u.lightViewProj, s_shadowLightVP, 1);
		R3DPass::setUniform(u.shadowParams, params, 1);
		R3DPass::setUniform(u.shadowParams2, sun, 1);
		R3DPass::setUniform(u.lightViewProjFar, s_shadowLightVPFar, 1);
		R3DPass::setUniform(u.cascades, cascades, 1);
		// Ronin @feature 10/10/2026 DX9: lighting part 3, step 2 - c24: what a sun shadow leaves on this map, and how far to follow it.
		R3DPass::setUniform(u.shadeColour, s_shadowShade, 1);
		R3DPass::setSampler(3, MAP_SAMPLER);
		R3DPass::setSampler(4, MAP_SAMPLER);
		// Ronin @feature 09/09/2026 DX9: §29i.3 step 2.
		// fxc cannot branch around tex2Dproj, so s4 is sampled even at count 1 — bind the near map as a
		// stand-in rather than leave a NULL sampler.
		R3DPass::setTexture(3, s_shadowMapTex);
		R3DPass::setTexture(4, (s_shadowMapTexFar != nullptr) ? s_shadowMapTexFar : s_shadowMapTex);
	} else {
		R3DPass::setUniform(u.shadowParams, off, 1);
		R3DPass::setTexture(3, nullptr);
		R3DPass::setTexture(4, nullptr);
	}

	// Ronin @bugfix 19/09/2026 DX9: shroud on s5 + c23, once per flush (batch-invariant). It used to arrive as a SECOND
	// fixed-function pass whose coverage was decided by a depth compare; on an alpha mesh that compare also passed on
	// texels the mesh never wrote, so the fog edge painted a black box around every light and flag. Sampled here it is
	// per pixel and carries this mesh's own alpha. c23.zw == 0 means the map has no shroud and the PS skips it.
	memset(shroud, 0, 4 * sizeof(float));
	TextureClass* shroudTex = W3DShaderManager::getShroudTexture();
	const bool shroudActive = (shroudTex != nullptr) &&
		(W3DShaderManager::getShroudMapState(&shroud[0], &shroud[1], &shroud[2], &shroud[3]) != 0);
	if (shroudActive) {
		// Match the overlay's own sampling: CLAMP both axes, no mips, and the shroud's point/linear option.
		const bool points = shroudTex->Get_Filter().Get_Min_Filter() == TextureFilterClass::FILTER_TYPE_NONE;
		R3DPass::setSampler(5, points ? POINT_SAMPLER : MAP_SAMPLER);
	}
	R3DPass::setTexture(5, shroudActive ? shroudTex->Peek_D3D_Texture() : nullptr);
}

// Ronin @feature 26/12/2026 DX9: what the batch's reflections share: the view, the sky, the ground, last frame's picture and depth.
// True = screen-space reflections are on.
static bool Set_Reflection_Uniforms(const float view[16])
{
	const RigidUniforms& u = Rigid_Uniforms();
	R3DPass::setUniform(u.view, view, 1);

	const float sky[4] = { (s_skyCube != nullptr) ? s_skyReflectMode : 0.0f, 0.0f, 0.0f, 0.0f };
	R3DPass::setUniform(u.skyMode, sky, 1);
	R3DPass::setSampler(6, CUBE_SAMPLER);
	R3DPass::setTexture(6, s_skyCube);

	float ground[16];
	memcpy(ground, s_reflGroundC, sizeof(ground));
	if (s_reflGround == nullptr)
		ground[4] = 0.0f;
	R3DPass::setUniform(u.groundUV, &ground[0], 1);
	R3DPass::setUniform(u.reflKnobs, &ground[4], 1);
	R3DPass::setUniform(u.groundLit, &ground[8], 1);
	R3DPass::setUniform(u.groundZ, &ground[12], 1);
	R3DPass::setSampler(7, MAP_SAMPLER);
	R3DPass::setTexture(7, s_reflGround);

	const bool ssrOn = (s_ssrColour != nullptr) && (s_ssrDepth != nullptr) && !ShaderClass::Is_Backface_Culling_Inverted();
	float ssr[24];
	memcpy(ssr, s_ssrC, sizeof(ssr));
	if (!ssrOn)
		ssr[20] = 0.0f;
	R3DPass::setUniform(u.prevViewProj, &ssr[0], 1);
	R3DPass::setUniform(u.prevView, &ssr[16], 1);
	R3DPass::setUniform(u.ssr, &ssr[20], 1);
	R3DPass::setSampler(8, MAP_SAMPLER);
	R3DPass::setSampler(9, POINT_SAMPLER);	// the depth is packed: never blended
	R3DPass::setTexture(8, ssrOn ? s_ssrColour : nullptr);
	R3DPass::setTexture(9, ssrOn ? s_ssrDepth : nullptr);
	return ssrOn;
}

// Ronin @feature 26/12/2026 DX9: the reflections' change mark: the change mask on target 1 where wanted (R3DTaa's hook), its values,
// the frame before last, and the mover mark's two velocities (packed: never blended). TRUE = bound: Clear_Reflect_Mark after the draws.
static bool Set_Reflect_Mark(bool wanted)
{
	const RigidUniforms& u = Rigid_Uniforms();
	ReflectMarkInputs in = { nullptr, nullptr, { 0.0f, 0.0f, 0.0f, 0.0f } };
	const bool bound = wanted && DX8InstanceManagerClass::s_ReflectMaskBegin != nullptr &&
		DX8InstanceManagerClass::s_ReflectMaskEnd != nullptr && DX8InstanceManagerClass::s_ReflectMaskBegin(in);
	float mark[24];
	memcpy(mark, s_ssrOlderC, sizeof(mark));
	mark[20] = bound ? 1.0f : 0.0f;
	R3DPass::setUniform(u.olderViewProj, &mark[0], 1);
	R3DPass::setUniform(u.olderView, &mark[16], 1);
	R3DPass::setUniform(u.reflMark, &mark[20], 1);
	R3DPass::setUniform(u.reflVel, in.c75, 1);
	R3DPass::setSampler(10, MAP_SAMPLER);
	R3DPass::setSampler(11, POINT_SAMPLER);
	R3DPass::setSampler(12, POINT_SAMPLER);
	R3DPass::setTexture(10, bound ? s_ssrOlder : nullptr);
	R3DPass::setTexture(11, in.velocity);
	R3DPass::setTexture(12, in.velocityBefore);
	return bound;
}

static void Clear_Reflect_Mark()
{
	DX8InstanceManagerClass::s_ReflectMaskEnd();
	R3DPass::setTexture(11, nullptr);
	R3DPass::setTexture(12, nullptr);
}

// Ronin @feature 26/12/2026 DX9: a faded panel's body, its texture (or none) and its light.
static void Set_Panel_Body(VertexMaterialClass* envMaterial, VertexMaterialClass* bodyMaterial, TextureClass* bodyTexture)
{
	const RigidUniforms& u = Rigid_Uniforms();
	const float body[4] = { (bodyTexture != nullptr) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	float scale[4], add[4];
	Panel_Body_Light(envMaterial, bodyMaterial, scale, add);
	R3DPass::setUniform(u.body, body, 1);
	R3DPass::setUniform(u.bodyLightScale, scale, 1);
	R3DPass::setUniform(u.bodyLightAdd, add, 1);
	R3DPass::setSampler(13, BODY_SAMPLER);
	R3DPass::setTexture(13, R3DPass::stockTexture(bodyTexture));
}

// Ronin @perf 30/07/2026 §16 DX9 AUTO-INSTANCING: draw this container's whole single-rigid batch with ONE
// ring lock and ONE programmable-state setup/teardown, collapsing each maximal run of records that share
// full pipeline state + geometry into ONE instanced DrawIndexedPrimitive. This REPLACES the old instancing
// bucket pass, which walked the per-category render-task linked list a SECOND time (pointer chasing +
// cache misses, ~60 fps fixed) to rediscover groups this array already contains. Same technique as
// Unreal's FMeshDrawCommand::MatchesForDynamicInstancing: sort the collected draws, merge identical runs.
void DX8InstanceManagerClass::Flush_Single_Rigid()
{
	// Ronin @perf §16 DX9: minimum identical records before we collapse them into ONE instanced draw. 2
	// matches the old bucket pass's minInstancedBatchSize so the numbers stay comparable. SWEEP this
	// (2/4/8) on a DENSE map — on a normal map almost nothing reaches it, which is exactly the intent:
	// instancing is free when it can't help. The threshold does NOT affect the ordering cost.
	static const unsigned MIN_INSTANCED_RUN = 2u;

	const unsigned count = m_pendingSingleRigidCount;
	if (count == 0) {
		return;
	}
	++g_SR_FlushCount; // P2 diagnostic: count non-empty container flushes this frame
	m_pendingSingleRigidCount = 0; // consume now so a re-entrant Collect (full) can't recurse

	const bool hasVertexColor = (m_srFVF & D3DFVF_DIFFUSE) != 0;
	const R3DPass::Program* const* programs = m_rigidPrograms[hasVertexColor ? 1 : 0];
	const R3DPass::Layout* layout = Get_Instance_Layout(m_srFVF);
	if (layout == nullptr || m_instanceRing == nullptr || programs[RIGID_SOLID] == nullptr || programs[RIGID_CUTOUT] == nullptr || !R3DPass::ready()) {
		return;
	}

	// --- Order the records so mergeable ones are adjacent (and a run's ring slots contiguous) ---------
	Build_Single_Rigid_Order(count);

	// --- Fill per-instance lighting and upload the whole batch to the ring (ONE lock) ----------
	int ringOffset = 0;
	InstanceData* dst = (InstanceData*)R3DPass::openInstances(m_instanceRing, sizeof(InstanceData), (int)count, &ringOffset);
	if (dst == nullptr) {
		WWDEBUG_SAY(("DX8InstanceManager: Single-rigid batch: no room in the instance ring"));
		return;
	}
	// Upload in DRAW order: ring slot k holds the record drawn at position k, so a merged run [i, i+L)
	// occupies contiguous slots i .. i+L-1 — what an instanced draw requires.
	for (unsigned k = 0; k < count; ++k) {
		PendingSingleRigid& rec = m_pendingSingleRigid[m_srOrder[k]];
		Extract_Instance_Lighting(rec.lightEnv, rec.inst); // no device queries
		rec.inst.lightDir0[3] = rec.fade;	// Ronin @feature 12/11/2026 DX9: the fade rides light 0's spare w (RigidInstance VS)
		dst[k] = rec.inst;
	}
	R3DPass::closeInstances(m_instanceRing);

	// Ronin @diagnostic §16 DX9: [INST] reports the MERGED flush now (self-contained per-frame roll —
	// do NOT go back to Begin/End_Frame_Statistics, they are double-bracketed and reset mid-frame).
	Roll_Instancing_Stats_Frame();
	m_instancedRecords += count;
	++m_instancedFlushes;

	// Ronin @feature 26/12/2026 DX9: on the pass layer, once for the whole batch. The camera first: it brings the container's vertices and
	// indices to the device too.
	float viewProj[16], view[16], camera[4], shroud[4];
	R3DPass::viewProjection(viewProj);
	R3DPass::view(view);
	R3DPass::eyePosition(camera);
	if (!R3DPass::begin()) {
		return;
	}
	const RigidUniforms& u = Rigid_Uniforms();
	const float off[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	// Ronin @bugfix 26/08/2026 DX9: match the terrain's night rule (BaseHeightMapRenderObjClass::
	// useCloud). Without it rigid meshes kept sampling the cloud after dark while terrain and trees
	// had dropped it.
	const bool clouds =
		(TheGlobalData != nullptr) &&
		TheGlobalData->m_useCloudMap &&
		(TheGlobalData->m_timeOfDay != TIME_OF_DAY_NIGHT) &&
		((m_srFVF & D3DFVF_DIFFUSE) == 0 || m_srSkinBatch);	// Ronin @bugfix 05/11/2026 DX9: the skin buffer's colour is empty - clouds, as the old path
	Set_Batch_Uniforms(viewProj, camera, clouds, shroud);
	R3DPass::setStockBuffers();
	R3DPass::setSampler(2, PICTURE_SAMPLER);

	// --- Draw loop. State that varies between texture-categories (shader, material, diffuse, normal map,
	// texGen) is swapped only when it changes; the sort put like with like, so these swaps happen about
	// once per distinct state, and the run-length scan then collapses whatever is left. -----------------
	VertexMaterialClass* lastMaterial = nullptr;
	TextureClass*        lastDiffuse  = nullptr;
	bool                 haveMaterial = false;
	bool                 haveDiffuse  = false;
	TextureClass*        curNormalMap = nullptr;     // ref owned here; released on change/teardown
	bool                 normalMapActive = false;
	RigidTexGen          lastTexGen;
	bool                 haveLastTexGen = false;
	unsigned             lastShaderBits = 0;
	bool                 haveShader = false;
	bool                 lastShroud = true;
	bool                 haveShroud = false;
	bool                 haveSpec = false;            // Ronin @feature 18/10/2026 DX9: 3b - the specular switch's c26
	bool                 lastSpecOn = false;
	VertexMaterialClass* lastSpecMaterial = nullptr;
	int                  lastAlphaRef = -1;           // Ronin @feature 26/12/2026 DX9: the cut-outs' limit, -1 = not set yet
	unsigned             lastShadeWrite = 0;
	// Ronin @perf 13/11/2026 DX9: reflective panels in the batch - the kind being drawn (0 rigid, 1 a reflection, 2 a faded panel),
	// the reflection's frame state and change mask, the last body and normal-map source.
	int                  curKind = -1;
	int                  curPixel = -1;
	bool                 reflFrameBound = false;
	bool                 reflSsrOn = false;
	bool                 reflMarkOn = false;
	bool                 haveBody = false;
	TextureClass*        lastBody = nullptr;
	VertexMaterialClass* lastBodyMaterial = nullptr;
	VertexMaterialClass* lastBodyEnvMaterial = nullptr;
	TextureClass*        lastNormalSource = nullptr;

	unsigned i = 0;
	while (i < count) {
		PendingSingleRigid& rec = m_pendingSingleRigid[m_srOrder[i]];

		// Ronin @perf 13/11/2026 DX9: a rigid mesh, a reflection or a faded panel: target 1 holds the sun-shade record for rigid meshes (lighting
		// part 3: RigidInstance_ps COLOR1, the main pass only), the change mask for reflections.
		if ((int)rec.kind != curKind) {
			if (reflMarkOn) {
				Clear_Reflect_Mark();
				reflMarkOn = false;
			}
			if (curKind == 0 && s_SunShadeEnd != nullptr) {
				s_SunShadeEnd();
			}
			if (rec.kind != 0 && !reflFrameBound) {
				reflSsrOn = Set_Reflection_Uniforms(view);
				reflFrameBound = true;
			}
			if (rec.kind != 0) {
				reflMarkOn = Set_Reflect_Mark(rec.kind == 1 && reflSsrOn);
			} else if (s_SunShadeBegin != nullptr) {
				s_SunShadeBegin();
				lastShadeWrite = R3DPass::WRITE_RGBA;
			}
			curKind = rec.kind;
		}

		// Ronin @feature 26/12/2026 DX9: the program: a cut-out has its own, its alpha test is clip() in there. A reflection's alpha is 1 and a faded
		// panel's its opacity: past any test.
		const bool cutout = rec.kind == 0 && rec.shader.Get_Alpha_Test() == ShaderClass::ALPHATEST_ENABLE;
		const int pixel = (rec.kind == 1) ? RIGID_REFLECTION : ((rec.kind == 2) ? RIGID_FADED_PANEL : (cutout ? RIGID_CUTOUT : RIGID_SOLID));
		if (pixel != curPixel) {
			R3DPass::setProgram(programs[pixel]);
			R3DPass::setLayout(layout);
			curPixel = pixel;
		}

		// Per-shader: this group's blend, depth and cull. The gate
		// guarantees opaque BLEND for merged records, but z/alpha-test/cull still vary and a container
		// flush spans many categories — so the batch must NOT inherit one category's state (that was the
		// translucent / popping bug).
		if (!haveShader || rec.shader.Get_Bits() != lastShaderBits) {
			R3DPass::State state = Pass_State(rec.shader);
			state.frameOwn = TRUE;	// the sun's depth pass, the MSAA depth prepass and the players' stencil marks draw batches too
			R3DPass::setState(state);
			lastShaderBits = rec.shader.Get_Bits();
			haveShader = true;
		}

		// Ronin @feature 25/10/2026 DX9: an added (ONE/ONE) pass leaves the sun-shade record alone - blended it would add its own
		// to the first pass's. Ronin @feature 12/11/2026 DX9: a faded record too, so the ground behind it keeps its own.
		if (rec.kind == 0) {
			const unsigned shadeWrite = (rec.fade > 0.0f || rec.shader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE) ? 0u : (unsigned)R3DPass::WRITE_RGBA;
			if (shadeWrite != lastShadeWrite) {
				R3DPass::setSecondTargetWrite(shadeWrite);
				lastShadeWrite = shadeWrite;
			}
		}

		// Ronin @feature 12/11/2026 DX9: a cut-out's alpha test: 0x60 or more, once rounded to 8 bits - lowered with a faded record's fade, as the
		// old path did.
		if (cutout) {
			const bool lowered = rec.shader.Get_Src_Blend_Func() != ShaderClass::SRCBLEND_ONE_MINUS_SRC_ALPHA;
			const int alphaRef = lowered ? (int)((float)0x60 * (1.0f - rec.fade)) : 0x60;
			if (alphaRef != lastAlphaRef) {
				const float limit[4] = { ((float)alphaRef - 0.5f) / 255.0f, 0.0f, 0.0f, 0.0f };
				R3DPass::setUniform(u.alphaLimit, limit, 1);
				lastAlphaRef = alphaRef;
			}
		}

		// Per-material: its constants. Lights ride the stream.
		if (!haveMaterial || rec.material != lastMaterial) {
			Set_Material_Uniforms(rec.material, hasVertexColor);
			lastMaterial = rec.material;
			haveMaterial = true;
		}

		// Ronin @feature 18/10/2026 DX9: 3b - the W3D specular switch (the shader's secondary gradient), lit as the 2003 fixed-function
		// path lit it, but in light 0's colour (2003: white) x the material's specular x (N.H)^shininess. c26.w < 0: off.
		// Ronin @perf 13/11/2026 DX9: a faded panel's switch is its body pass's (shader and material); a reflection has none.
		MeshModelClass* const specModel = (rec.kind == 2 && rec.bodyMaterial != nullptr) ? rec.renderer->Get_Mesh_Model_Class() : nullptr;
		VertexMaterialClass* const specMaterial = (rec.kind == 2) ? rec.bodyMaterial : rec.material;
		const bool specOn = (rec.kind == 0) ? ((rec.shader.Uses_Secondary_Gradient() != 0) && (rec.material != nullptr)) :
			(specModel != nullptr && specModel->Get_Pass_Count() == 2 && specModel->Get_Single_Shader(1).Uses_Secondary_Gradient() != 0);
		if (!haveSpec || specOn != lastSpecOn || (specOn && specMaterial != lastSpecMaterial)) {
			float specular[4] = { 0.0f, 0.0f, 0.0f, -1.0f };
			if (specOn) {
				Vector3 matSpecular;
				specMaterial->Get_Specular(&matSpecular);
				specular[0] = matSpecular.X;
				specular[1] = matSpecular.Y;
				specular[2] = matSpecular.Z;
				specular[3] = specMaterial->Get_Shininess();
			}
			R3DPass::setUniform(u.specular, specular, 1);
			lastSpecOn = specOn;
			lastSpecMaterial = specMaterial;
			haveSpec = true;
		}

		// Per-diffuse: bind the diffuse on sampler 0 and resolve/bind its optional normal map (s2).
		// normalMapActive also decides whether this run needs identical per-instance light payloads.
		// Ronin @perf 13/11/2026 DX9: the normal map is a faded panel's body's; a reflection reads none.
		TextureClass* const normalSource = (rec.kind == 0) ? rec.diffuse : rec.bodyTexture;
		if (!haveDiffuse || rec.diffuse != lastDiffuse || normalSource != lastNormalSource) {
			// Ronin @bugfix 08/10/2026 DX9: loaded again first (stockTexture), as TextureClass::Apply does. A device reset invalidates every model
			// texture and a raw Peek never asks for the reload: every instanced mesh drew black after one.
			R3DPass::setTexture(0, R3DPass::stockTexture(rec.diffuse));
			// Ronin @bugfix 26/12/2026 DX9: read as the texture asks, 16x, like the stock draws: one linear filter for the whole batch (since
			// 28/06) blurred what the camera sees at a low angle.
			if (rec.diffuse != nullptr) {
				R3DPass::setSampler(0, rec.diffuse->Get_Filter());
			}

			if (curNormalMap != nullptr) {
				curNormalMap->Release_Ref();
				curNormalMap = nullptr;
			}
			curNormalMap = Get_Normal_Map_For_Diffuse_Texture(normalSource);
			normalMapActive = (curNormalMap != nullptr);
			const float normalMap[4] = { normalMapActive ? 1.0f : 0.0f, 1.0f, 0.0f, 0.0f };
			R3DPass::setUniform(u.normalMap, normalMap, 1);
			R3DPass::setTexture(2, R3DPass::stockTexture(curNormalMap));
			lastDiffuse = rec.diffuse;
			lastNormalSource = normalSource;
			haveDiffuse = true;
		}

		// Ronin @perf 13/11/2026 DX9: a faded panel's body, per distinct body and reflection material.
		if (rec.kind == 2 && (!haveBody || rec.bodyTexture != lastBody || rec.bodyMaterial != lastBodyMaterial || rec.material != lastBodyEnvMaterial)) {
			Set_Panel_Body(rec.material, rec.bodyMaterial, rec.bodyTexture);
			lastBody = rec.bodyTexture;
			lastBodyMaterial = rec.bodyMaterial;
			lastBodyEnvMaterial = rec.material;
			haveBody = true;
		}

		// Per-mesh texgen (treads carry a per-unit UV offset). Skip the upload when unchanged.
		if (!haveLastTexGen || memcmp(&lastTexGen, &rec.texGen, sizeof(RigidTexGen)) != 0) {
			const float texGenParams[4] = { rec.texGen.enabled ? 1.0f : 0.0f, (float)rec.texGen.sourceMode, 0.0f, 0.0f };
			R3DPass::setUniform(u.texGen, texGenParams, 1);
			R3DPass::setUniform(u.texRow0, rec.texGen.row0, 1);
			R3DPass::setUniform(u.texRow1, rec.texGen.row1, 1);
			lastTexGen = rec.texGen;
			haveLastTexGen = true;
		}

		// Ronin @bugfix 08/10/2026 DX9: per-shroud. A ghost object is lit by the fogged environment, which is the fog already; the
		// shroud on top darkened fogged buildings twice. c23.zw == 0 switches it off in the pixel shader.
		if (!haveShroud || rec.shroud != lastShroud) {
			R3DPass::setUniform(u.shroud, rec.shroud ? shroud : off, 1);
			lastShroud = rec.shroud;
			haveShroud = true;
		}

		// How many of the FOLLOWING records can ride this same draw? State + geometry adjacency comes
		// from the sort; the light-payload check only applies when this diffuse resolved a normal map.
		unsigned runLen = 1;
		while ((i + runLen) < count &&
			Single_Rigid_Records_Merge(rec, m_pendingSingleRigid[m_srOrder[i + runLen]], normalMapActive || specOn)) {
			++runLen;
		}

		// Ronin @diagnostic §16 DX9: did a normal-mapped run stop ONLY because the next record's light
		// set differs? That count is the evidence for/against keeping NRM merging (flip the third
		// argument above to a hard false to disable it entirely).
		if (normalMapActive && (i + runLen) < count &&
			Single_Rigid_Records_Merge(rec, m_pendingSingleRigid[m_srOrder[i + runLen]], false)) {
			++m_instancedLightBreaks;
		}

		if (runLen < MIN_INSTANCED_RUN) {
			runLen = 1; // below the merge threshold -> draw this record on its own, exactly as before
		}

		// This run's FIRST record in the ring; the GPU walks runLen consecutive ones.
		R3DPass::setInstances(m_instanceRing, ringOffset + (int)(i * sizeof(InstanceData)), sizeof(InstanceData), (int)runLen);

		// PS per-pixel normal-map lighting needs this draw's lights as constants (only when a normal map
		// is present). For a merged run every instance's payload is identical by construction, so the
		// first record's values ARE the whole run's values.
		if (normalMapActive) {
			const float numLights[4] = { rec.inst.ambient[3], 0.0f, 0.0f, 0.0f };
			R3DPass::setUniform(u.lights, rec.inst.lightDir0, 8);	// the four pairs of direction and colour, one after the other
			R3DPass::setUniform(u.numLights, numLights, 1);
		}
		// Ronin @feature 18/10/2026 DX9: 3b - the specular switch's light: this run's light 0 (c27; a run's lights match, see above)
		// and its colour (c28), the sun's or the moon's.
		if (specOn) {
			R3DPass::setUniform(u.specLight, rec.inst.lightDir0, 1);
			R3DPass::setUniform(u.specColour, rec.inst.lightDiffuse0, 1);
		}

		// Ronin @feature 05/11/2026 DX9: from baseVertex on: 0, or a skin's place in the skin buffer.
		R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, rec.baseVertex, (int)rec.renderer->Get_Vertex_Index_Range(),
			(int)rec.renderer->Get_Index_Offset(), (int)rec.renderer->Get_Index_Count() / 3, (int)rec.renderer->Get_Min_Vertex_Index());
		m_reflectiveDraws += (rec.kind != 0) ? 1u : 0u;	// Ronin @perf 13/11/2026 DX9: [INST] refl= - the batch's reflective draws too

		if (runLen > 1) {
			++m_instancedDrawCalls;        // ONE instanced draw standing in for runLen individual draws
			m_instancedMeshes += runLen;
		} else {
			++m_instancedIndividualDraws;
		}

		// Ronin @diagnostic §16 DX9: makes lbrk readable. nrm=0 -> no normal-mapped records at all;
		// nrm>0 with nrmMerged=0 -> NRM records never had a state-matching neighbour (merging them is
		// moot); nrm>0, nrmMerged>0, lbrk=0 -> NRM merging works and the light payloads match.
		if (normalMapActive) {
			m_instancedNormalMapped += runLen;
			if (runLen > 1) {
				m_instancedNormalMappedMerged += runLen;
			}
		}

		i += runLen;
	}

	// Ronin @perf 13/11/2026 DX9: the second target comes off before anything else draws.
	if (reflMarkOn) {
		Clear_Reflect_Mark();
	}
	if (curKind == 0 && s_SunShadeEnd != nullptr) {
		s_SunShadeEnd();
	}
	R3DPass::end();

	if (curNormalMap != nullptr) {
		curNormalMap->Release_Ref();
	}
}

DX8InstanceManagerClass::~DX8InstanceManagerClass()
{
	Shutdown();
}

// ----------------------------------------------------------------------------

bool DX8InstanceManagerClass::Init()
{
	IDirect3DDevice9* dev = DX8Wrapper::_Get_D3D_Device8();
	if (!dev) return false;

	// Check for SM3.0 stream frequency support
	D3DCAPS9 caps;
	dev->GetDeviceCaps(&caps);

	if (caps.VertexShaderVersion < D3DVS_VERSION(3, 0)) {
		WWDEBUG_SAY(("DX8InstanceManager: VS 3.0 not available, instancing disabled"));
		m_available = false;
		return false;
	}

	// Ronin @feature 08/03/2026 DX9: The instancing path uses a small programmable
	// pixel shader instead of the fixed-function pixel combiner path.
	if (caps.PixelShaderVersion < D3DPS_VERSION(2, 0)) {
		WWDEBUG_SAY(("DX8InstanceManager: PS 2.0 not available, instancing disabled"));
		m_available = false;
		return false;
	}

	// D3DDEVCAPS2_STREAMOFFSET is required for stream frequency divider
	if (!(caps.DevCaps2 & D3DDEVCAPS2_STREAMOFFSET)) {
		WWDEBUG_SAY(("DX8InstanceManager: Stream offset not supported, instancing disabled"));
		m_available = false;
		return false;
	}

	m_instanceRing = R3DPass::createInstanceBuffer(INSTANCE_RING_RECORDS * sizeof(InstanceData));	// Ronin @feature 26/12/2026 DX9

	if (!Load_Instance_Shader()) {
		WWDEBUG_SAY(("DX8InstanceManager: Failed to load instancing shaders"));
		Release_Resources();
		return false;
	}

	m_available = true;
	WWDEBUG_SAY(("DX8InstanceManager: Programmable rigid path initialized (instance ring = %d)", (int)INSTANCE_RING_RECORDS));
	return true;
}

// ----------------------------------------------------------------------------

void DX8InstanceManagerClass::Shutdown()
{
	Release_Resources();
	m_available = false;
}

// ----------------------------------------------------------------------------

// Ronin @feature 26/12/2026 DX9: the pass layer's layout of a mesh's vertex format with a record per copy on stream 1. The record sits on TEXCOORD1..12
// whatever the format has, as RigidInstance.vso names them; of the format's own coordinates only the first set, so no index is there twice (AMD).
const R3DPass::Layout* DX8InstanceManagerClass::Get_Instance_Layout(DWORD geometryFVF)
{
	for (unsigned i = 0; i < m_instanceLayoutCount; ++i) {
		if (m_instanceLayouts[i].fvf == geometryFVF) {
			return m_instanceLayouts[i].layout;
		}
	}
	if (m_instanceLayoutCount >= MAX_INSTANCE_LAYOUTS || (geometryFVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZ) {
		return nullptr;
	}

	enum { RECORD_VALUES = sizeof(InstanceData) / (4 * sizeof(float)) };
	R3DPass::LayoutElement elements[5 + RECORD_VALUES];
	int count = 0;
	int offset = 12;
	elements[count++] = { 0, 0, R3DPass::ELEMENT_FLOAT3, R3DPass::USAGE_POSITION, 0 };
	if (geometryFVF & D3DFVF_NORMAL) {
		elements[count++] = { 0, offset, R3DPass::ELEMENT_FLOAT3, R3DPass::USAGE_NORMAL, 0 };
		offset += 12;
	}
	if (geometryFVF & D3DFVF_DIFFUSE) {
		elements[count++] = { 0, offset, R3DPass::ELEMENT_COLOR, R3DPass::USAGE_COLOR, 0 };
		offset += 4;
	}
	if (geometryFVF & D3DFVF_SPECULAR) {
		elements[count++] = { 0, offset, R3DPass::ELEMENT_COLOR, R3DPass::USAGE_COLOR, 1 };
		offset += 4;
	}
	if ((geometryFVF & D3DFVF_TEXCOUNT_MASK) != 0) {
		elements[count++] = { 0, offset, R3DPass::ELEMENT_FLOAT2, R3DPass::USAGE_TEXCOORD, 0 };
	}
	for (int v = 0; v < RECORD_VALUES; ++v) {
		elements[count++] = { 1, v * 16, R3DPass::ELEMENT_FLOAT4, R3DPass::USAGE_TEXCOORD, v + 1 };
	}

	R3DPass::Layout* layout = R3DPass::createLayout(elements, count);
	if (layout != nullptr) {
		m_instanceLayouts[m_instanceLayoutCount].fvf = geometryFVF;
		m_instanceLayouts[m_instanceLayoutCount].layout = layout;
		++m_instanceLayoutCount;
	}
	return layout;
}

// ----------------------------------------------------------------------------

// Ronin @diagnostic §14e.3 DX9: roll the instancing counters on frame change, independent of
// Debug_Statistics::Begin/End_Statistics (bracketed from ww3d.cpp AND W3DDisplay.cpp -> it reset these
// mid-frame, so the HUD read 0). Mirrors the [SR] counters' WW3D::Get_Frame_Count() reset.
// Ronin @diagnostic 13/11/2026 DX9: not once the panel rolls them (Roll_Stats_Now) - WW3D's frame count ticks mid-frame (the water's
// mirror), so a roll here sometimes kept a sliver of a frame ([INST] recs=2).
void DX8InstanceManagerClass::Roll_Instancing_Stats_Frame()
{
	if (s_statsRolledOutside) {
		return;
	}
	const unsigned f = WW3D::Get_Frame_Count();
	if (f == m_instancedStatsFrame) return;
	Snapshot_Instancing_Stats();
	m_instancedStatsFrame = f;
}

// Ronin @diagnostic 13/11/2026 DX9: the panel's roll, once per game frame (R3DDebugPanel::update) - [INST] and [SR] then hold one whole frame.
void DX8InstanceManagerClass::Roll_Stats_Now()
{
	s_statsRolledOutside = true;
	Snapshot_Instancing_Stats();
	g_SR_LastFrameCount      = g_SR_DrawCount;
	g_SR_LastFrameFlushCount = g_SR_FlushCount;
	g_SR_DrawCount  = 0;
	g_SR_FlushCount = 0;
}

// Ronin @diagnostic 13/11/2026 DX9: this frame's counters into the last frame's, then zeroed - for both rolls above.
void DX8InstanceManagerClass::Snapshot_Instancing_Stats()
{
	m_lastFrameInstancedRecords         = m_instancedRecords;
	m_lastFrameInstancedDrawCalls       = m_instancedDrawCalls;
	m_lastFrameInstancedMeshes          = m_instancedMeshes;
	m_lastFrameInstancedIndividualDraws = m_instancedIndividualDraws;
	m_lastFrameInstancedLightBreaks     = m_instancedLightBreaks;
	m_lastFrameInstancedNormalMapped       = m_instancedNormalMapped;
	m_lastFrameInstancedNormalMappedMerged = m_instancedNormalMappedMerged;
	m_lastFrameInstancedFlushes         = m_instancedFlushes;
	m_lastFrameReflectiveDraws          = m_reflectiveDraws;
	m_lastFrameAdditiveParts            = m_additivePartsCount;	// Ronin @perf 07/11/2026 DX9: the additive parts
	m_lastFrameAdditiveDraws            = m_additiveDraws;
	m_additivePartsCount = 0;
	m_additiveDraws = 0;
	m_instancedRecords = 0;
	m_instancedDrawCalls = 0;
	m_instancedMeshes = 0;
	m_instancedIndividualDraws = 0;
	m_instancedLightBreaks = 0;
	m_instancedNormalMapped = 0;
	m_instancedNormalMappedMerged = 0;
	m_instancedFlushes = 0;
	m_reflectiveDraws = 0;
}

// Ronin @diagnostic §14e.3 DX9: the instancing counters roll themselves now (Roll_Instancing_Stats_Frame,
// like the [SR] line). These stay no-ops so DX8Wrapper::Begin/End_Statistics still link — but they must NOT
// touch the counters (the mid-frame double-bracket was resetting them to 0).
void DX8InstanceManagerClass::Begin_Frame_Statistics() {}
void DX8InstanceManagerClass::End_Frame_Statistics()   {}

