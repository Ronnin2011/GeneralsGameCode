/*
**	Command & Conquer Generals Zero Hour(tm)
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

// FILE: R3DSprites.h
// Author: Ronin, January 2027
// Desc: The particles that face the camera, on their way to the sorting pool, and the order the pool draws in. Such a particle is kept as one
//       small record, is sorted as one thing and becomes its four corners once, straight in the vertex buffer.

#pragma once

#include "WWMath/rect.h"
#include "shader.h"

class TextureClass;
struct VertexFormatXYZNDUV2;

struct R3DSprite
{
	float		x, y, z;	// view space
	float		size;
	unsigned	colour;		// ARGB
	unsigned	place;		// its cell on the texture's page << 8 | its turn in 256 steps
};

class R3DSprites
{
public:
	// The blends the pool sorts. The others (solid, alpha tested) draw at once, through PointGroupClass.
	static bool sorts(const ShaderClass &shader);

	// Room for some sprites of one texture and blend: fill them from the returned pointer on, and say how many with close(). `place` is the
	// cell's part of R3DSprite::place.
	static R3DSprite *open(TextureClass *texture, const ShaderClass &shader, const RectClass &cell, unsigned room, unsigned &place);
	static void close(unsigned count);

	static void submit();	// everything since the last call goes into the sorting pool
	static void clear();	// the pool has drawn them
};

struct ShortVectorIStruct
{
	unsigned short i;
	unsigned short j;
	unsigned short k;
};

struct TempIndexStruct
{
	ShortVectorIStruct tri;
	unsigned short idx;	// its node
	float z;
};

// One flush of the sorting pool, farthest first: filled node by node, sorted, and read back as triangles and as runs of one node.
class R3DPoolOrder
{
public:
	struct Run { unsigned node; unsigned end; };	// end: the triangle after its last one

	static void begin(unsigned triangles);
	static void addTriangles(unsigned node, const TempIndexStruct *triangles, unsigned count, bool whole);	// whole: together, at their mean depth
	// Some of R3DSprites' particles: writes their corners, the first of them number `vertex` in the buffer.
	static void addSprites(unsigned node, unsigned group, unsigned first, unsigned count, VertexFormatXYZNDUV2 *corners, unsigned vertex);

	static void sort();									// equal depths stay in the order they came
	static void regroup(const bool *additive);			// neighbours that all add their colour: one node after the other
	static const ShortVectorIStruct *triangles();		// in the final order; finds the runs as well
	static const Run *runs();
};
