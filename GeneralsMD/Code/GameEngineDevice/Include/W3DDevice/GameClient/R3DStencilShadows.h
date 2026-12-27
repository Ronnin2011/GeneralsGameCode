/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the stencil shadows - the shadows of units and buildings while the sun's shadow map is off.
*/

// Ronin @feature 27/12/2026 DX9: the stencil shadows' draws, through the pass layer (docs/PassLayer_Design.md). W3DVolumetricShadow
// works out each volume, the space an object keeps in the dark; these count it into the stencil and darken what stays in one.
#pragma once

#include "Lib/BaseType.h"

class Matrix3D;
class Vector3;
class DX8VertexBufferClass;
class DX8IndexBufferClass;

namespace R3DStencilShadows
{
	void	acquireResources(void);
	void	releaseResources(void);		// before a device reset

	// Ronin @feature 27/12/2026 DX9: the volumes, in any order. occluderBits: the stencil bits that mark units behind buildings,
	// kept as they are. FALSE = nothing to draw with: no volumes, no endVolumes().
	Bool	beginVolumes(UnsignedInt occluderBits);
	void	drawVolume(const Matrix3D &world, DX8VertexBufferClass *vertices, Int firstVertex, Int vertexCount,
				DX8IndexBufferClass *indices, Int firstIndex, Int triangles);		// one kept in the stock buffers
	void	drawVolume(const Matrix3D &world, const Vector3 *vertices, Int vertexCount, const UnsignedShort *indices, Int triangles);
	void	endVolumes(void);

	// Ronin @feature 27/12/2026 DX9: every pixel still inside a volume takes the shadow's colour (ARGB), multiplied into the picture.
	void	darken(UnsignedInt occluderBits, UnsignedInt color);

	// Ronin @feature 27/12/2026 DX9: the units behind buildings (W3DScene marks them in the stencil): a player's colour (ARGB, laid on
	// by its alpha) over every pixel whose bits are exactly these.
	void	colorHidden(UnsignedInt stencilBits, UnsignedInt color);

	// Ronin @feature 27/12/2026 DX9: with many players' bits in use, too few are left to count shadows: every hidden unit's pixel down
	// to the top bit alone, all others to 0.
	void	packHidden(UnsignedInt occluderBits);
}
