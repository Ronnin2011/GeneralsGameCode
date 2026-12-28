/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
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

// Ronin @feature 28/12/2026 DX12: the Direct3D 12 renderer. It builds on the D3D9 one, which keeps the 2003 state
// (shader, material, lights, transforms) without a device; this class takes over each call that touches the card.

#pragma once

#include "WW3D2/RenderBackend.h"

#if defined(GGC_HAS_D3D12)

class R3DBackend12 final : public DX8RenderBackend
{
public:
	bool Init(void * window, bool lite) override;
};

// Ronin @diagnostic 28/12/2026 DX12: the card it found, or why there is none; for the session log
const char * Renderer_D3D12_Status();

#endif
