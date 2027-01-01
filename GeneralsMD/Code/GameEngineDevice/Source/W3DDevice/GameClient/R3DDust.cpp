/*
**	Command & Conquer Generals Zero Hour(tm)
**
**	Copyright 2027 The Generals Online Team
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

// FILE: R3DDust.cpp
// Author: Ronin, January 2027

// Ronin @feature 01/01/2027 DX9: the dust under a landing helicopter. See R3DDust.h.
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "Common/GameCommon.h"
#include "Common/GlobalData.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/TerrainVisual.h"
#include "GameLogic/TerrainLogic.h"
#include "WWMath/vector3.h"
#include "WWMath/sphere.h"
#include "WW3D2/ww3d.h"
#include "WW3D2/assetmgr.h"
#include "WW3D2/camera.h"
#include "WW3D2/shader.h"
#include "WW3D2/texture.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "W3DDevice/GameClient/R3DDust.h"
#include <math.h>
#include <string.h>
#include <algorithm>

// The look. Lengths in world units, times in seconds.
static const float	PUFFS_A_SECOND	= 1080.0f;					// under one helicopter on the ground
static const float	LIFE_LEAST = 0.30f, LIFE_MOST = 0.37f;
static const float	START_RADIUS	= 10.0f;
static const float	SPEED_LEAST = 195.0f, SPEED_MOST = 218.0f;	// outward
static const float	DRAG			= 0.84f;					// the share of its speed a puff loses a second, as exp(-DRAG t)
static const float	SIZE_LEAST = 4.0f, SIZE_MOST = 7.0f;		// half a puff along its way
static const float	GROWTH			= 20.0f;
static const float	ACROSS			= 1.9f;						// so much wider than long: side by side they close the ring
static const float	FLAT = 0.40f, FLAT_LATE = 0.10f;			// its height, as a share of its length; more when old
static const float	THICK_LEAST = 0.095f, THICK_MOST = 0.20f;	// its opacity
static const float	WAVE			= 0.17f;					// from one ring to the next
static const float	WAVE_DEPTH		= 0.88f;					// how much thinner the dust is between two rings
static const float	DARK = 0.50f, DARK_LIFT = 0.60f;			// light below DARK is raised by this power: dust scatters what there is
static const float	WATER_REACH		= 75.0f;					// water farther away than this is never reached

struct Puff
{
	unsigned int	born;		// game time, milliseconds
	float			life, x, y, dx, dy, speed, size, angle, thick;
	RGBColor		color;
	Int				picture;
	Bool			byWater;
};
struct Cloud { Vector3 middle, along, across, up; float length, width, height, angle, pictureAge, away; UnsignedInt color; };

// A corner of the quad that covers a cloud on the screen, and the cloud: its middle, and along each half axis 1 / its length.
struct DustVertex { float x, y, z; UnsignedInt color; float middle[4]; float along[4]; float across[4]; };
static const R3DPass::LayoutElement DUST_LAYOUT[] = { { 0, 0, R3DPass::ELEMENT_FLOAT3, R3DPass::USAGE_POSITION, 0 },
	{ 0, 12, R3DPass::ELEMENT_COLOR, R3DPass::USAGE_COLOR, 0 }, { 0, 16, R3DPass::ELEMENT_FLOAT4, R3DPass::USAGE_TEXCOORD, 0 },
	{ 0, 32, R3DPass::ELEMENT_FLOAT4, R3DPass::USAGE_TEXCOORD, 1 }, { 0, 48, R3DPass::ELEMENT_FLOAT4, R3DPass::USAGE_TEXCOORD, 2 } };

enum { MAX_PUFFS = 6000, DRAW_CLOUDS = 500, QUIET = 1000, WANT_DEPTH_FRAMES = 30 };
static const UnsignedInt	SEEN = 0xD0570D57;			// a ring whose puffs are made already
static Puff					s_puff[MAX_PUFFS];
static Int					s_puffs = 0;
static Cloud				s_cloud[MAX_PUFFS];
static Int					s_order[MAX_PUFFS];
static DustVertex			s_vertex[DRAW_CLOUDS * 4];
static UnsignedShort		s_index[DRAW_CLOUDS * 6];
static Int					s_quiet = QUIET;			// frames since the last dust
static Int					s_blind = 0;				// frames in a row without a depth to read
static Bool					s_tried = FALSE;
static R3DPass::Program		*s_program = NULL;
static TextureClass			*s_smoke = NULL;
static R3DPass::Uniform		*s_uViewProj = NULL, *s_uEye = NULL, *s_uDepth = NULL, *s_uScreen = NULL, *s_uSun = NULL, *s_uSunColor = NULL, *s_uAmbient = NULL;

static const R3DPass::State DUST_STATE = { TRUE, R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_INV_SRC_ALPHA, FALSE, FALSE, R3DPass::CMP_ALWAYS,
	0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB };
static const R3DPass::Sampler DEPTH_SAMPLER = { R3DPass::FILTER_POINT, R3DPass::FILTER_POINT, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler SMOKE_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_CLAMP };

// Its own dice: the game's stay as they are without this dust.
static float dice(float least, float most)
{
	static UnsignedInt seed = 20270101;
	seed = seed * 1664525u + 1013904223u;
	return least + (most - least) * ((float)(seed >> 8) / 16777216.0f);
}

static Bool ensureReady(void)
{
	if (!s_tried && R3DPass::ready())
	{
		s_tried = TRUE;
		if (R3DPass::sceneDepthSupport())
			s_program = R3DPass::loadProgram("shaders\\RotorDust.vso", "shaders\\RotorDust.pso", DUST_LAYOUT);
		s_uViewProj = R3DPass::createUniform("g_ViewProj", R3DPass::UNIFORM_MAT4, 1);
		s_uEye      = R3DPass::createUniform("g_Eye", R3DPass::UNIFORM_VEC4, 1);
		s_uDepth    = R3DPass::createUniform("g_Depth", R3DPass::UNIFORM_VEC4, 1);
		s_uScreen   = R3DPass::createUniform("g_Screen", R3DPass::UNIFORM_VEC4, 1);
		s_uSun      = R3DPass::createUniform("g_Sun", R3DPass::UNIFORM_VEC4, 1);
		s_uSunColor = R3DPass::createUniform("g_SunColor", R3DPass::UNIFORM_VEC4, 1);
		s_uAmbient  = R3DPass::createUniform("g_Ambient", R3DPass::UNIFORM_VEC4, 1);
		if (s_program != NULL)
			s_smoke = WW3DAssetManager::Get_Instance()->Get_Texture("EXRotorDust.tga");
		for (Int q = 0; q < DRAW_CLOUDS; ++q)
		{
			static const Int CORNER[6] = { 0, 1, 2, 2, 1, 3 };
			for (Int k = 0; k < 6; ++k)
				s_index[q * 6 + k] = (UnsignedShort)(q * 4 + CORNER[k]);
		}
	}
	return (s_program != NULL && s_smoke != NULL && !s_smoke->Is_Missing_Texture()) ? TRUE : FALSE;
}

// The dust of the ground here: its hue, paler. Grass holds its soil: brown there and less of it, never green - green is toxin. Snow on snow
// shows little: more of it. Returns how much.
static float groundDust(float x, float y, RGBColor &out)
{
	static const float AT[5][2] = { { 0.0f, 0.0f }, { 25.0f, 0.0f }, { -25.0f, 0.0f }, { 0.0f, 25.0f }, { 0.0f, -25.0f } };
	float r = 0.0f, g = 0.0f, b = 0.0f;
	for (Int i = 0; i < 5; ++i)
	{
		RGBColor c;
		c.red = c.green = c.blue = 0.5f;
		if (TheTerrainVisual != NULL)
			TheTerrainVisual->getTerrainColorAt(x + AT[i][0], y + AT[i][1], &c);
		r += c.red * 0.2f;
		g += c.green * 0.2f;
		b += c.blue * 0.2f;
	}
	const float most  = std::max(std::max(r, g), std::max(b, 0.02f));
	const float light = 0.55f + 0.45f * most;
	const float grass = WWMath::Clamp((g / std::max(r, 0.02f) - 0.85f) / 0.15f, 0.0f, 1.0f) * WWMath::Clamp((g - b) / most * 2.0f, 0.0f, 1.0f);
	out.red   = light * (0.5f + 0.5f * r / most);
	out.green = light * (0.5f + 0.5f * g / most);
	out.blue  = light * (0.5f + 0.5f * b / most);
	out.red   += (0.66f - out.red) * grass;
	out.green += (0.56f - out.green) * grass;
	out.blue  += (0.47f - out.blue) * grass;
	const float snow = WWMath::Clamp((most - 0.65f) / 0.15f, 0.0f, 1.0f) * WWMath::Clamp((std::min(std::min(r, g), b) / most - 0.75f) / 0.15f, 0.0f, 1.0f);
	return 1.0f - 0.15f * grass + 0.6f * snow;
}

// The puffs of one ring of the game's. It makes one a logic step, fewer while the helicopter is still high.
static void launch(const Coord3D &at)
{
	RGBColor color;
	const float much = groundDust(at.x, at.y, color);
	Bool byWater = FALSE;
	for (Int i = 0; i < 16 && !byWater && TheTerrainLogic != NULL; ++i)
	{
		const float turn = (float)i * 0.3926991f, reach = WATER_REACH * ((i & 1) ? 1.0f : 0.55f);
		byWater = TheTerrainLogic->isUnderwater(at.x + reach * cosf(turn), at.y + reach * sinf(turn));
	}
	const unsigned int now = WW3D::Get_Logic_Time_Milliseconds();
	// Two helicopters do not pulse together: each has its place in the wave from where it stands.
	const float wave = 0.5f + 0.5f * cosf(6.2831853f * ((float)(now % 17000) * 0.001f / WAVE) + at.x * 0.071f + at.y * 0.053f);
	const float share = much * (1.0f - WAVE_DEPTH * (1.0f - wave));
	const Int count = (Int)(PUFFS_A_SECOND / (float)LOGICFRAMES_PER_SECOND + dice(0.0f, 1.0f));
	for (Int i = 0; i < count && s_puffs < MAX_PUFFS; ++i)
	{
		const float turn = dice(0.0f, 6.2831853f);
		Puff &p = s_puff[s_puffs++];
		p.born    = now;
		p.life    = dice(LIFE_LEAST, LIFE_MOST);
		p.dx      = cosf(turn);
		p.dy      = sinf(turn);
		p.x       = at.x + p.dx * START_RADIUS;
		p.y       = at.y + p.dy * START_RADIUS;
		p.speed   = dice(SPEED_LEAST, SPEED_MOST);
		p.size    = dice(SIZE_LEAST, SIZE_MOST);
		p.angle   = dice(0.0f, 6.2831853f);
		p.thick   = dice(THICK_LEAST, THICK_MOST) * share;
		p.color   = color;
		p.picture = (Int)dice(0.0f, 3.999f);
		p.byWater = byWater;
	}
}

Bool R3DDust::takes(ParticleSystem *sys)
{
	const ParticleSystemTemplate *kind = sys->getTemplate();
	if (kind == NULL || strcmp(kind->getName().str(), "HelixRotorWashRing") != 0 || s_blind > WANT_DEPTH_FRAMES || !ensureReady())
		return FALSE;
	for (Particle *p = sys->getFirstParticle(); p != NULL; p = p->m_systemNext)
		if (p->getPersonality() != SEEN)
		{
			p->setPersonality(SEEN);
			launch(*p->getPosition());
		}
	return TRUE;
}

Bool R3DDust::wantsDepth(void)	{ return (s_quiet < WANT_DEPTH_FRAMES) ? TRUE : FALSE; }

// Where a puff is now: flat on the ground, with its slope. FALSE = out of the picture.
static Bool placeCloud(const Puff &p, unsigned int now, const CameraClass &camera, Cloud &c)
{
	const float age = (float)(now - p.born) * 0.001f, part = age / p.life;
	const float gone = p.speed * (1.0f - expf(-DRAG * age)) / DRAG;
	const float x = p.x + p.dx * gone, y = p.y + p.dy * gone;
	c.length = p.size + GROWTH * age;
	c.width  = c.length * ACROSS;
	c.height = c.length * (FLAT + FLAT_LATE * part);
	Coord3D up;
	up.x = up.y = 0.0f;
	up.z = 1.0f;
	float ground = (TheTerrainLogic != NULL) ? TheTerrainLogic->getGroundHeight(x, y, &up) : 0.0f;
	RGBColor color = p.color;
	float thick = p.thick;
	// Over water: on its surface, and spray, not dust.
	Real water = 0.0f;
	if (p.byWater && TheTerrainLogic != NULL && TheTerrainLogic->isUnderwater(x, y, &water))
	{
		ground = water;
		up.x = up.y = 0.0f;
		up.z = 1.0f;
		color.red = 0.92f;
		color.green = 0.96f;
		color.blue = 1.0f;
		thick *= 0.7f;
	}
	c.middle.Set(x, y, ground + c.height * 0.15f);
	if (const_cast<CameraClass &>(camera).Cull_Sphere(SphereClass(c.middle, c.width)))
		return FALSE;
	c.up.Set(up.x, up.y, up.z);
	c.up.Normalize();
	Vector3::Cross_Product(c.up, Vector3(p.dx, p.dy, 0.0f), &c.across);
	c.across.Normalize();
	Vector3::Cross_Product(c.across, c.up, &c.along);
	c.angle = p.angle;
	c.pictureAge = (float)p.picture + 0.99f * part;
	thick *= (part < 0.2f) ? part * 5.0f : ((part > 0.6f) ? (1.0f - part) * 2.5f : 1.0f);
	const Int a = (Int)(WWMath::Clamp(thick, 0.0f, 1.0f) * 255.0f), r = (Int)(WWMath::Clamp(color.red, 0.0f, 1.0f) * 255.0f);
	const Int g = (Int)(WWMath::Clamp(color.green, 0.0f, 1.0f) * 255.0f), b = (Int)(WWMath::Clamp(color.blue, 0.0f, 1.0f) * 255.0f);
	c.color = ((UnsignedInt)a << 24) | ((UnsignedInt)r << 16) | ((UnsignedInt)g << 8) | (UnsignedInt)b;
	return (a > 0) ? TRUE : FALSE;
}

// The quad stands across the line of sight and is as large as the cloud looks from the eye: its nearest part looks the largest.
static void putQuad(DustVertex *v, const Cloud &c, const Vector3 &eye, const Vector3 &cameraUp)
{
	const Vector3 a = c.along * c.length, b = c.across * c.width, u = c.up * c.height;
	Vector3 sight = c.middle - eye, side, top;
	const float away = sight.Length();
	sight *= 1.0f / away;
	Vector3::Cross_Product(sight, cameraUp, &side);
	side.Normalize();
	Vector3::Cross_Product(side, sight, &top);
	const auto reach = [&](const Vector3 &way) -> float
	{
		const float ra = Vector3::Dot_Product(a, way), rb = Vector3::Dot_Product(b, way), ru = Vector3::Dot_Product(u, way);
		return sqrtf(ra * ra + rb * rb + ru * ru);
	};
	const float nearest = 1.0f / std::max(1.0f - reach(sight) / away, 0.25f);
	side *= reach(side) * nearest;
	top  *= reach(top) * nearest;
	for (Int k = 0; k < 4; ++k)
	{
		const Vector3 at = c.middle + side * ((k & 1) ? 1.0f : -1.0f) + top * ((k & 2) ? -1.0f : 1.0f);
		v[k].x = at.X;
		v[k].y = at.Y;
		v[k].z = at.Z;
		v[k].color = c.color;
		for (Int n = 0; n < 3; ++n)
		{
			v[k].middle[n] = c.middle[n];
			v[k].along[n]  = c.along[n] / c.length;
			v[k].across[n] = c.across[n] / c.width;
		}
		v[k].middle[3] = c.angle;
		v[k].along[3]  = c.height;
		v[k].across[3] = c.pictureAge;
	}
}

void R3DDust::draw(const CameraClass &camera)
{
	// The dead go; a clock that went back (another game, a loaded save) takes all of them.
	const unsigned int now = WW3D::Get_Logic_Time_Milliseconds();
	Int living = 0;
	for (Int i = 0; i < s_puffs; ++i)
		if (now >= s_puff[i].born && (float)(now - s_puff[i].born) * 0.001f < s_puff[i].life)
			s_puff[living++] = s_puff[i];
	s_puffs = living;
	if (s_puffs == 0)
	{
		if (s_quiet < QUIET)
			++s_quiet;
		else
			s_blind = 0;
		return;
	}
	s_quiet = 0;
	if (ShaderClass::Is_Backface_Culling_Inverted() || R3DPass::secondTargetBound() || !ensureReady())
		return;
	R3DPass::Texture *smoke = R3DPass::stockTexture(s_smoke);
	R3DPass::FrameInfo frame;
	if (smoke == NULL || !R3DPass::frameInfo(frame))
		return;

	float viewProj[16], eye[4], zNear = 1.0f, zFar = 1000.0f;
	R3DPass::viewProjection(viewProj);
	R3DPass::eyePosition(eye);
	camera.Get_Clip_Planes(zNear, zFar);
	const Matrix3D &tm = camera.Get_Transform();
	const Vector3 up = tm.Get_Y_Vector(), back = tm.Get_Z_Vector(), from(eye[0], eye[1], eye[2]);
	Int count = 0;
	for (Int i = 0; i < s_puffs; ++i)
	{
		Cloud &c = s_cloud[count];
		if (!placeCloud(s_puff[i], now, camera, c))
			continue;
		c.away = -Vector3::Dot_Product(c.middle - from, back);
		if (c.away < zNear + c.width)
			continue;
		s_order[count] = count;
		++count;
	}
	if (count == 0)
		return;
	std::sort(s_order, s_order + count, [](Int a, Int b) { return s_cloud[a].away > s_cloud[b].away; });	// far ones first

	// The first frame has no depth yet when nothing else asked for one. Never one = the game's own ring again.
	if (!R3DPass::suspendSceneDepth())
	{
		++s_blind;
		return;
	}
	s_blind = 0;
	const Coord3D &way = TheGlobalData->m_terrainLightPos[0];
	const RGBColor &sunC = TheGlobalData->m_terrainDiffuse[0];
	Vector3 toSun(-way.x, -way.y, -way.z);
	toSun.Normalize();
	const float w = (float)frame.width, h = (float)frame.height, vw = 0.5f * (float)frame.viewWidth, vh = 0.5f * (float)frame.viewHeight;
	const float depthRange[4] = { zNear, zFar, 0.0f, 0.0f };
	// A place on the screen to the depth's uv: its share of the view, where that lies in the frame, and half a pixel.
	const float screen[4] = { vw / w, -vh / h, ((float)frame.viewX + vw + 0.5f) / w, ((float)frame.viewY + vh + 0.5f) / h };
	const float sun[4] = { toSun.X, toSun.Y, toSun.Z, 0.0f };
	float sunColor[4] = { sunC.red, sunC.green, sunC.blue, 0.0f };
	// The map's other lights as level ground gets them, or the dust is darker than the ground at night.
	float ambient[4] = { TheGlobalData->m_terrainAmbient[0].red, TheGlobalData->m_terrainAmbient[0].green, TheGlobalData->m_terrainAmbient[0].blue, 0.0f };
	for (Int i = 1; i < TheGlobalData->m_numGlobalLights && i < MAX_GLOBAL_LIGHTS; ++i)
	{
		const Coord3D &to = TheGlobalData->m_terrainLightPos[i];
		const float down = std::max(-to.z / std::max(sqrtf(to.x * to.x + to.y * to.y + to.z * to.z), 0.001f), 0.0f);
		ambient[0] += down * TheGlobalData->m_terrainDiffuse[i].red;
		ambient[1] += down * TheGlobalData->m_terrainDiffuse[i].green;
		ambient[2] += down * TheGlobalData->m_terrainDiffuse[i].blue;
	}
	// At night it would be as dark as the ground, and not be seen on it.
	const float light = (ambient[0] + ambient[1] + ambient[2] + (sunC.red + sunC.green + sunC.blue) * 0.7f) / 3.0f;
	const float lift  = (light < DARK) ? powf(DARK / std::max(light, 0.05f), DARK_LIFT) : 1.0f;
	for (Int i = 0; i < 3; ++i)
	{
		ambient[i]  *= lift;
		sunColor[i] *= lift;
	}
	if (R3DPass::begin())
	{
		R3DPass::setProgram(s_program);
		R3DPass::setState(DUST_STATE);
		R3DPass::setSampler(0, DEPTH_SAMPLER);
		R3DPass::setSampler(1, SMOKE_SAMPLER);
		R3DPass::setTexture(0, R3DPass::sceneDepth());
		R3DPass::setTexture(1, smoke);
		R3DPass::setUniform(s_uViewProj, viewProj, 1);
		R3DPass::setUniform(s_uEye, eye, 1);
		R3DPass::setUniform(s_uDepth, depthRange, 1);
		R3DPass::setUniform(s_uScreen, screen, 1);
		R3DPass::setUniform(s_uSun, sun, 1);
		R3DPass::setUniform(s_uSunColor, sunColor, 1);
		R3DPass::setUniform(s_uAmbient, ambient, 1);
		for (Int first = 0; first < count; first += DRAW_CLOUDS)
		{
			const Int quads = std::min(count - first, (Int)DRAW_CLOUDS);
			for (Int i = 0; i < quads; ++i)
				putQuad(&s_vertex[i * 4], s_cloud[s_order[first + i]], from, up);
			R3DPass::drawIndexedUP(R3DPass::PRIM_TRIANGLE_LIST, quads * 4, quads * 2, s_index, s_vertex, sizeof(DustVertex));
		}
		R3DPass::end();
	}
	R3DPass::resumeSceneDepth();
}

void R3DDust::shutdown(void)
{
	R3DPass::freeProgram(s_program);
	REF_PTR_RELEASE(s_smoke);
	s_tried = FALSE;
	s_puffs = 0;
}
