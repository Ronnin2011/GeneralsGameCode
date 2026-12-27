/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the heat shimmer - quads that bend the picture behind them (the Microwave Tank, the GPS scrambler).
*/

// Ronin @feature 27/12/2026 DX9: the shimmer's drawing, through the pass layer. W3DSmudge places the quads; programs distortion_vs.vso and
// distortion.pso, without them there is no shimmer.
#pragma once

#include "Lib/BaseType.h"
#include "GameClient/Smudge.h"

class R3DHeat
{
public:
	static void acquireResources(void);		// the programs and the noise
	static void releaseResources(void);		// before a device reset: the picture's copy too

	// The `count` smudges marked to be drawn. Their corners are in the camera's space, their uv on the frame; clamp = the view's last uv on it.
	static void draw(const SmudgeSetDeque &sets, Int count, Real clampU, Real clampV);
};
