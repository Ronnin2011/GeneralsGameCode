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

// FILE: R3DBackend12.cpp
// Author: Ronin, December 2026

#include "WW3D2/Backend/R3DBackend12.h"

#if defined(GGC_HAS_D3D12)

#include "R3DCalls12.h"
#include "R3DDevice12.h"
#include "WW3D2/dx8wrapper.h"

#include <cstdio>

#if defined(GGC_RENDER_MULTI_BACKEND)
static R3DBackend12 Instance;
#endif
static char Status[192] = "not asked";
static bool Picked = false;		// and it did not fail to start

#if !defined(GENONLINE)
// Ronin @diagnostic 29/12/2026 DX12: each start with Direct3D 12 writes it anew
static char LogPath[MAX_PATH];

void Renderer_D3D12_Log_File(const char *file)
{
	if (strlen(file) < sizeof(LogPath))
	{
		strcpy_s(LogPath, file);
		::DeleteFileA(LogPath);
	}
}
#endif

static void log(const char *text)
{
#if defined(GENONLINE)
	DX8Wrapper::GenOnline_Log("%s", text);
#else
	if (FILE *file = LogPath[0] != 0 ? fopen(LogPath, "a") : nullptr)
	{
		SYSTEMTIME now;
		::GetLocalTime(&now);
		fprintf(file, "%02u:%02u:%02u %s\n", now.wHour, now.wMinute, now.wSecond, text);
		fclose(file);
	}
#endif
}

// Ronin @feature 29/12/2026 DX12: a start leaves this file, which goes once the game has really drawn, or ends. A start that finds it
// knows the last one crashed or hung. It stays open, so a second copy of the game does not take a running start for a failed one.
static HANDLE GuardFile = INVALID_HANDLE_VALUE;
static char GuardPath[MAX_PATH];
static bool GuardTripped = false;
static unsigned GuardFrames = 0;
static ULONGLONG GuardSince = 0;

static void guardEnd()
{
	if (GuardFile != INVALID_HANDLE_VALUE)
	{
		::CloseHandle(GuardFile);
		GuardFile = INVALID_HANDLE_VALUE;
		::DeleteFileA(GuardPath);
	}
}

// Ronin @feature 29/12/2026 DX12: 120 frames with a battle in them, or a minute of any, and the start counts as done
static void guardFrame(unsigned draws)
{
	if (GuardFile == INVALID_HANDLE_VALUE)
	{
		return;
	}
	if (GuardSince == 0)
	{
		GuardSince = ::GetTickCount64();
	}
	if (draws >= 100)
	{
		++GuardFrames;
	}
	if (GuardFrames >= 120 || ::GetTickCount64() - GuardSince > 60000)
	{
		guardEnd();
	}
}

bool Renderer_D3D12_Guard(const char *file)
{
	if (file == nullptr || file[0] == 0 || strlen(file) >= sizeof(GuardPath))
	{
		return true;
	}
	const HANDLE left = ::CreateFileA(file, GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (left != INVALID_HANDLE_VALUE)
	{
		::CloseHandle(left);
		::DeleteFileA(file);
		GuardTripped = true;
		return false;
	}
	if (::GetLastError() != ERROR_FILE_NOT_FOUND)
	{
		return true;	// another copy of the game is starting
	}
	GuardFile = ::CreateFileA(file, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (GuardFile != INVALID_HANDLE_VALUE)
	{
		strcpy_s(GuardPath, file);
		static const char note[] = "A start with Direct3D 12 is under way. When the next start finds this file, the last one crashed or hung, and the game goes back to Direct3D 9Ex.\r\n";
		DWORD written = 0;
		::WriteFile(GuardFile, note, sizeof(note) - 1, &written, nullptr);
	}
	return true;
}

bool Renderer_D3D12_Guard_Tripped()
{
	const bool tripped = GuardTripped;
	GuardTripped = false;
	return tripped;
}

const char * Renderer_D3D12_Status()
{
	return Status;
}

void Renderer_D3D12_Pick()
{
	Picked = true;
}

#if defined(GGC_RENDER_MULTI_BACKEND)
RenderBackend * Renderer_D3D12_Backend()
{
	return &Instance;
}

bool R3DBackend12::Init(void * window, bool lite)
{
	Renderer_D3D12_Pick();
	return DX8RenderBackend::Init(window, lite);
}
#endif

bool Renderer_D3D12_Preflight()
{
	const bool found = R3DDevice12::findCard(Status, sizeof(Status));
	if (!found)
	{
		guardEnd();
	}
#if !defined(GENONLINE)
	char text[256];
	sprintf_s(text, "[RENDER] Direct3D 12: %s", Status);
	log(text);
#endif
	return found;
}

// Ronin @diagnostic 28/12/2026 DX12: "-d3d12check" on the command line runs it with Direct3D's error checker, which is slow
bool Renderer_D3D12_Make_Device(IDirect3D9 *direct3d, unsigned adapter, HWND window, unsigned long flags, D3DPRESENT_PARAMETERS *present, IDirect3DDevice9 **device)
{
	if (!Picked)
	{
		return false;
	}
	R3DCalls12::setLog(log, strstr(::GetCommandLineA(), "-d3d12check") != nullptr);
	R3DCalls12::setWatch(guardFrame, guardEnd);
	Picked = SUCCEEDED(R3DCalls12::makeDevice(direct3d, adapter, window, flags, present, device));
	if (!Picked)
	{
		guardEnd();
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
