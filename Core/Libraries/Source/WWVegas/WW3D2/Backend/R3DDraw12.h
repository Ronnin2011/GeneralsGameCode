/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 The Generals Online Team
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

// FILE: R3DDraw12.h
// Author: Ronin, December 2026

// Ronin @feature 28/12/2026 DX12: a Direct3D 9 draw on Direct3D 12: the state it is drawn with becomes a pipeline, and what changed since the
// last draw is bound again. Draws without shaders go through Fixed12.hlsl.

#pragma once

#include "R3DCalls12.h"

namespace R3DDraw12
{
	struct Call
	{
		D3DPRIMITIVETYPE	type;
		UINT				primitives;
		bool				indexed;
		INT					base;			// added to each index; the first vertex where there are none
		UINT				first;			// index
		const void			*vertices;		// from memory (the UP draws), else nullptr
		UINT				vertexCount;
		UINT				stride;
		const void			*indices;
		D3DFORMAT			indexFormat;
	};

	bool	start();
	void	stop();							// a lost device, too
	void	draw(R3DState12 &state, const Call &call);

	// the ps.1.1 files in the game's archives, by the number of their code; nullptr = none of them
	const R3DCode12	*stockShader(unsigned long long number);

	struct Totals
	{
		unsigned	draws, skipped;			// skipped = no Direct3D 12 shader stands for the one it wants
		unsigned	pipelines, samplers;
		double		pipelineTime;			// ms spent making them
	};
	const Totals	&totals();
}
