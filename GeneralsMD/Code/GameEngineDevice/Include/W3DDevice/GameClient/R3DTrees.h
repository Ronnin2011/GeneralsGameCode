/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the map's trees, drawn through the pass layer.
*/

// Ronin @feature 25/12/2026 DX9: the trees' own draw (Trees_vs / Trees_ps). W3DTreeBuffer keeps the trees, their sway and
// their buffers; this draws them: in the main view, in the sun's shadow maps and in the water mirror.
#pragma once

#include "Lib/BaseType.h"

class DX8VertexBufferClass;
class DX8IndexBufferClass;
class TextureClass;
class Vector3;

class R3DTrees
{
public:
	enum { SWAY_TYPES = 10 };		// the sway table in Trees_vs.hlsl, after its entry for no sway

	// The buffers up to the first empty one, drawn as triangle lists. clouds: NULL = the map has none.
	static void draw(TextureClass *atlas, TextureClass *clouds, const Vector3 *sway, Int swayTypes, DX8VertexBufferClass *const *vertices,
					 DX8IndexBufferClass *const *indices, const Int *vertexCounts, const Int *indexCounts, Int buffers);
	static void shutdown(void);		// frees the shaders while the device exists; the next draw loads them again
};
