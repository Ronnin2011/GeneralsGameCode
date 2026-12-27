/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the screen filters that mission scripts switch on - the black-and-white camera.
*/

// Ronin @feature 27/12/2026 DX9: laid over the finished picture, so TAA, MSAA and HDR stay on under it. W3DShaderManager's ScreenBWFilter keeps
// the mode and the fade; programs ScreenQuad.vso and ScreenGray.pso, without them its version for old cards draws.
#pragma once

#include "Lib/BaseType.h"

class R3DScreenFilters
{
public:
	static Bool acquireResources(void);		// FALSE = a program is missing
	static void releaseResources(void);		// before a device reset: the picture's copy too

	// Ronin @feature 27/12/2026 DX9: the view (pixels of the frame) towards its brightness times `tint` (r, g, b); amount 0 = as it is, 1 = all the way.
	static Bool drawGray(const float tint[3], Real amount, Int x, Int y, Int width, Int height);
};
