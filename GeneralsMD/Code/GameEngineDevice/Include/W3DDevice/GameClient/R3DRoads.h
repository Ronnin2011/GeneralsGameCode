/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the roads' own shader - the road textures, and their relief maps lit by the sun.
*/

// Ronin @feature 12/12/2026 DX9: roads on a shader (docs/Terrain_HD_Work.md 2q). W3DRoadBuffer::drawRoads calls begin, a draw
// per road type, end (Road_vs/_ps: what the 2003 passes drew, plus <texture>_NRM lit as the terrain's bumps).
#pragma once

#include "Lib/BaseType.h"

class DX8VertexBufferClass;
class DX8IndexBufferClass;
class TextureClass;

class R3DRoads
{
public:
	// TRUE when the shader draws the roads this frame (loaded, switched on); FALSE = the 2003 passes draw them.
	static Bool begin(TextureClass *clouds, TextureClass *lightMap);
	// One road type, after its RoadType::applyTexture: its texture names its relief map (<name>_NRM, Art/Textures).
	static void draw(TextureClass *roadTexture, DX8VertexBufferClass *vb, DX8IndexBufferClass *ib, Int numVertices, Int numIndices);
	static void end(void);			// the device's states back; the wrapper re-applies its own
	static void shutdown(void);		// frees the shaders and the relief maps while the device exists

	static void setEnabled(Bool on);	// the panel's `roads on|off`: off = the 2003 passes (not saved)
	static Bool isEnabled(void);
	static Bool isLoaded(void);			// both shaders created
	static Int reliefCount(void);		// road textures looked up so far, and
	static const char *reliefName(Int i, Bool *found, Int *verts, Int *indices);	// each one's name, relief map, last draw's size
};
