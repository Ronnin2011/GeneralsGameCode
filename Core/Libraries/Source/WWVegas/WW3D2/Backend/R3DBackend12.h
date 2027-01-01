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

// FILE: R3DBackend12.h
// Author: Ronin, December 2026

// Ronin @feature 28/12/2026 DX12: the Direct3D 12 renderer. It is the D3D9 one on another device: R3DCalls12 answers the
// Direct3D 9 calls on Direct3D 12, so the wrapper, the passes and the resets are the same code for both.

#pragma once

#if defined(GGC_RENDER_MULTI_BACKEND)
#include "WW3D2/RenderBackend.h"
#endif

#include <d3d9.h>

#if defined(GGC_HAS_D3D12)

// Ronin @build 29/12/2026 DX12: the class is for Generals Online's choice of a backend; an exe without it calls Renderer_D3D12_Pick()
#if defined(GGC_RENDER_MULTI_BACKEND)
class R3DBackend12 final : public DX8RenderBackend
{
public:
	bool Init(void * window, bool lite) override;
};
#endif

void Renderer_D3D12_Pick();	// Direct3D 12 for this session; before the device is made
bool Renderer_D3D12_Preflight();	// FALSE = no card for it

// Ronin @diagnostic 28/12/2026 DX12: the card it found, or why there is none; for the session log
const char * Renderer_D3D12_Status();
#if !defined(GENONLINE)
void Renderer_D3D12_Log_File(const char *file);	// Ronin @diagnostic 29/12/2026 DX12: without a session log its messages go here
#endif

// Ronin @feature 28/12/2026 DX12: for DX8Wrapper, where it makes its Direct3D 9Ex device: FALSE = that one is to be made
bool Renderer_D3D12_Make_Device(IDirect3D9 *direct3d, unsigned adapter, HWND window, unsigned long flags, D3DPRESENT_PARAMETERS *present, IDirect3DDevice9 **device);
bool Renderer_D3D12_Picked();	// picked, and it did not fail to start
// Ronin @feature 29/12/2026 DX12: before the preflight, with a file of its own: FALSE = the last start crashed or hung
bool Renderer_D3D12_Guard(const char *file);
bool Renderer_D3D12_Guard_Tripped();	// for the menu that tells it: TRUE once
void Renderer_D3D12_Set_Brightness(float gamma, float bright, float contrast, bool useLimit);

#endif
