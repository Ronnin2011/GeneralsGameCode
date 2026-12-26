/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the ground's textures and the sun's shade on it, drawn through the pass layer.
*/

// Ronin @feature 25/12/2026 DX9: the ground's two passes: its textures (terrainpermaterial_ps) and the sun's shade over them
// (TerrainShadow_ps). HeightMapRenderObjClass keeps the tiles and says which to draw.
#pragma once

#include "Lib/BaseType.h"

class DX8VertexBufferClass;
class DX8IndexBufferClass;
class TextureClass;
class Vector3;
class WorldHeightMap;

namespace R3DTerrain
{
	// One tile: its vertices (VERTEX_FORMAT) and the materials round its cells (WorldHeightMap::getSplatCellMaskForCell).
	struct Tile
	{
		DX8VertexBufferClass	*vertices;
		UnsignedInt64			materials;		// drawShade does not read them
	};
	// The tiles to draw; all have the same triangles.
	struct Tiles
	{
		const Tile				*list;
		Int						count;
		DX8IndexBufferClass		*indices;
		Int						vertexCount;	// of one tile
		Int						triangleCount;
	};
	struct Textures
	{
		TextureClass			*atlas;			// the ground's textures while they fit one page; further pages are the map's
		TextureClass			*clouds;		// NULL = none
		TextureClass			*lightMap;		// NULL = none
	};

	Bool splatReady(void);		// both load their shaders the first time; FALSE = missing
	Bool shadeReady(void);

	// The textures, solid. In a depth-only render (the sun's maps, the view's prepass) the depth alone.
	void drawSplat(WorldHeightMap *map, const Textures &textures, const Tiles &tiles, const Vector3 &eye);
	// The sun's shade, multiplied into the frame. No tiles: this frame's record of it is still made, all lit.
	void drawShade(const Tiles &tiles);
	void shutdown(void);		// frees the shaders, while the device exists
}
