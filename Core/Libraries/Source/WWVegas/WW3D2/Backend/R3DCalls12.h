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

// FILE: R3DCalls12.h
// Author: Ronin, December 2026

// Ronin @feature 28/12/2026 DX12: the Direct3D 9 device the game draws through, answered on Direct3D 12. DX8Wrapper, the passes and
// the resets stay as they are; the capabilities and display modes come from the real Direct3D 9 beside it, which makes no device.

#pragma once

#include "R3DResource12.h"

// Ronin @feature 28/12/2026 DX12: a shader as Direct3D 12 takes it, with what a draw must know of it
struct R3DCode12
{
	struct Input
	{
		char			name[16];
		UINT			index;
	};
	const void			*code[2];		// without and with the alpha test; a vertex shader: with clip planes
	size_t				size[2];
	unsigned long long	number;			// of the code: the same number, the same shader
	UINT				constants;		// how many registers it reads
	UINT				textures, compared, cubes;		// a bit for each slot: read at all, as a shadow map, as a cube
	UINT				outputs;		// a bit for each target a pixel shader writes
	std::vector<Input>	inputs;			// of a vertex shader
	bool				stock;			// a ps.1.1 file of the game: takes the fixed pipeline's constants

	void	readInputs();				// from the code's own input signature
};

// Ronin @feature 28/12/2026 DX12: a shader file holds both: the Direct3D 9 code, and in comment blocks of it, which Direct3D 9 skips,
// the Direct3D 12 code made from the same source (shaders/tools/shader_twins.py)
template <class Interface> class R3DShader12 final : public Interface
{
public:
	R3DShader12(IDirect3DDevice9 *device, const DWORD *code);

	STDMETHOD(QueryInterface)(REFIID id, void **object) override;
	STDMETHOD_(ULONG, AddRef)() override { return static_cast<ULONG>(::InterlockedIncrement(&References)); }
	STDMETHOD_(ULONG, Release)() override;
	STDMETHOD(GetDevice)(IDirect3DDevice9 **device) override;
	STDMETHOD(GetFunction)(void *data, UINT *size) override;

	std::vector<DWORD>		Code;
	unsigned long long		Number;		// of its code
	R3DCode12				Twin;		// code[0] = nullptr: the file has no Direct3D 12 code
private:
	std::vector<DWORD>		TwinCode;
	~R3DShader12() {}
	LONG					References;
	IDirect3DDevice9		*Device;
};
typedef R3DShader12<IDirect3DVertexShader9>	R3DVertexShader12;
typedef R3DShader12<IDirect3DPixelShader9>	R3DPixelShader12;

class R3DLayout12 final : public IDirect3DVertexDeclaration9
{
public:
	R3DLayout12(IDirect3DDevice9 *device, const D3DVERTEXELEMENT9 *elements);

	STDMETHOD(QueryInterface)(REFIID id, void **object) override;
	STDMETHOD_(ULONG, AddRef)() override { return static_cast<ULONG>(::InterlockedIncrement(&References)); }
	STDMETHOD_(ULONG, Release)() override;
	STDMETHOD(GetDevice)(IDirect3DDevice9 **device) override;
	STDMETHOD(GetDeclaration)(D3DVERTEXELEMENT9 *elements, UINT *count) override;

	std::vector<D3DVERTEXELEMENT9>	Elements;	// without the end mark
	unsigned long long		Number;
private:
	~R3DLayout12() {}
	LONG					References;
	IDirect3DDevice9		*Device;
};

// Ronin @feature 28/12/2026 DX12: all the game has set, as Direct3D 9 names it. The bound objects are held.
struct R3DState12
{
	enum { TEXTURES = 20, VERTEX_TEXTURE = 16, STAGES = 8, STREAMS = 16, TARGETS = 4, VERTEX_CONSTANTS = 256, PIXEL_CONSTANTS = 224, LIGHTS = 8, CLIP_PLANES = 6 };

	DWORD					render[256];
	DWORD					stage[STAGES][33];
	DWORD					sampler[TEXTURES][14];
	IDirect3DBaseTexture9	*texture[TEXTURES];		// 16 of the pixel shader, 4 of the vertex shader
	struct Stream { R3DVertexBuffer12 *buffer; UINT offset, stride, frequency; } stream[STREAMS];
	R3DIndexBuffer12		*indices;
	R3DLayout12				*layout;
	DWORD					fvf;
	R3DVertexShader12		*vertexShader;
	R3DPixelShader12		*pixelShader;
	float					vertexConstant[VERTEX_CONSTANTS][4];
	float					pixelConstant[PIXEL_CONSTANTS][4];
	unsigned				vertexSets, pixelSets;		// how often a constant changed
	D3DMATRIX				world, view, projection, textureMatrix[STAGES];
	D3DMATERIAL9			material;
	D3DLIGHT9				light[LIGHTS];
	BOOL					lightOn[LIGHTS];
	float					plane[CLIP_PLANES][4];
	D3DVIEWPORT9			viewport;
	RECT					scissor;
	R3DSurface12			*target[TARGETS];
	R3DSurface12			*depth;
};

namespace R3DCalls12
{
	// Ronin @feature 28/12/2026 DX12: IDirect3D9Ex::CreateDeviceEx's place; the window and the present parameters mean the same
	HRESULT	makeDevice(IDirect3D9 *direct3d, UINT adapter, HWND window, DWORD flags, D3DPRESENT_PARAMETERS *present, IDirect3DDevice9 **device);
	void	setLog(void (*log)(const char *text), bool checker);	// before makeDevice
	void	setWatch(void (*frame)(unsigned draws), void (*end)());	// Ronin @feature 29/12/2026 DX12: told of each shown frame, and of a normal end

	struct Counts
	{
		unsigned	frames, draws, clears, copies;		// since the start
	};
	const Counts	&counts();
}
