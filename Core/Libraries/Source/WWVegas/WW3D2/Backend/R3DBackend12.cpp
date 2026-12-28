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

#include "WW3D2/Backend/R3DBackend12.h"

#if defined(GGC_HAS_D3D12)

#include "R3DDevice12.h"

static R3DBackend12 Instance;
static char Status[192] = "not asked";

const char * Renderer_D3D12_Status()
{
	return Status;
}

RenderBackend * Renderer_D3D12_Backend()
{
	return &Instance;
}

bool Renderer_D3D12_Preflight()
{
	return R3DDevice12::findCard(Status, sizeof(Status));
}

// Ronin @feature 28/12/2026 DX12: it does not draw yet, so it says no and the session runs D3D9Ex
bool R3DBackend12::Init(void *, bool)
{
	return false;
}

#endif
