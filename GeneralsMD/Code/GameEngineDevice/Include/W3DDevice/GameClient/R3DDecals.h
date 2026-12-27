/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: pictures laid on the ground - ability rings, target and selection marks, blob shadows.
*/

// Ronin @feature 27/12/2026 DX9: their drawing, through the pass layer (docs/PassLayer_Design.md). W3DProjectedShadow lays them over the ground's
// cells into the batch here; programs GroundDecal.vso / .pso, without them nothing is drawn.
#pragma once

#include "Lib/BaseType.h"

class TextureClass;

class R3DDecals
{
public:
	enum Kind	{ KIND_MULTIPLY, KIND_ALPHA, KIND_ADDITIVE };		// a shadow; by the picture's alpha; light
	struct Vertex { float x, y, z; UnsignedInt diffuse; float u, v; };
	enum		{ MAX_VERTICES = 32768, MAX_INDICES = 65536 };

	static void acquireResources(void);
	static void releaseResources(void);

	static Vertex			*vertices(void);		// the batch, MAX_VERTICES and MAX_INDICES long: filled from its start, indices from vertex 0
	static UnsignedShort	*indices(void);
	static void draw(TextureClass *texture, Kind kind, Int vertexCount, Int triangles);
};
