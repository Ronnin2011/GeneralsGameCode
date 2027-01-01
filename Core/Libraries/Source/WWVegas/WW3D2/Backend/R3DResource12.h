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

// FILE: R3DResource12.h
// Author: Ronin, December 2026

// Ronin @feature 28/12/2026 DX12: textures, surfaces and buffers on Direct3D 12 that answer the Direct3D 9 calls the game makes on them.
// No engine headers here either. D3DPOOL_SYSTEMMEM lives in memory alone; a lockable one on the card keeps a copy in memory.

#pragma once

#include <windows.h>
#include <d3d9.h>
#include <d3d12.h>
#include <vector>

namespace R3DResource12
{
	struct Format
	{
		D3DFORMAT	game;
		DXGI_FORMAT	resource;
		DXGI_FORMAT	view;		// what a shader reads
		DXGI_FORMAT	target;		// what a draw writes, colour or depth
		UINT		mapping;	// a missing alpha reads 1, luminance reads into all three
		unsigned	bytes;		// a pixel, or a block of 4x4
		bool		blocks;
		bool		depth;
	};
	const Format	*findFormat(D3DFORMAT format);	// nullptr = not in the list; one without a view stays in memory

	const D3DFORMAT	FORMAT_NULL = static_cast<D3DFORMAT>(MAKEFOURCC('N', 'U', 'L', 'L'));	// a colour target that is none
	const D3DFORMAT	FORMAT_INTZ = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));	// a depth buffer a shader reads

	// Ronin @feature 28/12/2026 DX12: a slot of a descriptor heap; NO_SLOT = none
	const unsigned	NO_SLOT = 0xffffffffu;
	enum { EMPTY_FLAT, EMPTY_CUBE, EMPTY_SHADOW };		// the first of viewHeap(): for a stage without a texture

	struct Image
	{
		const Format	*format;
		D3DFORMAT		gameFormat;
		UINT			width, height, levels, faces, samples;
		DWORD			usage;
		D3DPOOL			pool;

		ID3D12Resource			*resource;	// nullptr = in memory alone
		D3D12_RESOURCE_STATES	state;
		bool			borrowed;			// the frame's own picture: the device's, not ours to free
		unsigned		view;				// what a shader reads, in viewHeap()

		unsigned char	*memory;			// rows without gaps, one level after the other; made at the first lock on the card's
		RECT			dirty;				// of level 0, for UpdateTexture; left >= right = none
		Image			*before, *after;	// all images on the card, for a new device
	};

	bool	start();						// heaps and rings; after R3DDevice12::start
	// Ronin @feature 28/12/2026 DX12: a format Direct3D 9 has on this card and Direct3D 12 has not; D3DFMT_UNKNOWN = none
	D3DFORMAT	missingFormat(IDirect3D9 *direct3d, UINT adapter);
	void	stop();
	void	lost();							// everything of the old device goes
	void	restored();						// and comes back: buffers and locked textures with their content, the others empty
	void	tidy();							// once a frame

	Image	*makeImage(D3DFORMAT format, UINT width, UINT height, UINT levels, UINT faces, UINT samples, DWORD usage, D3DPOOL pool);
	Image	*borrowImage(ID3D12Resource *resource, D3DFORMAT format, UINT width, UINT height, DWORD usage, D3D12_RESOURCE_STATES state);
	void	freeImage(Image *image);
	UINT	levelWidth(const Image *image, UINT level);
	UINT	levelHeight(const Image *image, UINT level);
	UINT	levelPitch(const Image *image, UINT level);
	UINT	levelRows(const Image *image, UINT level);		// of pixels, or of blocks
	size_t	levelOffset(const Image *image, UINT face, UINT level);
	size_t	imageBytes(const Image *image);
	void	use(Image *image, D3D12_RESOURCE_STATES state);		// a barrier where it is needed
	bool	copyToCard(Image *target, UINT face, UINT level, const RECT *rect, const unsigned char *pixels, UINT pitch);
	bool	readFromCard(Image *source, UINT face, UINT level, unsigned char *pixels, UINT pitch);		// waits for the card

	ID3D12DescriptorHeap	*viewHeap();
	D3D12_GPU_DESCRIPTOR_HANDLE	viewOf(unsigned slot);
	D3D12_CPU_DESCRIPTOR_HANDLE	targetOf(unsigned slot);	// of a colour target, R3DSurface12::target
	D3D12_CPU_DESCRIPTOR_HANDLE	depthOf(unsigned slot);

	// Ronin @feature 28/12/2026 DX12: memory the card reads directly, good until it has done what is being recorded: constants, vertices from memory
	struct Scratch
	{
		ID3D12Resource		*resource;
		UINT64				offset;
		unsigned char		*memory;
		D3D12_GPU_VIRTUAL_ADDRESS	address;
	};
	bool	scratch(size_t bytes, size_t align, Scratch &out);

	// Ronin @feature 28/12/2026 DX12: a vertex or index buffer. A dynamic one is written where the card reads it, in a fresh piece after each
	// DISCARD; any other lies in the card's memory, with a copy here that a lock hands out.
	struct Data
	{
		UINT			bytes;
		DWORD			usage;
		D3DPOOL			pool;
		unsigned char	*memory;
		D3D12_GPU_VIRTUAL_ADDRESS	address;	// 0 = nothing on the card yet
		unsigned		block;				// the static one's place
		UINT			blockOffset;
		struct Piece	{ ID3D12Resource *resource; unsigned char *memory; D3D12_GPU_VIRTUAL_ADDRESS address; unsigned long long work; };
		std::vector<Piece>	pieces;			// the dynamic one's, the current one last
		UINT			dirtyFrom, dirtyTo;	// what the card has not got yet
		int				locks;
		Data			*before, *after;
	};
	Data	*makeData(UINT bytes, DWORD usage, D3DPOOL pool);
	void	freeData(Data *data);
	void	*lockData(Data *data, UINT offset, UINT bytes, DWORD flags);
	void	unlockData(Data *data);
	D3D12_GPU_VIRTUAL_ADDRESS	useData(Data *data);		// ready for a draw; 0 = nothing to draw from

	struct Totals
	{
		unsigned	images, buffers;
		size_t		imageMemory, bufferMemory;		// copies in this process
		size_t		imageCard, bufferCard;			// on the card
		size_t		pages, uploaded;				// upload memory held, bytes sent so far
		unsigned	slowLocks;						// a dynamic buffer locked without DISCARD or NOOVERWRITE
	};
	const Totals	&totals();
}

class R3DSurface12 final : public IDirect3DSurface9
{
public:
	// owner = the texture it is a level of, which holds the references; nullptr = a surface of its own, which frees the image
	R3DSurface12(IDirect3DDevice9 *device, IUnknown *owner, R3DResource12::Image *image, UINT face, UINT level);
	~R3DSurface12();

	R3DResource12::Image	*image() const { return Picture; }
	UINT	face() const { return Face; }
	UINT	level() const { return Level; }
	unsigned	target();			// its slot as a colour target or depth buffer, made when first asked for
	void	forgetTarget();			// a new device

	STDMETHOD(QueryInterface)(REFIID id, void **object) override;
	STDMETHOD_(ULONG, AddRef)() override;
	STDMETHOD_(ULONG, Release)() override;
	STDMETHOD(GetDevice)(IDirect3DDevice9 **device) override;
	STDMETHOD(SetPrivateData)(REFGUID, const void *, DWORD, DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(GetPrivateData)(REFGUID, void *, DWORD *) override { return D3DERR_NOTFOUND; }
	STDMETHOD(FreePrivateData)(REFGUID) override { return D3DERR_NOTFOUND; }
	STDMETHOD_(DWORD, SetPriority)(DWORD) override { return 0; }
	STDMETHOD_(DWORD, GetPriority)() override { return 0; }
	STDMETHOD_(void, PreLoad)() override {}
	STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return D3DRTYPE_SURFACE; }
	STDMETHOD(GetContainer)(REFIID id, void **container) override;
	STDMETHOD(GetDesc)(D3DSURFACE_DESC *desc) override;
	STDMETHOD(LockRect)(D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override;
	STDMETHOD(UnlockRect)() override;
	STDMETHOD(GetDC)(HDC *) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(ReleaseDC)(HDC) override { return D3DERR_INVALIDCALL; }

private:
	LONG					References;
	IDirect3DDevice9		*Device;
	IUnknown				*Owner;
	R3DResource12::Image	*Picture;
	UINT					Face, Level;
	unsigned				Target;
	unsigned				TargetStart;	// R3DDevice12::starts() when it was made
	bool					Locked;
	RECT					LockedRect;
	DWORD					LockedFlags;
};

// Ronin @feature 28/12/2026 DX12: what a flat texture and a cube share
template <class Interface, D3DRESOURCETYPE TYPE, UINT FACES> class R3DTextureBase12 : public Interface
{
public:
	R3DTextureBase12(IDirect3DDevice9 *device, R3DResource12::Image *image);
	virtual ~R3DTextureBase12();

	R3DSurface12	*surface(UINT face, UINT level);

	STDMETHOD(QueryInterface)(REFIID id, void **object) override;
	STDMETHOD_(ULONG, AddRef)() override;
	STDMETHOD_(ULONG, Release)() override;
	STDMETHOD(GetDevice)(IDirect3DDevice9 **device) override;
	STDMETHOD(SetPrivateData)(REFGUID, const void *, DWORD, DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(GetPrivateData)(REFGUID, void *, DWORD *) override { return D3DERR_NOTFOUND; }
	STDMETHOD(FreePrivateData)(REFGUID) override { return D3DERR_NOTFOUND; }
	STDMETHOD_(DWORD, SetPriority)(DWORD priority) override { const DWORD old = Priority; Priority = priority; return old; }
	STDMETHOD_(DWORD, GetPriority)() override { return Priority; }
	STDMETHOD_(void, PreLoad)() override {}
	STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return TYPE; }
	STDMETHOD_(DWORD, SetLOD)(DWORD lod) override { const DWORD old = Lod; Lod = lod; return old; }
	STDMETHOD_(DWORD, GetLOD)() override { return Lod; }
	STDMETHOD_(DWORD, GetLevelCount)() override { return Picture->levels; }
	STDMETHOD(SetAutoGenFilterType)(D3DTEXTUREFILTERTYPE) override { return D3D_OK; }
	STDMETHOD_(D3DTEXTUREFILTERTYPE, GetAutoGenFilterType)() override { return D3DTEXF_LINEAR; }
	STDMETHOD_(void, GenerateMipSubLevels)() override {}

	R3DResource12::Image	*Picture;
protected:
	LONG				References;
	IDirect3DDevice9	*Device;
	DWORD				Priority;
	DWORD				Lod;
	std::vector<R3DSurface12 *>	Surfaces;	// made when first asked for
};

class R3DTexture12 final : public R3DTextureBase12<IDirect3DTexture9, D3DRTYPE_TEXTURE, 1>
{
public:
	using R3DTextureBase12::R3DTextureBase12;
	STDMETHOD(GetLevelDesc)(UINT level, D3DSURFACE_DESC *desc) override;
	STDMETHOD(GetSurfaceLevel)(UINT level, IDirect3DSurface9 **surface) override;
	STDMETHOD(LockRect)(UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override;
	STDMETHOD(UnlockRect)(UINT level) override;
	STDMETHOD(AddDirtyRect)(const RECT *rect) override;
};

class R3DCube12 final : public R3DTextureBase12<IDirect3DCubeTexture9, D3DRTYPE_CUBETEXTURE, 6>
{
public:
	using R3DTextureBase12::R3DTextureBase12;
	STDMETHOD(GetLevelDesc)(UINT level, D3DSURFACE_DESC *desc) override;
	STDMETHOD(GetCubeMapSurface)(D3DCUBEMAP_FACES face, UINT level, IDirect3DSurface9 **surface) override;
	STDMETHOD(LockRect)(D3DCUBEMAP_FACES face, UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override;
	STDMETHOD(UnlockRect)(D3DCUBEMAP_FACES face, UINT level) override;
	STDMETHOD(AddDirtyRect)(D3DCUBEMAP_FACES face, const RECT *rect) override;
};

R3DResource12::Image	*R3DImageOf12(IDirect3DBaseTexture9 *texture);		// either kind; nullptr stays nullptr

template <class Interface, D3DRESOURCETYPE TYPE> class R3DBufferBase12 : public Interface
{
public:
	R3DBufferBase12(IDirect3DDevice9 *device, UINT bytes, DWORD usage, D3DPOOL pool);
	virtual ~R3DBufferBase12();

	STDMETHOD(QueryInterface)(REFIID id, void **object) override;
	STDMETHOD_(ULONG, AddRef)() override;
	STDMETHOD_(ULONG, Release)() override;
	STDMETHOD(GetDevice)(IDirect3DDevice9 **device) override;
	STDMETHOD(SetPrivateData)(REFGUID, const void *, DWORD, DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(GetPrivateData)(REFGUID, void *, DWORD *) override { return D3DERR_NOTFOUND; }
	STDMETHOD(FreePrivateData)(REFGUID) override { return D3DERR_NOTFOUND; }
	STDMETHOD_(DWORD, SetPriority)(DWORD) override { return 0; }
	STDMETHOD_(DWORD, GetPriority)() override { return 0; }
	STDMETHOD_(void, PreLoad)() override {}
	STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return TYPE; }
	STDMETHOD(Lock)(UINT offset, UINT bytes, void **data, DWORD flags) override;
	STDMETHOD(Unlock)() override;

	R3DResource12::Data	*Data;
protected:
	LONG				References;
	IDirect3DDevice9	*Device;
};

class R3DVertexBuffer12 final : public R3DBufferBase12<IDirect3DVertexBuffer9, D3DRTYPE_VERTEXBUFFER>
{
public:
	R3DVertexBuffer12(IDirect3DDevice9 *device, UINT bytes, DWORD usage, DWORD fvf, D3DPOOL pool) : R3DBufferBase12(device, bytes, usage, pool), Fvf(fvf) {}
	STDMETHOD(GetDesc)(D3DVERTEXBUFFER_DESC *desc) override;
	const DWORD	Fvf;
};

class R3DIndexBuffer12 final : public R3DBufferBase12<IDirect3DIndexBuffer9, D3DRTYPE_INDEXBUFFER>
{
public:
	R3DIndexBuffer12(IDirect3DDevice9 *device, UINT bytes, DWORD usage, D3DFORMAT format, D3DPOOL pool) : R3DBufferBase12(device, bytes, usage, pool), IndexFormat(format) {}
	STDMETHOD(GetDesc)(D3DINDEXBUFFER_DESC *desc) override;
	const D3DFORMAT	IndexFormat;
};
