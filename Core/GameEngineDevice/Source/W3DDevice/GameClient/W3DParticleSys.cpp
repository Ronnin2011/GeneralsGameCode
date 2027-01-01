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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// W3DParticleSys.cpp
// W3D Particle System implementation
// Author: Michael S. Booth, November 2001

#include "Common/GlobalData.h"
#include "GameClient/Color.h"
#include "W3DDevice/GameClient/W3DParticleSys.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "W3DDevice/GameClient/W3DSmudge.h"
#include "W3DDevice/GameClient/W3DSnow.h"
#include "W3DDevice/GameClient/W3DTerrainParticles.h"
#include "W3DDevice/GameClient/R3DDust.h"		// Ronin @feature 01/01/2027 DX9: the dust under a landing helicopter
#include "W3DDevice/GameClient/R3DWaterFloat.h"	// Ronin @feature 03/10/2026 DX9: phase 5 - R3DWater_OwnsWake
#include "WW3D2/camera.h"
#include "WW3D2/R3DSprites.h"	// Ronin @perf 01/01/2027 DX9: the camera-facing particles go straight to the sorting pool
#include "WW3D2/Renderer.h"
#include "WW3D2/textureatlas.h"
#include <Utility/algorithm_adapter.h>


static const float WATER_WAKE_SIZE_BOOST = 2.0f;
static const float WATER_WAKE_COLOR_BOOST = 1.5f;

static bool needsWaterWakeCompensation(ParticleSystem *sys)
{
	const ParticleSystemTemplate *particleTemplate = sys != nullptr ? sys->getTemplate() : nullptr;
	if (particleTemplate == nullptr)
	{
		return false;
	}

	const AsciiString name = particleTemplate->getName();
	return name.compareNoCase("BattleShipWaterRipples") == 0
		|| name.compareNoCase("AirCarrierWaterRipples") == 0
		|| name.compareNoCase("AmphibWaveRest") == 0;
}

//------------------------------------------------------------------------------ Performance Timers
//#include "Common/PerfMetrics.h"
//#include "Common/PerfTimer.h"

//-------------------------------------------------------------------------------------------------

// Ronin @perf 07/11/2026 DX9: one doParticles call's texture and atlas lookups, by the particle type's name: the asset manager and the
// atlas are asked once per texture instead of once per system. Emptied at the end of every call.
namespace
{
	struct ParticleTextureLookup
	{
		const char*							name;
		RefCountPtr<TextureClass>			texture;
		TextureAtlasClass::TextureLocation	location[2];	// [premultiplied]
		Bool								located[2];
	};
	enum { TEXTURE_LOOKUP_SLOTS = 512 };
	ParticleTextureLookup s_textureLookups[TEXTURE_LOOKUP_SLOTS];
	UnsignedShort s_textureLookupUsed[TEXTURE_LOOKUP_SLOTS];
	UnsignedInt s_textureLookupCount = 0;

	// nullptr once the table is half full: the caller then asks the asset manager itself, as before.
	ParticleTextureLookup* findTextureLookup(const char* name)
	{
		UnsignedInt slot = (UnsignedInt)(((size_t)name >> 3) & (TEXTURE_LOOKUP_SLOTS - 1));
		for (UnsignedInt probe = 0; probe < TEXTURE_LOOKUP_SLOTS; ++probe, slot = (slot + 1) & (TEXTURE_LOOKUP_SLOTS - 1))
		{
			ParticleTextureLookup& entry = s_textureLookups[slot];
			if (entry.name == name)
				return &entry;
			if (entry.name == nullptr)
			{
				if (s_textureLookupCount >= TEXTURE_LOOKUP_SLOTS / 2)
					return nullptr;
				entry.name = name;
				entry.texture.Assign_No_Add_Ref(W3DDisplay::m_assetManager->Get_Texture(name));
				entry.located[0] = entry.located[1] = FALSE;
				s_textureLookupUsed[s_textureLookupCount++] = (UnsignedShort)slot;
				return &entry;
			}
		}
		return nullptr;
	}

	// Ends the call: no reference outlives it, so an atlas eviction or a device reset never meets a stale entry.
	void clearTextureLookups()
	{
		for (UnsignedInt i = 0; i < s_textureLookupCount; ++i)
		{
			ParticleTextureLookup& entry = s_textureLookups[s_textureLookupUsed[i]];
			entry.name = nullptr;
			entry.texture.Clear();
		}
		s_textureLookupCount = 0;
	}
}

// Ronin @perf 06/11/2026 DX9: streaks too - they draw between the sprites, and on a texture of their own they cut every merged draw.
static Bool canUseTextureAtlas(const ParticleSystem& system)
{
	return (system.isUsingParticles() || system.isUsingStreak()) && system.getParticleAlignment() != ParticleSystemInfo::PARTICLE_ALIGNMENT_CONFORMING;
}

static Bool usesSharedBlendMode(ParticleSystemInfo::ParticleShaderType shaderType, Bool useTextureAtlas)
{
	return useTextureAtlas && (shaderType == ParticleSystemInfo::ALPHA || shaderType == ParticleSystemInfo::ADDITIVE);
}

static ShaderClass getParticleShader(ParticleSystemInfo::ParticleShaderType shaderType, Bool sharedBlend)
{
	if (sharedBlend)
	{
		ShaderClass shader = ShaderClass::_PresetAlphaSpriteShader;
		shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ONE);
		return shader;
	}

	switch (shaderType)
	{
		case ParticleSystemInfo::ADDITIVE:
			return ShaderClass::_PresetAdditiveSpriteShader;
		case ParticleSystemInfo::ALPHA:
			return ShaderClass::_PresetAlphaSpriteShader;
		case ParticleSystemInfo::ALPHA_TEST:
			return ShaderClass::_PresetATestSpriteShader;
		case ParticleSystemInfo::MULTIPLY:
			return ShaderClass::_PresetMultiplicativeSpriteShader;
		default:
			return ShaderClass();
	}
}

static Vector4 getVertexColor(const RGBColor& color, Real alpha, ParticleSystemInfo::ParticleShaderType shaderType, Bool sharedBlendMode)
{
	if (sharedBlendMode)
	{
		if (shaderType == ParticleSystemInfo::ADDITIVE)
		{
			return Vector4(color.red, color.green, color.blue, 0.0f);
		}
		if (shaderType == ParticleSystemInfo::ALPHA)
		{
			alpha = std::clamp(alpha, 0.0f, 1.0f);
			return Vector4(std::clamp(color.red, 0.0f, 1.0f) * alpha, std::clamp(color.green, 0.0f, 1.0f) * alpha, std::clamp(color.blue, 0.0f, 1.0f) * alpha, alpha);
		}
	}

	return Vector4(color.red, color.green, color.blue, alpha);
}

// Ronin @perf 01/01/2027 DX9: outside the box round everything the camera can see: past the edge of the screen or of the terrain.
static Bool isOutOfView(Particle& particle, const AABoxClass& box)
{
	const Coord3D* pos = particle.getPosition();
	const Real size = particle.getSize();
	const Real dx = pos->x - box.Center.X, dy = pos->y - box.Center.Y, dz = pos->z - box.Center.Z;
	const Real ex = box.Extent.X + size, ey = box.Extent.Y + size, ez = box.Extent.Z + size;
	return dx > ex || dx < -ex || dy > ey || dy < -ey || dz > ez || dz < -ez;
}

// Ronin @perf 01/01/2027 DX9: getVertexColor and DX8Wrapper::Convert_Color_Clamp in one step, for gatherSprites.
static unsigned packSpriteColor(const RGBColor& color, Real alpha, ParticleSystemInfo::ParticleShaderType shaderType, Bool sharedBlendMode)
{
	Real red = std::clamp(color.red, 0.0f, 1.0f), green = std::clamp(color.green, 0.0f, 1.0f), blue = std::clamp(color.blue, 0.0f, 1.0f);
	alpha = std::clamp(alpha, 0.0f, 1.0f);
	if (sharedBlendMode && shaderType == ParticleSystemInfo::ADDITIVE)
	{
		alpha = 0.0f;
	}
	else if (sharedBlendMode)
	{
		red *= alpha;
		green *= alpha;
		blue *= alpha;
	}
	return ((unsigned)(int)(alpha * 255.0f) << 24) | ((unsigned)(int)(red * 255.0f) << 16) | ((unsigned)(int)(green * 255.0f) << 8) |
		(unsigned)(int)(blue * 255.0f);
}

// Ronin @perf 01/01/2027 DX9: a system's particles that face the camera, from `first` on: culled, moved to view space and coloured in one pass,
// as records of the sorting pool. Returns how many are in view.
static UnsignedInt gatherSprites(Particle* first, const AABoxClass& box, const Matrix4x4& view, ParticleSystemInfo::ParticleShaderType shaderType,
	Bool sharedBlendMode, UnsignedInt place, R3DSprite* sprites, UnsignedInt room)
{
	UnsignedInt count = 0;
	for (Particle* p = first; p != nullptr && count < room; p = p->m_systemNext)
	{
		const Bool culled = isOutOfView(*p, box);
		p->setIsCulled(culled);
		if (culled)
			continue;

		const Coord3D pos = *p->getPosition();
		R3DSprite& sprite = sprites[count++];
		sprite.x = view[0][0] * pos.x + view[0][1] * pos.y + view[0][2] * pos.z + view[0][3];
		sprite.y = view[1][0] * pos.x + view[1][1] * pos.y + view[1][2] * pos.z + view[1][3];
		sprite.z = view[2][0] * pos.x + view[2][1] * pos.y + view[2][2] * pos.z + view[2][3];
		sprite.size = p->getSize();
		sprite.colour = packSpriteColor(*p->getColor(), p->getAlpha(), shaderType, sharedBlendMode);
		sprite.place = place | (uint8)(int)(p->getAngle() * 255.0f / (2.0f * PI));
	}
	return count;
}

W3DParticleSystemManager::W3DParticleSystemManager()
{
	m_batchParticleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD;

	m_pointGroup = nullptr;
	m_streakLine = nullptr;
	m_terrainParticles = nullptr;
	m_posBuffer = nullptr;
	m_RGBABuffer = nullptr;
	m_sizeBuffer = nullptr;
	m_angleBuffer = nullptr;
	m_readyToRender = false;

	m_onScreenParticleCount = 0;

	m_pointGroup = NEW PointGroupClass();
	//m_streakLine = nullptr;
	m_streakLine = NEW StreakLineClass();
	m_terrainParticles = NEW W3DTerrainParticles();
	m_textureAtlas = NEW TextureAtlasClass();

	m_posBuffer = NEW_REF( ShareBufferClass<Vector3>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_posBuffer") );
	m_RGBABuffer = NEW_REF( ShareBufferClass<Vector4>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_RGBABuffer") );
	m_sizeBuffer = NEW_REF( ShareBufferClass<float>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_sizeBuffer") );
	m_angleBuffer = NEW_REF( ShareBufferClass<uint8>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_angleBuffer") );
}

W3DParticleSystemManager::~W3DParticleSystemManager()
{
	delete m_pointGroup;

//	W3DDisplay::m_3DScene->Remove_Render_Object( m_streakLine );

	if (m_streakLine)
	{
		REF_PTR_RELEASE(m_streakLine);
	}

	delete m_terrainParticles;
	m_terrainParticles = nullptr;
	delete m_textureAtlas;
	m_textureAtlas = nullptr;

	REF_PTR_RELEASE(m_posBuffer);
	REF_PTR_RELEASE(m_RGBABuffer);
	REF_PTR_RELEASE(m_sizeBuffer);
	REF_PTR_RELEASE(m_angleBuffer);
}

void W3DParticleSystemManager::reset()
{
	ParticleSystemManager::reset();
	m_textureAtlas->Reset();
}

/**
 * Hack because DoParticles is called from Flush(), which is called
 * multiple times per frame.  We only want to render once.
 * @todo Clean up the flag/Flush hack.
 */
void W3DParticleSystemManager::queueParticleRender()
{
	m_readyToRender = true;
}

/**
 * Nasty hack to render particles last. Called directly by WW3D::Flush()
 */
void DoParticles( RenderInfoClass &rinfo )
{
	if (TheParticleSystemManager)
		TheParticleSystemManager->doParticles(rinfo);
}

void W3DParticleSystemManager::doParticles(RenderInfoClass &rinfo)
{

	if (m_readyToRender == false)
		return;

	// external mechanism must tell us when it's OK to render again...
	m_readyToRender = false;
	const double renderStart = FrameCost_Now();	// Ronin @diagnostic 07/11/2026 DX9: [CPU] the particle render

	//reset each frame
	/// @todo lorenzen sez: this should be debug only:
	m_onScreenParticleCount = 0;

 	const FrustumClass & frustum = rinfo.Camera.Get_Frustum();
	AABoxClass bbox;

	//Get a bounding box around our visible universe.  Bounded by terrain and the sky
	//so much tighter fitting volume than what's actually visible.  This will cull
	//particles falling under the ground.

 	TheTerrainRenderObject->getMaximumVisibleBox(frustum, &bbox, TRUE);
	m_currentBoundingBox = bbox;

	unsigned int personalities[MAX_POINTS_PER_GROUP];


	m_fieldParticleCount = 0;

#if defined(GENONLINE)
	const Bool drawSmudge = TheSmudgeManager && TheSmudgeManager->getHardwareSupport() && TheGlobalData->drawsHeatEffects();
#else
	const Bool drawSmudge = TheSmudgeManager && TheSmudgeManager->getHardwareSupport() && TheGlobalData->m_useHeatEffects;
#endif

	if (drawSmudge)
	{
		TheSmudgeManager->resetDraw();
	}

	// Number of particles/points being rendered.
	UnsignedInt pointCount = 0;

	const Bool useShaderPipeline = Renderer::Has_Shader_Pipeline();

	Matrix4x4 view;	// Ronin @perf 01/01/2027 DX9: for gatherSprites
	Renderer::Get_Transform(RenderTransform_View, view);

	ParticleSystemManager::ParticleSystemList &particleSysList = TheParticleSystemManager->getAllParticleSystems();
	for( ParticleSystemManager::ParticleSystemListIt it = particleSysList.begin(); it != particleSysList.end(); ++it)
	{
		ParticleSystem *sys = (*it);
		if (!sys) {
			continue;
		}

		// only look at particle/point style systems
		if (sys->isUsingDrawables())
			continue;

		// Ronin @feature 03/10/2026 DX9: phase 5 - the water draws this unit's wake itself (`water oldwakes 1` = both)
		if (sys->isFieldParticle() && R3DWater_OwnsWake((unsigned int)sys->getAttachedDrawable()))
			continue;

		// Ronin @feature 01/01/2027 DX9: the Helix's landing ring: R3DDust draws its dust instead.
		if (R3DDust::takes(sys))
			continue;

		// TheSuperHackers @performance Mauller 16/08/2026 Skip processing particle system if no particles are in view.
		// Ronin @perf 01/01/2027 DX9: this looks no further than the first one in view.
		Particle* first = sys->getFirstParticle();
		for (; first != nullptr && isOutOfView(*first, bbox); first = first->m_systemNext)
			first->setIsCulled(true);
		if (first == nullptr)
			continue;

		// Ronin @perf 01/01/2027 DX9: a plain blended system that faces the camera needs no batch: gatherSprites below takes it whole.
		const Bool plain = sys->isUsingParticles() ||
			(sys->isUsingVolumeParticles() && sys->getVolumeParticleDepth() <= DEFAULT_VOLUME_PARTICLE_DEPTH);
		const Bool straightToPool = plain && !useShaderPipeline && sys->getParticleAlignment() == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD &&
			R3DSprites::sorts(getParticleShader(sys->getShaderType(), FALSE));
		if (!straightToPool)
		{
			for (Particle* vp = first; vp; vp = vp->m_systemNext)
				vp->setIsCulled(isOutOfView(*vp, bbox));
		}

		// Handle smudge type particles
		if (sys->isUsingSmudge())
		{
			if (!drawSmudge)
				continue;

			for (Particle *p = sys->getFirstParticle(); p; p = p->m_systemNext)
			{
				if (p->isCulled())
					continue;

				if (Smudge *smudge = TheSmudgeManager->findSmudge(p))
				{
					// The particle is in view. Draw the smudge!
					smudge->m_draw = true;
				}
			}
			continue;
		}

		// TheSuperHackers @performance Ronin/Mauller 09/08/2026 Implement batched rendering for similar particles.
		// Particles with the same properties will now be batched onto a single texture surface before being drawn.
		// If a different particle type appears before the batch is filled, the previous batch will be drawn first.
		RefCountPtr<TextureClass> texture;
		ParticleTextureLookup* lookup = findTextureLookup(sys->getParticleTypeName().str());	// Ronin @perf 07/11/2026 DX9: once per texture
		if (lookup != nullptr)
			texture = lookup->texture;
		else
			texture.Assign_No_Add_Ref(W3DDisplay::m_assetManager->Get_Texture(sys->getParticleTypeName().str()));

		// TheSuperHackers @performance stephanmeesters 21/11/2026 Find or insert the texture into a common texture atlas
		// so that particles with different textures can join the same batch. Secondly, a shared blend mode is used such that
		// both additive and alpha particles can join the same batch. To this end, alpha particles must use a premultiplied alpha texture.
		const ParticleSystemInfo::ParticleShaderType shaderType = sys->getShaderType();
		RectClass uvRect(0.0f, 0.0f, 1.0f, 1.0f);
		Bool useTextureAtlas = FALSE;
		if (canUseTextureAtlas(*sys) && texture.Peek() != nullptr)
		{
			// Ronin @perf 07/11/2026 DX9: the atlas answers the same for a texture all through one call; asked once.
			const Int premultiplied = (shaderType == ParticleSystemInfo::ALPHA) ? 1 : 0;
			if (lookup != nullptr && !lookup->located[premultiplied])
			{
				lookup->location[premultiplied] = m_textureAtlas->Find_Or_Insert(*texture.Peek(), premultiplied != 0);
				lookup->located[premultiplied] = TRUE;
			}
			const TextureAtlasClass::TextureLocation location = (lookup != nullptr) ? lookup->location[premultiplied] :
				m_textureAtlas->Find_Or_Insert(*texture.Peek(), premultiplied != 0);
			if (location.page != nullptr)
			{
				texture = location.page;
				uvRect = location.uvRect;
				useTextureAtlas = TRUE;
			}
		}

		const Bool useSharedBlendMode = usesSharedBlendMode(shaderType, useTextureAtlas);
		const ShaderClass shader = getParticleShader(shaderType, useSharedBlendMode);

		if (straightToPool)
		{
			unsigned place = 0;
			const UnsignedInt room = sys->getParticleCount();
			R3DSprite* const sprites = R3DSprites::open(texture.Peek(), shader, uvRect, room, place);
			const UnsignedInt count = gatherSprites(first, bbox, view, shaderType, useSharedBlendMode, place, sprites, room);
			R3DSprites::close(count);
			m_onScreenParticleCount += count;
			if (sys->getPriority() == AREA_EFFECT && sys->isFieldParticle())
				m_fieldParticleCount += count;
			continue;
		}

		// Ronin @bugfix 24/10/2026 DX9: a volume system at depth 1 is a plain one - it took no branch below, and its points were left
		// in the buffer with no texture set.
		const Bool canBatch = plain;
		const Bool batchDone = finishedBatch(*sys, texture, shader);
		if (!canBatch || batchDone)
		{
			flushParticleBatch(rinfo, pointCount);
		}

		// setup a new particle batch texture if prior batch was flushed.
		if (canBatch && m_batchTexture == nullptr)
		{
			initializeBatch(*sys, texture, shader);
		}

		UnsignedInt startCount = pointCount;

		// build W3D particle buffer
		Vector3 *posArray = m_posBuffer->Get_Array();
		Real *sizeArray = m_sizeBuffer->Get_Array();
		Vector4 *RGBAArray = m_RGBABuffer->Get_Array();
		uint8 *angleArray = m_angleBuffer->Get_Array();
		const Coord3D *pos;
		Real psize;



		//set-up all the per-particle
		for (Particle *p = sys->getFirstParticle(); p; p = p->m_systemNext)
		{
			if (p->isCulled())
				continue;

			pos = p->getPosition();
			psize = p->getSize();

			m_fieldParticleCount += ( sys->getPriority() == AREA_EFFECT && sys->isFieldParticle() );

			//@todo lorenzen sez: use pointer arithmetic for these arrays
			personalities[pointCount] = p->getPersonality();

			posArray[pointCount].X = pos->x;
			posArray[pointCount].Y = pos->y;
			posArray[pointCount].Z = pos->z;

			sizeArray[pointCount] = psize;

			RGBAArray[pointCount] = getVertexColor(*p->getColor(), p->getAlpha(), shaderType, useSharedBlendMode);

			if (useShaderPipeline && needsWaterWakeCompensation(sys))
			{
				sizeArray[pointCount] *= WATER_WAKE_SIZE_BOOST;
				RGBAArray[pointCount].X = std::min(RGBAArray[pointCount].X * WATER_WAKE_COLOR_BOOST, 1.0f);
				RGBAArray[pointCount].Y = std::min(RGBAArray[pointCount].Y * WATER_WAKE_COLOR_BOOST, 1.0f);
				RGBAArray[pointCount].Z = std::min(RGBAArray[pointCount].Z * WATER_WAKE_COLOR_BOOST, 1.0f);
			}

			if (useShaderPipeline && !useSharedBlendMode && shaderType == ParticleSystemInfo::ADDITIVE)
			{
				RGBAArray[pointCount].W = 1.0f;
			}

			m_uvRects[pointCount] = uvRect;
			angleArray[pointCount] = (uint8)(p->getAngle() * 255.0f / (2.0f * PI));

			if (++pointCount == MAX_POINTS_PER_GROUP)
			{
				if (!canBatch)
				{
					break;
				}

				// TheSuperHackers @info The Buffer is full mid-system so draw what we have and carry on with the SAME system.
				// This prevents particles being dropped. Bank the stats first as the flush resets count to 0.
				m_onScreenParticleCount += (pointCount - startCount);
				flushParticleBatch(rinfo, pointCount);
				initializeBatch(*sys, texture, shader);
				startCount = 0;
			}
		}

		if (pointCount == startCount)
		{
			continue;	//this system has no particles to render
		}

		const UnsignedInt volumeParticleDepth = sys->getVolumeParticleDepth();

		// Handle drawing streak type particles.
		if ( sys->isUsingStreak() && (pointCount >= 2) )
		{
			m_streakLine->Reset_Line();

			// Ronin @perf 06/11/2026 DX9: the page, cell and blend chosen above, as the sprites get; off the atlas, the same presets as before.
			m_streakLine->Set_Texture( texture.Peek() );
			m_streakLine->Set_Shader(shader);
			// Ronin @perf 02/12/2026 DX9: the streak's cell on the atlas page; the streak keeps it as left, top, right, bottom.
			m_streakLine->Set_Texture_UV_Rect(Vector4(uvRect.Left, uvRect.Top, uvRect.Right, uvRect.Bottom));

			//UPDATE THE STREAK'S ARRAYS
			m_streakLine->Set_LocsWidthsColors(
				pointCount,
				m_posBuffer->Get_Array(),
				m_sizeBuffer->Get_Array(),
				m_RGBABuffer->Get_Array(),
				&personalities[0]
				);

			//WWASSERT( m_streakLine->Get_Num_Points() == pointCount );

			// This is the happy place for this!
			RGBAArray[0].X = 0;//eliminates the scissor edge on the trailing edge of the streak
			RGBAArray[0].Y = 0;
			RGBAArray[0].Z = 0;
			RGBAArray[0].W = 0;


			//RENDER STREAK!
			const double streakStart = FrameCost_Now();	// Ronin @diagnostic 07/11/2026 DX9: [CPU] the ribbon's geometry and its pool insert
			m_streakLine->Render( rinfo );
			FrameCost_Add(FrameCostStats::MS_STREAKS, streakStart);
			++TheFrameCostStats.streaks;
			m_onScreenParticleCount += (pointCount - startCount);
			pointCount = startCount;
		}
		// Handle lone streak type particles by drawing them as regular particles.
		else if (sys->isUsingStreak() && (pointCount == 1))
		{
			m_onScreenParticleCount += (pointCount - startCount);
			initializeBatch(*sys, texture, shader);
			flushParticleBatch(rinfo, pointCount);
			startCount = 0;
		}
		// Handle volumetric type particle systems.
		else if( sys->isUsingVolumeParticles() && volumeParticleDepth > DEFAULT_VOLUME_PARTICLE_DEPTH )
		{
			m_pointGroup->Set_Texture( texture.Peek() );
			m_pointGroup->Set_Flag( PointGroupClass::TRANSFORM, true );	// transform to screen space
			m_pointGroup->Set_Shader(shader);

			/// @todo Use both QUADS and TRIS for particles
			m_pointGroup->Set_Point_Mode( PointGroupClass::QUADS );
			m_pointGroup->Set_Arrays( m_posBuffer, m_RGBABuffer, nullptr, m_sizeBuffer, m_angleBuffer, nullptr, pointCount );
			m_pointGroup->Set_Billboard(sys->getParticleAlignment() == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD);

			/// @todo Support animated texture particles
			/// @todo lorenzen sez: unimplemented code wastes cpu cycles
			m_pointGroup->Set_Point_Frame( 0 );

			m_pointGroup->RenderVolumeParticle( rinfo, volumeParticleDepth);
			m_onScreenParticleCount += (pointCount - startCount);
			pointCount = startCount;
		}


		/// @todo lorenzen sez: this should be debug only:
		//add particle count to total
		m_onScreenParticleCount += (pointCount - startCount);

	/*
		// draw the wind vector for this particle system on the screen
		UnsignedInt width = TheDisplay->getWidth();
		UnsignedInt height = TheDisplay->getHeight();
		Coord3D worldStart, worldEnd;
		ICoord2D pixelStart, pixelEnd;
		sys->getPosition( &worldStart );
		worldEnd.x = Cos( sys->getWindAngle() ) * 50.0f + worldStart.x;
		worldEnd.y = Sin( sys->getWindAngle() ) * 50.0f + worldStart.y;
		worldEnd.z = worldStart.z;
		TheTacticalView->worldToScreen( &worldStart, &pixelStart );
		TheTacticalView->worldToScreen( &worldEnd, &pixelEnd );
		Color colorStart = GameMakeColor( 255, 255, 255, 255 );
		Color colorEnd = GameMakeColor( 255, 128, 128, 255 );
		TheDisplay->drawLine( pixelStart.x, pixelStart.y, pixelEnd.x, pixelEnd.y, 1.0f, colorStart, colorEnd );
	*/


	}

	R3DDust::draw(rinfo.Camera);	// Ronin @feature 01/01/2027 DX9: on the ground, so before the smoke in the air

	// TheSuperHackers @info Flush the last batch if one is pending.
	flushParticleBatch(rinfo, pointCount);
	R3DSprites::submit();	// Ronin @perf 01/01/2027 DX9: what gatherSprites took
	clearTextureLookups();	// Ronin @perf 07/11/2026 DX9: the call's lookups end with it
	FrameCost_Add(FrameCostStats::MS_PARTICLE_RENDER, renderStart);	// Ronin @diagnostic 07/11/2026 DX9: [CPU] snow and smudges not included

		/// @todo lorenzen sez: this should be debug only:
	TheParticleSystemManager->setOnScreenParticleCount(m_onScreenParticleCount);

	//Draw any particles belonging to weather effects
	if (TheSnowManager)
		((W3DSnowManager *)TheSnowManager)->render(rinfo);

	//Now process screen smudges which are particles that distort the background behind them.
	if(TheSmudgeManager)
	{
		((W3DSmudgeManager *)TheSmudgeManager)->render(rinfo);
	}
}

Bool W3DParticleSystemManager::finishedBatch(const ParticleSystem& system, const RefCountPtr<TextureClass>& texture, const ShaderClass& shader)
{
	return texture.Peek() != m_batchTexture.Peek() ||
		shader.Get_Bits() != m_batchShader.Get_Bits() ||
		system.getParticleAlignment() != m_batchParticleAlignment;
}

void W3DParticleSystemManager::initializeBatch(const ParticleSystem& system, const RefCountPtr<TextureClass>& texture, const ShaderClass& shader)
{
	m_batchTexture = texture;
	m_batchShader = shader;
	m_batchParticleAlignment = system.getParticleAlignment();
}

void W3DParticleSystemManager::flushParticleBatch(RenderInfoClass& rinfo, UnsignedInt& pointCount)
{
	if (pointCount > 0)
	{
		if (m_batchParticleAlignment == ParticleSystemInfo::PARTICLE_ALIGNMENT_CONFORMING)
		{
			m_terrainParticles->setTexture(m_batchTexture.Peek());
			m_terrainParticles->setShader( m_batchShader );
			m_terrainParticles->setArrays( m_posBuffer, m_RGBABuffer, m_sizeBuffer, m_angleBuffer, pointCount );
			m_terrainParticles->setBoundingBox( m_currentBoundingBox );
			m_terrainParticles->render();
		}
		else // draw regular point group
		{
			m_pointGroup->Set_Texture(m_batchTexture.Peek());
			m_pointGroup->Set_Shader(m_batchShader);
			m_pointGroup->Set_Flag(PointGroupClass::TRANSFORM, true);
			m_pointGroup->Set_Point_Mode(PointGroupClass::QUADS);
			m_pointGroup->Set_Arrays(m_posBuffer, m_RGBABuffer, nullptr, m_sizeBuffer, m_angleBuffer, nullptr, pointCount);
			m_pointGroup->Set_Billboard(m_batchParticleAlignment == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD);
			m_pointGroup->Set_Point_Frame(0);
			m_pointGroup->Set_Texture_UV_Rects(m_uvRects);
			m_pointGroup->Render(rinfo);
		}

		pointCount = 0;
	}

	m_batchTexture.Clear();
	m_batchParticleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD;
	m_batchShader = ShaderClass();
}
