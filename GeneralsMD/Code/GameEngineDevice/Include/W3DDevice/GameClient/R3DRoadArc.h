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
