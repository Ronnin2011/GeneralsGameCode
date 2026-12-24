/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 screen-space ambient occlusion.
*/

// Ronin @feature 13/09/2026 DX9: SSAO. The depth swap itself lives in DX8Wrapper (Begin_Scene_Depth), which owns every
// device reset; this file gates it on SSAOQuality, runs the AO pass mid-frame and draws the debug views.

#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/camera.h"
#include "WW3D2/texture.h"
#include "Common/GlobalData.h"
#include "W3DDevice/GameClient/R3DSsao.h"
#include "W3DDevice/GameClient/R3DTaa.h"	// Ronin @feature 27/09/2026 DX9: trees AO follows TAA
#include "WW3D2/ww3d.h"						// Ronin @feature 06/10/2026 DX9: the depth prepass renders the scene
#include "WW3D2/statistics.h"
#include "W3DDevice/GameClient/R3DShadowMapState.h"
#include "W3DDevice/GameClient/R3DLocalLights.h"	// Ronin @feature 12/10/2026 DX9: the sun's shade, for the AO's multiply
#include "W3DDevice/GameClient/R3DPass.h"			// Ronin @feature 24/12/2026 DX9: drawn through the pass layer

// Ronin @feature 13/09/2026 DX9: SSAO step 2. The two tuning knobs, in world units and as a multiplier.
static const float AO_RADIUS    = 20.0f;

// Ronin @feature 20/09/2026 DX9: SSAO quality tiers, indexed by TheGlobalData->m_ssaoQuality (0 Off .. 3 Ultra).
// Measured 20/09/2026 on a 230 fps scene: the High path costs ~0.12 ms/frame (230 -> 224 fps), so every tier is
// affordable and the split is about scaling down for weaker cards, not about clawing back time here.
//   divisor - render-target divisor off the depth buffer's size: 2 = half resolution, 1 = full.
//   samples - kernel taps per pixel.
//   stride  - step through KERNEL[]. NOT a prefix: the kernel's lengths grow with index, so the first N entries are
//             all close-contact and a prefix would change the CHARACTER of the shading, not just its noise.
struct SsaoTier
{
	Int divisor;
	Int samples;
	Int stride;
};
static const SsaoTier AO_TIERS[4] =
{
	{ 2,  0, 1 },   // 0 Off    - never used; renderPass returns before this is read
	{ 2,  6, 2 },   // 1 Normal - half res, every other kernel entry
	{ 2, 12, 1 },   // 2 High   - half res, the whole kernel (the path tuned and verified 2026-09-14)
	{ 1, 12, 1 },   // 3 Ultra  - full res, the whole kernel
};

static const SsaoTier &activeTier(void)
{
	Int q = (TheGlobalData != NULL) ? TheGlobalData->m_ssaoQuality : 0;
	if (q < 0) q = 0;
	if (q > 3) q = 3;
	return AO_TIERS[q];
}
static const float AO_INTENSITY = 1.0f;
// Ronin @feature 13/09/2026 DX9: SSAO step 3a. The blur ignores a tap whose depth differs by more than this fraction of
// the centre's distance — that is what keeps occlusion from bleeding across object edges.
static const float BLUR_DEPTH_TOLERANCE = 0.02f;

static Bool						s_activeThisFrame   = FALSE;
static Bool						s_aoReadyThisFrame  = FALSE;
// Ronin @feature 06/10/2026 DX9: SSAO under MSAA. This frame's depth came from updateDepthPrepass, not from the swap.
static Bool						s_prepassThisFrame  = FALSE;
// Ronin @feature 27/09/2026 DX9: `ssao trees` - AUTO (default) runs the pass after the trees only while TAA runs, so its
// history smooths the foliage flicker; without TAA or under MSAA the pass stays before them, as on 14/09.
static Int						s_aoTrees           = R3DSsao::TREES_AUTO;

// Ronin @feature 13/09/2026 DX9: SSAO step 3a. Half-resolution ping-pong pair. TextureClass render targets, so
// DX8TextureManagerClass recreates them across a device reset — the shadow map's colour targets rely on the same.
static TextureClass				*s_aoTarget[2]      = { NULL, NULL };
static UnsignedInt				s_aoWidth           = 0;
static UnsignedInt				s_aoHeight          = 0;

// Ronin @feature 24/10/2026 DX9: COLOUR BLEED (Lighting_Work.md 6h) - the frame before SSAO, which the raw pass reads the occluders'
// colour from and the composite the surface's. `ssao bleed` / `ssao colour`, panel only (not in DX9Lights.ini); under `lights 0|1`.
static TextureClass				*s_frameCopy        = NULL;
static float					s_bleed             = 3.0f;		// one bounce is a few % of the sun: 1 read as nothing, 3 his pick (24/10)
static float					s_colourAO          = 1.0f;
void  R3DSsao::setBleed(float v)		{ s_bleed = (v < 0.0f) ? 0.0f : ((v > 8.0f) ? 8.0f : v); }
float R3DSsao::getBleed(void)			{ return s_bleed; }
void  R3DSsao::setColourAO(float v)	{ s_colourAO = (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v); }
float R3DSsao::getColourAO(void)		{ return s_colourAO; }
static Bool bleedNow(void)		{ return (s_bleed > 0.0f && R3DLocalLights::isEnabled()) ? TRUE : FALSE; }
static Bool colourNow(void)		{ return (s_colourAO > 0.0f && R3DLocalLights::isEnabled()) ? TRUE : FALSE; }

// Ronin @feature 13/09/2026 DX9: SSAO step 3a. (Re)create the half-resolution pair when the size changes.
static Bool ensureTargets(UnsignedInt width, UnsignedInt height)
{
	if (s_aoTarget[0] != NULL && s_aoTarget[1] != NULL && s_aoWidth == width && s_aoHeight == height)
		return TRUE;

	REF_PTR_RELEASE(s_aoTarget[0]);
	REF_PTR_RELEASE(s_aoTarget[1]);
	s_aoWidth  = 0;
	s_aoHeight = 0;

	for (Int i = 0; i < 2; ++i)
	{
		s_aoTarget[i] = NEW_REF(TextureClass, (width, height, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1,
											   TextureClass::POOL_DEFAULT, true));
		if (s_aoTarget[i]->Peek_D3D_Base_Texture() == NULL)
		{
			REF_PTR_RELEASE(s_aoTarget[0]);
			REF_PTR_RELEASE(s_aoTarget[1]);
			return FALSE;
		}
	}
	s_aoWidth  = width;
	s_aoHeight = height;
	return TRUE;
}

// Ronin @feature 24/12/2026 DX9: the passes' programs (ScreenQuad.vso + each pixel shader) and their constants by name.
static R3DPass::Program			*s_rawProg          = NULL;
static R3DPass::Program			*s_blurProg         = NULL;
static R3DPass::Program			*s_showProg         = NULL;
static R3DPass::Program			*s_depthProg        = NULL;
static Bool						s_programsTried     = FALSE;
static R3DPass::Uniform			*s_uAOParams = NULL, *s_uViewPlane = NULL, *s_uViewport = NULL, *s_uTexelSize = NULL;
static R3DPass::Uniform			*s_uAOQuality = NULL, *s_uBleed = NULL;
static R3DPass::Uniform			*s_uBlurParams = NULL, *s_uBlurStep = NULL, *s_uDepthTexel = NULL;
static R3DPass::Uniform			*s_uSun = NULL, *s_uHave = NULL, *s_uBounce = NULL, *s_uAOMode = NULL, *s_uDepthParams = NULL;

// Full-screen passes: no depth, nothing culled, all four channels; the composite MULTIPLIES the AO into the frame
// (dest x ao, or dest x src x 2 with the bleed or coloured AO), RGB only - destination alpha belongs to the frame.
static const R3DPass::State SCREEN_STATE = {
	FALSE, R3DPass::BLEND_ONE, R3DPass::BLEND_ZERO,
	FALSE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGBA };
static const R3DPass::State MULTIPLY_STATE = {
	TRUE, R3DPass::BLEND_ZERO, R3DPass::BLEND_SRC_COLOR,
	FALSE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB };
static const R3DPass::State MULTIPLY2X_STATE = {
	TRUE, R3DPass::BLEND_DEST_COLOR, R3DPass::BLEND_SRC_COLOR,
	FALSE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB };
static const R3DPass::Sampler POINT_CLAMP  = { R3DPass::FILTER_POINT, R3DPass::FILTER_POINT, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler LINEAR_CLAMP = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };

static void ensurePrograms(void)
{
	if (s_programsTried)
		return;
	s_programsTried = TRUE;
	const UnsignedInt quadFVF = D3DFVF_XYZ | D3DFVF_TEX1;
	s_rawProg   = R3DPass::loadProgram("shaders\\ScreenQuad.vso", "shaders\\SsaoRaw.pso", quadFVF);
	s_blurProg  = R3DPass::loadProgram("shaders\\ScreenQuad.vso", "shaders\\SsaoBlur.pso", quadFVF);
	s_showProg  = R3DPass::loadProgram("shaders\\ScreenQuad.vso", "shaders\\SsaoShow.pso", quadFVF);
	s_depthProg = R3DPass::loadProgram("shaders\\ScreenQuad.vso", "shaders\\SceneDepthDebug.pso", quadFVF);
	s_uAOParams    = R3DPass::createUniform("g_AOParams", R3DPass::UNIFORM_VEC4, 1);
	s_uViewPlane   = R3DPass::createUniform("g_ViewPlane", R3DPass::UNIFORM_VEC4, 1);
	s_uViewport    = R3DPass::createUniform("g_Viewport", R3DPass::UNIFORM_VEC4, 1);
	s_uTexelSize   = R3DPass::createUniform("g_TexelSize", R3DPass::UNIFORM_VEC4, 1);
	s_uAOQuality   = R3DPass::createUniform("g_AOQuality", R3DPass::UNIFORM_VEC4, 1);
	s_uBleed       = R3DPass::createUniform("g_Bleed", R3DPass::UNIFORM_VEC4, 1);
	s_uBlurParams  = R3DPass::createUniform("g_BlurParams", R3DPass::UNIFORM_VEC4, 1);
	s_uBlurStep    = R3DPass::createUniform("g_BlurStep", R3DPass::UNIFORM_VEC4, 1);
	s_uDepthTexel  = R3DPass::createUniform("g_DepthTexel", R3DPass::UNIFORM_VEC4, 1);
	s_uSun         = R3DPass::createUniform("g_Sun", R3DPass::UNIFORM_VEC4, 1);
	s_uHave        = R3DPass::createUniform("g_Have", R3DPass::UNIFORM_VEC4, 1);
	s_uBounce      = R3DPass::createUniform("g_Bounce", R3DPass::UNIFORM_VEC4, 1);
	s_uAOMode      = R3DPass::createUniform("g_AOMode", R3DPass::UNIFORM_VEC4, 1);
	s_uDepthParams = R3DPass::createUniform("g_DepthParams", R3DPass::UNIFORM_VEC4, 1);
}

// Ronin @feature 13/09/2026 DX9: SSAO step 2. SsaoRaw's constants from the camera that rendered the depth buffer.
static void setAOUniforms(const CameraClass &camera, UnsignedInt depthW, UnsignedInt depthH, Bool gather, Bool greyOut)
{
	float zNear = 1.0f;
	float zFar  = 1000.0f;
	camera.Get_Clip_Planes(zNear, zFar);
	Vector2 planeMin, planeMax, vpMin, vpMax;
	camera.Get_View_Plane(planeMin, planeMax);
	camera.Get_Viewport(vpMin, vpMax);
	const float params[4]    = { zNear, zFar, AO_RADIUS, AO_INTENSITY };
	const float viewPlane[4] = { planeMin.X, planeMax.Y, planeMax.X - planeMin.X, planeMax.Y - planeMin.Y };
	const float viewport[4]  = { vpMin.X, vpMin.Y, vpMax.X - vpMin.X, vpMax.Y - vpMin.Y };
	const float texel[4]     = { 1.0f / (float)depthW, 1.0f / (float)depthH, (float)depthW, (float)depthH };
	R3DPass::setUniform(s_uAOParams, params, 1);
	R3DPass::setUniform(s_uViewPlane, viewPlane, 1);
	R3DPass::setUniform(s_uViewport, viewport, 1);
	R3DPass::setUniform(s_uTexelSize, texel, 1);
	// Ronin @feature 20/09/2026 DX9: the tier's sample count, kernel stride, and 1/count for the normalise.
	const SsaoTier &tier = activeTier();
	const float q[4] = { (float)tier.samples, (float)tier.stride,
						 (tier.samples > 0) ? (1.0f / (float)tier.samples) : 0.0f, 0.0f };
	R3DPass::setUniform(s_uAOQuality, q, 1);
	// Ronin @feature 24/10/2026 DX9: gather the occluders' colour; grey AO out (the corner view 2).
	const float bleed[4] = { gather ? 1.0f : 0.0f, 0.0f, 0.0f, greyOut ? 1.0f : 0.0f };
	R3DPass::setUniform(s_uBleed, bleed, 1);
}

// Ronin @feature 13/09/2026 DX9: SSAO. A target-pixel rectangle with UV 0..1 across it, through ScreenQuad.vso.
// D3D9 puts texel centres half a pixel off pixel centres, so the geometry moves by half a pixel, not the UVs.
static void drawQuad(float targetW, float targetH, float x0, float y0, float w, float h)
{
	const float l = ((x0 - 0.5f) / targetW) * 2.0f - 1.0f;
	const float r = ((x0 + w - 0.5f) / targetW) * 2.0f - 1.0f;
	const float t = 1.0f - ((y0 - 0.5f) / targetH) * 2.0f;
	const float b = 1.0f - ((y0 + h - 0.5f) / targetH) * 2.0f;

	struct QuadVertex { float x, y, z; float u, v; } q[4];
	q[0].x = l; q[0].y = t; q[0].u = 0.0f; q[0].v = 0.0f;
	q[1].x = r; q[1].y = t; q[1].u = 1.0f; q[1].v = 0.0f;
	q[2].x = l; q[2].y = b; q[2].u = 0.0f; q[2].v = 1.0f;
	q[3].x = r; q[3].y = b; q[3].u = 1.0f; q[3].v = 1.0f;
	for (int i = 0; i < 4; ++i)
		q[i].z = 0.0f;
	R3DPass::drawUP(R3DPass::PRIM_TRIANGLE_STRIP, 2, q, (Int)sizeof(QuadVertex));
}

void R3DSsao::getTargetSize(Int *outW, Int *outH)
{
	if (outW != NULL) *outW = (Int)s_aoWidth;
	if (outH != NULL) *outH = (Int)s_aoHeight;
}

Int R3DSsao::getSampleCount(void)
{
	return activeTier().samples;
}

Int R3DSsao::getQuality(void)
{
	return (TheGlobalData != NULL) ? TheGlobalData->m_ssaoQuality : 0;
}

void R3DSsao::beginFrame(void)
{
	s_aoReadyThisFrame = FALSE;
	// Ronin @feature 06/10/2026 DX9: a prepass frame already holds its depth; Begin_Scene_Depth would mark it unwritten.
	s_activeThisFrame  = (getQuality() > 0 && (s_prepassThisFrame || DX8Wrapper::Begin_Scene_Depth())) ? TRUE : FALSE;
}

// Ronin @feature 06/10/2026 DX9: SSAO under MSAA (SSAO_Work.md 6). INTZ has no multisampled form, so the solid scene's
// depth is rendered once more - main camera, colour off - into the texture the swap fills. A no-op without MSAA.
void R3DSsao::updateDepthPrepass(CameraClass *camera, SceneClass *scene)
{
	s_prepassThisFrame = FALSE;
	IDirect3DDevice9 *dev = DX8Wrapper::_Get_D3D_Device8();
	// Ronin @feature 17/10/2026 DX9: for the local lights too, with SSAO off - under MSAA this is their only scene depth.
	if (dev == NULL || camera == NULL || scene == NULL || (getQuality() <= 0 && !R3DLocalLights::wantsDepthPrepass()) ||
		!DX8Wrapper::Begin_Scene_Depth_Prepass())
		return;

	DWORD oldColorWrite = 0xFFFFFFFF;
	dev->GetRenderState(D3DRS_COLORWRITEENABLE, &oldColorWrite);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0);
	{
		Debug_Statistics::DrawSubsystemScope drawTag(Debug_Statistics::DRAW_SUBSYS_PREPASS, true);
		// Ronin @feature 06/10/2026 DX9: a second scene render (inDepthPass), not the light's (viewDepthPass). The shadow receiver is off.
		const Bool receiverWas = TheTerrainShadowPass.enabled;
		TheTerrainShadowPass.enabled       = FALSE;
		TheTerrainShadowPass.inDepthPass   = TRUE;
		TheTerrainShadowPass.viewDepthPass = TRUE;
		WW3D::Render(scene, camera);
		TheTerrainShadowPass.viewDepthPass = FALSE;
		TheTerrainShadowPass.inDepthPass   = FALSE;
		TheTerrainShadowPass.enabled       = receiverWas;
	}
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, oldColorWrite);

	DX8Wrapper::End_Scene_Depth_Prepass();
	s_prepassThisFrame = TRUE;
}

// Ronin @feature 06/10/2026 DX9: from RTS3DScene::Flush, where the AO pass sits in the main render: depth stops here.
void R3DSsao::prepassSolidDone(void)
{
	DX8Wrapper::Freeze_Scene_Depth_Prepass();
}

Int R3DSsao::getPrepassTarget(void)
{
	return s_prepassThisFrame ? DX8Wrapper::Get_Scene_Depth_Prepass_Target() : 0;
}

// Ronin @feature 13/09/2026 DX9: SSAO step 3a. Everything solid is in the depth buffer and nothing see-through has drawn.
// Raw AO into target 0, then the depth-aware blur across into target 1 and down back into target 0.
void R3DSsao::setTrees(Int mode) { s_aoTrees = (mode < 0) ? TREES_AUTO : ((mode > 0) ? TREES_ON : TREES_OFF); }
Int  R3DSsao::getTrees(void)     { return s_aoTrees; }
Bool R3DSsao::treesNow(void)
{
	// TAA decides isActive in its beginFrame, which runs before the scene draws this pass.
	// Ronin @feature 06/10/2026 DX9: never on a prepass frame - its depth holds no trees, and MSAA has no TAA to smooth them.
	if (s_prepassThisFrame)
		return FALSE;
	return (s_aoTrees == TREES_ON || (s_aoTrees == TREES_AUTO && R3DTaa::isActive())) ? TRUE : FALSE;
}

// Ronin @feature 24/12/2026 DX9: through R3DPass - raw AO into target 0, the depth-aware blur across into target 1 and
// down back into target 0, then the composite into the frame.
void R3DSsao::renderPass(const CameraClass &camera, Bool afterTrees)
{
	if (!s_activeThisFrame || afterTrees != treesNow())
		return;
	if (!R3DPass::ready())
		return;
	ensurePrograms();
	if (s_rawProg == NULL || s_blurProg == NULL)
		return;
	// A second render target still bound would force every target to one size. The trees release theirs before here.
	if (R3DPass::secondTargetBound())
		return;
	if (!DX8Wrapper::Suspend_Scene_Depth())
		return;

	IDirect3DTexture9 *depthTex = DX8Wrapper::Peek_Scene_Depth_Texture();
	UnsignedInt depthW = 0, depthH = 0, frameW = 0, frameH = 0;
	if (depthTex == NULL || !R3DPass::textureSize(depthTex, &depthW, &depthH) ||
		!ensureTargets((depthW + activeTier().divisor - 1) / activeTier().divisor, (depthH + activeTier().divisor - 1) / activeTier().divisor) ||
		!R3DPass::begin())
	{
		DX8Wrapper::Resume_Scene_Depth();
		return;
	}
	const Bool haveFrameSize = R3DPass::frameSize(&frameW, &frameH);
	R3DPass::setState(SCREEN_STATE);
	const float aoW = (float)s_aoWidth;
	const float aoH = (float)s_aoHeight;

	// Ronin @feature 24/10/2026 DX9: colour bleed - the frame as it stands, before the AO darkens it.
	const Bool haveFrame = ((bleedNow() || colourNow()) && haveFrameSize && R3DPass::copyFrame(s_frameCopy)) ? TRUE : FALSE;
	const Bool gather    = (haveFrame && bleedNow()) ? TRUE : FALSE;

	// Raw AO. A new target resets the viewport to the whole half-size target, which is what the quad expects.
	R3DPass::setTarget(s_aoTarget[0]);
	R3DPass::setProgram(s_rawProg);
	setAOUniforms(camera, depthW, depthH, gather, FALSE);
	R3DPass::setTexture(0, depthTex);
	R3DPass::setSampler(0, POINT_CLAMP);
	R3DPass::setTexture(2, gather ? s_frameCopy->Peek_D3D_Texture() : NULL);
	R3DPass::setSampler(2, LINEAR_CLAMP);
	drawQuad(aoW, aoH, 0.0f, 0.0f, aoW, aoH);

	float zNear = 1.0f;
	float zFar  = 1000.0f;
	camera.Get_Clip_Planes(zNear, zFar);
	const float blurParams[4] = { zNear, zFar, BLUR_DEPTH_TOLERANCE, 0.0f };
	const float stepAcross[4] = { 1.0f / aoW, 0.0f, 0.0f, 0.0f };
	const float stepDown[4]   = { 0.0f, 1.0f / aoH, 0.0f, 0.0f };
	const float depthTexel[4] = { 1.0f / (float)depthW, 1.0f / (float)depthH, (float)depthW, (float)depthH };
	R3DPass::setTexture(2, NULL);
	R3DPass::setTexture(1, depthTex);
	R3DPass::setSampler(1, POINT_CLAMP);

	// Blur across: target 0 -> target 1.
	R3DPass::setTarget(s_aoTarget[1]);
	R3DPass::setProgram(s_blurProg);
	R3DPass::setUniform(s_uBlurParams, blurParams, 1);
	R3DPass::setUniform(s_uBlurStep, stepAcross, 1);
	R3DPass::setUniform(s_uDepthTexel, depthTexel, 1);
	R3DPass::setTexture(0, s_aoTarget[0]->Peek_D3D_Texture());
	drawQuad(aoW, aoH, 0.0f, 0.0f, aoW, aoH);

	// Blur down: target 1 -> target 0.
	R3DPass::setTarget(s_aoTarget[0]);
	R3DPass::setUniform(s_uBlurStep, stepDown, 1);
	R3DPass::setTexture(0, s_aoTarget[1]->Peek_D3D_Texture());
	drawQuad(aoW, aoH, 0.0f, 0.0f, aoW, aoH);
	s_aoReadyThisFrame = TRUE;

	// Back to the frame: its whole target, as the composite needs.
	R3DPass::setTexture(1, NULL);
	R3DPass::setTarget(NULL);

	// Ronin @feature 13/09/2026 DX9: SSAO step 3b. MULTIPLY the blurred AO into the frame, upsampled bilinearly from half
	// resolution. Ronin @feature 12/10/2026 DX9: the sun's shade on s1 and s2, its floor in g_Sun - AO shades the ambient only.
	if (APPLY_TO_FRAME && s_showProg != NULL && haveFrameSize)
	{
		R3DLocalLights::SunShadeAO shade;
		R3DLocalLights::sunShadeForAO(afterTrees, shade);	// may run the lights' shade pass: before this composite binds anything
		// Ronin @feature 24/10/2026 DX9: with the bleed or coloured AO the frame may also gain light: 2x multiply.
		const Bool coloured = (haveFrame && (gather || colourNow())) ? TRUE : FALSE;
		R3DPass::setProgram(s_showProg);
		R3DPass::setState(coloured ? MULTIPLY2X_STATE : MULTIPLY_STATE);
		R3DPass::setTexture(0, s_aoTarget[0]->Peek_D3D_Texture());
		R3DPass::setSampler(0, LINEAR_CLAMP);
		R3DPass::setTexture(1, shade.mesh);
		R3DPass::setTexture(2, shade.ground);
		R3DPass::setSampler(1, POINT_CLAMP);
		R3DPass::setSampler(2, POINT_CLAMP);
		R3DPass::setUniform(s_uSun, &shade.c[0], 1);
		R3DPass::setUniform(s_uHave, &shade.c[4], 1);
		float light[3] = { 1.0f, 1.0f, 1.0f };
		R3DTaa::getMapLightFactor(light);
		const float bounce[4] = { light[0], light[1], light[2], gather ? s_bleed : 0.0f };
		const float mode[4]   = { colourNow() ? s_colourAO : 0.0f, coloured ? 1.0f : 0.0f, 0.0f, 0.0f };
		R3DPass::setUniform(s_uBounce, bounce, 1);
		R3DPass::setUniform(s_uAOMode, mode, 1);
		R3DPass::setTexture(3, coloured ? s_frameCopy->Peek_D3D_Texture() : NULL);
		R3DPass::setSampler(3, POINT_CLAMP);
		drawQuad((float)frameW, (float)frameH, 0.0f, 0.0f, (float)frameW, (float)frameH);
	}

	R3DPass::end();		// the frame's target and 3D viewport, the states and slots back; the wrapper re-asserts itself
	DX8Wrapper::Resume_Scene_Depth();
}

void R3DSsao::endFrame(void)
{
	DX8Wrapper::End_Scene_Depth();
}

Bool R3DSsao::isSupported(void)
{
	return DX8Wrapper::Is_Scene_Depth_Supported() ? TRUE : FALSE;
}

Bool R3DSsao::isActive(void)
{
	return s_activeThisFrame;
}

// Ronin @diagnostic 07/10/2026 DX9: `ssao view 0..3` - the corner view at runtime, so the MSAA prepass's depth and AO can
// be compared with the swap path's without a rebuild.
static Int s_debugView = 0;
void R3DSsao::setDebugView(Int view) { s_debugView = (view < 0) ? 0 : ((view > 4) ? 4 : view); }
Int  R3DSsao::getDebugView(void)     { return s_debugView; }

// Ronin @feature 13/09/2026 DX9: SSAO. Top-right corner at the screen's aspect. 1 = depth (grey = distance), 2 = raw AO
// recomputed here, 3 = the blurred AO renderPass produced. White = open, black = occluded; RED = outside the 3D viewport.
void R3DSsao::drawDebugView(const CameraClass *camera)
{
	const Int view = s_debugView;
	if (view == 0 || !s_activeThisFrame || camera == NULL || !R3DPass::ready())
		return;
	IDirect3DTexture9 *depthTex = DX8Wrapper::Peek_Scene_Depth_Texture();
	UnsignedInt depthW = 0, depthH = 0;
	if (depthTex == NULL || !R3DPass::textureSize(depthTex, &depthW, &depthH) || depthW == 0 || depthH == 0)
		return;
	ensurePrograms();

	R3DPass::Program *prog = NULL;
	IDirect3DTexture9 *tex = NULL;
	Bool linear = FALSE;
	if (view == 1)
	{
		prog = s_depthProg;
		tex  = depthTex;
	}
	else if (view == 2)
	{
		prog = s_rawProg;
		tex  = depthTex;
	}
	else
	{
		prog   = s_showProg;
		tex    = (s_aoReadyThisFrame && s_aoTarget[0] != NULL) ? s_aoTarget[0]->Peek_D3D_Texture() : NULL;
		linear = TRUE;
	}
	if (prog == NULL || tex == NULL)
		return;

	R3DLocalLights::SunShadeAO shade = {};
	if (view >= 3)
		R3DLocalLights::sunShadeForAO(FALSE, shade);	// Ronin @feature 12/10/2026 DX9: view 3 is the AO as the frame takes it
	if (!R3DPass::begin())
		return;
	R3DPass::setProgram(prog);
	if (view == 1)
	{
		float zNear = 1.0f;
		float zFar  = 1000.0f;
		camera->Get_Clip_Planes(zNear, zFar);
		const float depthParams[4] = { zNear, zFar, 1500.0f, 0.0f };
		R3DPass::setUniform(s_uDepthParams, depthParams, 1);
	}
	else if (view == 2)
		setAOUniforms(*camera, depthW, depthH, FALSE, TRUE);
	else
	{
		R3DPass::setTexture(1, shade.mesh);
		R3DPass::setTexture(2, shade.ground);
		R3DPass::setSampler(1, POINT_CLAMP);
		R3DPass::setSampler(2, POINT_CLAMP);
		R3DPass::setUniform(s_uSun, &shade.c[0], 1);
		R3DPass::setUniform(s_uHave, &shade.c[4], 1);
		// Ronin @feature 24/10/2026 DX9: grey, as before; view 4 the colour bleed's bounce alone.
		const float bounce[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
		const float mode[4]   = { 0.0f, (view == 4) ? 2.0f : 0.0f, 0.0f, 0.0f };
		R3DPass::setUniform(s_uBounce, bounce, 1);
		R3DPass::setUniform(s_uAOMode, mode, 1);
	}
	R3DPass::setTexture(0, tex);
	R3DPass::setSampler(0, linear ? LINEAR_CLAMP : POINT_CLAMP);
	R3DPass::setState(SCREEN_STATE);
	const float H = (float)depthH * 0.35f;
	const float W = H * (float)depthW / (float)depthH;
	drawQuad((float)depthW, (float)depthH, (float)depthW - W - 8.0f, 60.0f, W, H);
	R3DPass::end();
}

void R3DSsao::shutdown(void)
{
	REF_PTR_RELEASE(s_aoTarget[0]);
	REF_PTR_RELEASE(s_aoTarget[1]);
	REF_PTR_RELEASE(s_frameCopy);		// Ronin @feature 24/10/2026 DX9: the colour bleed's
	s_aoWidth  = 0;
	s_aoHeight = 0;
	R3DPass::freeProgram(s_rawProg);
	R3DPass::freeProgram(s_blurProg);
	R3DPass::freeProgram(s_showProg);
	R3DPass::freeProgram(s_depthProg);
	s_programsTried = FALSE;
}
