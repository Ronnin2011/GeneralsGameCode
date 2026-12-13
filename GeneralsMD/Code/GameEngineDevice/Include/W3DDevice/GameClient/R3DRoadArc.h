/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: a road bend laid as a circular arc - the maths alone, so it can be tested without the game.
*/

// Ronin @feature 12/12/2026 DX9: smooth road bends (docs/Terrain_HD_Work.md 2q). W3DRoadBuffer::insertArcAt lays a bend from
// R3DRoadArcBuild, W3DRoadBuffer::loadArc rebuilds it from its ends (R3DRoadArcFromEnds); docs/tools/roadarc checks both.
#pragma once

#include "WWMath/vector2.h"
#include <math.h>

struct R3DRoadArc
{
	enum { MAX_PIECES = 36 };			// a near U-turn in 5-degree steps
	enum { MADE = 0, STRAIGHT_ON, HAIRPIN, NO_ROOM, NO_ENDS };	// why there is no arc (pieces 0)
	int		pieces;						// steps along the arc; 0 = no arc: the corner stays a mitre
	int		why;
	float	radius;						// the centre line's radius used
	float	turn;						// radians
	Vector2	loc[MAX_PIECES + 1];		// the centre line: [0] on the road coming in, [pieces] on the road going out
	Vector2	left[MAX_PIECES + 1];		// the unit normal left of travel at each point (the edges: loc +- left x half width)
};

// The points of an arc round centre, from heading a0 (radians), turning by turn (side +1 = left).
inline void R3DRoadArcPoints(R3DRoadArc &arc, const Vector2 &centre, float side, float a0, float turn, float radius, int pieces)
{
	for (int k = 0; k <= pieces; ++k)
	{
		const float a = a0 + side * turn * (float)k / (float)pieces;
		const Vector2 left(-sinf(a), cosf(a));			// the heading (cos a, sin a) turned left
		arc.left[k] = left;
		arc.loc[k] = centre - left * (side * radius);
	}
	arc.pieces = pieces;
	arc.why = R3DRoadArc::MADE;
	arc.radius = radius;
	arc.turn = turn;
}

inline int R3DRoadArcSteps(float turn, float maxStep)
{
	const int pieces = (int)ceilf(turn / maxStep - 0.001f);	// 90 / 5 is 18, not 18.0000x rounded up
	return (pieces < 1) ? 1 : pieces;
}

// corner = where the two straights meet; dirIn, dirOut = their unit directions of travel; lenIn, lenOut = their lengths (an arc
// takes at most half of each: the other half is the next bend's); radius = the centre line's radius wanted, raised to keep the
// inner edge round (1.1 x half width); maxStep = the largest turn of one step, radians. Returns the steps (0 = mitre, see why).
inline int R3DRoadArcBuild(R3DRoadArc &arc, const Vector2 &corner, const Vector2 &dirIn, const Vector2 &dirOut,
	float lenIn, float lenOut, float radius, float halfWidth, float maxStep)
{
	arc.pieces = 0;
	arc.radius = 0.0f;
	arc.turn = 0.0f;
	float c = dirIn.X * dirOut.X + dirIn.Y * dirOut.Y;
	if (c > 1.0f)
		c = 1.0f;
	if (c < -1.0f)
		c = -1.0f;
	const float turn = acosf(c);
	arc.turn = turn;
	if (turn < 0.0087f)		// under half a degree: straight on
	{
		arc.why = R3DRoadArc::STRAIGHT_ON;
		return 0;
	}
	if (turn > 2.83f)		// over 162 degrees: a hairpin, mitred as 2003
	{
		arc.why = R3DRoadArc::HAIRPIN;
		return 0;
	}
	const float side = (dirIn.X * dirOut.Y - dirIn.Y * dirOut.X >= 0.0f) ? 1.0f : -1.0f;	// +1 = a left turn: the centre on the left
	const float tanHalf = tanf(turn * 0.5f);
	const float minRadius = 1.1f * halfWidth;
	if (radius < minRadius)
		radius = minRadius;
	const float room = 0.5f * ((lenIn < lenOut) ? lenIn : lenOut);
	if (radius * tanHalf > room)
		radius = room / tanHalf;
	const int pieces = R3DRoadArcSteps(turn, maxStep);
	if (radius < minRadius || pieces > R3DRoadArc::MAX_PIECES)
	{
		arc.why = R3DRoadArc::NO_ROOM;
		return 0;
	}

	const float t = radius * tanHalf;					// corner to where the arc meets each straight
	const Vector2 leftIn(-dirIn.Y, dirIn.X);
	const Vector2 start = corner - dirIn * t;
	const Vector2 end = corner + dirOut * t;
	R3DRoadArcPoints(arc, start + leftIn * (side * radius), side, atan2f(dirIn.Y, dirIn.X), turn, radius, pieces);
	arc.loc[0] = start;									// exact: the straights end on these
	arc.loc[pieces] = end;
	arc.left[0] = leftIn;
	arc.left[pieces] = Vector2(-dirOut.Y, dirOut.X);
	return pieces;
}

// The same arc again from its two ends: start with the unit normal left of travel there, end, the radius. Returns the steps.
inline int R3DRoadArcFromEnds(R3DRoadArc &arc, const Vector2 &start, const Vector2 &leftStart, const Vector2 &end, float radius,
	float maxStep)
{
	arc.pieces = 0;
	arc.why = R3DRoadArc::NO_ENDS;
	arc.radius = 0.0f;
	arc.turn = 0.0f;
	const Vector2 chord = end - start;
	const float c = chord.Length();
	if (c < 1.0e-3f || radius <= 0.0f)
		return 0;
	const float side = (chord.X * leftStart.X + chord.Y * leftStart.Y >= 0.0f) ? 1.0f : -1.0f;	// the end lies to the turn's side
	float s = c / (2.0f * radius);
	if (s > 1.0f)
		s = 1.0f;
	const float turn = 2.0f * asinf(s);
	const int pieces = R3DRoadArcSteps(turn, maxStep);
	if (pieces > R3DRoadArc::MAX_PIECES)
		return 0;
	R3DRoadArcPoints(arc, start + leftStart * (side * radius), side, atan2f(-leftStart.X, leftStart.Y), turn, radius, pieces);
	arc.loc[0] = start;
	arc.loc[pieces] = end;
	arc.left[0] = leftStart;
	return pieces;
}

// Ronin @feature 12/12/2026 DX9: a track switch built from parts (R3DRoads::buildSwitch): the branch leaves the main track on an
// arc, then runs straight on to where it clears the main track - one path of columns.
struct R3DRoadPath
{
	enum { MAX_COLUMNS = R3DRoadArc::MAX_PIECES + 1 };	// as a bend's (R3DRoads::arcHeights)
	int		columns;
	float	length;							// along the centre line, first column to last
	Vector2	loc[MAX_COLUMNS];				// the centre line
	Vector2	left[MAX_COLUMNS];				// unit, left of travel
	float	along[MAX_COLUMNS];				// each column's distance from the first
};

inline float R3DRoadDistToSegment(const Vector2 &p, const Vector2 &a, const Vector2 &b)
{
	const Vector2 ab = b - a;
	const float len2 = ab.X * ab.X + ab.Y * ab.Y;
	float t = (len2 > 1.0e-6f) ? ((p.X - a.X) * ab.X + (p.Y - a.Y) * ab.Y) / len2 : 0.0f;
	if (t < 0.0f)
		t = 0.0f;
	if (t > 1.0f)
		t = 1.0f;
	return (p - (a + ab * t)).Length();
}

// How far past end (heading dir) a branch's centre runs before it lies clearDist from both main arms' centre lines
// (corner-armA, corner-armB); maxTail at most.
inline float R3DRoadClearance(const Vector2 &end, const Vector2 &dir, const Vector2 &corner, const Vector2 &armA,
	const Vector2 &armB, float clearDist, float maxTail)
{
	for (float d = 0.0f; d < maxTail; d += 1.0f)
	{
		const Vector2 q = end + dir * d;
		if (R3DRoadDistToSegment(q, corner, armA) >= clearDist && R3DRoadDistToSegment(q, corner, armB) >= clearDist)
			return d;
	}
	return (maxTail > 0.0f) ? maxTail : 0.0f;
}

// The branch again from its ends: start and end, each with the unit left of travel there; the arc's radius. The arc (steps
// of maxStep or less), then straight to end (steps of tailStep or less). Returns the columns (0 = none).
inline int R3DRoadSwitchPath(R3DRoadPath &path, const Vector2 &start, const Vector2 &leftStart, const Vector2 &end,
	const Vector2 &leftEnd, float radius, float maxStep, float tailStep)
{
	path.columns = 0;
	path.length = 0.0f;
	const Vector2 dirIn(leftStart.Y, -leftStart.X);		// left = (-dir.y, dir.x)
	const Vector2 dirOut(leftEnd.Y, -leftEnd.X);
	float c = dirIn.X * dirOut.X + dirIn.Y * dirOut.Y;
	if (c > 1.0f)
		c = 1.0f;
	if (c < -1.0f)
		c = -1.0f;
	const float turn = acosf(c);
	int k = 1;
	path.loc[0] = start;
	path.left[0] = leftStart;
	path.along[0] = 0.0f;
	if (turn >= 0.0087f && radius > 0.0f)
	{
		const float side = (dirIn.X * dirOut.Y - dirIn.Y * dirOut.X >= 0.0f) ? 1.0f : -1.0f;
		const int pieces = R3DRoadArcSteps(turn, maxStep);
		if (pieces + 1 >= R3DRoadPath::MAX_COLUMNS)
			return 0;
		R3DRoadArc arc;
		R3DRoadArcPoints(arc, start + leftStart * (side * radius), side, atan2f(dirIn.Y, dirIn.X), turn, radius, pieces);
		for (k = 1; k <= pieces; ++k)
		{
			path.loc[k] = arc.loc[k];
			path.left[k] = arc.left[k];
			path.along[k] = radius * turn * (float)k / (float)pieces;
		}
		path.left[pieces] = leftEnd;
		k = pieces + 1;
	}
	const Vector2 arcEnd = path.loc[k - 1];
	const float tail = (end.X - arcEnd.X) * dirOut.X + (end.Y - arcEnd.Y) * dirOut.Y;
	if (tail > 0.01f)
	{
		int steps = (int)ceilf(tail / tailStep - 0.001f);
		if (steps < 1)
			steps = 1;
		if (k + steps > R3DRoadPath::MAX_COLUMNS)
			steps = R3DRoadPath::MAX_COLUMNS - k;
		const float along0 = path.along[k - 1];
		for (int s = 1; s <= steps; ++s, ++k)
		{
			path.loc[k] = arcEnd + dirOut * (tail * (float)s / (float)steps);
			path.left[k] = leftEnd;
			path.along[k] = along0 + tail * (float)s / (float)steps;
		}
	}
	path.loc[k - 1] = end;									// exact: the branch's straight starts on it
	path.columns = k;
	path.length = path.along[k - 1];
	return (k >= 2) ? k : 0;
}

// Ronin @feature 12/12/2026 DX9: a merging road's branch against the main road. The main road: two arms from corner - its
// normals nFrom (the arm the branch leaves) and nTo (the other, running dirTo away from the corner), both toward the branch.
// A point's offset from the main road's centre line, toward the branch:
inline float R3DRoadOffMain(const Vector2 &p, const Vector2 &corner, const Vector2 &nFrom, const Vector2 &dirTo, const Vector2 &nTo)
{
	const Vector2 r = p - corner;
	return (r.X * dirTo.X + r.Y * dirTo.Y >= 0.0f) ? r.X * nTo.X + r.Y * nTo.Y : r.X * nFrom.X + r.Y * nFrom.Y;
}

// Where one edge of the branch (outer = the one further off the main road, else the nearer) first reaches offset: point =
// that spot on the edge. Returns the column it is reached by (0 = never: point = that edge at the path's end). The mouth:
// the outer edge past the main road's edge; the gore: the inner edge reaching it.
inline int R3DRoadEdgeCrossing(const R3DRoadPath &path, float halfWidth, const Vector2 &corner, const Vector2 &nFrom,
	const Vector2 &dirTo, const Vector2 &nTo, bool outer, float offset, Vector2 &point)
{
	float prev = 0.0f;
	Vector2 prevEdge(0.0f, 0.0f);
	for (int k = 0; k < path.columns; ++k)
	{
		const Vector2 e1 = path.loc[k] + path.left[k] * halfWidth;
		const Vector2 e2 = path.loc[k] - path.left[k] * halfWidth;
		const float d1 = R3DRoadOffMain(e1, corner, nFrom, dirTo, nTo);
		const float d2 = R3DRoadOffMain(e2, corner, nFrom, dirTo, nTo);
		const bool first = outer ? (d1 >= d2) : (d1 < d2);
		const float d = first ? d1 : d2;
		const Vector2 edge = first ? e1 : e2;
		if (k > 0 && d >= offset && prev < offset)
		{
			point = prevEdge + (edge - prevEdge) * ((offset - prev) / (d - prev));
			return k;
		}
		prev = d;
		prevEdge = edge;
	}
	point = prevEdge;
	return 0;
}

// Ronin @feature 12/12/2026 DX9: z = evenly spaced column heights (the ground's highest under each), ironed as 2003's straights
// (loadFloat4PtSection): a column goes if the line over it runs above it by under maxError; never under; the ends stay.
inline void R3DRoadArcHeights(float *z, int count, float maxError)
{
	int a = 0;											// the last column kept
	for (int c = 1; c < count; ++c)
	{
		bool drop = (c < count - 1);					// the last column always stays
		for (int m = a + 1; m <= c && drop; ++m)		// every column between a and c+1 under the line from a to c+1
		{
			const float line = z[a] + (z[c + 1] - z[a]) * (float)(m - a) / (float)(c + 1 - a);
			drop = (line >= z[m] && line < z[m] + maxError);
		}
		if (drop)
			continue;
		for (int m = a + 1; m < c; ++m)					// keep c: those between a and c onto the line from a to c
			z[m] = z[a] + (z[c] - z[a]) * (float)(m - a) / (float)(c - a);
		a = c;
	}
}
