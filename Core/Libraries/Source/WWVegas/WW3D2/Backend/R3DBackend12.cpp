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

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <cstdio>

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

// Ronin @feature 28/12/2026 DX12: both dlls load here, so the exe still starts on a Windows without them
bool Renderer_D3D12_Preflight()
{
	typedef HRESULT (WINAPI * CreateFactory)(REFIID, void **);
	HMODULE d3d12 = ::LoadLibraryA("d3d12.dll");
	HMODULE dxgi = ::LoadLibraryA("dxgi.dll");
	PFN_D3D12_CREATE_DEVICE createDevice = d3d12 ? reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(::GetProcAddress(d3d12, "D3D12CreateDevice")) : nullptr;
	CreateFactory createFactory = dxgi ? reinterpret_cast<CreateFactory>(::GetProcAddress(dxgi, "CreateDXGIFactory1")) : nullptr;
	if (createDevice == nullptr || createFactory == nullptr)
	{
		snprintf(Status, sizeof(Status), "this Windows has no Direct3D 12");
		return false;
	}

	IDXGIFactory1 * factory = nullptr;
	HRESULT hr = createFactory(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory));
	if (FAILED(hr))
	{
		snprintf(Status, sizeof(Status), "no DXGI factory (0x%08lx)", static_cast<unsigned long>(hr));
		return false;
	}

	// the first real card of feature level 11_0; Windows' own software adapter does not count
	bool found = false;
	snprintf(Status, sizeof(Status), "no card with a Direct3D 12 driver");
	IDXGIAdapter1 * adapter = nullptr;
	for (UINT i = 0; !found && factory->EnumAdapters1(i, &adapter) == S_OK; ++i)
	{
		DXGI_ADAPTER_DESC1 desc = {};
		if (SUCCEEDED(adapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0
			&& SUCCEEDED(createDevice(adapter, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr)))
		{
			found = true;
			snprintf(Status, sizeof(Status), "%ls", desc.Description);
		}
		adapter->Release();
		adapter = nullptr;
	}
	factory->Release();
	return found;
}

// Ronin @feature 28/12/2026 DX12: it does not draw yet, so it says no and the session runs D3D9Ex
bool R3DBackend12::Init(void *, bool)
{
	return false;
}

#endif
