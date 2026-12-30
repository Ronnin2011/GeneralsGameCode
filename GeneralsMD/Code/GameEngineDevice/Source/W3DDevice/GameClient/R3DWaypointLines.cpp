/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: waypoint ribbons - the waypoint, rally point and enemy-path lines as flat bands on the ground.
*/

// Ronin @feature 09/11/2026 DX9: waypoint ribbons (docs/Waypoints_Work.md). See R3DWaypointLines.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WWMath/vector3.h"
#include "WW3D2/shader.h"
#include "GameLogic/TerrainLogic.h"
#include "W3DDevice/GameClient/R3DShadowMapState.h"
#include "W3DDevice/GameClient/R3DWaypointLines.h"
#include <math.h>
#include "W3DDevice/GameClient/R3DPass.h"			// Ronin @feature 23/12/2026 DX9: drawn through the pass layer

static R3DPass::Program			*s_prog = NULL;
// Ronin @feature 23/12/2026 DX9: its programs' constants by name (WaypointRibbon_vs / _ps).
static R3DPass::Uniform			*s_uViewProj = NULL;
static R3DPass::Uniform			*s_uFlow = NULL;
static R3DPass::Uniform			*s_uShape = NULL;
static R3DPass::Uniform			*s_uRing = NULL;
static Bool						s_triedShaders = FALSE;
static const float				WIDTH = 5.0f;	// the band's width, world units
static const float				ALPHA = 1.0f;	// overall opacity of everything it draws
static const float				RINGS = 0.35f;	// the rings' opacity; 0 = none (G2 has none)
static const float				FLOW  = 24.0f;	// the arrows' speed towards the destination, units/s; 0 = still

static const float LIFT      = 0.8f;	// over the ground: depth-tested against it without fighting it
static const float STEP      = 6.0f;	// the ground is sampled this often along a segment (its cells are 10)
static const float RAISED    = 4.0f;	// a node this far over the ground is on a bridge: the band keeps its height
static const float RING      = 4.5f;	// a waypoint's ring; the destination's the same (09/11: subtle, no bigger end)

// What drawWaypoints handed over this frame.
enum { MAX_PATHS = 256, MAX_POINTS = 4096, MAX_SAMPLES = 1024, MAX_RINGS = 512 };
struct GatheredPath { Int first; Int count; Int style; };
static GatheredPath	s_paths[MAX_PATHS];
static Vector3		s_points[MAX_POINTS];
static Int			s_pathCount  = 0;
static Int			s_pointCount = 0;

// t: x across the band -1..1 (a ring: -1..1 across its square), y the distance along the path, z the path's length,
// w 1 on a ring.
struct RibbonVertex { float x, y, z; UnsignedInt color; float tx, ty, tz, tw; };
static const R3DPass::LayoutElement RIBBON_LAYOUT[] = { { 0, 0, R3DPass::ELEMENT_FLOAT3, R3DPass::USAGE_POSITION, 0 },
	{ 0, 12, R3DPass::ELEMENT_COLOR, R3DPass::USAGE_COLOR, 0 }, { 0, 16, R3DPass::ELEMENT_FLOAT4, R3DPass::USAGE_TEXCOORD, 0 } };
static RibbonVertex	s_strip[2 * MAX_SAMPLES];
static RibbonVertex	s_ringVerts[MAX_RINGS * 24];

// The path being built: its nodes without repeats, and which stand on a bridge.
static Vector3		s_node[MAX_POINTS];
static Bool			s_nodeRaised[MAX_POINTS];
static Int			s_nodeCount = 0;

// Over the ground, under what stands on it: depth tested, never written; colour only, not alpha.
static const R3DPass::State RIBBON_STATE = {
	TRUE, R3DPass::BLEND_SRC_ALPHA, R3DPass::BLEND_INV_SRC_ALPHA,
	TRUE, FALSE, R3DPass::CMP_LESS_EQUAL, 0.0f, 0.0f, R3DPass::CULL_NONE, R3DPass::WRITE_RGB };

static void ensureShaders(void)
{
	if (s_triedShaders)
		return;
	s_triedShaders = TRUE;
	s_prog = R3DPass::loadProgram("shaders\\WaypointRibbon.vso", "shaders\\WaypointRibbon.pso", RIBBON_LAYOUT);
	s_uViewProj = R3DPass::createUniform("g_ViewProj", R3DPass::UNIFORM_MAT4, 1);
	s_uFlow     = R3DPass::createUniform("g_flow", R3DPass::UNIFORM_VEC4, 1);
	s_uShape    = R3DPass::createUniform("g_shape", R3DPass::UNIFORM_VEC4, 1);
	s_uRing     = R3DPass::createUniform("g_ring", R3DPass::UNIFORM_VEC4, 1);
}

// The frame's own pass: not the water's mirror, not the sun's depth map.
static Bool mainPass(void)
{
	return (!ShaderClass::Is_Backface_Culling_Inverted() && !TheTerrainShadowPass.inDepthPass) ? TRUE : FALSE;
}

static float groundAt(float x, float y)
{
	return (TheTerrainLogic != NULL) ? TheTerrainLogic->getGroundHeight(x, y) : 0.0f;
}

static UnsignedInt styleColor(Int style)
{
	return (style == R3DWaypointLines::STYLE_ENEMY) ? 0xFFFF8C1A : 0xFF40D8FF;
}

// Seconds for the arrows and the rings' pulse, on the real clock (they move while the game is paused, as a cursor does).
// Wrapped at 10 minutes so a float keeps its precision.
static float secondsNow(void)
{
	static LARGE_INTEGER freq = {}, start = {};
	LARGE_INTEGER now;
	if (freq.QuadPart == 0)
	{
		QueryPerformanceFrequency(&freq);
		QueryPerformanceCounter(&start);
	}
	QueryPerformanceCounter(&now);
	return (float)fmod((double)(now.QuadPart - start.QuadPart) / (double)freq.QuadPart, 600.0);
}

static void putVertex(RibbonVertex &o, float x, float y, float z, UnsignedInt color, float tx, float ty, float tz, float tw)
{
	o.x = x; o.y = y; o.z = z; o.color = color;
	o.tx = tx; o.ty = ty; o.tz = tz; o.tw = tw;
}

// The band: every STEP units along each segment a pair of vertices across it, each at the ground's height under it (a
// segment between two bridge nodes keeps their height). Corners are mitred so the edges stay straight. Leaves the
// path's nodes in s_node for the rings; returns the vertices written to s_strip.
static Int buildStrip(const Vector3 *p, Int count, UnsignedInt color, float halfWidth)
{
	s_nodeCount = 0;
	for (Int i = 0; i < count && s_nodeCount < MAX_SAMPLES / 2; ++i)
	{
		if (s_nodeCount > 0)
		{
			const float dx = p[i].X - s_node[s_nodeCount - 1].X;
			const float dy = p[i].Y - s_node[s_nodeCount - 1].Y;
			if (dx * dx + dy * dy < 0.01f)
				continue;		// a repeat has no direction
		}
		s_nodeRaised[s_nodeCount] = (p[i].Z > groundAt(p[i].X, p[i].Y) + RAISED) ? TRUE : FALSE;
		s_node[s_nodeCount++] = p[i];
	}
	const Int n = s_nodeCount;
	if (n < 2)
		return 0;

	static float segNX[MAX_SAMPLES], segNY[MAX_SAMPLES], segLen[MAX_SAMPLES];
	float total = 0.0f;
	Int samples = 1;
	for (Int k = 0; k + 1 < n; ++k)
	{
		const float dx = s_node[k + 1].X - s_node[k].X;
		const float dy = s_node[k + 1].Y - s_node[k].Y;
		const float len = sqrtf(dx * dx + dy * dy);
		segLen[k] = len;
		segNX[k]  = -dy / len;		// the band's sideways, left to right
		segNY[k]  = dx / len;
		total    += len;
		samples  += (Int)ceilf(len / STEP);
	}
	const float step = (samples > MAX_SAMPLES) ? STEP * (float)samples / (float)(MAX_SAMPLES - n) : STEP;	// a long path: coarser

	Int v = 0;
	float along = 0.0f;
	for (Int k = 0; k + 1 < n; ++k)
	{
		Int pieces = (Int)ceilf(segLen[k] / step);
		if (pieces < 1)
			pieces = 1;
		const Bool bridge = (s_nodeRaised[k] && s_nodeRaised[k + 1]) ? TRUE : FALSE;
		const Int last = (k + 2 == n) ? pieces : pieces - 1;	// the next segment writes the corner they share
		for (Int j = 0; j <= last && v + 2 <= 2 * MAX_SAMPLES; ++j)
		{
			const float t  = (float)j / (float)pieces;
			const float cx = s_node[k].X + (s_node[k + 1].X - s_node[k].X) * t;
			const float cy = s_node[k].Y + (s_node[k + 1].Y - s_node[k].Y) * t;
			float nx = segNX[k];
			float ny = segNY[k];
			if (j == 0 && k > 0)
			{
				float mx = segNX[k - 1] + segNX[k];
				float my = segNY[k - 1] + segNY[k];
				const float ml = sqrtf(mx * mx + my * my);
				if (ml > 0.05f)		// a reversal has no mitre: the band turns on the spot, under its ring
				{
					mx /= ml;
					my /= ml;
					const float c = mx * segNX[k] + my * segNY[k];	// the cosine of half the turn
					const float scale = 1.0f / ((c > 0.5f) ? c : 0.5f);	// at most twice as wide, past 120 degrees
					nx = mx * scale;
					ny = my * scale;
				}
			}
			const float ox = nx * halfWidth;
			const float oy = ny * halfWidth;
			float zl, zr;
			if (bridge)
				zl = zr = s_node[k].Z + (s_node[k + 1].Z - s_node[k].Z) * t + LIFT;
			else
			{
				zl = groundAt(cx - ox, cy - oy) + LIFT;
				zr = groundAt(cx + ox, cy + oy) + LIFT;
			}
			const float at = along + segLen[k] * t;
			putVertex(s_strip[v++], cx - ox, cy - oy, zl, color, -1.0f, at, total, 0.0f);
			putVertex(s_strip[v++], cx + ox, cy + oy, zr, color,  1.0f, at, total, 0.0f);
		}
		along += segLen[k];
	}
	return v;
}

// A ring flat on the ground: a 3 x 3 grid, each vertex at the ground's height (a ring is wider than the ground is flat).
static void buildRing(RibbonVertex *out, const Vector3 &c, float radius, UnsignedInt color, Bool raised)
{
	RibbonVertex g[9];
	for (Int gy = 0; gy < 3; ++gy)
	{
		for (Int gx = 0; gx < 3; ++gx)
		{
			const float a = (float)gx - 1.0f;
			const float b = (float)gy - 1.0f;
			const float x = c.X + a * radius;
			const float y = c.Y + b * radius;
			const float z = (raised ? c.Z : groundAt(x, y)) + LIFT + 0.05f;	// over the band
			putVertex(g[gy * 3 + gx], x, y, z, color, a, b, 0.0f, 1.0f);
		}
	}
	static const Int idx[24] = { 0, 1, 4,  0, 4, 3,  1, 2, 5,  1, 5, 4,  3, 4, 7,  3, 7, 6,  4, 5, 8,  4, 8, 7 };
	for (Int i = 0; i < 24; ++i)
		out[i] = g[idx[i]];
}

void R3DWaypointLines::beginGather(void)
{
	if (!mainPass())
		return;
	s_pathCount  = 0;
	s_pointCount = 0;
}

void R3DWaypointLines::addPath(const Vector3 *points, Int count, Int style)
{
	if (!mainPass() || points == NULL || count < 2 || s_pathCount >= MAX_PATHS || s_pointCount + count > MAX_POINTS)
		return;
	GatheredPath &gp = s_paths[s_pathCount++];
	gp.first = s_pointCount;
	gp.count = count;
	gp.style = style;
	for (Int i = 0; i < count; ++i)
		s_points[s_pointCount++] = points[i];
}

static void drawPaths(Int pathCount)
{
	Int rings = 0;
	for (Int i = 0; i < pathCount; ++i)
	{
		const GatheredPath &gp = s_paths[i];
		const UnsignedInt color = styleColor(gp.style);
		const Int verts = buildStrip(&s_points[gp.first], gp.count, color, 0.5f * WIDTH);
		if (verts < 4)
			continue;
		R3DPass::drawUP(R3DPass::PRIM_TRIANGLE_STRIP, verts - 2, s_strip, sizeof(RibbonVertex));
		// a waypoint path rings every node past the unit; a rally line only its end
		const Int firstRing = (gp.style == R3DWaypointLines::STYLE_RALLY) ? s_nodeCount - 1 : 1;
		for (Int k = firstRing; k < s_nodeCount && rings < MAX_RINGS && RINGS > 0.0f; ++k)
		{
			buildRing(&s_ringVerts[rings * 24], s_node[k], RING, color, s_nodeRaised[k]);
			++rings;
		}
	}
	if (rings > 0)
		R3DPass::drawUP(R3DPass::PRIM_TRIANGLE_LIST, rings * 8, s_ringVerts, sizeof(RibbonVertex));
}

void R3DWaypointLines::drawGathered(void)
{
	const Int pathCount = s_pathCount;
	s_pathCount = 0;		// used up: a frame that gathers nothing draws nothing
	if (pathCount == 0 || !R3DPass::ready() || R3DPass::secondTargetBound())
		return;				// a second target bound: not the frame's own pass
	ensureShaders();
	if (s_prog == NULL)
		return;

	float vpT[16];
	R3DPass::viewProjection(vpT);		// the camera the scene was just drawn with, TAA's jitter in it
	const float flow[4]  = { secondsNow(), FLOW, 16.0f, ALPHA };	// time, arrows' speed and spacing, overall alpha
	const float shape[4] = { 0.22f, 0.65f, 24.0f, 10.0f };			// fill, rims, the end's glow and the start's fade (units)
	const float ring[4]  = { RINGS, 0.0f, 0.0f, 0.0f };

	if (!R3DPass::begin())
		return;
	R3DPass::setProgram(s_prog);
	R3DPass::setUniform(s_uViewProj, vpT, 1);
	R3DPass::setUniform(s_uFlow, flow, 1);
	R3DPass::setUniform(s_uShape, shape, 1);
	R3DPass::setUniform(s_uRing, ring, 1);
	R3DPass::setState(RIBBON_STATE);
	drawPaths(pathCount);
	R3DPass::end();
}

void R3DWaypointLines::shutdown(void)
{
	R3DPass::freeProgram(s_prog);
	s_triedShaders = FALSE;
}

// FALSE only once its shaders failed to load: drawWaypoints then draws 2003's lines and pucks.
Bool R3DWaypointLines::getEnabled(void)
{
	return (!s_triedShaders || s_prog != NULL) ? TRUE : FALSE;
}
