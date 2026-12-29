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

#include "R3DCalls12.h"
#include "R3DDevice12.h"
#include "WW3D2/dx8wrapper.h"

static R3DBackend12 Instance;
static char Status[192] = "not asked";
static bool Picked = false;		// and it did not fail to start

static void log(const char *text)
{
#if defined(GENONLINE)
	DX8Wrapper::GenOnline_Log("%s", text);
#else
	WWDEBUG_SAY(("%s", text));
#endif
}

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

bool R3DBackend12::Init(void * window, bool lite)
{
	Picked = true;
	return DX8RenderBackend::Init(window, lite);
}

// Ronin @diagnostic 28/12/2026 DX12: "-d3d12check" on the command line runs it with Direct3D's error checker, which is slow
bool Renderer_D3D12_Make_Device(IDirect3D9 *direct3d, unsigned adapter, HWND window, unsigned long flags, D3DPRESENT_PARAMETERS *present, IDirect3DDevice9 **device)
{
	if (!Picked)
	{
		return false;
	}
	R3DCalls12::setLog(log, strstr(::GetCommandLineA(), "-d3d12check") != nullptr);
	Picked = SUCCEEDED(R3DCalls12::makeDevice(direct3d, adapter, window, flags, present, device));
	if (!Picked)
	{
		log("[RENDER] d3d12: no device, so this session draws with Direct3D 9Ex");
	}
	return Picked;
}

bool Renderer_D3D12_Picked()
{
	return Picked;
}

void Renderer_D3D12_Set_Brightness(float gamma, float bright, float contrast, bool useLimit)
{
	R3DDevice12::setBrightness(gamma, bright, contrast, useLimit);
}

#endif
