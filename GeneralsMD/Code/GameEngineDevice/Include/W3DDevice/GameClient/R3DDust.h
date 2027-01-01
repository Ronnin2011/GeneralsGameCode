/*
**	Command & Conquer Generals Zero Hour(tm)
**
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

// FILE: R3DDust.h
// Author: Ronin, January 2027

// Ronin @feature 01/01/2027 DX9: the dust under a landing helicopter (docs/Effects_Work.md). Where the game puts a HelixRotorWashRing, rings of dust
// run outward over the ground instead of its flat picture. Programs RotorDust.vso and .pso, picture EXRotorDust.tga.
#pragma once

#include "Lib/BaseType.h"

class ParticleSystem;
class CameraClass;

class R3DDust
{
public:
	// TRUE = the dust stands in for this system: do not draw it. FALSE for any other system, and where the dust cannot be drawn.
	static Bool takes(ParticleSystem *sys);
	static void draw(const CameraClass &camera);	// once a frame, before the game's particles
	static Bool wantsDepth(void);					// dust in the last frames: it needs the scene's depth, whatever else is switched off
	static void shutdown(void);
};
