/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 shadow-map path — §29 phases 0-1.
*/

// Ronin @feature 12/08/2026 DX9: §29 phases 0-1. Probe first — the depth format decides whether
// we get hardware PCF or must filter an R32F map by hand.

#include "WWLib/always.h"
#include "WWDebug/wwdebug.h"
#include "Lib/BaseType.h"
#include <math.h>
#include <string.h>
#include "WW3D2/texture.h"
#include "WW3D2/statistics.h"
#include "WWMath/aabox.h"
#include "WWMath/frustum.h"
#include "WWMath/matrix3d.h"
#include "WW3D2/camera.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/scene.h"
#include "WW3D2/hlod.h"
#include "Common/GlobalData.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "WW3D2/dx8instancing.h"
#include "W3DDevice/GameClient/R3DPass.h"		// Ronin @feature 27/12/2026 DX9: every call to the GPU goes through it
#include "W3DDevice/GameClient/R3DShadowMapState.h"
#include "W3DDevice/GameClient/R3DShadowMap.h"
#include "W3DDevice/GameClient/R3DTerrain.h"
#include "W3DDevice/GameClient/R3DTaa.h"		// Ronin @bugfix 26/12/2026 DX9: noteSunCasters
#include "W3DDevice/GameClient/R3DLocalLights.h"	// Ronin @feature 26/12/2026 DX9: drawRotorMap
// Ronin @perf 19/08/2026 DX9: §29j.7 static caster bake
#include <algorithm>
#include <unordered_set>
#include <vector>
#include "WW3D2/rendobj.h"
#include "WW3D2/mesh.h"
#include "WW3D2/meshgeometry.h"
#include "WW3D2/meshmdl.h"		// MeshModelClass; meshgeometry.h only declares the base
#include "WW3D2/dx8fvf.h"
#include "WW3D2/shader.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "GameClient/Drawable.h"
#include "Common/KindOf.h"
#include "GameClient/GameClient.h"		// Ronin @bugfix 13/09/2026 DX9: §29j.7 — TheGameClient->findDrawableByID

Bool TheUseShadowMaps = TRUE;
// Set TRUE to run stencil volumes alongside the map — for comparison only; objects get shadowed twice.
Bool TheKeepShadowVolumesWithMaps = FALSE;


ShadowMapMode	R3DShadowMap::m_mode		= SHADOWMAP_UNAVAILABLE;
Int				R3DShadowMap::m_resolution	= 0;
// Ronin @feature 23/08/2026 DX9: §29i.2. Defaults are the SHIPPED values (High), so nothing moves
// until applyQuality runs.
Real			R3DShadowMap::m_maxShadowDistance = 1200.0f;
Int				R3DShadowMap::m_quality		= R3DShadowMap::SHADOWQ_HIGH;
Int				R3DShadowMap::m_splitCount	= 2;
ZTextureClass	*R3DShadowMap::m_depthTarget[R3DShadowMap::MAX_SHADOW_SPLITS] = { NULL };
R3DPass::Texture	*R3DShadowMap::m_accumTex[2]  = { NULL, NULL };
R3DPass::Texture	*R3DShadowMap::m_treeAccumTex[2]  = { NULL, NULL };
R3DPass::Texture	*R3DShadowMap::m_movingMaskTex[R3DShadowMap::MAX_SHADOW_SPLITS] = { NULL };
UnsignedInt			R3DShadowMap::m_movingMaskGrid[R3DShadowMap::MOVING_MASK_RES * R3DShadowMap::MOVING_MASK_RES] = { 0 };
Int					R3DShadowMap::m_movingMaskSplit = -1;
Int				R3DShadowMap::m_accumIndex	= 0;
Int				R3DShadowMap::m_accumW		= 0;
Int				R3DShadowMap::m_accumH		= 0;
static Bool		s_castersLost = TRUE;	// Ronin @perf 30/12/2026 DX9: every static caster is baked again

// Ronin @feature 03/09/2026 DX9: §29j.13h. Screen-space accumulation pair.
void R3DShadowMap::releaseAccumTargets(void)
{
	for (int i = 0; i < 2; ++i)
	{
		R3DPass::freeTexture(m_accumTex[i]);
		R3DPass::freeTexture(m_treeAccumTex[i]);
	}
	m_accumW = 0;
	m_accumH = 0;
}

// Made lazily and re-made on a resolution change or a device reset: nothing else recreates them.
// Failure is non-fatal — NULL means no accumulation.
void R3DShadowMap::ensureAccumTargets(void)
{
	int w = 0, h = 0, bits = 0;
	bool windowed = false;
	WW3D::Get_Render_Target_Resolution(w, h, bits, windowed);
	if (w <= 0 || h <= 0)
		return;

	// Ronin @feature 27/12/2026 DX9: one try per size, so a GPU without a float target is not asked again every frame.
	if (m_accumW == w && m_accumH == h)
		return;

	releaseAccumTargets();
	m_accumW = w;
	m_accumH = h;

	// Ronin @bugfix 04/09/2026 DX9: §29j.13h. FLOAT, never A8R8G8B8 — the EMA increment rounds to zero
	// at 8 bits and never converges. Four channels: the FFP composite leaves G and B undefined otherwise.
	for (int i = 0; i < 2; ++i)
	{
		if (!R3DPass::createTarget(m_accumTex[i], (UnsignedInt)w, (UnsignedInt)h, R3DPass::TARGET_RGBA16F) ||
			!R3DPass::createTarget(m_treeAccumTex[i], (UnsignedInt)w, (UnsignedInt)h, R3DPass::TARGET_RGBA16F))
		{
#ifdef DEBUG_LOGGING
			WWDEBUG_SAY(("[SHADOWACCUM] %dx%d creation FAILED — no temporal accumulation", w, h));
#endif
			releaseAccumTargets();
			m_accumW = w;
			m_accumH = h;
			return;
		}
	}
}


// Ronin @feature 27/12/2026 DX9: the still casters' own draw into the map. No program = they are not left out of the scene's draws.
static R3DPass::Program	*s_depthProg = NULL;
static Bool				s_depthProgTried = FALSE;
static R3DPass::Uniform	*s_uDepthClip = NULL;
static const R3DPass::State DEPTH_ONLY = { FALSE, R3DPass::BLEND_ONE, R3DPass::BLEND_ZERO, TRUE, TRUE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_CW, 0 };

static Bool depthProgramReady(void)
{
	if (!s_depthProgTried)
	{
		s_depthProgTried = TRUE;
		s_depthProg  = R3DPass::loadProgram("shaders\\DepthOnly.vso", "shaders\\DepthOnly.pso", DX8_FVF_XYZ);
		s_uDepthClip = R3DPass::createUniform("g_DepthClip", R3DPass::UNIFORM_MAT4, 1);
	}
	return (s_depthProg != NULL) ? TRUE : FALSE;
}

Matrix4x4		R3DShadowMap::m_lightViewProj[R3DShadowMap::MAX_SHADOW_SPLITS];
Real			R3DShadowMap::m_lastRadius[R3DShadowMap::MAX_SHADOW_SPLITS] = { 0.0f };
Real			R3DShadowMap::m_lastSunCot	= 2.0f;	// ~27 deg sun until updateLightMatrices runs
Real			R3DShadowMap::m_lastDepthHalf[R3DShadowMap::MAX_SHADOW_SPLITS] = { 0.0f };
Real			R3DShadowMap::m_lastRequired = 0.0f;	// §29j.13f — fit before the extent hold
Real			R3DShadowMap::m_lastBoxX	= 0.0f;
Real			R3DShadowMap::m_lastBoxY	= 0.0f;
Real			R3DShadowMap::m_lastBareBoxX = 0.0f;
Real			R3DShadowMap::m_lastBareBoxY = 0.0f;
Real			R3DShadowMap::m_lastExtentX = 0.0f;
Real			R3DShadowMap::m_lastExtentY = 0.0f;
Real			R3DShadowMap::m_frameMaxReceiverZ = -1.0e30f;
Real			R3DShadowMap::m_heldHeadroom = 400.0f;
// Ronin @perf 14/09/2026 DX9: §29i.3. Near map's own held headroom, unfloored. Starts high like the far one.
Real			R3DShadowMap::m_heldNearHeadroom = 400.0f;

CameraClass		*R3DShadowMap::m_lightCamera	= NULL;

Bool R3DShadowMap::isAvailable(void)
{
	return m_mode != SHADOWMAP_UNAVAILABLE && m_depthTarget[0] != NULL;
}

TextureBaseClass *R3DShadowMap::peekShadowTexture(void)
{
	// The depth texture IS the shadow map.
	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. Split 0 is the NEAR map; the far one is published separately.
	return m_depthTarget[0];
}


//=============================================================================================
// Phase 0 — capability probe
//=============================================================================================

ShadowMapMode R3DShadowMap::probeCapabilities(void)
{
	// Ronin @bugfix 24/08/2026 DX9: §29a. D24S8 or nothing. SHADOWMAP_R32F is NOT selected: it is declared
	// but has no receiver — both shaders do a hardware tex2Dproj compare that a colour target cannot
	// service — so picking it rendered GARBAGE on exactly the cards that most needed a fallback. Falling
	// to UNAVAILABLE instead makes init() fail, applyQuality clear TheUseShadowMaps, and DoShadows run the
	// stencil volumes, which is the graceful degradation §29a asked for and which already works.
	// Ronin @feature 27/12/2026 DX9: the layer asks; what D24S8 is on another GPU API is its business.
	m_mode = R3DPass::shadowMapSupport(2048) ? SHADOWMAP_HW_DEPTH : SHADOWMAP_UNAVAILABLE;

#ifdef DEBUG_LOGGING
	WWDEBUG_SAY(("[SHADOWMAP] mode = %s",
		m_mode == SHADOWMAP_HW_DEPTH ? "HW_DEPTH" :
		m_mode == SHADOWMAP_R32F     ? "R32F"     : "UNAVAILABLE"));
#endif

	return m_mode;
}

//=============================================================================================
// Phase 1 — target, light matrices, depth-pass bind
//=============================================================================================

Bool R3DShadowMap::init(Int resolution)
{
	shutdown();

	if (m_mode == SHADOWMAP_UNAVAILABLE)
		return FALSE;

	// Ronin @feature 13/09/2026 DX9: §29i.3. A non-power-of-two size needs the card to allow one; otherwise fall to 2048.
	if (!R3DPass::shadowMapSupport((UnsignedInt)resolution))
		resolution = 2048;
	m_resolution = resolution;

	// ZTextureClass, so DX8TextureManagerClass recreates them across device reset (§27c.1, verified).
	// Ronin @perf 27/12/2026 DX9: depth alone. The colour beside it was never read: 16 MB a map at 2048, 36 MB at 3072.
	// Ronin @feature 13/09/2026 DX9: §29i.3. Built here, NOT via Create_Render_Target — it rounds up to a power of two
	// (dx8wrapper.cpp:4294), so 3072 would become a 4096 texture while every lookup assumes 3072.
	for (Int i = 0; i < m_splitCount && i < MAX_SHADOW_SPLITS; ++i)
	{
		m_depthTarget[i] = NEW_REF(ZTextureClass, (resolution, resolution, WW3D_ZFORMAT_D24S8, MIP_LEVELS_1,
												  TextureClass::POOL_DEFAULT));
		if (R3DPass::peekTexture(m_depthTarget[i]) == NULL)
			REF_PTR_RELEASE(m_depthTarget[i]);
	}

	if (m_depthTarget[0] == NULL)
	{
#ifdef DEBUG_LOGGING
		WWDEBUG_SAY(("[SHADOWMAP] %dx%d target creation FAILED", resolution, resolution));
#endif
		m_mode = SHADOWMAP_UNAVAILABLE;
		return FALSE;
	}

	// Ronin @feature 27/12/2026 DX9: the moving-caster masks are made as they are first filled (uploadMovingMask).
	// The light's ORTHO camera. Phase (b) will render the whole scene with this same camera.
	m_lightCamera = NEW_REF(CameraClass, ());
	m_lightCamera->Set_Projection_Type(CameraClass::ORTHO);

	for (Int i = 0; i < MAX_SHADOW_SPLITS; ++i)
		m_lightViewProj[i].Make_Identity();

#ifdef DEBUG_LOGGING
	WWDEBUG_SAY(("[SHADOWMAP] created %dx%d", resolution, resolution));
#endif
	return TRUE;
}

void R3DShadowMap::shutdown(void)
{
	for (Int i = 0; i < MAX_SHADOW_SPLITS; ++i)
	{
		REF_PTR_RELEASE(m_depthTarget[i]);
		R3DPass::freeTexture(m_movingMaskTex[i]);
	}
	R3DPass::releaseNoColour();

	releaseAccumTargets();
	REF_PTR_RELEASE(m_lightCamera);
	R3DPass::freeProgram(s_depthProg);
	s_depthProgTried = FALSE;

	for (Int i = 0; i < MAX_SHADOW_SPLITS; ++i)
		m_lastRadius[i] = 0.0f;
}

void R3DShadowMap::releaseResources(void)
{
	// Ronin @bugfix 08/10/2026 DX9: unpublish first, as applyQuality does. The receivers keep raw pointers; after a device
	// reset the water mirror (drawn before the next update) bound a freed depth texture and crashed in SetTexture.
	DX8InstanceManagerClass::Set_Shadow_Map(NULL, NULL, 0.0f, 0.0f, NULL, 0.0f);
	TheTerrainShadowPass.enabled   = FALSE;
	TheTerrainShadowPass.active    = FALSE;
	TheTerrainShadowPass.shadowTex = NULL;
	s_castersLost = TRUE;
	shutdown();
}

void R3DShadowMap::reacquireResources(void)
{
	if (m_resolution > 0)
		init(m_resolution);
}

// Ronin @feature 23/08/2026 DX9: §29i.2 quality ladder.
// HAZARD: init() calls shutdown(), which releases the targets — so both receivers are pushed to NULL
// FIRST, then the target is rebuilt, and the bake is dirtied because its map is gone.
// RESOLUTION AND MAP COUNT are the levers, measured: PCF is not a tier. Doc §6.
Bool R3DShadowMap::applyQuality(void)
{
	Int level = (TheGlobalData != NULL) ? TheGlobalData->m_shadowMapQuality : (Int)SHADOWQ_HIGH;
	if (level < SHADOWQ_OFF)    level = SHADOWQ_OFF;
	if (level >= SHADOWQ_COUNT) level = SHADOWQ_COUNT - 1;

	// Ronin @feature 13/09/2026 DX9: §29i.3. Normal one 2048 (1024 measured the same cost), High two 2048, Ultra two 3072 —
	// two 4096 measured +9.4 ms. init drops 3072 to 2048 on a card that needs power-of-two sizes. Doc §8.8.
	static const Int  s_res[SHADOWQ_COUNT]    = {    0,    2048,    2048,    3072 };
	static const Int  s_splits[SHADOWQ_COUNT] = {    1,       1,       2,       2 };
	static const Real s_dist[SHADOWQ_COUNT]   = { 0.0f, 1200.0f, 1200.0f, 1200.0f };

	m_quality           = level;
	m_splitCount        = s_splits[level];
	m_maxShadowDistance = s_dist[level];
	TheUseShadowMaps    = (level != SHADOWQ_OFF);

	DX8InstanceManagerClass::Set_Shadow_Map(NULL, NULL, 0.0f, 0.0f, NULL, 0.0f);
	TheTerrainShadowPass.enabled   = FALSE;
	TheTerrainShadowPass.active    = FALSE;
	TheTerrainShadowPass.shadowTex = NULL;
	s_castersLost = TRUE;

	if (level == SHADOWQ_OFF)
	{
		releaseResources();
		m_resolution = 0;		// keeps reacquireResources a no-op while the path is off
#ifdef DEBUG_LOGGING
		WWDEBUG_SAY(("[SHADOWMAP] quality = Off — stencil volumes and decals back in charge"));
#endif
		return FALSE;
	}

	const Bool ok = init(s_res[level]);
	// Ronin @bugfix 23/08/2026 DX9: the flag must not claim the path is live when the probe said
	// UNAVAILABLE or the target failed. DoShadows checks isAvailable() too, but a flag that lies is
	// how the next caller gets it wrong.
	TheUseShadowMaps = ok;
#ifdef DEBUG_LOGGING
	WWDEBUG_SAY(("[SHADOWMAP] quality = %d, resolution %d, max shadow distance %.0f, init %s",
				 level, s_res[level], m_maxShadowDistance, ok ? "ok" : "FAILED"));
#endif
	return ok;
}

// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. `split` selects the held-extent lattice; fitNear/fitFar
// are the ground band along the view ray. Split 0 over 0..maxShadowDistance is the fit that shipped.
// Ronin @bugfix 13/09/2026 DX9: §29i.3. screenFrac fits only the central fraction of the screen; 1 = the whole view.
void R3DShadowMap::updateLightMatrices(const FrustumClass &cameraFrustum, Int split, Real fitNear, Real fitFar, Real screenFrac)
{
	if (split < 0) split = 0;
	if (split >= MAX_SHADOW_SPLITS) split = MAX_SHADOW_SPLITS - 1;

	// Fit to the CAMERA FRUSTUM, not getMaximumVisibleBox — that is a map-sized particle-cull volume
	// whose centre sits ~170 units in the air. Corners 0-3 near, 4-7 far (frustum.h:65-72).
	// Project the corner rays onto the GROUND; a fraction of zfar is not a shadow range. Doc §9.2.
	Real groundZ = 0.0f;
	if (TheTerrainRenderObject != NULL)
	{
		const Vector3 camPos = cameraFrustum.CameraTransform.Get_Translation();
		groundZ = TheTerrainRenderObject->getHeightMapHeight(camPos.X, camPos.Y, NULL);
	}

	// Safety net for rays that point at or above the horizon and never meet the ground.
	// Ronin @feature 23/08/2026 DX9: §29i.2. Was a local const 1200.0f; now driven by the quality
	// level, because this is the only lever on depth-pass draw count (§29j.7).
	const Real MAX_SHADOW_DISTANCE = m_maxShadowDistance;

	// Ronin @feature 31/08/2026 DX9: §29i.3 step 1. The fit is a BAND along the view ray, which is
	// exactly what one cascade split is. Footprint corners reach 397..1196 from the eye (§29j.11).
	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. The band comes from the caller now, one per split.
	// Clamped here so a bad band can never invert or outrun the quality tier's shadow distance.
	Real SHADOW_FIT_NEAR = (fitNear > 0.0f) ? fitNear : 0.0f;
	Real SHADOW_FIT_FAR  = (fitFar < MAX_SHADOW_DISTANCE) ? fitFar : MAX_SHADOW_DISTANCE;
	if (SHADOW_FIT_FAR <= SHADOW_FIT_NEAR)
		SHADOW_FIT_FAR = MAX_SHADOW_DISTANCE;

	// Ronin @bugfix 17/08/2026 DX9: §29h-7. Iterate the ground plane — project, sample terrain over the
	// footprint, drop to the LOWEST ground found, project again. One sample under the camera is wrong
	// whenever it sits over high ground looking at low. Converges, never undershoots. Doc §2.
	const int FIT_PASSES     = 3;
	const int HEIGHT_SAMPLES = 5;	// 25 lookups per pass, free next to the pass itself

	Vector3 pts[4];
	Real planeZ     = groundZ;
	Real minGroundZ = groundZ;
	Real maxGroundZ = groundZ;

	// Ronin @bugfix 13/09/2026 DX9: §29i.3. Pull the corner rays toward the screen CENTRE by screenFrac. Scaling the near
	// and far corners about their own plane centres keeps each ray on the same point of the screen.
	Real frac = (screenFrac > 0.05f) ? screenFrac : 0.05f;
	if (frac > 1.0f) frac = 1.0f;
	Vector3 nearCtr(0.0f, 0.0f, 0.0f);
	Vector3 farCtr(0.0f, 0.0f, 0.0f);
	for (int c = 0; c < 4; ++c)
	{
		nearCtr += cameraFrustum.Corners[c];
		farCtr  += cameraFrustum.Corners[c + 4];
	}
	nearCtr *= 0.25f;
	farCtr  *= 0.25f;

	for (int pass = 0; pass < FIT_PASSES; ++pass)
	{
		// GROUND POINTS ONLY. The near corners sit at the camera EYE; averaging them in put the centre
		// 263 units above terrain. A shadow map fits the visible GROUND — height is the clip planes'
		// job, not the XY fit's.
		for (int i = 0; i < 4; ++i)
		{
			const Vector3 nearC = nearCtr + (cameraFrustum.Corners[i] - nearCtr) * frac;
			const Vector3 ray   = (farCtr + (cameraFrustum.Corners[i + 4] - farCtr) * frac) - nearC;

			Real t = 1.0f;
			if (fabsf(ray.Z) > 1e-4f)
			{
				const Real tHit = (planeZ - nearC.Z) / ray.Z;
				if (tHit > 0.0f && tHit < t)
					t = tHit;
			}

			Vector3 hit   = nearC + ray * t;
			Vector3 delta = hit - nearC;
			const Real len = delta.Length();
			// Ronin @feature 31/08/2026 DX9: §29i.3 step 1. Clamp BOTH ends, not just the far one — a
			// cascade split is the ground band between two distances along the view ray, and the far
			// clamp alone always started the footprint at the eye. The len guard is new and required:
			// the near branch divides by len, which the old far-only branch could never reach with
			// len == 0. With SHADOW_FIT_NEAR = 0 the near branch is dead and this is bit-identical.
			if (len > 1e-4f)
			{
				if (len > SHADOW_FIT_FAR)
					hit = nearC + delta * (SHADOW_FIT_FAR / len);
				else if (len < SHADOW_FIT_NEAR)
					hit = nearC + delta * (SHADOW_FIT_NEAR / len);
			}

			// Force to the plane. The two UPPER rays are near-horizontal at this pitch and can end up
			// mid-air, which is what put the fitted centre 170 units up.
			hit.Z  = planeZ;
			pts[i] = hit;
		}

		if (TheTerrainRenderObject == NULL)
			break;

		// Sample the real terrain height range over this footprint. It is BOTH the receiver VOLUME
		// bound (§29h-7: a flat quad is a plane, not a volume) and the next pass's ground plane.
		Real minX = pts[0].X, maxX = pts[0].X, minY = pts[0].Y, maxY = pts[0].Y;
		for (int i = 1; i < 4; ++i)
		{
			if (pts[i].X < minX) minX = pts[i].X;
			if (pts[i].X > maxX) maxX = pts[i].X;
			if (pts[i].Y < minY) minY = pts[i].Y;
			if (pts[i].Y > maxY) maxY = pts[i].Y;
		}

		for (int iy = 0; iy < HEIGHT_SAMPLES; ++iy)
		{
			for (int ix = 0; ix < HEIGHT_SAMPLES; ++ix)
			{
				const Real fx = (Real)ix / (Real)(HEIGHT_SAMPLES - 1);
				const Real fy = (Real)iy / (Real)(HEIGHT_SAMPLES - 1);
				const Real h  = TheTerrainRenderObject->getHeightMapHeight(
									minX + (maxX - minX) * fx,
									minY + (maxY - minY) * fy, NULL);
				if (h < minGroundZ) minGroundZ = h;
				if (h > maxGroundZ) maxGroundZ = h;
			}
		}

		planeZ = minGroundZ;	// next pass reaches down to the lowest ground actually in view
	}

	// Head-room for what STANDS on the terrain — buildings and trees receive too.
	// Ronin @perf 06/09/2026 DX9: §29j.13k. Adaptive, was a flat 400. Bounded [200,400] so it can never
	// cover less than before. Grow at once, shrink 5%/frame. Input is one frame stale by construction.
	const Real HEADROOM_MIN = 200.0f;
	const Real HEADROOM_MAX = 400.0f;
	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. SPLIT 0 ONLY. Headroom is a frame property, and
	// m_frameMaxReceiverZ is CONSUMED here — a later split would read it reset and collapse to MIN.
	if (split == 0)
	{
		Real needed = HEADROOM_MIN;
		if (m_frameMaxReceiverZ > -1.0e29f)
			needed = m_frameMaxReceiverZ - maxGroundZ;	// maxGroundZ is still bare terrain here
		// Ronin @perf 14/09/2026 DX9: §29i.3. NEAR map: the real height, no 200 floor — it predates the light-space caster cull, and
		// a receiver above the near volume still reads the far map. Nothing seen yet: needed is still the floor.
		Real nearNeeded = needed;
		if (nearNeeded < 0.0f)          nearNeeded = 0.0f;
		if (nearNeeded > HEADROOM_MAX)  nearNeeded = HEADROOM_MAX;
		if (nearNeeded > m_heldNearHeadroom)
			m_heldNearHeadroom = nearNeeded;
		else
			m_heldNearHeadroom += (nearNeeded - m_heldNearHeadroom) * 0.05f;
		if (needed < HEADROOM_MIN) needed = HEADROOM_MIN;
		if (needed > HEADROOM_MAX) needed = HEADROOM_MAX;
		if (needed > m_heldHeadroom)
			m_heldHeadroom = needed;
		else
			m_heldHeadroom += (needed - m_heldHeadroom) * 0.05f;
		m_frameMaxReceiverZ = -1.0e30f;					// consumed; re-accumulated next frame
	}
	const Real RECEIVER_HEADROOM = (split == 0 && m_splitCount > 1) ? m_heldNearHeadroom : m_heldHeadroom;
	maxGroundZ += RECEIVER_HEADROOM;

	// Ronin @bugfix 14/09/2026 DX9: §29h-7 sideways. A tall receiver at the screen's BOTTOM edge shows its roof over ground
	// below the screen, so the ground outline extruded upward misses it. Trace the corner rays to the volume's TOP as well.
	// Ronin @bugfix 14/09/2026 DX9: §29i.3. Same pulled-in rays as the ground fit. The near map fits ONLY the two outlines, the
	// slab its rays can see; the far map keeps the columns too.
	Vector3 topPts[4];
	const Bool nearHullOnly = (frac < 1.0f);
	for (int i = 0; i < 4; ++i)
	{
		const Vector3 nearC = nearCtr + (cameraFrustum.Corners[i] - nearCtr) * frac;
		const Vector3 ray   = (farCtr + (cameraFrustum.Corners[i + 4] - farCtr) * frac) - nearC;
		Real t = 1.0f;
		if (fabsf(ray.Z) > 1e-4f)
		{
			// Camera below the top plane, or a ray that never comes down to it: the near corner is the bound.
			const Real tHit = (maxGroundZ - nearC.Z) / ray.Z;
			t = (tHit < 0.0f) ? 0.0f : ((tHit < 1.0f) ? tHit : 1.0f);
		}
		Vector3 hit = nearC + ray * t;
		const Vector3 delta = hit - nearC;
		const Real len = delta.Length();
		if (len > SHADOW_FIT_FAR && len > 1e-4f)
			hit = nearC + delta * (SHADOW_FIT_FAR / len);
		hit.Z = maxGroundZ;
		topPts[i] = hit;
	}

	// Ronin @perf 23/08/2026 DX9: §29i.3/§29j.10. Light-space BOX, not a bounding sphere — the sphere
	// wrapped trapezoid AND height range in one radius, and that radius set the texel (measured r=576
	// vs box 278x253, 2.07x thrown away). Now XY sets the texel, Z sets the depth.
	// TRADE: rotation invariance — half-extents quantise to EXTENT_STEP, so yaw STEPS the texel size.

	// Sun direction FIRST — the fit is done in light space now, so the axes are needed before the extents.
	// W3DShadow.cpp:114-118 NEGATES m_terrainLightPos to place the source, so light TRAVELS along it.
	Vector3 lightDir(TheGlobalData->m_terrainLightPos[0].x,
					 TheGlobalData->m_terrainLightPos[0].y,
					 TheGlobalData->m_terrainLightPos[0].z);
	if (lightDir.Length2() < 1e-6f)
		lightDir.Set(0.0f, 0.0f, -1.0f);
	lightDir.Normalize();

	// Ronin @feature 17/08/2026 DX9: §29h-6. Publish cot(sun elevation) for getDepthBias(). Clamped both
	// ways: cot goes to infinity at the horizon, and during load the sun briefly reads straight down
	// (§29e), which would otherwise hand the bias a zero.
	{
		const Real sinElev = fabsf(lightDir.Z);			// lightDir is normalised
		Real c2 = 1.0f - sinElev * sinElev;
		if (c2 < 0.0f) c2 = 0.0f;
		Real cot = (sinElev > 1e-3f) ? (sqrtf(c2) / sinElev) : 4.0f;
		if (cot < 0.25f) cot = 0.25f;					// overhead sun still needs a floor
		if (cot > 4.0f)  cot = 4.0f;					// ~14 deg elevation; below that, clamp
		m_lastSunCot = cot;
	}

	if (m_lightCamera == NULL)
		return;

	// Orientation only, so we can fit and snap along the light's own axes.
	Matrix3D lightXform;
	lightXform.Look_At_Dir(Vector3(0.0f, 0.0f, 0.0f), lightDir, 0.0f);
	// Ronin @perf 14/09/2026 DX9: §29i.3. Every map rolls to the angle whose box is SMALLEST. Camera screen-right measured no gain
	// (exact 0.41 vs rot 0.33): the sun shears the fitted area in the light plane, so the angle is searched, not derived.
	Real lightRoll = 0.0f;
	{
		// The box's own point set at roll 0 — ground outline, column tops (far map only), top outline — as the corner loop below.
		const Vector3 baseX = lightXform.Get_X_Vector();
		const Vector3 baseY = lightXform.Get_Y_Vector();
		Real bpx[12], bpy[12];
		int  np = 0;
		for (int i = 0; i < 4; ++i)
		{
			const Vector3 g(pts[i].X, pts[i].Y, minGroundZ);
			bpx[np] = Vector3::Dot_Product(g, baseX);
			bpy[np] = Vector3::Dot_Product(g, baseY);
			++np;
			if (!nearHullOnly)
			{
				const Vector3 colTop(pts[i].X, pts[i].Y, maxGroundZ);
				bpx[np] = Vector3::Dot_Product(colTop, baseX);
				bpy[np] = Vector3::Dot_Product(colTop, baseY);
				++np;
			}
			bpx[np] = Vector3::Dot_Product(topPts[i], baseX);
			bpy[np] = Vector3::Dot_Product(topPts[i], baseY);
			++np;
		}
		const int  ROLL_STEPS = 72;						// 1.25 deg over a quarter turn — a square box repeats every 90
		const Real ROLL_STEP  = 1.5707963f / (Real)ROLL_STEPS;
		static int s_heldRollStep[MAX_SHADOW_SPLITS] = { 0 };
		Real bestSize = 1e30f;
		Real heldSize = 1e30f;
		int  bestStep = 0;
		for (int a = 0; a < ROLL_STEPS; ++a)
		{
			const Real ca = cosf((Real)a * ROLL_STEP);
			const Real sa = sinf((Real)a * ROLL_STEP);
			Real loA = 1e30f, hiA = -1e30f, loB = 1e30f, hiB = -1e30f;
			for (int k = 0; k < np; ++k)
			{
				const Real va =  ca * bpx[k] + sa * bpy[k];
				const Real vb = -sa * bpx[k] + ca * bpy[k];
				if (va < loA) loA = va;
				if (va > hiA) hiA = va;
				if (vb < loB) loB = vb;
				if (vb > hiB) hiB = vb;
			}
			const Real size = ((hiA - loA) > (hiB - loB)) ? (hiA - loA) : (hiB - loB);
			if (size < bestSize)
			{
				bestSize = size;
				bestStep = a;
			}
			if (a == s_heldRollStep[split])
				heldSize = size;
		}
		// Hold the angle unless another is 2% smaller — a new roll re-registers the whole map, so it must not flip between near-equal minima.
		if (bestSize < heldSize * 0.98f)
			s_heldRollStep[split] = bestStep;
		// The search's X is cos(a)*X + sin(a)*Y; Look_At_Dir's is cos(roll)*X - sin(roll)*Y (matrix3d.cpp:406, matrix3d.h:901).
		lightRoll = -(Real)s_heldRollStep[split] * ROLL_STEP;
		lightXform.Look_At_Dir(Vector3(0.0f, 0.0f, 0.0f), lightDir, lightRoll);
	}
	const Vector3 lightX = lightXform.Get_X_Vector();
	const Vector3 lightY = lightXform.Get_Y_Vector();
	const Vector3 lightZ = lightXform.Get_Z_Vector();

	// The eight corners of the ground volume, in light space.
	// Ronin @diagnostic 06/09/2026 DX9: §29j.13k. Third Z per corner fits a parallel "bare" box (headroom
	// removed) in the same loop, so the readout can price the headroom per axis.
	const Real bareMaxZ = maxGroundZ - RECEIVER_HEADROOM;
	Real loX = 1e30f, hiX = -1e30f, loY = 1e30f, hiY = -1e30f, loZ = 1e30f, hiZ = -1e30f;
	Real bLoX = 1e30f, bHiX = -1e30f, bLoY = 1e30f, bHiY = -1e30f;
	for (int i = 0; i < 4; ++i)
	{
		const Vector3 corner[3] = { Vector3(pts[i].X, pts[i].Y, minGroundZ),
									Vector3(pts[i].X, pts[i].Y, maxGroundZ),
									Vector3(pts[i].X, pts[i].Y, bareMaxZ) };
		for (int c = 0; c < 3; ++c)
		{
			const Real px = Vector3::Dot_Product(corner[c], lightX);
			const Real py = Vector3::Dot_Product(corner[c], lightY);
			// Ronin @bugfix 14/09/2026 DX9: §29i.3. Corners 0 and 1 are the REAL box; the near map drops 1, the column top.
			if (c == 0 || (c == 1 && !nearHullOnly))
			{
				const Real pz = Vector3::Dot_Product(corner[c], lightZ);
				if (px < loX) loX = px;
				if (px > hiX) hiX = px;
				if (py < loY) loY = py;
				if (py > hiY) hiY = py;
				if (pz < loZ) loZ = pz;
				if (pz > hiZ) hiZ = pz;
			}
			if (c != 1)			// corners 0 and 2 are the same box WITHOUT the headroom
			{
				if (px < bLoX) bLoX = px;
				if (px > bHiX) bHiX = px;
				if (py < bLoY) bLoY = py;
				if (py > bHiY) bHiY = py;
			}
		}
	}

	// Ronin @bugfix 14/09/2026 DX9: §29h-7 sideways. The top outline's corners — what covers a tall receiver at the bottom edge.
	for (int i = 0; i < 4; ++i)
	{
		const Real px = Vector3::Dot_Product(topPts[i], lightX);
		const Real py = Vector3::Dot_Product(topPts[i], lightY);
		const Real pz = Vector3::Dot_Product(topPts[i], lightZ);
		if (px < loX) loX = px;
		if (px > hiX) hiX = px;
		if (py < loY) loY = py;
		if (py > hiY) hiY = py;
		if (pz < loZ) loZ = pz;
		if (pz > hiZ) hiZ = pz;
	}

	// Quantise, or zooming re-scales the map every frame and the shadows swim again.
	// Ronin @perf 06/09/2026 DX9: §29j.13k. Both axes quantised and held independently.

	const Real EXTENT_STEP = 16.0f;
	// Ronin @bugfix 08/09/2026 DX9: §29j.13p. Lateral margin for casters at the footprint edge — the
	// power-of-two round-up was supplying this by accident. Doc §8.6.
	// Ronin @perf 14/09/2026 DX9: §29i.3. NEAR map: none. Under an ortho light a shadow inside the box comes from geometry inside
	// it, and the seam band already sends edge pixels to the far map. 16 was 5% of the near texel.
	// Ronin @perf 14/09/2026 DX9: §29i.3. FAR / single map 48 -> 16: the top outline now covers the tall receivers 48 was hiding.
	const Real CASTER_MARGIN = (split == 0 && m_splitCount > 1) ? 0.0f : 16.0f;
	const Real halfX = ceilf(((hiX - loX) * 0.5f + CASTER_MARGIN) / EXTENT_STEP) * EXTENT_STEP;
	const Real halfY = ceilf(((hiY - loY) * 0.5f + CASTER_MARGIN) / EXTENT_STEP) * EXTENT_STEP;
	const Real required = (halfX > halfY) ? halfX : halfY;


	if (required <= 0.0f)
		return;

	// Ronin @perf 06/09/2026 DX9: §29j.13k. One held value per AXIS.
	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. One PAIR PER SPLIT — sharing one pair makes the near
	// split hold the far split's extent, which is the entire gain thrown away.
	static Real s_heldExtentX[MAX_SHADOW_SPLITS] = { 0.0f };
	static Real s_heldExtentY[MAX_SHADOW_SPLITS] = { 0.0f };
	// Ronin @perf 14/09/2026 DX9: §29i.3. EXACT size, replaces §29j.13f's power-of-two step (near measured 0.50 -> 0.36, no popping).
	// Grow at once with 4% slack, shrink only below 85%, so a pan never re-registers the map. Every map, far included.
	{
		const Real GROW_SLACK   = 1.04f;
		const Real SHRINK_BELOW = 0.85f;
		if (halfX > s_heldExtentX[split] || halfX < s_heldExtentX[split] * SHRINK_BELOW)
			s_heldExtentX[split] = ceilf(halfX * GROW_SLACK / EXTENT_STEP) * EXTENT_STEP;
		if (halfY > s_heldExtentY[split] || halfY < s_heldExtentY[split] * SHRINK_BELOW)
			s_heldExtentY[split] = ceilf(halfY * GROW_SLACK / EXTENT_STEP) * EXTENT_STEP;
	}
	const Real extentX = s_heldExtentX[split];
	const Real extentY = s_heldExtentY[split];

	m_lastExtentX = extentX;
	m_lastExtentY = extentY;

	// Ronin @perf 06/09/2026 DX9: §29j.13k. max(X,Y) is the scalar every single-value consumer (bias, texel readout) takes.
	const Real extent = (extentX > extentY) ? extentX : extentY;
	m_lastRadius[split] = extent;

	// Ronin @diagnostic 06/09/2026 DX9: §29j.13k. Fit numbers for the [SHADOW] readout.
	m_lastRequired = required;
	m_lastBoxX     = (hiX - loX) * 0.5f;
	m_lastBoxY     = (hiY - loY) * 0.5f;
	m_lastBareBoxX = (bHiX - bLoX) * 0.5f;
	m_lastBareBoxY = (bHiY - bLoY) * 0.5f;

	// Depth only has to clear the fitted volume plus any caster standing above it along the light. This is
	// now INDEPENDENT of texel size — the whole point — so it can be generous for free.
	const Real depthHalf = ((hiZ - loZ) * 0.5f) + extent * 2.0f;
	m_lastDepthHalf[split] = depthHalf;

	// Box centre in light space. Z is NOT snapped: only the two axes carrying texels matter.
	Real cx = (loX + hiX) * 0.5f;
	Real cy = (loY + hiY) * 0.5f;
	const Real cz = (loZ + hiZ) * 0.5f;

	// TEXEL SNAP: quantise the centre along the light's X/Y to whole shadow texels. Without this the texel
	// grid slides under the geometry and every shadow edge crawls as the camera moves.
	// Ronin @perf 06/09/2026 DX9: §29j.13k. One texel size PER AXIS. Each axis is independently
	// power-of-two, so each axis's lattice still nests across a change and §29j.13f's rule survives whole.
	const Real texelX = (extentX * 2.0f) / (Real)m_resolution;
	const Real texelY = (extentY * 2.0f) / (Real)m_resolution;

	// Ronin @feature 07/09/2026 DX9: §29j.13o. LATTICE JITTER. The quantisation is in the MAP, not the
	// lookup: a canopy is rasterised as a texel-resolution coverage mask, so sub-texel sway changes
	// nothing until a texel flips. Moving the grid's phase each frame makes it rasterise differently and
	// the EMA integrates the coverage. §29j.13g measured this working ("it does break the hold-and-jump")
	// and rejected it for shimmering — with no temporal filter to resolve it. Gated on the accumulation
	// existing, because without the resolve it IS just shimmer.
	Real jitterX = 0.0f, jitterY = 0.0f;
	if (m_accumTex[0] != NULL)
	{
		static UnsignedInt s_jitterFrame = 0;
		++s_jitterFrame;
		// OFF until RIGID receivers have accumulation. Measured 07/09/2026: terrain resolves this to
		// barely-visible at 0.125 (EMA attenuates ~5.7x, as predicted), but rigid has no EMA and sees it
		// raw — trading stepping for shimmer on units. Set to 0.5 the day rigid accumulates. §29j.13o.
		const Real JITTER_TEXELS = 0.0f;
		const Real jf = (Real)s_jitterFrame;
		jitterX = ((jf * 0.6180340f) - floorf(jf * 0.6180340f) - 0.5f) * JITTER_TEXELS;
		jitterY = ((jf * 0.7548776f) - floorf(jf * 0.7548776f) - 0.5f) * JITTER_TEXELS;
	}
	cx = (floorf(cx / texelX) + jitterX) * texelX;
	cy = (floorf(cy / texelY) + jitterY) * texelY;
	const Vector3 snappedCenter = lightX * cx + lightY * cy + lightZ * cz;


	// Pull back far enough that the entire depth range sits in front of the near plane.
	// Pull back far enough that the entire depth range sits in front of the near plane.
	const Real pullBack = depthHalf + 1.0f;
	const Vector3 eye = snappedCenter - lightDir * pullBack;
	// Ronin @perf 14/09/2026 DX9: §29i.3. Same roll as the fit, or the map renders on axes the box was not measured on.
	lightXform.Look_At_Dir(eye, lightDir, lightRoll);


	m_lightCamera->Set_Transform(lightXform);
	m_lightCamera->Set_Projection_Type(CameraClass::ORTHO);
	// Ronin @perf 06/09/2026 DX9: §29j.13k. PER-AXIS. Set_View_Plane always took separate X and Y — it
	// was being handed the same number twice. Measured aspect 1.69:1, so X was paying 2.80x zoomed in.
	m_lightCamera->Set_View_Plane(Vector2(-extentX, -extentY), Vector2(extentX, extentY));
	m_lightCamera->Set_Clip_Planes(0.1f, pullBack + depthHalf * 2.0f);


	// Ronin @feature 15/08/2026 DX9: §29i.2. Publish the fitted footprint. Snapped centre, so anything
	// drawing over it rides the same texel grid the map does and cannot crawl relative to it.
	TheTerrainShadowPass.fitCentre[0] = snappedCenter.X;
	TheTerrainShadowPass.fitCentre[1] = snappedCenter.Y;
	TheTerrainShadowPass.fitCentre[2] = snappedCenter.Z;
	// Ronin @feature 13/09/2026 DX9: §29i.3 step 2. The same axes cx/cy were measured in, so a cull can test the
	// box in light space instead of treating a light-space extent as a world-space width.
	TheTerrainShadowPass.lightAxisX[0] = lightX.X;
	TheTerrainShadowPass.lightAxisX[1] = lightX.Y;
	TheTerrainShadowPass.lightAxisX[2] = lightX.Z;
	TheTerrainShadowPass.lightAxisY[0] = lightY.X;
	TheTerrainShadowPass.lightAxisY[1] = lightY.Y;
	TheTerrainShadowPass.lightAxisY[2] = lightY.Z;
	TheTerrainShadowPass.fitExtentX    = extentX;
	TheTerrainShadowPass.fitExtentY    = extentY;

	// Cache light view-projection for the RECEIVER (phase 2). D3D flavour: z maps to [0,1].
	Matrix4x4 proj;
	m_lightCamera->Get_D3D_Projection_Matrix(&proj);
	Matrix4x4::Multiply(proj, m_lightCamera->Get_View_Matrix(), &m_lightViewProj[split]);
}


//=============================================================================================
// §29j.8 — static caster geometry cache, PER MESH
//=============================================================================================

// Ronin @perf 20/08/2026 DX9: §29j.8. Static meshes baked once into world-space position-only buffers,
// drawn in a few calls. World space => camera independent, so panning never invalidates it. PER MESH,
// not per object: a building's bulk bakes while its flag or turret keeps drawing normally.
// Ronin @perf 30/12/2026 DX9: in chunks that know their objects: a change bakes its own chunk again, not the whole map. A battle
// asked for 15 full bakes a second (measured): a Fire Base swaps its model, a garrison's muzzle flash is an immobile object too.
#define CASTER_CHUNK_FILL		8000		// a chunk with this many vertices takes no more objects
#define CASTER_MESH_VERTS		60000
#define CASTER_MESH_IDX			60000		// a bigger mesh keeps its own draw
#define CASTER_VERIFY_PER_FRAME	256
#define CASTER_POS_EPSILON		0.01f		// world units
#define CASTER_AXIS_EPSILON		0.001f
#define CASTER_CELL				200.0f		// the first bake puts neighbours into one chunk
static const UnsignedInt CASTER_WALK_MS = 500;	// how often new objects are looked for; one in the same place at the next look is baked

// Its reference is held, so the pointer cannot dangle; out of the scene, or hidden, it leaves its chunk.
struct CasterObject
{
	RenderObjClass	*robj;
	DrawableID		id;		// INVALID_DRAWABLE_ID: map scenery, which nothing hides
};

// Baked mesh record for the motion check, its reference held too.
struct CasterMesh
{
	MeshClass		*mesh;
	Vector3			pos;
	Vector3			axis;
};

struct StaticCasterChunk
{
	std::vector<CasterObject>	objects;
	std::vector<CasterMesh>		meshes;
	R3DPass::Buffer				*vb;
	R3DPass::Buffer				*ib;
	int							vertCount;
	int							polyCount;
	Vector3						centre;		// its box in the world
	Vector3						extent;
	Bool						dirty;
};

// A static object the last look found, not baked yet. The pointer is only compared, never read.
struct CasterWait
{
	RenderObjClass	*robj;
	Vector3			pos;
	Vector3			axis;
};

static std::vector<StaticCasterChunk *>		s_casterChunk;
static std::unordered_set<RenderObjClass *>	s_casterObjects;	// every object of the chunks
static std::vector<CasterWait>				s_casterWaiting;
static Bool									s_casterRemoved = FALSE;	// a static object left the scene
static UnsignedInt							s_casterWalkTime = 0;
static size_t								s_verifyChunk = 0;
static size_t								s_verifyMesh = 0;
static std::vector<Vector3>					s_bakeVerts;		// scratch for the chunk being built
static std::vector<Int>						s_bakeIndices;

// The chunk's meshes draw themselves again; its objects stay.
static void emptyCasterChunk(StaticCasterChunk &c)
{
	R3DPass::freeBuffer(c.vb);
	R3DPass::freeBuffer(c.ib);
	c.vertCount = 0;
	c.polyCount = 0;
	for (size_t i = 0; i < c.meshes.size(); ++i)
	{
		c.meshes[i].mesh->Set_Baked_Shadow_Caster(false);
		REF_PTR_RELEASE(c.meshes[i].mesh);
	}
	c.meshes.clear();
}

static void releaseCasterChunks(void)
{
	for (size_t i = 0; i < s_casterChunk.size(); ++i)
	{
		StaticCasterChunk *c = s_casterChunk[i];
		emptyCasterChunk(*c);
		for (size_t o = 0; o < c->objects.size(); ++o)
			REF_PTR_RELEASE(c->objects[o].robj);
		delete c;
	}
	s_casterChunk.clear();
	s_casterObjects.clear();
	s_casterWaiting.clear();
	s_casterRemoved = FALSE;
	s_verifyChunk = 0;
	s_verifyMesh = 0;
}

// Ronin @bugfix 23/08/2026 DX9: §29j.8. A baked chunk is POSITION ONLY (DX8_FVF_XYZ) and is drawn
// untextured through _PresetOpaqueShader, so an alpha-tested or blended mesh loses its holes and
// casts its full quad — a chain-link fence shadows as a solid wall. There is no UV in the chunk to
// fix it with, so these meshes stay OFF the bake and keep their own draw in the depth pass, where
// Set_Shader applies ALPHATESTENABLE and the texture is bound (alpha test still discards with
// COLORWRITEENABLE=0). Costs one draw per such mesh; a fence is not worth a wrong silhouette.
static Bool casterSilhouetteNeedsAlpha(MeshModelClass *model)
{
	const int passes = model->Get_Pass_Count();
	const int pcount = model->Get_Polygon_Count();
	for (int pass = 0; pass < passes; ++pass)
	{
		for (int p = 0; p < pcount; ++p)
		{
			const ShaderClass s = model->Get_Shader(p, pass);
			if (s.Get_Alpha_Test() != ShaderClass::ALPHATEST_DISABLE ||
				s.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ZERO)
				return TRUE;
		}
	}
	return FALSE;
}

// One mesh, transformed to world space.
static void bakeCasterMesh(StaticCasterChunk &c, MeshClass *mesh)
{
	MeshModelClass *model = mesh->Peek_Model();
	if (model == NULL)
		return;

	// Ronin @bugfix 15/11/2026 DX9: a skin (the cloth flags) moves through its bones while its transform stays put, so the
	// sweep never saw it move and it was baked from bone-space vertices: never baked - drawn every frame, as a mover.
	if (model->Get_Flag(MeshGeometryClass::SKIN))
	{
		mesh->Set_Shadow_Caster_Mover(true);
		return;
	}

	const int vcount = model->Get_Vertex_Count();
	const int pcount = model->Get_Polygon_Count();
	if (vcount <= 0 || pcount <= 0 || vcount > CASTER_MESH_VERTS || pcount * 3 > CASTER_MESH_IDX)
		return;

	if (casterSilhouetteNeedsAlpha(model))
		return;

	const Int base = (Int)s_bakeVerts.size();
	const Matrix3D &xform = mesh->Get_Transform();
	const Vector3 *src = model->Get_Vertex_Array();

	for (int i = 0; i < vcount; ++i)
	{
		Vector3 world;
		Matrix3D::Transform_Vector(xform, src[i], &world);
		s_bakeVerts.push_back(world);
	}

	const TriIndex *poly = model->Get_Polygon_Array();
	for (int p = 0; p < pcount; ++p)
	{
		s_bakeIndices.push_back(base + poly[p].I);
		s_bakeIndices.push_back(base + poly[p].J);
		s_bakeIndices.push_back(base + poly[p].K);
	}

	mesh->Add_Ref();
	CasterMesh m;
	m.mesh = mesh;
	m.pos  = xform.Get_Translation();
	m.axis = xform.Get_X_Vector();
	c.meshes.push_back(m);
	mesh->Set_Baked_Shadow_Caster(true);		// MeshClass::Render now skips it in the depth pass
}

// Recurse a caster. Get_Sub_Object add-refs, so release.
static void bakeCasterObject(StaticCasterChunk &c, RenderObjClass *robj)
{
	if (robj == NULL || robj->Is_Not_Hidden_At_All() == false)
		return;

	if (robj->Class_ID() == RenderObjClass::CLASSID_MESH)
	{
		MeshClass *mesh = (MeshClass *)robj;
		if (!mesh->Is_Shadow_Caster_Mover())	// proven mover: stays on the normal path
			bakeCasterMesh(c, mesh);
	}

	const int n = robj->Get_Num_Sub_Objects();
	for (int i = 0; i < n; ++i)
	{
		RenderObjClass *sub = robj->Get_Sub_Object(i);
		bakeCasterObject(c, sub);
		REF_PTR_RELEASE(sub);
	}
}

static void buildCasterChunk(StaticCasterChunk &c)
{
	emptyCasterChunk(c);
	c.dirty = FALSE;
	s_bakeVerts.clear();
	s_bakeIndices.clear();
	for (size_t i = 0; i < c.objects.size(); ++i)
		bakeCasterObject(c, c.objects[i].robj);
	if (s_bakeIndices.empty())
		return;

	Vector3 lo = s_bakeVerts[0];
	Vector3 hi = s_bakeVerts[0];
	for (size_t i = 1; i < s_bakeVerts.size(); ++i)
	{
		lo.Update_Min(s_bakeVerts[i]);
		hi.Update_Max(s_bakeVerts[i]);
	}
	c.centre = (lo + hi) * 0.5f;
	c.extent = (hi - lo) * 0.5f;
	c.vb = R3DPass::createVertexBuffer(&s_bakeVerts[0], (Int)(s_bakeVerts.size() * sizeof(Vector3)));
	c.ib = R3DPass::createIndexBuffer(&s_bakeIndices[0], (Int)s_bakeIndices.size());
	if (c.vb == NULL || c.ib == NULL)
	{
		emptyCasterChunk(c);	// no room: they keep their own draws
		return;
	}
	c.vertCount = (int)s_bakeVerts.size();
	c.polyCount = (int)(s_bakeIndices.size() / 3);
}

// Round-robin, bounded per frame. Compares DIFFERENCES of same-magnitude values, so there is no
// precision trap: the old signature summed absolute world coordinates and landed near 64000, where one
// float step already exceeded the epsilon and every building read as a mover.
// Ronin @perf 30/12/2026 DX9: a mover's chunk is baked again without it; a part its object hides counts as one, or it would go on casting.
static void verifyCasterMotion(void)
{
	for (int n = 0; n < CASTER_VERIFY_PER_FRAME; ++n)
	{
		if (s_verifyChunk >= s_casterChunk.size())
		{
			s_verifyChunk = 0;
			s_verifyMesh = 0;
			return;
		}
		StaticCasterChunk &c = *s_casterChunk[s_verifyChunk];
		if (s_verifyMesh >= c.meshes.size())
		{
			++s_verifyChunk;
			s_verifyMesh = 0;
			continue;
		}
		const CasterMesh &b = c.meshes[s_verifyMesh++];
		const Matrix3D &m = b.mesh->Get_Transform();
		if (b.mesh->Is_Not_Hidden_At_All() &&
			(m.Get_Translation() - b.pos).Length2() <= CASTER_POS_EPSILON * CASTER_POS_EPSILON &&
			(m.Get_X_Vector()    - b.axis).Length2() <= CASTER_AXIS_EPSILON * CASTER_AXIS_EPSILON)
			continue;

		b.mesh->Set_Shadow_Caster_Mover(true);
		c.dirty = TRUE;
	}
}

// Ronin @perf 19/08/2026 DX9: §29j.7. Terrain has no drawable but is not a CLASSID_MESH, so it is NOT
// static and stays on the normal path.
Bool R3DShadowMap::isStaticCaster(RenderObjClass *robj)
{
	if (robj == NULL)
		return FALSE;

	DrawableInfo *info = (DrawableInfo *)robj->Get_User_Data();
	if (info == NULL || info->m_drawable == NULL)
		return FALSE;						// terrain, engine helpers: not baked

	Drawable *d = info->m_drawable;
	if (d->getObject() == NULL)
	{
		// Ronin @bugfix 18/09/2026 DX9: object-less USUALLY means map scenery, which is baked and never marked in the moving
		// mask. The build cursor's preview is object-less too and moves every frame: baked, its shadow stayed where the
		// preview had been, and the terrain EMA kept its history — the trail behind a preview dragged quickly.
		return !d->testDrawableStatus(DRAWABLE_STATUS_CURSOR_PREVIEW);
	}

	return d->isKindOf(KINDOF_STRUCTURE) || d->isKindOf(KINDOF_IMMOBILE);
}

// Ronin @feature 13/09/2026 DX9: §29i.3. Start a split's moving-caster mask. Cleared every split every frame — the
// light box moves with the camera, so a grid kept across frames would sit in the wrong place.
void R3DShadowMap::beginMovingMask(Int split)
{
	m_movingMaskSplit = split;
	for (Int i = 0; i < MOVING_MASK_RES * MOVING_MASK_RES; ++i)
		m_movingMaskGrid[i] = 0xFF000000;
}

// Ronin @feature 13/09/2026 DX9: §29i.3. Project a moving caster's bounding sphere through THIS split's light camera
// — the same mapping the receiver's shadowUV uses — and fill its disc, dilated one texel for bilinear sampling.
void R3DShadowMap::noteMovingCaster(Real cx, Real cy, Real cz, Real radius)
{
	if (m_movingMaskSplit < 0 || m_lightCamera == NULL)
		return;

	Vector3 ndc;
	if (m_lightCamera->Project(ndc, Vector3(cx, cy, cz)) == CameraClass::OUTSIDE_NEAR_CLIP)
		return;					// in front of the near plane: not in this split's map at all

	Vector2 vpMin, vpMax;
	m_lightCamera->Get_View_Plane(vpMin, vpMax);
	const Real halfW = (vpMax.X - vpMin.X) * 0.5f;
	const Real halfH = (vpMax.Y - vpMin.Y) * 0.5f;
	if (halfW <= 0.0f || halfH <= 0.0f)
		return;

	// NDC to the receiver's UV, in texels: u = x*0.5+0.5, v = -y*0.5+0.5, exactly as TerrainShadow_ps builds shadowUV.
	const Real res = (Real)MOVING_MASK_RES;
	const Real u  = (ndc.X * 0.5f + 0.5f) * res;
	const Real v  = (-ndc.Y * 0.5f + 0.5f) * res;
	const Real ru = (radius / (2.0f * halfW)) * res + 1.0f;
	const Real rv = (radius / (2.0f * halfH)) * res + 1.0f;

	Int x0 = (Int)floorf(u - ru);
	Int x1 = (Int)ceilf(u + ru);
	Int y0 = (Int)floorf(v - rv);
	Int y1 = (Int)ceilf(v + rv);
	if (x1 < 0 || y1 < 0 || x0 >= MOVING_MASK_RES || y0 >= MOVING_MASK_RES)
		return;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 >= MOVING_MASK_RES) x1 = MOVING_MASK_RES - 1;
	if (y1 >= MOVING_MASK_RES) y1 = MOVING_MASK_RES - 1;

	for (Int y = y0; y <= y1; ++y)
	{
		const Real dy = ((Real)y + 0.5f - v) / rv;
		for (Int x = x0; x <= x1; ++x)
		{
			const Real dx = ((Real)x + 0.5f - u) / ru;
			if (dx * dx + dy * dy <= 1.0f)
				m_movingMaskGrid[y * MOVING_MASK_RES + x] = 0xFFFFFFFF;
		}
	}
}

// Ronin @feature 13/09/2026 DX9: §29i.3. Copy the grid into this split's texture. Non-fatal on failure: the receiver then
// samples NULL, which reads as black — no mask.
void R3DShadowMap::uploadMovingMask(Int split)
{
	m_movingMaskSplit = -1;
	if (split >= 0 && split < MAX_SHADOW_SPLITS)
		R3DPass::fillTexture(m_movingMaskTex[split], MOVING_MASK_RES, MOVING_MASK_RES, m_movingMaskGrid);
}

// Flag only — releasing buffers mid-frame could pull them from under a bound draw.
void R3DShadowMap::invalidateStaticCasters(void)
{
	s_casterRemoved = TRUE;
}

static Bool casterIsHidden(Drawable *draw)
{
	return (draw->isDrawableEffectivelyHidden() || draw->getFullyObscuredByShroud()) ? TRUE : FALSE;
}

void R3DShadowMap::ensureStaticCasters(SceneClass *scene)
{
	if (s_castersLost)
	{
		s_castersLost = FALSE;
		releaseCasterChunks();
		findStaticCasters(scene, TRUE);
	}
	else
	{
		// Ronin @bugfix 13/09/2026 DX9: §29j.7. A baked building that has since become invisible to the player — shrouded,
		// stealthed, hidden — would keep casting from the bake. Its chunk is baked without it.
		for (size_t i = 0; i < s_casterChunk.size(); ++i)
		{
			StaticCasterChunk &c = *s_casterChunk[i];
			for (size_t o = c.objects.size(); o-- > 0; )
			{
				CasterObject &obj = c.objects[o];
				Bool gone = (s_casterRemoved && obj.robj->Peek_Scene() != scene) ? TRUE : FALSE;
				if (!gone && obj.id != INVALID_DRAWABLE_ID && TheGameClient != NULL)
				{
					Drawable *draw = TheGameClient->findDrawableByID(obj.id);
					gone = (draw != NULL && casterIsHidden(draw)) ? TRUE : FALSE;
				}
				if (!gone)
					continue;
				s_casterObjects.erase(obj.robj);
				REF_PTR_RELEASE(obj.robj);
				c.objects.erase(c.objects.begin() + o);
				c.dirty = TRUE;
			}
		}
		s_casterRemoved = FALSE;
		verifyCasterMotion();
		if (WW3D::Get_Sync_Time() - s_casterWalkTime >= CASTER_WALK_MS)
			findStaticCasters(scene, FALSE);
	}

	for (size_t i = s_casterChunk.size(); i-- > 0; )
	{
		StaticCasterChunk *c = s_casterChunk[i];
		if (!c->dirty)
			continue;
		buildCasterChunk(*c);
		if (c->objects.empty())
		{
			delete c;
			s_casterChunk.erase(s_casterChunk.begin() + i);
		}
	}
}

// Neighbours get neighbouring keys: the bits of the cell's column and row by turns.
static UnsignedInt casterCellKey(const Vector3 &pos)
{
	const Int col = (Int)(pos.X / CASTER_CELL) + 64;
	const Int row = (Int)(pos.Y / CASTER_CELL) + 64;
	UnsignedInt key = 0;
	for (Int bit = 0; bit < 10; ++bit)
		key |= (((UnsignedInt)col >> bit) & 1) << (2 * bit) | (((UnsignedInt)row >> bit) & 1) << (2 * bit + 1);
	return key;
}

static bool casterBefore(const CasterWait &a, const CasterWait &b)
{
	return casterCellKey(a.pos) < casterCellKey(b.pos);
}

static int casterVertices(RenderObjClass *robj)
{
	int verts = (robj->Class_ID() == RenderObjClass::CLASSID_MESH && ((MeshClass *)robj)->Peek_Model() != NULL) ?
		((MeshClass *)robj)->Peek_Model()->Get_Vertex_Count() : 0;
	const int n = robj->Get_Num_Sub_Objects();
	for (int i = 0; i < n; ++i)
	{
		RenderObjClass *sub = robj->Get_Sub_Object(i);
		if (sub != NULL)
			verts += casterVertices(sub);
		REF_PTR_RELEASE(sub);
	}
	return verts;
}

// Bakes the static objects no chunk has. all: at once; else only those the last look found in the same place, so what comes and
// goes, or still rises out of the ground, keeps its own draws.
void R3DShadowMap::findStaticCasters(SceneClass *scene, Bool all)
{
	s_casterWalkTime = WW3D::Get_Sync_Time();
	SceneIterator *it = (scene != NULL) ? scene->Create_Iterator(false) : NULL;
	if (it == NULL)
		return;

	std::vector<CasterWait> waiting;
	std::vector<CasterWait> found;
	for (it->First(); !it->Is_Done(); it->Next())
	{
		RenderObjClass *robj = it->Current_Item();
		if (!isStaticCaster(robj) || s_casterObjects.count(robj) != 0)
			continue;
		// Ronin @bugfix 13/09/2026 DX9: §29j.7. Never bake what the player cannot see: it stays on the normal path, where
		// Visibility_Check hides it (W3DScene.cpp:557). Baked, an unscouted enemy base cast its shadows through the shroud.
		if (casterIsHidden(((DrawableInfo *)robj->Get_User_Data())->m_drawable))
			continue;
		CasterWait w;
		w.robj = robj;
		w.pos  = robj->Get_Transform().Get_Translation();
		w.axis = robj->Get_Transform().Get_X_Vector();
		Bool still = all;
		for (size_t i = 0; i < s_casterWaiting.size() && !still; ++i)
			still = (s_casterWaiting[i].robj == robj && s_casterWaiting[i].pos == w.pos && s_casterWaiting[i].axis == w.axis) ? TRUE : FALSE;
		(still ? found : waiting).push_back(w);
	}
	scene->Destroy_Iterator(it);
	s_casterWaiting.swap(waiting);

	std::sort(found.begin(), found.end(), casterBefore);
	StaticCasterChunk *last = NULL;
	for (size_t i = 0; i < found.size(); ++i)
	{
		const int verts = casterVertices(found[i].robj);
		// the first bake fills one chunk after the other; later an object goes to the nearest one with room
		StaticCasterChunk *c = (all && last != NULL && last->vertCount + verts <= CASTER_CHUNK_FILL) ? last : NULL;
		float best = 0.0f;
		for (size_t k = 0; k < s_casterChunk.size() && !all; ++k)
		{
			StaticCasterChunk *t = s_casterChunk[k];
			const float d = (t->centre - found[i].pos).Length2();
			if (t->vertCount + verts <= CASTER_CHUNK_FILL && (c == NULL || d < best))
			{
				c = t;
				best = d;
			}
		}
		if (c == NULL)
		{
			c = new StaticCasterChunk;
			c->vb = c->ib = NULL;
			c->vertCount = c->polyCount = 0;
			c->centre = found[i].pos;
			c->extent.Set(0.0f, 0.0f, 0.0f);
			s_casterChunk.push_back(c);
		}
		Drawable *draw = ((DrawableInfo *)found[i].robj->Get_User_Data())->m_drawable;
		CasterObject o;
		o.robj = found[i].robj;
		o.robj->Add_Ref();
		o.id = (draw->getObject() != NULL) ? draw->getID() : INVALID_DRAWABLE_ID;
		c->objects.push_back(o);
		c->vertCount += verts;		// until it is baked
		c->dirty = TRUE;
		s_casterObjects.insert(o.robj);
		last = c;
	}
}

// Draw the bake into the depth map: positions only, in world space already.
void R3DShadowMap::drawStaticCasters(Int split)
{
	if (s_casterChunk.empty() || !depthProgramReady() || !R3DPass::begin())
		return;
	R3DPass::setProgram(s_depthProg);
	R3DPass::setUniform(s_uDepthClip, (const float *)&m_lightViewProj[split], 1);
	R3DPass::setState(DEPTH_ONLY);
	const Matrix3D &cam = m_lightCamera->Get_Transform();
	const Vector3 camX = cam.Get_X_Vector();
	const Vector3 camY = cam.Get_Y_Vector();
	Vector2 lo, hi;
	m_lightCamera->Get_View_Plane(lo, hi);
	for (size_t i = 0; i < s_casterChunk.size(); ++i)
	{
		const StaticCasterChunk &c = *s_casterChunk[i];
		if (c.vb == NULL)
			continue;
		// Ronin @perf 30/12/2026 DX9: nothing of a chunk beside this split's box lands in its map
		const Vector3 d = c.centre - cam.Get_Translation();
		const float x = Vector3::Dot_Product(d, camX);
		const float y = Vector3::Dot_Product(d, camY);
		const float ex = fabsf(camX.X) * c.extent.X + fabsf(camX.Y) * c.extent.Y + fabsf(camX.Z) * c.extent.Z;
		const float ey = fabsf(camY.X) * c.extent.X + fabsf(camY.Y) * c.extent.Y + fabsf(camY.Z) * c.extent.Z;
		if (x + ex < lo.X || x - ex > hi.X || y + ey < lo.Y || y - ey > hi.Y)
			continue;
		R3DPass::setBuffers(c.vb, sizeof(Vector3), c.ib);
		R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, 0, c.vertCount, 0, c.polyCount);
	}
	R3DPass::end();
}

// Ronin @feature 12/08/2026 DX9: §29 phase 1b. Mirrors the water reflection pass exactly
// (W3DWater.cpp:1485-1521) — a full scene render with an alternate camera, NOT hand-picked objects.
void R3DShadowMap::updateRenderTargetTexture(CameraClass *sceneCam, SceneClass *scene)
{
	// Ronin @bugfix 14/08/2026 DX9: §29h-4.2. Every early return here means NO map this frame, so the
	// flags must go down — otherwise the terrain pass keeps sampling a stale texture and the decals
	// stay suppressed with nothing casting in their place.
	if (!isAvailable() || sceneCam == NULL || scene == NULL)
	{
		TheTerrainShadowPass.enabled = FALSE;
		TheTerrainShadowPass.active  = FALSE;
		return;
	}

	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. The fit moved INTO the depth pass, once per split.
	// Nothing between here and beginDepthPass reads it, and each split must publish before it renders.

	// Ronin @feature 03/09/2026 DX9: §29j.13h. Flip the accumulation pair. Reprojection makes the weight camera-independent.
	ensureAccumTargets();
	m_accumIndex ^= 1;

	ensureStaticCasters(scene);		// §29j.7 — bake on first use
	if (m_lightCamera == NULL)
	{
		TheTerrainShadowPass.enabled = FALSE;
		TheTerrainShadowPass.active  = FALSE;
		return;
	}

	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. beginDepthPass moved INTO the split loop — each split
	// binds and clears its own target. Same guard, same early-out; isAvailable is all the old call tested.
	if (!isAvailable())
	{
		TheTerrainShadowPass.enabled = FALSE;
		TheTerrainShadowPass.active  = FALSE;
		return;
	}

	{
		// Ronin @diagnostic 12/08/2026 §29 DX9: tag the whole depth pass so its draws stop
		// masquerading as rigid/terrain in [DRAW].
		Debug_Statistics::DrawSubsystemScope smTag(Debug_Statistics::DRAW_SUBSYS_SHADOWMAP, true);
		// Ronin @bugfix 14/08/2026 §29h DX9: this render draws the TERRAIN, which would re-enter
		// renderTerrainShadowPass and bind the shadow map as a texture while it IS the render target.
		TheTerrainShadowPass.enabled = FALSE;
		// Ronin @bugfix 14/08/2026 §29h-4.3 DX9: mark the depth pass — it is a SECOND scene render,
		// and subsystems that latch per-frame camera state must not consume it for the light camera.
		TheTerrainShadowPass.inDepthPass = TRUE;
		// Ronin @bugfix 15/08/2026 §29h-4.3 DX9: publish the MAIN camera so caster culling inside the
		// depth pass tests against the view instead of the stepping light fit.
		TheTerrainShadowPass.sceneCamera = sceneCam;

		// Ronin @perf 19/08/2026 DX9: §29i.5. Caster LOD — measured ~0 here (single-LOD models), kept
		// because it costs nothing and pays on assets that have levels.
		// Ronin @bugfix 19/08/2026 DX9: UNBIND THE SHADOW MAP FIRST — m_depthTarget is this pass's render
		// target, and reading a bound surface is undefined. Handed back down after the pass.
		DX8InstanceManagerClass::Set_Shadow_Map(NULL, NULL, 0.0f, 0.0f, NULL, 0.0f);
		MeshClass::Skip_Baked_Shadow_Casters(depthProgramReady() ? true : false);		// §29j.8 — baked meshes don't draw here
		MeshClass::Set_In_Shadow_Depth_Pass(true);		// §29i.5 — colour writes are off past here
		// Ronin @bugfix 19/09/2026 DX9: a mover mesh marks ITSELF in the mask as it draws. Visibility_Check can only mark
		// per object, and a flag's parent structure is a static caster, so its moving shadow kept full EMA history.
		MeshClass::Set_Shadow_Mover_Note_Func(&R3DShadowMap::noteMovingCaster);
		HLodClass::Set_Force_Lowest_LOD(true);

		// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. One fit + one scene render per split. The fit
		// publishes fitCentre and the light-space box, so the tile cull and Visibility_Check re-cull per split.
		// Ronin @diagnostic 09/09/2026 DX9: §29i.3 step 2. BACKWARDS so the LAST fit is split 0 and the
		// [SHADOW] line shows the NEAR split — the far one is the whole box and tells us nothing.
		for (Int split = m_splitCount - 1; split >= 0; --split)
		{
			// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. Bind and clear THIS split's own depth target
			// before its fit runs — one shared target lets the second split destroy the first.
			if (!beginDepthPass(split))
				continue;
			// Ronin @bugfix 13/09/2026 DX9: §29i.3. Both maps take the full distance band; the NEAR one fits only the central
			// NEAR_SCREEN_PCT of the screen, the FAR one the whole view. At COUNT 1 this is the fit that shipped.
			const Real screenFrac = (split == 0 && m_splitCount > 1) ? ((Real)NEAR_SCREEN_PCT * 0.01f) : 1.0f;
			updateLightMatrices(sceneCam->Get_Frustum(), split, 0.0f, m_maxShadowDistance, screenFrac);
			// Ronin @feature 13/09/2026 DX9: §29i.3. Visibility_Check marks moving casters into this split's mask during the
			// render; the grid is uploaded once the split's draws are done.
			beginMovingMask(split);
			WW3D::Render(scene, m_lightCamera);
			if (split == m_splitCount - 1)		// Ronin @bugfix 26/12/2026 DX9: the whole view's casters, for TAA's moving-shadow mask
				R3DTaa::noteSunCasters(scene);

			// Ronin @bugfix 12/08/2026 §29 DX9: re-Apply AFTER the render, then capture. Reading the
			// device cold returned whatever drew last (particles set VIEW to identity) — the blinking.
			// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. Per split, while m_lightCamera still holds
			// THIS split's transform.
			// Ronin @feature 27/12/2026 DX9: before the still casters now: they take the matrix the receivers read.
			m_lightCamera->Apply();
			R3DPass::viewProjection((float *)&m_lightViewProj[split]);
			// §29j.7 — the static casters the scene render just skipped, in a few draws.
			drawStaticCasters(split);
			uploadMovingMask(split);
			if (split == m_splitCount - 1)		// Ronin @feature 26/12/2026 DX9: the whole view's rotors, into a map of their own
				R3DLocalLights::drawRotorMap((const float *)&m_lightViewProj[split]);
			TheDX8InstanceManager.Forget_See_Through_Casters();
		}

		HLodClass::Set_Force_Lowest_LOD(false);
		MeshClass::Skip_Baked_Shadow_Casters(false);
		MeshClass::Set_In_Shadow_Depth_Pass(false);

		TheTerrainShadowPass.sceneCamera = NULL;
		TheTerrainShadowPass.inDepthPass = FALSE;
	}

	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. The capture moved INTO the split loop — sitting here
	// it could only ever record the LAST split, so the far cascade never had a matrix of its own.

	R3DPass::endDepthScene();

	// Ronin @bugfix 17/08/2026 DX9: §29h-4.4/§29h-6. The sun direction is computed ONCE here and fed to
	// BOTH receivers, instead of being derived after the fact for the terrain only — the rigid path
	// needs it now too, and two copies of a sign convention is how §29e's sign question stayed open.
	Vector3 travel(TheGlobalData->m_terrainLightPos[0].x,
				   TheGlobalData->m_terrainLightPos[0].y,
				   TheGlobalData->m_terrainLightPos[0].z);
	if (travel.Length2() < 1e-6f)
		travel.Set(0.0f, 0.0f, -1.0f);
	travel.Normalize();
	const float travelF[3] = { travel.X, travel.Y, travel.Z };

	// Hand the finished map down to the rigid flush (§29 phase 2).
	TextureBaseClass *smap = peekShadowTexture();
	DX8InstanceManagerClass::Set_Shadow_Map(
		smap ? R3DPass::peekTexture(smap) : NULL,
		(const float *)&m_lightViewProj[0],
		getTexelOffset(),
		getDepthBias(0),
		travelF,
		getTexelWorldSize(0));

	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. FAR cascade for the rigid receiver.
	TextureBaseClass *smapFarRigid = (m_splitCount > 1 && m_mode == SHADOWMAP_HW_DEPTH)
									 ? (TextureBaseClass *)m_depthTarget[1] : NULL;
	DX8InstanceManagerClass::Set_Shadow_Map_Far(
		smapFarRigid ? R3DPass::peekTexture(smapFarRigid) : NULL,
		(const float *)&m_lightViewProj[1],
		getDepthBias(1),
		getTexelWorldSize(1));

	// And down to the TERRAIN pass (§29h). Core/HeightMap.cpp cannot include this header — it is
	// compiled for the Generals target too — so the state is pushed into a Core-owned struct.
	TheTerrainShadowPass.enabled     = (smap != NULL && R3DTerrain::shadeReady());
	// Ronin @feature 14/08/2026 DX9: §29h-4.2. `active` keys off the MAP existing, not the terrain
	// receiver's shaders — rigid receivers (§29f) take the map by a different route, so the decal
	// suppression must not depend on the terrain pass being ready.
	TheTerrainShadowPass.active      = (smap != NULL);
	TheTerrainShadowPass.shadowTex   = smap ? R3DPass::peekTexture(smap) : NULL;
	// Ronin @feature 03/09/2026 DX9: §29j.13h. 0.94 history weight is an EMA time constant of ~16
	// frames, which is the tree step period measured in §29j.13g — anything shorter just adds one
	// intermediate step to the jump and is invisible, which is exactly what the N=2 attempt proved.
	// Zeroed the moment the camera moves, because there is no reprojection.
	TheTerrainShadowPass.accumPrev   = m_accumTex[1 - m_accumIndex];
	TheTerrainShadowPass.accumCur    = m_accumTex[m_accumIndex];
	// §29j.13n — tree pair, same ping-pong phase so both receivers agree on which frame is "previous".
	TheTerrainShadowPass.treeAccumPrev = m_treeAccumTex[1 - m_accumIndex];
	TheTerrainShadowPass.treeAccumCur  = m_treeAccumTex[m_accumIndex];
	// Ronin @feature 06/09/2026 DX9: §29j.13l. Reprojection makes the weight camera-independent; the
	// shader zeroes it per pixel where no history exists.
	TheTerrainShadowPass.accumWeight = (m_accumTex[0] != NULL) ? 0.94f : 0.0f;

	TheTerrainShadowPass.depthBias   = getDepthBias(0);
	TheTerrainShadowPass.texelOffset = getTexelOffset();
	TheTerrainShadowPass.texelWorldSize = getTexelWorldSize(0);
	memcpy(TheTerrainShadowPass.lightViewProjT, &m_lightViewProj[0], sizeof(float) * 16);

	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. FAR cascade. Only HW_DEPTH has a second depth
	// texture; anything else publishes count 1 and the receiver stays on the near map alone.
	TextureBaseClass *smapFar = (m_splitCount > 1 && m_mode == SHADOWMAP_HW_DEPTH)
								? (TextureBaseClass *)m_depthTarget[1] : NULL;
	TheTerrainShadowPass.shadowTexFar      = smapFar ? R3DPass::peekTexture(smapFar) : NULL;
	TheTerrainShadowPass.depthBiasFar      = getDepthBias(1);
	TheTerrainShadowPass.texelWorldSizeFar = getTexelWorldSize(1);
	TheTerrainShadowPass.cascadeCount      = (TheTerrainShadowPass.shadowTexFar != NULL) ? 2.0f : 1.0f;
	memcpy(TheTerrainShadowPass.lightViewProjFarT, &m_lightViewProj[1], sizeof(float) * 16);
	// Ronin @feature 13/09/2026 DX9: §29i.3. Moving-caster masks, in the same split order as the maps.
	TheTerrainShadowPass.movingMaskNear = m_movingMaskTex[0];
	TheTerrainShadowPass.movingMaskFar  = (m_splitCount > 1) ? m_movingMaskTex[1] : NULL;

	// §29h-4.4: the same direction also drives caster sweeping in W3DTreeBuffer::cull().
	TheTerrainShadowPass.lightTravelDir[0] = travel.X;
	TheTerrainShadowPass.lightTravelDir[1] = travel.Y;
	TheTerrainShadowPass.lightTravelDir[2] = travel.Z;
}

Bool R3DShadowMap::beginDepthPass(Int split)
{
	if (!isAvailable())
		return FALSE;
	// Ronin @feature 09/09/2026 DX9: §29i.3 step 2. Clamp, then refuse a split whose target was never
	// created — init only makes m_splitCount of them.
	if (split < 0) split = 0;
	if (split >= MAX_SHADOW_SPLITS) split = MAX_SHADOW_SPLITS - 1;
	return R3DPass::beginDepthScene(m_depthTarget[split]);
}
