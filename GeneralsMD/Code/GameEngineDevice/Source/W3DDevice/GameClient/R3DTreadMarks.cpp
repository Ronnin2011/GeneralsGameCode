/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: tread relief - the tread and tyre marks shaded as grooves pressed into the ground.
*/

// Ronin @feature 09/11/2026 DX9: tread marks with depth (docs/TreadMarks_Work.md). See R3DTreadMarks.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8fvf.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/texture.h"
#include "WW3D2/assetmgr.h"
#include "Common/GlobalData.h"
#include "W3DDevice/GameClient/R3DShadowMapState.h"	// Ronin @feature 10/11/2026 DX9: the sun's shadow map
#include "W3DDevice/GameClient/W3DShaderManager.h"	// Ronin @feature 10/11/2026 DX9: the ground's cloud drift
#include "W3DDevice/GameClient/R3DTreadMarks.h"
#include "W3DDevice/GameClient/R3DPass.h"			// Ronin @feature 23/12/2026 DX9: drawn through the pass layer
#include <cstring>
#include <vector>

static void freePaths(void);	// the kept strips, below

static R3DPass::Program			*s_prog = NULL;
// Ronin @feature 23/12/2026 DX9: its programs' constants by name (TreadRelief_vs / _ps).
static R3DPass::Uniform			*s_uWorldViewProj = NULL;
static R3DPass::Uniform			*s_uSunDir = NULL;
static R3DPass::Uniform			*s_uSunCol = NULL;
static R3DPass::Uniform			*s_uAmbCol = NULL;
static R3DPass::Uniform			*s_uSunVP = NULL;
static R3DPass::Uniform			*s_uSunVPFar = NULL;
static R3DPass::Uniform			*s_uSunMapPrm = NULL;
static R3DPass::Uniform			*s_uSunMapPrm2 = NULL;
static R3DPass::Uniform			*s_uCloudPrm = NULL;
static Bool						s_triedShaders = FALSE;
static Bool						s_open     = FALSE;
static Bool  s_markClosed  = TRUE;	// beginRelief ends a frame's tracks: the next track starts a new set
// Ronin @tweak 10/12/2026 DX9: 1.4 (was 1) - the ruts against the HD terrain's stronger bumps, picked in game.
static const float				RELIEF_STRENGTH = 1.4f;		// how strongly the sun shades the grooves (0..3)
static const float				RELIEF_GROOVE   = 0.25f;	// how much darker the rut's floor is (0..1)

// The relief map of each track texture, by name (four in the game); NULL = it has none.
enum { RELIEF_CACHE = 8 };
struct ReliefEntry { char name[64]; TextureClass *relief; };
static ReliefEntry	s_reliefs[RELIEF_CACHE];
static Int			s_reliefCount = 0;

// Ground x 2 x output: 0.5 leaves it as it was (fog stays off: it would tint that 0.5). Depth tested as the decal,
// never written; colour only, not alpha.
static const R3DPass::State RELIEF_STATE = {
	TRUE, R3DPass::BLEND_DEST_COLOR, R3DPass::BLEND_SRC_COLOR,
	TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB };
// Ronin @feature 23/12/2026 DX9: s0 the relief map; s1, s2 the sun's map (a depth texture: the hardware's compare); s3
// the clouds, wrapped.
static const R3DPass::Sampler RELIEF_SAMPLER  = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler SUN_MAP_SAMPLER = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };
static const R3DPass::Sampler CLOUD_SAMPLER   = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_LINEAR, R3DPass::ADDRESS_WRAP };
static TextureClass *s_cloudTex = NULL;					// Ronin @feature 10/11/2026 DX9: the ground's cloud shadow texture (TerrainTex.cpp)

static void ensureShaders(void)
{
	if (s_triedShaders)
		return;
	s_triedShaders = TRUE;
	s_prog = R3DPass::loadProgram("shaders\\TreadRelief.vso", "shaders\\TreadRelief.pso", D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
	s_uWorldViewProj = R3DPass::createUniform("g_WorldViewProj", R3DPass::UNIFORM_MAT4, 1);
	s_uSunDir        = R3DPass::createUniform("g_sunDir", R3DPass::UNIFORM_VEC4, 1);
	s_uSunCol        = R3DPass::createUniform("g_sunCol", R3DPass::UNIFORM_VEC4, 1);
	s_uAmbCol        = R3DPass::createUniform("g_ambCol", R3DPass::UNIFORM_VEC4, 1);
	s_uSunVP         = R3DPass::createUniform("g_SunVP", R3DPass::UNIFORM_MAT4, 1);
	s_uSunVPFar      = R3DPass::createUniform("g_SunVPFar", R3DPass::UNIFORM_MAT4, 1);
	s_uSunMapPrm     = R3DPass::createUniform("g_SunMapPrm", R3DPass::UNIFORM_VEC4, 1);
	s_uSunMapPrm2    = R3DPass::createUniform("g_SunMapPrm2", R3DPass::UNIFORM_VEC4, 1);
	s_uCloudPrm      = R3DPass::createUniform("g_CloudPrm", R3DPass::UNIFORM_VEC4, 1);
}

// "EXTnkTrack.tga" -> its relief map "EXTnkTrack_nrm.tga" (Art/Textures), loaded once; NULL when there is none.
// Ronin @feature 10/11/2026 DX9: the 2003 cloud shadows' texture, as the sun shafts take it (R3DLocalLights); NULL when missing.
static TextureClass *cloudTexture(void)
{
	if (s_cloudTex == NULL)
		s_cloudTex = WW3DAssetManager::Get_Instance()->Get_Texture("TSCloudMed.tga");
	if (s_cloudTex != NULL && !s_cloudTex->Is_Initialized())
		s_cloudTex->Init();
	return (s_cloudTex != NULL && !s_cloudTex->Is_Missing_Texture() && R3DPass::peekTexture(s_cloudTex) != NULL) ? s_cloudTex : NULL;
}

static TextureClass *reliefFor(TextureClass *track)
{
	if (track == NULL)
		return NULL;
	const char *name = track->Get_Texture_Name().str();
	for (Int i = 0; i < s_reliefCount; ++i)
		if (_stricmp(s_reliefs[i].name, name) == 0)
			return s_reliefs[i].relief;
	if (s_reliefCount >= RELIEF_CACHE || strlen(name) >= sizeof(s_reliefs[0].name) - 8)
		return NULL;
	ReliefEntry &e = s_reliefs[s_reliefCount++];
	strcpy(e.name, name);
	e.relief = NULL;
	char file[80];
	strcpy(file, name);
	char *dot = strrchr(file, '.');
	if (dot != NULL)
		*dot = 0;
	strcat(file, "_nrm.tga");
	WW3DAssetManager *assets = WW3DAssetManager::Get_Instance();
	TextureClass *tex = (assets != NULL) ? assets->Get_Texture(file) : NULL;
	if (tex != NULL)
	{
		tex->Init();
		if (tex->Is_Missing_Texture())
			REF_PTR_RELEASE(tex);
	}
	e.relief = tex;
	return tex;
}

Bool R3DTreadMarks::beginRelief(DX8VertexBufferClass *vb, DX8IndexBufferClass *ib, const Matrix3D &world)
{
	s_markClosed = TRUE;	// Ronin @bugfix 10/11/2026 DX9: this frame's tracks are written (flush fills them all before the relief)
	if (!R3DPass::ready() || vb == NULL || ib == NULL || TheGlobalData == NULL)
		return FALSE;
	ensureShaders();
	if (s_prog == NULL || vb->Get_DX8_Vertex_Buffer() == NULL || ib->Get_DX8_Index_Buffer() == NULL)
		return FALSE;

	float wvpT[16];
	R3DPass::worldViewProjection(world, wvpT);	// the camera the terrain was just drawn with, TAA's jitter in it
	if (!R3DPass::begin())
		return FALSE;
	R3DPass::setProgram(s_prog);
	R3DPass::setBuffers(vb, sizeof(VertexFormatXYZDUV1), ib);
	R3DPass::setUniform(s_uWorldViewProj, wvpT, 1);

	// The sun as the terrain shader takes it (HeightMap.cpp: lightPos is the direction the light TRAVELS).
	const Coord3D &lp = TheGlobalData->m_terrainLightPos[0];
	float sun[4] = { -lp.x, -lp.y, -lp.z, 0.0f };
	const float len = sqrtf(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
	if (len > 1.0e-6f)
		for (Int k = 0; k < 3; ++k)
			sun[k] /= len;
	const RGBColor &dif = TheGlobalData->m_terrainDiffuse[0];
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0];
	const float sunCol[4] = { dif.red, dif.green, dif.blue, RELIEF_STRENGTH };
	const float ambCol[4] = { amb.red, amb.green, amb.blue, RELIEF_GROOVE };
	R3DPass::setUniform(s_uSunDir, sun, 1);
	R3DPass::setUniform(s_uSunCol, sunCol, 1);
	R3DPass::setUniform(s_uAmbCol, ambCol, 1);
	R3DPass::setState(RELIEF_STATE);
	R3DPass::setSampler(0, RELIEF_SAMPLER);

	// Ronin @feature 10/11/2026 DX9: the sun's shadow map (s1 near, s2 far) as the terrain's receiver gets it: in a shadow the
	// grooves show no sunlit side (TreadRelief_ps sunVisible). No map this frame (shadow maps off) = lit, as before.
	const TerrainShadowPassState &sp = TheTerrainShadowPass;
	const Bool sunMap  = (sp.active && sp.shadowTex != NULL) ? TRUE : FALSE;
	const Bool twoMaps = (sunMap && sp.cascadeCount > 1.5f && sp.shadowTexFar != NULL) ? TRUE : FALSE;
	if (sunMap)
	{
		R3DPass::setUniform(s_uSunVP, sp.lightViewProjT, 1);
		R3DPass::setUniform(s_uSunVPFar, twoMaps ? sp.lightViewProjFarT : sp.lightViewProjT, 1);
	}
	const float mapPrm[4]  = { sunMap ? 1.0f : 0.0f, sp.depthBias, sp.texelOffset, twoMaps ? 2.0f : 1.0f };
	const float mapPrm2[4] = { twoMaps ? sp.depthBiasFar : sp.depthBias, sp.texelWorldSize,
							   twoMaps ? sp.texelWorldSizeFar : sp.texelWorldSize, 0.0f };
	R3DPass::setUniform(s_uSunMapPrm, mapPrm, 1);
	R3DPass::setUniform(s_uSunMapPrm2, mapPrm2, 1);
	R3DPass::setTexture(1, sunMap ? sp.shadowTex : NULL);
	R3DPass::setTexture(2, sunMap ? (twoMaps ? sp.shadowTexFar : sp.shadowTex) : NULL);
	R3DPass::setSampler(1, SUN_MAP_SAMPLER);
	R3DPass::setSampler(2, SUN_MAP_SAMPLER);
	// Ronin @feature 10/11/2026 DX9: the 2003 cloud shadows (s3), mapped as the ground's (W3DShaderManager::getCloudMapState).
	TextureClass *clouds = cloudTexture();
	const Bool cloudsOn = (clouds != NULL && TheGlobalData->m_useCloudMap) ? TRUE : FALSE;
	float cloudScale = 0.0f, cloudX = 0.0f, cloudY = 0.0f;
	W3DShaderManager::getCloudMapState(&cloudScale, &cloudX, &cloudY);
	const float cloudPrm[4] = { cloudsOn ? 1.0f : 0.0f, cloudScale, cloudX, cloudY };
	R3DPass::setUniform(s_uCloudPrm, cloudPrm, 1);
	R3DPass::setTexture(3, cloudsOn ? R3DPass::peekTexture(clouds) : NULL);
	R3DPass::setSampler(3, CLOUD_SAMPLER);
	s_open = TRUE;
	return TRUE;
}

void R3DTreadMarks::drawRelief(TextureClass *trackTexture, Int baseVertex, Int edgeCount)
{
	if (!s_open || edgeCount < 2)
		return;
	TextureClass *relief = reliefFor(trackTexture);
	if (relief == NULL)
		return;
	R3DPass::Texture *tex = R3DPass::stockTexture(relief);
	if (tex == NULL)
		return;
	R3DPass::setTexture(0, tex);
	R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, baseVertex, edgeCount * 2, 0, (edgeCount - 1) * 2);
}

void R3DTreadMarks::endRelief(void)
{
	if (!s_open)
		return;
	s_open = FALSE;
	R3DPass::end();		// the decal's own Set_* calls follow; the camera stays: it was applied above
}

void R3DTreadMarks::shutdown(void)
{
	for (Int i = 0; i < s_reliefCount; ++i)
		REF_PTR_RELEASE(s_reliefs[i].relief);
	s_reliefCount = 0;
	REF_PTR_RELEASE(s_cloudTex);	// Ronin @feature 10/11/2026 DX9
	R3DPass::freeProgram(s_prog);
	s_triedShaders = FALSE;
	freePaths();	// Ronin @bugfix 30/12/2026 DX9
}

// ---- Ronin @feature 09/11/2026 DX9: rounded tread marks (see the header) ----

// ---- Ronin @feature 10/11/2026 DX9: the strip laid like a road (docs/TreadMarks_Work.md §13): the vehicle's centre path, its
// corners rounded with circular arcs, each edge square to it at the full width - both tread lanes stay parallel round a turn. ----
// ---- Ronin @bugfix 30/12/2026 DX9: laid once and kept (§16): a new stored edge works out only the piece from the path's last final
// point to the vehicle, and what lies behind never moves again. A frame only writes the kept edges with their fades. ----

static const float	PATH_DEG       = 3.14159265f / 180.0f;
static const float	PATH_KEEP      = 1.0f;		// x spacing: a stored edge this far from the path's last point becomes its next one
static const float	PATH_NEAR      = 0.3f;		// x spacing: nearer than this the vehicle still stands on that point
static const float	PATH_IN_PLACE  = 0.1f;		// x spacing: a shorter step is the vehicle standing (measured: 0-0.5 units)
static const float	PATH_GAP       = 2.5f;		// x spacing: a longer step is a jump - the strip breaks
static const float	PATH_ROUND     = 1.25f;		// x half the width: a corner's radius where there is room, so the inner lane rounds too
static const float	PATH_PIN_TURN  = 25.0f;		// degrees: a turn past this right after a sharp corner lets its inner end go
static const float	PATH_SAG       = 0.15f;		// how far an arc's outer lane may run beside the round one, between two edges
static const float	PATH_ARC_STEP  = 15.0f;		// degrees of arc per edge, at most
static const float	PATH_ARC_MIN   = 4.0f;		// degrees: a gentler corner takes one edge
static const float	PATH_COS_BREAK = -0.7071f;	// cos 135: a sharper corner (backing up, a turn round) breaks the strip
static const float	PATH_COS_MAX   = -0.8660f;	// cos 150: the same for a corner that was already laid rounded
static const float	PATH_COS_AHEAD = 0.9925f;	// cos 7: the way goes straight on
static const float	PATH_SIDE      = 0.3f;		// the vehicle's left this clearly on the path's other side: it backs up
static const float	PATH_TILE_SNAP = 0.25f;		// how much a segment may stretch the pattern to end on a whole tile
enum { PATH_MAX_ARC = 18, PATH_MAX_TRACKS = 512, PATH_IDLE_FRAMES = 60, PATH_THIN_EDGES = 8, PATH_FORGET = 128, TAA_MARK_MAX = 6144 };

// A point of the vehicle's path: the middle of a stored edge, the ground's rise per unit along that edge, the vehicle's left.
struct PathPoint
{
	float x, y, z, gx, gy, lx, ly, tile;
	Int   src;		// the stored edge's number
};

enum PathCut { CUT_NONE, CUT_RUN, CUT_WEDGE };	// a run starts here; a sharp corner's inner ends move to the way on

// An edge of the strip: its ends on the path's left and right, V, the break's fade, the stored edges its fade runs between;
// along = its way from the run's start; cut = nothing joins it to the edge before it; flip = the vehicle's left is the path's right.
struct PathEdge
{
	Vector3 l, r;
	float   tile, v, along, keep, f;
	Int     a, b;
	Int     cut;	// PathCut
	Bool    flip;	// it backs up
};

struct TreadPath
{
	std::vector<PathEdge> edges;
	Int       first;		// the oldest edge still drawn
	Int       laid;			// the edges before it are final
	Int       faded;		// from here to 'laid' a break's fade is on the final edges, not final itself
	Int       newest;		// the newest stored edge's number, its ends (they name the track) and its V
	Vector3   endL, endR;
	float     endV;
	PathPoint last;			// that edge
	PathPoint from, at;		// the path's last two final points
	float     inX, inY, inLen, inUsed;	// the segment between them, and what the corner at its start took
	float     half;			// half the track's width
	Bool      hasIn, flip, jumped;		// from is there; the run is laid backing up; at is where a jump ended
	Bool      rounded, broken;		// the corner at 'at' as it was laid while the vehicle was still there
	float     pinX, pinY, pinSide;		// where a sharp corner's two inner lines meet
	float     pinLeft, pinNext;		// how far past 'at' the inner ends still stay there; the same past the point being laid
	UnsignedInt seen;
};
static TreadPath  *s_paths[PATH_MAX_TRACKS];
static Int         s_pathCount = 0;
static Int         s_order[PATH_MAX_TRACKS];	// the paths in the order the tracks were written last frame
static Int         s_orderCount = 0;
static UnsignedInt s_frame = 0;

static float pathDist(const PathPoint &a, const PathPoint &b)
{
	const float dx = b.x - a.x;
	const float dy = b.y - a.y;
	return sqrtf(dx * dx + dy * dy);
}

static PathPoint pathPoint(const Vector3 &l, const Vector3 &r, Int src)
{
	const float ex = r.X - l.X;
	const float ey = r.Y - l.Y;
	const float e2 = ex * ex + ey * ey;
	const float rise = (e2 > 1.0e-6f) ? (r.Z - l.Z) / e2 : 0.0f;
	const float inv = (e2 > 1.0e-6f) ? 1.0f / sqrtf(e2) : 0.0f;
	PathPoint p;
	p.x = 0.5f * (l.X + r.X);
	p.y = 0.5f * (l.Y + r.Y);
	p.z = 0.5f * (l.Z + r.Z);
	p.gx = ex * rise;
	p.gy = ey * rise;
	p.lx = -ex * inv;
	p.ly = -ey * inv;
	p.tile = 0.0f;
	p.src = src;
	return p;
}

static Bool pathNear(const Vector3 &a, const Vector3 &b)
{
	return (fabsf(a.X - b.X) + fabsf(a.Y - b.Y) < 0.02f) ? TRUE : FALSE;
}

static float pathFadeIn(const TreadPath &T, const PathEdge &e)
{
	return (e.along < T.half) ? e.along / T.half : 1.0f;
}

static void pathPush(TreadPath &T, PathEdge &e)
{
	if (e.cut == CUT_NONE && !T.edges.empty() && pathNear(T.edges.back().l, e.l) && pathNear(T.edges.back().r, e.r))
		return;		// the edge is there already
	if (e.cut == CUT_RUN || T.edges.empty())
		e.along = (e.cut == CUT_RUN && (T.hasIn || T.jumped)) ? 0.0f : 1.0e6f;	// a run after a break fades in over half the width
	else
	{
		const PathEdge &p = T.edges.back();
		const Vector3 d = (e.l + e.r - p.l - p.r) * 0.5f;
		e.along = p.along + sqrtf(d.X * d.X + d.Y * d.Y);
	}
	const float f = fmodf(e.tile, 2.0f);
	e.v = (f <= 1.0f) ? f : 2.0f - f;	// the tile mirrored
	e.keep = pathFadeIn(T, e);
	T.edges.push_back(e);
}

// An edge at (cx, cy) heading (ux, uy), on the segment p0 to p1 at f of its length. side: its left end (1) or its right (-1) at (qx, qy).
static void pathEmit(TreadPath &T, const PathPoint &p0, const PathPoint &p1, float f, float cx, float cy, float ux, float uy, Bool flip,
	Int cut, float side = 0.0f, float qx = 0.0f, float qy = 0.0f)
{
	const float zc = p0.z + (p1.z - p0.z) * f;
	const float ul = sqrtf(ux * ux + uy * uy);
	ux /= ul;
	uy /= ul;
	const float gx = p0.gx + (p1.gx - p0.gx) * f;
	const float gy = p0.gy + (p1.gy - p0.gy) * f;
	float lx = cx - uy * T.half;	// the path's left is (-uy, ux)
	float ly = cy + ux * T.half;
	float rx = cx + uy * T.half;
	float ry = cy - ux * T.half;
	if (side > 0.0f)
	{
		lx = qx;
		ly = qy;
	}
	else if (side < 0.0f)
	{
		rx = qx;
		ry = qy;
	}
	PathEdge e;
	e.l.Set(lx, ly, zc + gx * (lx - cx) + gy * (ly - cy));
	e.r.Set(rx, ry, zc + gx * (rx - cx) + gy * (ry - cy));
	e.tile = p0.tile + (p1.tile - p0.tile) * f;
	e.f = f;
	e.a = p0.src;
	e.b = p1.src;
	e.cut = cut;
	e.flip = flip;
	// V is the tile mirrored, interpolated straight between edges: an edge at each whole tile crossed keeps the pattern from folding
	if (cut == CUT_NONE && !T.edges.empty())
	{
		const PathEdge p = T.edges.back();
		for (float w = floorf(p.tile + 1.0e-3f) + 1.0f; w < e.tile - 1.0e-3f; w += 1.0f)
		{
			const float u = (w - p.tile) / (e.tile - p.tile);
			PathEdge m = e;
			m.l = p.l + (e.l - p.l) * u;
			m.r = p.r + (e.r - p.r) * u;
			m.tile = w;
			m.f = (p.a == e.a) ? p.f + (e.f - p.f) * u : e.f * u;
			pathPush(T, m);
		}
	}
	pathPush(T, e);
}

// The corner at T.at, t of each segment rounded with a circular arc, laid no further than upTo past the corner: the vehicle is there.
// An arc tighter than half the width would run its inner ends backwards: they stay where the two inner lines meet, or on the arc's first
// one when the way to the corner is too short for that. Returns how much of the way on it takes.
static float pathArc(TreadPath &T, const PathPoint &to, float dx, float dy, float len, float ang, float sgn, float t, float upTo)
{
	const PathPoint &at = T.at;
	const float tanHalf = tanf(0.5f * ang);
	const float rad = t / tanHalf;
	const float sx = at.x - T.inX * t;		// it starts t before the corner, round a centre on the inner side
	const float sy = at.y - T.inY * t;
	const float ox = sx - T.inY * sgn * rad;
	const float oy = sy + T.inX * sgn * rad;
	const Bool pivot = (rad < 0.999f * T.half) ? TRUE : FALSE;
	const float meet = T.half * tanHalf;	// the inner lines meet this far before and after the corner
	const Bool sharp = (pivot && meet <= T.inLen - T.inUsed && meet <= 2.0f * T.half) ? TRUE : FALSE;
	const float side = pivot ? sgn : 0.0f;
	const float back = sharp ? meet : t;
	const float qx = at.x - T.inX * back - T.inY * sgn * T.half;
	const float qy = at.y - T.inY * back + T.inX * sgn * T.half;
	if (sharp)
		pathEmit(T, T.from, at, 1.0f - meet / T.inLen, at.x - T.inX * meet, at.y - T.inY * meet, T.inX, T.inY, T.flip, CUT_NONE);
	float step = 2.0f * sqrtf(2.0f * PATH_SAG / (rad + T.half));	// a longer arc would leave its chord by more than PATH_SAG
	step = (step < PATH_ARC_STEP * PATH_DEG) ? step : PATH_ARC_STEP * PATH_DEG;
	Int pieces = (Int)ceilf(ang / step);
	pieces = (pieces < 2) ? 2 : ((pieces > PATH_MAX_ARC) ? PATH_MAX_ARC : pieces);
	pieces += pieces & 1;	// even: the middle edge sits on the corner's own tile
	const float v0x = sx - ox;
	const float v0y = sy - oy;
	for (Int p = 0; p <= pieces; ++p)
	{
		const float g = (float)p / (float)pieces;
		const float ca = cosf(sgn * ang * g);
		const float sa = sinf(sgn * ang * g);
		const float x = 2.0f * t * g - t;		// the arc laid over [corner - t, corner + t], for the pattern and the fade
		if (x > upTo + 1.0e-3f)
			return t;
		const float ex = ox + v0x * ca - v0y * sa;
		const float ey = oy + v0x * sa + v0y * ca;
		const float ux = T.inX * ca - T.inY * sa;
		const float uy = T.inX * sa + T.inY * ca;
		if (x < 0.0f)
			pathEmit(T, T.from, at, 1.0f + x / T.inLen, ex, ey, ux, uy, T.flip, CUT_NONE, side, qx, qy);
		else
			pathEmit(T, at, to, x / len, ex, ey, ux, uy, T.flip, CUT_NONE, side, qx, qy);
	}
	if (!pivot)
		return t;
	const float on = sharp ? meet : t;
	if (on <= len)
	{
		pathEmit(T, at, to, on / len, at.x + dx * on, at.y + dy * on, dx, dy, T.flip, sharp ? CUT_NONE : CUT_WEDGE);	// full width again
		return on;
	}
	T.pinX = qx;	// not on this segment
	T.pinY = qy;
	T.pinSide = sgn;
	T.pinNext = on - len;
	return len;
}

// A run's end at a turn round or where the vehicle backs up fades over half the width, as 2003 fades a track that starts again:
// two cut ends laid over each other read as planks, not as a turn.
static void pathFadeEnd(TreadPath &T)
{
	if (T.edges.empty())
		return;
	const float end = T.edges.back().along;
	for (Int e = (Int)T.edges.size() - 1; e >= T.first; --e)
	{
		PathEdge &pe = T.edges[e];
		const float k = (end - pe.along) / T.half;
		if (k >= 1.0f)
			break;
		if (k < pe.keep)
			pe.keep = k;
		if (e < T.faded)
			T.faded = e;
		if (pe.cut == CUT_RUN)
			break;
	}
}

// How much of its two segments the corner at T.at takes: half the way on, more when half the width needs it (the next corner finds the
// rest), and no more than the corner before left of the way there. c = the turn's cosine, ang = the turn.
static float pathCorner(const TreadPath &T, float c, float len, float &ang)
{
	ang = (c < 1.0f) ? acosf(c) : 0.0f;
	if (ang <= PATH_ARC_MIN * PATH_DEG)
		return 0.0f;
	const float need = PATH_ROUND * T.half * tanf(0.5f * ang);
	const float room = T.inLen - T.inUsed;
	float t = 0.5f * len;
	if (need > t)
		t = (need < len) ? need : len;
	t = (t < room) ? t : room;
	return (t > 1.0e-3f) ? t : 0.0f;
}

// The run ends at T.at, faded out where the vehicle turned round.
static void pathEndRun(TreadPath &T, Bool fades)
{
	pathEmit(T, T.from, T.at, 1.0f, T.at.x, T.at.y, T.inX, T.inY, T.flip, CUT_NONE, (T.pinLeft > 0.0f) ? T.pinSide : 0.0f,
		T.pinX, T.pinY);
	if (fades)
		pathFadeEnd(T);
}

static void pathEnd(TreadPath &T, float dx, float dy, float spacing);

// The strip on from the path's last final point to n, square to the way there. stays: n becomes the path's last point, and the strip up
// to the end of the corner before it stays as it is laid here.
static void pathLay(TreadPath &T, PathPoint n, float spacing, Bool stays)
{
	const float len = pathDist(T.at, n);
	const float dx = (n.x - T.at.x) / len;
	const float dy = (n.y - T.at.y) / len;
	const float tiles = len / spacing;
	n.tile = T.at.tile + tiles;
	if (stays)
	{
		// the pattern ends the segment on a whole tile, or comes nearer to one
		const float whole = floorf(n.tile + 0.5f) - n.tile;
		const float most = PATH_TILE_SNAP * tiles;
		n.tile = (fabsf(whole) <= most) ? floorf(n.tile + 0.5f) : n.tile + ((whole > 0.0f) ? most : -most);
	}
	const Bool gap = (len > PATH_GAP * spacing) ? TRUE : FALSE;
	const float side = dx * n.ly - dy * n.lx;	// > 0: the vehicle's left on the path's left
	const Bool other = (side < 0.0f) ? TRUE : FALSE;
	const float c = T.hasIn ? T.inX * dx + T.inY * dy : 1.0f;
	Bool flip = T.flip;
	float used = 0.0f;
	Bool open = TRUE;	// the strip goes on past the corner, up to n
	T.pinNext = 0.0f;
	const Bool rounds = (T.hasIn && !gap && !T.broken && c >= (T.rounded ? PATH_COS_MAX : PATH_COS_BREAK) &&
		(other == T.flip || fabsf(side) < PATH_SIDE)) ? TRUE : FALSE;
	if (rounds)
	{
		float ang;
		used = pathCorner(T, c, (stays || len > spacing) ? len : spacing, ang);	// it goes on: the corner as it will be
		if (used > 0.0f)
		{
			open = (used <= len) ? TRUE : FALSE;
			used = pathArc(T, n, dx, dy, len, ang, (T.inX * dy - T.inY * dx > 0.0f) ? 1.0f : -1.0f, used, len);
		}
		else
		{
			const Bool pinned = (T.pinLeft > 0.0f && ang < PATH_PIN_TURN * PATH_DEG) ? TRUE : FALSE;	// it leaves a sharp corner
			pathEmit(T, T.at, n, 0.0f, T.at.x, T.at.y, T.inX + dx, T.inY + dy, flip, CUT_NONE, pinned ? T.pinSide : 0.0f,
				T.pinX, T.pinY);
			if (pinned && T.pinLeft < len)
				pathEmit(T, T.at, n, T.pinLeft / len, T.at.x + dx * T.pinLeft, T.at.y + dy * T.pinLeft, dx, dy, flip, CUT_NONE);
			else if (pinned)
				T.pinNext = T.pinLeft - len;
			used = pinned ? ((T.pinLeft < len) ? T.pinLeft : len) : 0.0f;
		}
	}
	else
	{
		if (T.hasIn)
			pathEndRun(T, !gap);
		if (gap)
		{
			// a jump: the vehicle was not seen on the way; the marks it left stay as they are
			T.at = n;
			T.hasIn = T.rounded = T.broken = FALSE;
			T.jumped = TRUE;
			T.pinLeft = 0.0f;
			T.laid = T.faded = (Int)T.edges.size();
			return;
		}
		flip = other;
		pathEmit(T, T.at, n, 0.0f, T.at.x, T.at.y, dx, dy, flip, CUT_RUN);
	}
	const Int laid = (Int)T.edges.size();
	if (!stays)
	{
		if (open)
			pathEmit(T, T.at, n, 1.0f, n.x, n.y, dx, dy, flip, CUT_NONE, (T.pinNext > 0.0f) ? T.pinSide : 0.0f,
				T.pinX, T.pinY);
		return;
	}
	T.laid = T.faded = laid;
	T.from = T.at;
	T.at = n;
	T.inX = dx;
	T.inY = dy;
	T.inLen = len;
	T.inUsed = used;
	T.pinLeft = T.pinNext;
	T.hasIn = TRUE;
	T.jumped = T.rounded = T.broken = FALSE;
	T.flip = flip;
	pathEnd(T, dx, dy, spacing);
}

// The strip's end at the path's last point, where the vehicle is: the first half of the corner it takes there on its way to (dx, dy).
static void pathEnd(TreadPath &T, float dx, float dy, float spacing)
{
	float ang;
	const float used = pathCorner(T, T.inX * dx + T.inY * dy, spacing, ang);
	if (used > 0.0f)
		pathArc(T, T.at, dx, dy, spacing, ang, (T.inX * dy - T.inY * dx > 0.0f) ? 1.0f : -1.0f, used, 0.0f);
	else
		pathEndRun(T, FALSE);
}

// It stands there and turns: it leaves the way it faces (n), and the corner is decided while it covers the place.
static void pathStand(TreadPath &T, const PathPoint &n, float spacing)
{
	if (!T.hasIn)
		return;
	const float dx = T.flip ? -n.ly : n.ly;
	const float dy = T.flip ? n.lx : -n.lx;
	T.broken = (T.inX * dx + T.inY * dy < PATH_COS_BREAK) ? TRUE : FALSE;
	T.rounded = !T.broken;
	if (T.broken)
		pathEndRun(T, TRUE);
	else
		pathEnd(T, dx, dy, spacing);
}

// It turns where it stands, at p: that place becomes a point of the path, its corner decided while the vehicle covers it. When the way
// there from the path's last point goes straight on, p takes that point's place: the corner gets the whole way for its arc.
static void pathTurnAt(TreadPath &T, const PathPoint &p, float spacing)
{
	const float len = pathDist(T.at, p);
	const float c = T.hasIn ? (T.inX * (p.x - T.at.x) + T.inY * (p.y - T.at.y)) / len : 0.0f;
	if (c < PATH_COS_AHEAD || len > spacing || T.edges.empty())
	{
		pathLay(T, p, spacing, TRUE);
		return;
	}
	const float tile = T.at.tile + len / spacing;
	T.at = p;
	T.at.tile = tile;
	T.pinLeft = 0.0f;
	T.inLen = pathDist(T.from, p);
	T.inX = (p.x - T.from.x) / T.inLen;
	T.inY = (p.y - T.from.y) / T.inLen;
}

// A stored edge the track gained.
static void pathAdd(TreadPath &T, const Vector3 &l, const Vector3 &r, float v, float spacing)
{
	PathPoint n = pathPoint(l, r, ++T.newest);
	const float half = 0.5f * (r - l).Length();
	if (half > T.half)
		T.half = half;		// the track's own width: an edge on a slope is narrower
	if (T.newest == 0)
		T.at = n;
	else
	{
		T.edges.resize(T.laid);
		if (T.first > T.laid)
			T.first = T.laid;
		for (Int e = T.faded; e < T.laid; ++e)
			T.edges[e].keep = pathFadeIn(T, T.edges[e]);
		T.faded = T.laid;
		const Bool travel = (fabsf(v - T.endV) > 0.5f) ? TRUE : FALSE;	// an edge laid turning copies the last one's V
		if (!travel && pathDist(n, T.last) < PATH_IN_PLACE * spacing && pathDist(T.last, T.at) >= PATH_NEAR * spacing)
		{
			pathTurnAt(T, T.last, spacing);
			T.edges.resize(T.laid);		// the end it laid there: the stand below lays its own
		}
		const float len = pathDist(T.at, n);
		if (len >= PATH_NEAR * spacing)
			pathLay(T, n, spacing, (travel || len >= PATH_KEEP * spacing) ? TRUE : FALSE);
		else
			pathStand(T, n, spacing);
	}
	T.last = n;
	T.endL = l;
	T.endR = r;
	T.endV = v;
}

// The kept path of the track whose edges these are: its newest edge is the one stored last, or a few back. guess: last frame's.
static Bool pathIs(const TreadPath &T, const Vector3 *left, const Vector3 *right, Int count, Int &gained)
{
	if (T.seen == s_frame)
		return FALSE;	// another track's, this frame
	for (gained = 0; gained < count && gained < 4; ++gained)
	{
		const Vector3 &l = left[count - 1 - gained];
		const Vector3 &r = right[count - 1 - gained];
		if (l.X == T.endL.X && l.Y == T.endL.Y && r.X == T.endR.X && r.Y == T.endR.Y)
			return TRUE;
	}
	return FALSE;
}

static TreadPath *pathFind(const Vector3 *left, const Vector3 *right, Int count, Int guess, Int &index, Int &gained)
{
	index = guess;
	if (guess >= 0 && guess < s_pathCount && pathIs(*s_paths[guess], left, right, count, gained))
		return s_paths[guess];
	for (index = 0; index < s_pathCount; ++index)
		if (pathIs(*s_paths[index], left, right, count, gained))
			return s_paths[index];
	// a new track: a path no track has used for a while, or one more
	Int oldest = -1;
	for (Int i = 0; i < s_pathCount; ++i)
		if (s_frame - s_paths[i]->seen > PATH_IDLE_FRAMES && (oldest < 0 || s_paths[i]->seen < s_paths[oldest]->seen))
			oldest = i;
	index = oldest;
	if (oldest < 0)
	{
		if (s_pathCount >= PATH_MAX_TRACKS)
			return NULL;
		index = s_pathCount++;
		s_paths[index] = new TreadPath;
	}
	TreadPath &T = *s_paths[index];
	T.edges.clear();
	T.first = T.laid = T.faded = 0;
	T.newest = -1;
	T.half = 0.01f;
	T.inUsed = T.pinLeft = 0.0f;
	T.hasIn = T.flip = T.jumped = T.rounded = T.broken = FALSE;
	gained = count;
	return &T;
}

// ---- Ronin @bugfix 10/11/2026 DX9: the pieces laid this frame, for R3DTaa's velocity pass. ----

static Vector3 s_markVerts[TAA_MARK_MAX];	// a triangle list
static Int     s_markCount = 0;

static void taaMarkQuad(const Vector3 &l0, const Vector3 &r0, const Vector3 &l1, const Vector3 &r1)
{
	if (s_markCount + 6 > TAA_MARK_MAX)
		return;
	s_markVerts[s_markCount++] = l0;
	s_markVerts[s_markCount++] = r0;
	s_markVerts[s_markCount++] = r1;
	s_markVerts[s_markCount++] = l0;
	s_markVerts[s_markCount++] = r1;
	s_markVerts[s_markCount++] = l1;
}

Bool R3DTreadMarks::hasTaaMarks(void)
{
	return (s_markCount >= 3) ? TRUE : FALSE;
}

Int R3DTreadMarks::takeTaaMarks(const Vector3 **verts)
{
	const Int n = s_markCount;
	*verts = s_markVerts;
	s_markCount = 0;
	return n;
}

// Ronin @perf 30/12/2026 DX9: one vertex pair with its own U; an empty pair breaks the strip.
static VertexFormatXYZDUV1 *putPair(VertexFormatXYZDUV1 *out, const Vector3 &l, float ul, const Vector3 &r, float ur, float v,
	UnsignedInt col)
{
	out->x = l.X; out->y = l.Y; out->z = l.Z; out->u1 = ul; out->v1 = v; out->diffuse = col; ++out;
	out->x = r.X; out->y = r.Y; out->z = r.Z; out->u1 = ur; out->v1 = v; out->diffuse = col; ++out;
	return out;
}

Int R3DTreadMarks::writeRoundedStrip(const Vector3 *left, const Vector3 *right, const float *v, const float *fade, Int count,
	float spacing, UnsignedInt diffuseRGB, VertexFormatXYZDUV1 *out, Int maxEdges)
{
	if (s_markClosed)
	{
		s_markClosed = FALSE;	// the frame's first track
		s_markCount = 0;
		s_orderCount = 0;
		++s_frame;
	}
	const Int call = s_orderCount;
	Int index = -1;
	Int gained = 0;
	TreadPath *path = pathFind(left, right, count, (call < PATH_MAX_TRACKS) ? s_order[call] : -1, index, gained);
	if (path == NULL)
		return 0;
	if (call < PATH_MAX_TRACKS)
		s_order[s_orderCount++] = index;
	TreadPath &T = *path;
	T.seen = s_frame;

	// The edges it gained: usually none, or one.
	Int markFrom = -1;
	for (Int i = count - gained; i < count; ++i)
	{
		if (markFrom < 0 || gained > 4)
			markFrom = T.laid;
		pathAdd(T, left[i], right[i], v[i], spacing);
	}

	// What has faded away is forgotten: both stored edges its fade runs between are gone.
	const Int bottom = T.newest - (count - 1);
	Int size = (Int)T.edges.size();
	while (T.first < size && T.edges[T.first].b < bottom)
		++T.first;
	if (T.first > PATH_FORGET)
	{
		T.edges.erase(T.edges.begin(), T.edges.begin() + T.first);
		T.laid = (T.laid > T.first) ? T.laid - T.first : 0;
		T.faded = (T.faded > T.first) ? T.faded - T.first : 0;
		markFrom -= (markFrom >= 0) ? T.first : 0;
		size -= T.first;
		T.first = 0;
	}

	// No room for all of it: the oldest marks go, faded where they are cut off.
	Int start = T.first;
	if (3 * (size - start) > maxEdges)
	{
		Int room = maxEdges;
		for (start = size; start > T.first; --start)
		{
			room -= (T.edges[start - 1].cut != CUT_NONE) ? 3 : 1;
			if (room < 0)
				break;
		}
	}
	const Bool thin = (start > T.first) ? TRUE : FALSE;
	VertexFormatXYZDUV1 *const first = out;
	const PathEdge *const edges = T.edges.data();
	for (Int e = start; e < size; ++e)
	{
		const PathEdge &pe = edges[e];
		if (pe.cut != CUT_NONE && e > start)
		{
			// two empty pairs: no triangle joins the two
			out = putPair(out, edges[e - 1].r, 1.0f, edges[e - 1].r, 1.0f, 0.0f, diffuseRGB);
			out = putPair(out, pe.l, 0.0f, pe.l, 0.0f, 0.0f, diffuseRGB);
		}
		const float fa = (pe.a >= bottom) ? fade[pe.a - bottom] : 0.0f;
		const float fb = (pe.b >= bottom) ? fade[pe.b - bottom] : 0.0f;
		float k = (fa + (fb - fa) * pe.f) * pe.keep;
		if (thin && e - start < PATH_THIN_EDGES)
			k *= (float)(e - start) / (float)PATH_THIN_EDGES;
		const UnsignedInt col = diffuseRGB | ((UnsignedInt)REAL_TO_INT(k * 255.0f) << 24);
		out = putPair(out, pe.l, pe.flip ? 1.0f : 0.0f, pe.r, pe.flip ? 0.0f : 1.0f, pe.v, col);
		if (markFrom >= 0 && e >= markFrom && e > start && pe.cut == CUT_NONE)
			taaMarkQuad(edges[e - 1].l, edges[e - 1].r, pe.l, pe.r);
	}
	return (Int)((out - first) / 2);
}

static void freePaths(void)
{
	for (Int i = 0; i < s_pathCount; ++i)
		delete s_paths[i];
	s_pathCount = 0;
}
