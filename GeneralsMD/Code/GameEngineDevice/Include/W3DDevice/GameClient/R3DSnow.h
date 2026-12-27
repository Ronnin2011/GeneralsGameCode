/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the flakes of snow and the drops of rain, on the pass layer.
*/

// Ronin @feature 27/12/2026 DX9: a flake is a small quad, as large on the screen as the point sprite of 2003 was (D3D12 has none). W3DSnow.cpp
// places them; programs Snow.vso and ScreenCopy.pso, without them it draws the quads it keeps for old cards.
#pragma once

#include "Lib/BaseType.h"

class TextureClass;
class Vector3;

class R3DSnow
{
public:
	enum { MAX_FLAKES = 2048 };				// in one draw

	static Bool acquireResources(void);		// FALSE = a program is missing: not looked for again before a releaseResources
	static void releaseResources(void);		// before a device reset
	static Bool ready(void);

	// Ronin @feature 27/12/2026 DX9: begin, then open / draw as often as needed, then end. Sizes are Weather.ini's: a flake is `size` x the view's
	// height / its distance in pixels, between the two limits. open: room for `count` places in the world, NULL = none.
	static Bool begin(TextureClass *texture, Real size, Real minPixels, Real maxPixels);
	static Vector3 *open(Int count);
	static void draw(void);					// what open gave, filled
	static void end(void);
};
