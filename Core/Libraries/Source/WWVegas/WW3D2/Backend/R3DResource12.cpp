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

// FILE: R3DResource12.cpp
// Author: Ronin, December 2026

#include "R3DResource12.h"
#include "R3DDevice12.h"

#include <malloc.h>
#include <algorithm>
#include <cstring>
#include <new>

using namespace R3DResource12;

namespace
{
	const unsigned VIEWS = 16384;				// textures at a time
	const unsigned TARGETS = 1024;
	const unsigned DEPTHS = 256;
	const size_t PAGE = 4 * 1024 * 1024;		// of upload memory, and of the card's memory for static buffers
	const size_t BIG = 1024 * 1024;				// a buffer from here on gets its own
	const size_t SEND_LIMIT = 32 * 1024 * 1024;	// a loading screen sends more than fits: the card gets it in these parts
	const DWORD PAGE_IDLE_MS = 5000;
	const size_t SPARE_SIZE = 1024 * 1024;		// freed textures up to this size wait for the next one like them
	const size_t SPARE_COUNT = 128;
	const D3D12_RESOURCE_STATES BUFFER_READ = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER;

	#define MAP4(r, g, b, a) D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(D3D12_SHADER_COMPONENT_MAPPING_##r, D3D12_SHADER_COMPONENT_MAPPING_##g, D3D12_SHADER_COMPONENT_MAPPING_##b, D3D12_SHADER_COMPONENT_MAPPING_##a)
	const UINT RGBA = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	const UINT RGB1 = MAP4(FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_1, FROM_MEMORY_COMPONENT_2, FORCE_VALUE_1);
	const UINT RG11 = MAP4(FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_1, FORCE_VALUE_1, FORCE_VALUE_1);
	const UINT R111 = MAP4(FROM_MEMORY_COMPONENT_0, FORCE_VALUE_1, FORCE_VALUE_1, FORCE_VALUE_1);
	const UINT RRR1 = MAP4(FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_0, FORCE_VALUE_1);
	const UINT RRRG = MAP4(FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_1);
	const UINT RRRR = MAP4(FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_0, FROM_MEMORY_COMPONENT_0);
	const UINT NOTHING = MAP4(FORCE_VALUE_0, FORCE_VALUE_0, FORCE_VALUE_0, FORCE_VALUE_1);	// an empty stage reads black, solid

	const DXGI_FORMAT NONE = DXGI_FORMAT_UNKNOWN;
	// Ronin @build 29/12/2026 DX12: DXGI_FORMAT_B4G4R4A4_UNORM, a name the June 2010 SDK's DXGIFormat.h, the first in main's build, lacks
	const DXGI_FORMAT B4G4R4A4 = static_cast<DXGI_FORMAT>(115);

	// Ronin @feature 28/12/2026 DX12: a format without a view stays in memory. X8 has the bytes of A8, so one copies to the other.
	const Format Formats[] =
	{
		{ D3DFMT_A8R8G8B8,		DXGI_FORMAT_B8G8R8A8_UNORM,		DXGI_FORMAT_B8G8R8A8_UNORM,		DXGI_FORMAT_B8G8R8A8_UNORM,		RGBA, 4, false, false },
		{ D3DFMT_X8R8G8B8,		DXGI_FORMAT_B8G8R8A8_UNORM,		DXGI_FORMAT_B8G8R8A8_UNORM,		DXGI_FORMAT_B8G8R8A8_UNORM,		RGB1, 4, false, false },
		{ D3DFMT_A8B8G8R8,		DXGI_FORMAT_R8G8B8A8_UNORM,		DXGI_FORMAT_R8G8B8A8_UNORM,		DXGI_FORMAT_R8G8B8A8_UNORM,		RGBA, 4, false, false },
		{ D3DFMT_X8B8G8R8,		DXGI_FORMAT_R8G8B8A8_UNORM,		DXGI_FORMAT_R8G8B8A8_UNORM,		DXGI_FORMAT_R8G8B8A8_UNORM,		RGB1, 4, false, false },
		{ D3DFMT_A2B10G10R10,	DXGI_FORMAT_R10G10B10A2_UNORM,	DXGI_FORMAT_R10G10B10A2_UNORM,	DXGI_FORMAT_R10G10B10A2_UNORM,	RGBA, 4, false, false },
		{ D3DFMT_R5G6B5,		DXGI_FORMAT_B5G6R5_UNORM,		DXGI_FORMAT_B5G6R5_UNORM,		DXGI_FORMAT_B5G6R5_UNORM,		RGB1, 2, false, false },
		{ D3DFMT_A1R5G5B5,		DXGI_FORMAT_B5G5R5A1_UNORM,		DXGI_FORMAT_B5G5R5A1_UNORM,		DXGI_FORMAT_B5G5R5A1_UNORM,		RGBA, 2, false, false },
		{ D3DFMT_X1R5G5B5,		DXGI_FORMAT_B5G5R5A1_UNORM,		DXGI_FORMAT_B5G5R5A1_UNORM,		DXGI_FORMAT_B5G5R5A1_UNORM,		RGB1, 2, false, false },
		{ D3DFMT_A4R4G4B4,		B4G4R4A4,						B4G4R4A4,						NONE,							RGBA, 2, false, false },
		{ D3DFMT_X4R4G4B4,		B4G4R4A4,						B4G4R4A4,						NONE,							RGB1, 2, false, false },
		{ D3DFMT_A8,			DXGI_FORMAT_A8_UNORM,			DXGI_FORMAT_A8_UNORM,			DXGI_FORMAT_A8_UNORM,			RGBA, 1, false, false },
		{ D3DFMT_L8,			DXGI_FORMAT_R8_UNORM,			DXGI_FORMAT_R8_UNORM,			DXGI_FORMAT_R8_UNORM,			RRR1, 1, false, false },
		{ D3DFMT_A8L8,			DXGI_FORMAT_R8G8_UNORM,			DXGI_FORMAT_R8G8_UNORM,			NONE,							RRRG, 2, false, false },
		{ D3DFMT_L16,			DXGI_FORMAT_R16_UNORM,			DXGI_FORMAT_R16_UNORM,			NONE,							RRR1, 2, false, false },
		{ D3DFMT_V8U8,			DXGI_FORMAT_R8G8_SNORM,			DXGI_FORMAT_R8G8_SNORM,			NONE,							RG11, 2, false, false },
		{ D3DFMT_Q8W8V8U8,		DXGI_FORMAT_R8G8B8A8_SNORM,		DXGI_FORMAT_R8G8B8A8_SNORM,		NONE,							RGBA, 4, false, false },
		{ D3DFMT_V16U16,		DXGI_FORMAT_R16G16_SNORM,		DXGI_FORMAT_R16G16_SNORM,		NONE,							RG11, 4, false, false },
		{ D3DFMT_G16R16,		DXGI_FORMAT_R16G16_UNORM,		DXGI_FORMAT_R16G16_UNORM,		DXGI_FORMAT_R16G16_UNORM,		RG11, 4, false, false },
		{ D3DFMT_A16B16G16R16,	DXGI_FORMAT_R16G16B16A16_UNORM,	DXGI_FORMAT_R16G16B16A16_UNORM,	DXGI_FORMAT_R16G16B16A16_UNORM,	RGBA, 8, false, false },
		{ D3DFMT_R16F,			DXGI_FORMAT_R16_FLOAT,			DXGI_FORMAT_R16_FLOAT,			DXGI_FORMAT_R16_FLOAT,			R111, 2, false, false },
		{ D3DFMT_G16R16F,		DXGI_FORMAT_R16G16_FLOAT,		DXGI_FORMAT_R16G16_FLOAT,		DXGI_FORMAT_R16G16_FLOAT,		RG11, 4, false, false },
		{ D3DFMT_A16B16G16R16F,	DXGI_FORMAT_R16G16B16A16_FLOAT,	DXGI_FORMAT_R16G16B16A16_FLOAT,	DXGI_FORMAT_R16G16B16A16_FLOAT,	RGBA, 8, false, false },
		{ D3DFMT_R32F,			DXGI_FORMAT_R32_FLOAT,			DXGI_FORMAT_R32_FLOAT,			DXGI_FORMAT_R32_FLOAT,			R111, 4, false, false },
		{ D3DFMT_G32R32F,		DXGI_FORMAT_R32G32_FLOAT,		DXGI_FORMAT_R32G32_FLOAT,		DXGI_FORMAT_R32G32_FLOAT,		RG11, 8, false, false },
		{ D3DFMT_A32B32G32R32F,	DXGI_FORMAT_R32G32B32A32_FLOAT,	DXGI_FORMAT_R32G32B32A32_FLOAT,	DXGI_FORMAT_R32G32B32A32_FLOAT,	RGBA, 16, false, false },
		{ D3DFMT_DXT1,			DXGI_FORMAT_BC1_UNORM,			DXGI_FORMAT_BC1_UNORM,			NONE,							RGBA, 8, true, false },
		{ D3DFMT_DXT2,			DXGI_FORMAT_BC2_UNORM,			DXGI_FORMAT_BC2_UNORM,			NONE,							RGBA, 16, true, false },
		{ D3DFMT_DXT3,			DXGI_FORMAT_BC2_UNORM,			DXGI_FORMAT_BC2_UNORM,			NONE,							RGBA, 16, true, false },
		{ D3DFMT_DXT4,			DXGI_FORMAT_BC3_UNORM,			DXGI_FORMAT_BC3_UNORM,			NONE,							RGBA, 16, true, false },
		{ D3DFMT_DXT5,			DXGI_FORMAT_BC3_UNORM,			DXGI_FORMAT_BC3_UNORM,			NONE,							RGBA, 16, true, false },
		{ D3DFMT_D24S8,			DXGI_FORMAT_R24G8_TYPELESS,		DXGI_FORMAT_R24_UNORM_X8_TYPELESS,	DXGI_FORMAT_D24_UNORM_S8_UINT,	RRRR, 4, false, true },
		{ D3DFMT_D24X8,			DXGI_FORMAT_R24G8_TYPELESS,		DXGI_FORMAT_R24_UNORM_X8_TYPELESS,	DXGI_FORMAT_D24_UNORM_S8_UINT,	RRRR, 4, false, true },
		{ D3DFMT_D24X4S4,		DXGI_FORMAT_R24G8_TYPELESS,		DXGI_FORMAT_R24_UNORM_X8_TYPELESS,	DXGI_FORMAT_D24_UNORM_S8_UINT,	RRRR, 4, false, true },
		{ FORMAT_INTZ,			DXGI_FORMAT_R24G8_TYPELESS,		DXGI_FORMAT_R24_UNORM_X8_TYPELESS,	DXGI_FORMAT_D24_UNORM_S8_UINT,	RRRR, 4, false, true },
		{ D3DFMT_D16,			DXGI_FORMAT_R16_TYPELESS,		DXGI_FORMAT_R16_UNORM,			DXGI_FORMAT_D16_UNORM,			RRRR, 2, false, true },
		{ D3DFMT_D16_LOCKABLE,	DXGI_FORMAT_R16_TYPELESS,		DXGI_FORMAT_R16_UNORM,			DXGI_FORMAT_D16_UNORM,			RRRR, 2, false, true },
		{ D3DFMT_D32,			DXGI_FORMAT_R32_TYPELESS,		DXGI_FORMAT_R32_FLOAT,			DXGI_FORMAT_D32_FLOAT,			RRRR, 4, false, true },
		{ FORMAT_NULL,			NONE, NONE, NONE, RGBA, 4, false, false },
		{ D3DFMT_R8G8B8,		NONE, NONE, NONE, RGBA, 3, false, false },
		{ D3DFMT_R3G3B2,		NONE, NONE, NONE, RGBA, 1, false, false },
		{ D3DFMT_A8R3G3B2,		NONE, NONE, NONE, RGBA, 2, false, false },
		{ D3DFMT_P8,			NONE, NONE, NONE, RGBA, 1, false, false },
		{ D3DFMT_A8P8,			NONE, NONE, NONE, RGBA, 2, false, false },
		{ D3DFMT_A4L4,			NONE, NONE, NONE, RGBA, 1, false, false },
		{ D3DFMT_L6V5U5,		NONE, NONE, NONE, RGBA, 2, false, false },
		{ D3DFMT_X8L8V8U8,		NONE, NONE, NONE, RGBA, 4, false, false },
	};

	template <class T> void drop(T *&object)
	{
		if (object != nullptr)
		{
			object->Release();
			object = nullptr;
		}
	}

	// Ronin @feature 28/12/2026 DX12: the slots of one heap. A shader's view may still be read by the card when its texture goes, so it rests until then.
	// Ronin @perf 31/12/2026 DX12: a target's rests too: it is read when the second thread makes the call
	struct Heap
	{
		ID3D12DescriptorHeap	*heap;
		UINT					step;
		unsigned				size, used;
		std::vector<unsigned>	unused;
		struct Resting			{ unsigned slot; unsigned long long work; };
		std::vector<Resting>	resting;

		bool make(D3D12_DESCRIPTOR_HEAP_TYPE type, unsigned count)
		{
			D3D12_DESCRIPTOR_HEAP_DESC desc = {};
			desc.Type = type;
			desc.NumDescriptors = count;
			desc.Flags = type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
			size = count;
			used = 0;
			step = R3DDevice12::device()->GetDescriptorHandleIncrementSize(type);
			return R3DDevice12::went(R3DDevice12::device()->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)), "a descriptor heap");
		}
		void end()
		{
			drop(heap);
			used = 0;
			std::vector<unsigned>().swap(unused);
			std::vector<Resting>().swap(resting);
		}
		unsigned take()
		{
			if (heap == nullptr)
			{
				return NO_SLOT;
			}
			if (unused.empty() && !resting.empty())
			{
				size_t kept = 0;
				for (const Resting &rest : resting)
				{
					if (R3DDevice12::finished(rest.work))
					{
						unused.push_back(rest.slot);
					}
					else
					{
						resting[kept++] = rest;
					}
				}
				resting.resize(kept);
			}
			if (!unused.empty())
			{
				const unsigned slot = unused.back();
				unused.pop_back();
				return slot;
			}
			if (used < size)
			{
				return used++;
			}
			R3DDevice12::say("[RENDER] d3d12: all %u descriptors of a heap are taken", size);
			return NO_SLOT;
		}
		void give(unsigned slot)
		{
			if (slot != NO_SLOT && heap != nullptr)
			{
				resting.push_back({ slot, R3DDevice12::recording() });
			}
		}
		D3D12_CPU_DESCRIPTOR_HANDLE at(unsigned slot) const
		{
			D3D12_CPU_DESCRIPTOR_HANDLE handle = heap->GetCPUDescriptorHandleForHeapStart();
			handle.ptr += static_cast<SIZE_T>(slot) * step;
			return handle;
		}
	};

	struct Page
	{
		ID3D12Resource		*resource;
		unsigned char		*memory;
		size_t				size, used;
		unsigned long long	work;			// the last one that reads it
		DWORD				time;
		D3D12_GPU_VIRTUAL_ADDRESS	address;
	};

	// Ronin @feature 28/12/2026 DX12: a piece of the card's memory that static buffers share. Its state holds for one list: the card forgets it after each.
	struct Hole
	{
		UINT				offset, size;
	};
	struct Block
	{
		ID3D12Resource		*resource;		// nullptr = this place in the list is free
		UINT				size;
		std::vector<Hole>	holes;
		unsigned			list;
		D3D12_RESOURCE_STATES	state;
	};

	bool				Running;
	Heap				Views, Targets, Depths;
	std::vector<Page>	Pages;				// the last one is being filled
	std::vector<Block>	Blocks;
	size_t				SentSince;			// bytes since the card last got its work
	Image				*Images;
	R3DResource12::Data	*Buffers;
	Totals				Sums;

	// Ronin @diagnostic 28/12/2026 DX12: what the log after a page fault calls it
	void nameIt(ID3D12Resource *resource, const wchar_t *what, UINT width, UINT height, unsigned kind)
	{
		if (resource != nullptr)
		{
			wchar_t name[80];
			swprintf(name, _countof(name), L"%ls %u x %u, format or heap %u", what, width, height, kind);
			resource->SetName(name);
		}
	}

	ID3D12Resource *makeBuffer(D3D12_HEAP_TYPE type, size_t bytes)
	{
		if (!R3DDevice12::running())
		{
			return nullptr;
		}
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = type;
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = bytes;
		desc.Height = 1;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.SampleDesc.Count = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		const D3D12_RESOURCE_STATES state = type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ
			: type == D3D12_HEAP_TYPE_READBACK ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COMMON;
		ID3D12Resource *resource = nullptr;
		if (!R3DDevice12::went(R3DDevice12::device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&resource)), "a buffer"))
		{
			drop(resource);
		}
		nameIt(resource, L"buffer", static_cast<UINT>(bytes), 1, type);
		return resource;
	}

	ID3D12Resource *makeUpload(size_t bytes, unsigned char *&memory)
	{
		ID3D12Resource *resource = makeBuffer(D3D12_HEAP_TYPE_UPLOAD, bytes);
		const D3D12_RANGE none = { 0, 0 };
		void *data = nullptr;
		if (resource != nullptr && !R3DDevice12::went(resource->Map(0, &none, &data), "an upload buffer's Map"))
		{
			drop(resource);
		}
		memory = static_cast<unsigned char *>(data);
		return resource;
	}

	void barrier(ID3D12Resource *resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to, UINT width, UINT height)
	{
		D3D12_RESOURCE_BARRIER change = {};
		change.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		change.Transition.pResource = resource;
		change.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		change.Transition.StateBefore = from;
		change.Transition.StateAfter = to;
		R3DDevice12::step(R3DDevice12::STEP_CHANGE, from, to, width, height);
		R3DDevice12::list()->ResourceBarrier(1, &change);
	}

	template <class T> void link(T *&first, T *item)
	{
		item->before = nullptr;
		item->after = first;
		if (first != nullptr)
		{
			first->before = item;
		}
		first = item;
	}

	template <class T> void unlink(T *&first, T *item)
	{
		(item->before != nullptr ? item->before->after : first) = item->after;
		if (item->after != nullptr)
		{
			item->after->before = item->before;
		}
	}

	size_t cardBytes(const Image *image)
	{
		return image->resource != nullptr && !image->borrowed ? imageBytes(image) * image->samples : 0;
	}

	// Ronin @perf 28/12/2026 DX12: making a texture is dear (0.3 ms), and the game's clock and counters make theirs anew at each change:
	// a freed one is kept for the next of its kind
	struct Spare
	{
		ID3D12Resource			*resource;
		D3D12_RESOURCE_STATES	state;
		DXGI_FORMAT				format;
		UINT					width, height, levels, faces;
		unsigned long long		work;		// the last one that read it
		DWORD					time;
	};
	std::vector<Spare>	Spares;

	bool isPlain(const Image *image)
	{
		return image->usage == 0 && image->samples == 1;
	}

	bool takeSpare(Image *image)
	{
		for (size_t i = 0; i < Spares.size(); ++i)
		{
			const Spare &one = Spares[i];
			if (one.width == image->width && one.height == image->height && one.levels == image->levels && one.faces == image->faces
				&& one.format == image->format->resource && R3DDevice12::finished(one.work))
			{
				image->resource = one.resource;
				image->state = one.state;
				Spares.erase(Spares.begin() + i);
				return true;
			}
		}
		return false;
	}

	// the texture on the card and what a shader reads of it
	bool putOnCard(Image *image)
	{
		const Format &format = *image->format;
		if (format.resource == NONE)
		{
			return format.game == FORMAT_NULL;
		}
		// Ronin @bugfix 31/12/2026 DX12: made while the device is lost, it comes to the card with the others in restored(). The match clock makes
		// a texture a second, and the game does not expect to get none.
		if (!R3DDevice12::running())
		{
			return true;
		}
		if (isPlain(image) && takeSpare(image))
		{
			Sums.imageCard += cardBytes(image);
			return true;
		}
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = image->width;
		desc.Height = image->height;
		desc.DepthOrArraySize = static_cast<UINT16>(image->faces);
		desc.MipLevels = static_cast<UINT16>(image->levels);
		desc.Format = format.resource;
		desc.SampleDesc.Count = image->samples;
		const bool target = (image->usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) != 0;
		D3D12_CLEAR_VALUE clear = {};
		clear.Format = format.target;
		image->state = D3D12_RESOURCE_STATE_COPY_DEST;
		if (target)
		{
			desc.Flags = format.depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
			image->state = format.depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;
			if (format.depth)
			{
				clear.DepthStencil.Depth = 1.0f;
			}
		}
		if (!R3DDevice12::went(R3DDevice12::device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, image->state, target ? &clear : nullptr,
			IID_PPV_ARGS(&image->resource)), "a texture"))
		{
			if (!R3DDevice12::running())
			{
				return true;		// lost at this moment
			}
			R3DDevice12::say("[RENDER] d3d12: the texture was %ux%u, %u levels, format %u, usage 0x%lx, %u samples", image->width, image->height, image->levels,
				static_cast<unsigned>(image->gameFormat), static_cast<unsigned long>(image->usage), image->samples);
			return false;
		}
		nameIt(image->resource, L"texture", image->width, image->height, image->gameFormat);
		Sums.imageCard += cardBytes(image);
		return true;
	}

	bool makeView(Image *image)
	{
		if (image->resource == nullptr || image->samples > 1 || image->view != NO_SLOT)
		{
			return true;
		}
		image->view = Views.take();
		if (image->view == NO_SLOT)
		{
			return false;
		}
		D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
		view.Format = image->format->view;
		view.Shader4ComponentMapping = image->format->mapping;
		if (image->faces == 6)
		{
			view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
			view.TextureCube.MipLevels = image->levels;
		}
		else
		{
			view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			view.Texture2D.MipLevels = image->levels;
		}
		R3DDevice12::device()->CreateShaderResourceView(image->resource, &view, Views.at(image->view));
		return true;
	}

	// Ronin @bugfix 28/12/2026 DX12: D3DX compares addresses as signed numbers: a texture across the 2 GB line comes out of D3DXFilterTexture
	// with empty mip levels and "OK" (the terrain lost its relief in some matches). None is handed out there.
	unsigned char *takeMemory(size_t bytes)
	{
		void *memory = ::_aligned_malloc(bytes, 16);
		const uintptr_t line = 0x80000000u, first = reinterpret_cast<uintptr_t>(memory);
		if (first < line && first + bytes > line)
		{
			void *other = ::_aligned_malloc(bytes, 16);		// it cannot lie there while the first one does
			if (other != nullptr)
			{
				::_aligned_free(memory);
				memory = other;
			}
		}
		return static_cast<unsigned char *>(memory);
	}

	bool makeMemory(Image *image)
	{
		if (image->memory == nullptr)
		{
			const size_t bytes = imageBytes(image);
			image->memory = takeMemory(bytes);
			if (image->memory == nullptr)
			{
				R3DDevice12::say("[RENDER] d3d12: no memory for a texture of %u KB", static_cast<unsigned>(bytes / 1024));
				return false;
			}
			memset(image->memory, 0, bytes);
			Sums.imageMemory += bytes;
		}
		return true;
	}

	ID3D12Resource *Empty;		// one black point, six faces

	bool startHeaps()
	{
		if (!Views.make(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, VIEWS) || !Targets.make(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, TARGETS)
			|| !Depths.make(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, DEPTHS))
		{
			return false;
		}
		// The first slots: what an empty stage reads, flat and cube. A view of nothing would read 0 in alpha too, Direct3D 9 reads 1 there.
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = desc.Height = 1;
		desc.DepthOrArraySize = 6;
		desc.MipLevels = 1;
		desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		desc.SampleDesc.Count = 1;
		if (!R3DDevice12::went(R3DDevice12::device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&Empty)), "the empty texture"))
		{
			Empty = nullptr;
			return false;
		}
		D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
		view.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		view.Shader4ComponentMapping = NOTHING;
		view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		view.Texture2D.MipLevels = 1;
		R3DDevice12::device()->CreateShaderResourceView(Empty, &view, Views.at(Views.take()));
		view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
		view.TextureCube.MipLevels = 1;
		R3DDevice12::device()->CreateShaderResourceView(Empty, &view, Views.at(Views.take()));
		view.Format = DXGI_FORMAT_R32_FLOAT;		// and a third, a shadow map that is not there
		view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		view.Texture2D = {};
		view.Texture2D.MipLevels = 1;
		R3DDevice12::device()->CreateShaderResourceView(nullptr, &view, Views.at(Views.take()));
		return true;
	}

	void endHeaps()
	{
		Views.end();
		Targets.end();
		Depths.end();
		drop(Empty);
		for (Page &page : Pages)
		{
			drop(page.resource);
		}
		std::vector<Page>().swap(Pages);
		for (Block &block : Blocks)
		{
			drop(block.resource);
		}
		std::vector<Block>().swap(Blocks);
		Sums.pages = 0;
		SentSince = 0;
	}

	bool isDynamic(const R3DResource12::Data *data)
	{
		return (data->usage & D3DUSAGE_DYNAMIC) != 0 && data->pool != D3DPOOL_SYSTEMMEM;
	}

	void setBlockState(Block &block, D3D12_RESOURCE_STATES state)
	{
		if (block.list != R3DDevice12::lists())
		{
			block.list = R3DDevice12::lists();
			block.state = D3D12_RESOURCE_STATE_COMMON;
		}
		if (block.state != state)
		{
			barrier(block.resource, block.state, state, block.size, 1);
			block.state = state;
		}
	}

	bool takePlace(R3DResource12::Data *data)
	{
		const UINT need = (data->bytes + 255u) & ~255u;
		if (need < BIG)
		{
			for (unsigned i = 0; i < Blocks.size(); ++i)
			{
				Block &block = Blocks[i];
				for (size_t h = 0; block.resource != nullptr && h < block.holes.size(); ++h)
				{
					Hole &hole = block.holes[h];
					if (hole.size >= need)
					{
						data->block = i;
						data->blockOffset = hole.offset;
						hole.offset += need;
						hole.size -= need;
						if (hole.size == 0)
						{
							block.holes.erase(block.holes.begin() + h);
						}
						return true;
					}
				}
			}
		}
		Block fresh = {};
		fresh.size = need < BIG ? static_cast<UINT>(PAGE) : need;
		fresh.resource = makeBuffer(D3D12_HEAP_TYPE_DEFAULT, fresh.size);
		if (fresh.resource == nullptr)
		{
			return false;
		}
		fresh.list = R3DDevice12::lists() - 1;
		if (need < fresh.size)
		{
			fresh.holes.push_back({ need, fresh.size - need });
		}
		Sums.bufferCard += fresh.size;
		unsigned place = 0;
		while (place < Blocks.size() && Blocks[place].resource != nullptr)
		{
			++place;
		}
		if (place == Blocks.size())
		{
			Blocks.push_back(fresh);
		}
		else
		{
			Blocks[place] = fresh;
		}
		data->block = place;
		data->blockOffset = 0;
		return true;
	}

	// The place is free at once: what the card still draws from it comes before the copy that fills it anew.
	void givePlace(R3DResource12::Data *data)
	{
		if (data->block == NO_SLOT || data->block >= Blocks.size())
		{
			return;
		}
		Block &block = Blocks[data->block];
		const UINT size = (data->bytes + 255u) & ~255u;
		size_t at = 0;
		while (at < block.holes.size() && block.holes[at].offset < data->blockOffset)
		{
			++at;
		}
		block.holes.insert(block.holes.begin() + at, { data->blockOffset, size });
		if (at + 1 < block.holes.size() && block.holes[at].offset + block.holes[at].size == block.holes[at + 1].offset)
		{
			block.holes[at].size += block.holes[at + 1].size;
			block.holes.erase(block.holes.begin() + at + 1);
		}
		if (at > 0 && block.holes[at - 1].offset + block.holes[at - 1].size == block.holes[at].offset)
		{
			block.holes[at - 1].size += block.holes[at].size;
			block.holes.erase(block.holes.begin() + at);
		}
		if (block.holes.size() == 1 && block.holes[0].size == block.size)
		{
			Sums.bufferCard -= block.size;
			R3DDevice12::releaseLater(block.resource);
			block.resource = nullptr;
			std::vector<Hole>().swap(block.holes);
		}
		data->block = NO_SLOT;
		data->address = 0;
	}

	// The next piece of a dynamic buffer: one the card is done with, or a new one.
	bool nextPiece(R3DResource12::Data *data)
	{
		for (size_t i = 0; i + 1 < data->pieces.size(); ++i)
		{
			if (R3DDevice12::finished(data->pieces[i].work))
			{
				std::rotate(data->pieces.begin() + i, data->pieces.begin() + i + 1, data->pieces.end());
				data->address = data->pieces.back().address;
				return true;
			}
		}
		R3DResource12::Data::Piece piece = {};
		piece.resource = makeUpload(data->bytes, piece.memory);
		if (piece.resource == nullptr)
		{
			return false;
		}
		piece.address = piece.resource->GetGPUVirtualAddress();
		data->pieces.push_back(piece);
		data->address = piece.address;
		Sums.bufferCard += data->bytes;
		return true;
	}

	// Ronin @bugfix 31/12/2026 DX12: a lost device still gives memory for a lock, as in Direct3D 9; what is written there goes nowhere
	void *lockLost(R3DResource12::Data *data, UINT offset)
	{
		if (data->memory == nullptr && !R3DDevice12::running())
		{
			data->memory = static_cast<unsigned char *>(::_aligned_malloc(data->bytes, 16));
			Sums.bufferMemory += data->memory != nullptr ? data->bytes : 0;
		}
		if (data->memory == nullptr)
		{
			--data->locks;
			return nullptr;
		}
		return data->memory + offset;
	}

	void dropPieces(R3DResource12::Data *data, bool later)
	{
		for (R3DResource12::Data::Piece &piece : data->pieces)
		{
			Sums.bufferCard -= data->bytes;
			if (later)
			{
				R3DDevice12::releaseLater(piece.resource);
			}
			else
			{
				piece.resource->Release();
			}
		}
		data->pieces.clear();
		data->address = 0;
	}

	RECT wholeOf(const Image *image, UINT level)
	{
		const RECT all = { 0, 0, static_cast<LONG>(levelWidth(image, level)), static_cast<LONG>(levelHeight(image, level)) };
		return all;
	}
}

const Format *R3DResource12::findFormat(D3DFORMAT format)
{
	for (const Format &one : Formats)
	{
		if (one.game == format)
		{
			return &one;
		}
	}
	return nullptr;
}

D3DFORMAT R3DResource12::missingFormat(IDirect3D9 *direct3d, UINT adapter)
{
	auto has = [](DXGI_FORMAT format, UINT what)
	{
		D3D12_FEATURE_DATA_FORMAT_SUPPORT support = { format, D3D12_FORMAT_SUPPORT1_NONE, D3D12_FORMAT_SUPPORT2_NONE };
		return SUCCEEDED(R3DDevice12::device()->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) && (support.Support1 & what) == what;
	};
	auto nine = [&](D3DFORMAT format, DWORD usage)
	{
		return SUCCEEDED(direct3d->CheckDeviceFormat(adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, usage, D3DRTYPE_TEXTURE, format));
	};
	for (const Format &one : Formats)
	{
		if (one.resource == NONE)
		{
			continue;
		}
		const DWORD drawn = one.depth ? D3DUSAGE_DEPTHSTENCIL : D3DUSAGE_RENDERTARGET;
		const UINT draws = one.depth ? D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL : D3D12_FORMAT_SUPPORT1_RENDER_TARGET;
		if ((nine(one.game, 0) && !has(one.view, D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_LOAD))
			|| (one.target != NONE && nine(one.game, drawn) && !has(one.target, draws)))
		{
			return one.game;
		}
	}
	return D3DFMT_UNKNOWN;
}

// Ronin @bugfix 28/12/2026 DX12: the first upload page is taken here: a card that gives none would start, and draw nothing.
bool R3DResource12::start()
{
	Running = true;		// stop() frees what a start that fails has made
	Scratch first;
	return startHeaps() && scratch(16, 16, first);
}

void R3DResource12::stop()
{
	if (Running)
	{
		if (R3DDevice12::running())
		{
			R3DDevice12::submit(true);
		}
		lost();
		Running = false;
	}
}

void R3DResource12::lost()
{
	for (Image *image = Images; image != nullptr; image = image->after)
	{
		Sums.imageCard -= cardBytes(image);
		if (image->borrowed)
		{
			image->resource = nullptr;
		}
		drop(image->resource);
		image->view = NO_SLOT;
	}
	for (Spare &one : Spares)
	{
		one.resource->Release();
	}
	std::vector<Spare>().swap(Spares);
	for (R3DResource12::Data *data = Buffers; data != nullptr; data = data->after)
	{
		dropPieces(data, false);
		data->block = NO_SLOT;
		data->address = 0;
		data->dirtyFrom = 0;
		data->dirtyTo = data->bytes;
	}
	for (Block &block : Blocks)
	{
		if (block.resource != nullptr)
		{
			Sums.bufferCard -= block.size;
		}
	}
	endHeaps();
}

void R3DResource12::restored()
{
	Running = startHeaps();
	for (Image *image = Images; Running && image != nullptr; image = image->after)
	{
		if (image->borrowed || !putOnCard(image) || !makeView(image) || image->memory == nullptr)
		{
			continue;
		}
		for (UINT face = 0; face < image->faces; ++face)
		{
			for (UINT level = 0; level < image->levels; ++level)
			{
				copyToCard(image, face, level, nullptr, image->memory + levelOffset(image, face, level), levelPitch(image, level));
			}
		}
	}
}

void R3DResource12::tidy()
{
	const DWORD now = ::GetTickCount();
	for (size_t i = 0; i + 1 < Pages.size(); )
	{
		if (now - Pages[i].time > PAGE_IDLE_MS && R3DDevice12::finished(Pages[i].work))
		{
			Sums.pages -= Pages[i].size;
			Pages[i].resource->Release();
			Pages.erase(Pages.begin() + i);
		}
		else
		{
			++i;
		}
	}
	while (!Spares.empty() && now - Spares.front().time > PAGE_IDLE_MS && R3DDevice12::finished(Spares.front().work))
	{
		Spares.front().resource->Release();
		Spares.erase(Spares.begin());
	}
	SentSince = 0;
}

UINT R3DResource12::levelWidth(const Image *image, UINT level)
{
	return std::max<UINT>(image->width >> level, 1u);
}

UINT R3DResource12::levelHeight(const Image *image, UINT level)
{
	return std::max<UINT>(image->height >> level, 1u);
}

UINT R3DResource12::levelPitch(const Image *image, UINT level)
{
	const UINT width = levelWidth(image, level);
	return image->format->blocks ? (width + 3) / 4 * image->format->bytes : (width * image->format->bytes + 3u) & ~3u;
}

UINT R3DResource12::levelRows(const Image *image, UINT level)
{
	const UINT height = levelHeight(image, level);
	return image->format->blocks ? (height + 3) / 4 : height;
}

size_t R3DResource12::levelOffset(const Image *image, UINT face, UINT level)
{
	size_t one = 0, before = 0;
	for (UINT i = 0; i < image->levels; ++i)
	{
		if (i == level)
		{
			before = one;
		}
		one += static_cast<size_t>(levelPitch(image, i)) * levelRows(image, i);
	}
	return one * face + before;
}

size_t R3DResource12::imageBytes(const Image *image)
{
	size_t one = 0;
	for (UINT i = 0; i < image->levels; ++i)
	{
		one += static_cast<size_t>(levelPitch(image, i)) * levelRows(image, i);
	}
	return one * image->faces;
}

Image *R3DResource12::makeImage(D3DFORMAT format, UINT width, UINT height, UINT levels, UINT faces, UINT samples, DWORD usage, D3DPOOL pool)
{
	const Format *known = findFormat(format);
	if (known == nullptr || width == 0 || height == 0 || (pool != D3DPOOL_SYSTEMMEM && pool != D3DPOOL_SCRATCH && known->resource == NONE && format != FORMAT_NULL))
	{
		R3DDevice12::say("[RENDER] d3d12: no texture of format %u (0x%08x), %ux%u, pool %d", static_cast<unsigned>(format), static_cast<unsigned>(format), width, height, static_cast<int>(pool));
		return nullptr;
	}
	UINT most = 1;
	while ((std::max(width, height) >> most) != 0)
	{
		++most;
	}
	Image *image = new Image();
	image->format = known;
	image->gameFormat = format;
	image->width = width;
	image->height = height;
	image->levels = levels == 0 ? most : std::min(levels, most);
	image->faces = faces;
	image->samples = std::max(samples, 1u);
	image->usage = usage;
	image->pool = pool;
	image->view = NO_SLOT;
	image->dirty = wholeOf(image, 0);
	const bool inMemory = pool == D3DPOOL_SYSTEMMEM || pool == D3DPOOL_SCRATCH;
	if (inMemory ? !makeMemory(image) : (!putOnCard(image) || !makeView(image)))
	{
		if (image->resource != nullptr)
		{
			Sums.imageCard -= cardBytes(image);
			drop(image->resource);
		}
		delete image;
		return nullptr;
	}
	if (!inMemory)
	{
		link(Images, image);
	}
	++Sums.images;
	return image;
}

Image *R3DResource12::borrowImage(ID3D12Resource *resource, D3DFORMAT format, UINT width, UINT height, DWORD usage, D3D12_RESOURCE_STATES state)
{
	Image *image = new Image();
	image->format = findFormat(format);
	image->gameFormat = format;
	image->width = width;
	image->height = height;
	image->levels = image->faces = image->samples = 1;
	image->usage = usage;
	image->pool = D3DPOOL_DEFAULT;
	image->resource = resource;
	image->state = state;
	image->borrowed = true;
	image->view = NO_SLOT;
	link(Images, image);
	++Sums.images;
	return image;
}

void R3DResource12::freeImage(Image *image)
{
	if (image == nullptr)
	{
		return;
	}
	if (image->pool != D3DPOOL_SYSTEMMEM && image->pool != D3DPOOL_SCRATCH)
	{
		unlink(Images, image);
		Sums.imageCard -= cardBytes(image);
		Views.give(image->view);
		if (image->resource != nullptr && !image->borrowed && isPlain(image) && Spares.size() < SPARE_COUNT && imageBytes(image) <= SPARE_SIZE && R3DDevice12::running())
		{
			Spares.push_back({ image->resource, image->state, image->format->resource, image->width, image->height, image->levels, image->faces,
				R3DDevice12::recording(), ::GetTickCount() });
		}
		else if (!image->borrowed)
		{
			R3DDevice12::releaseLater(image->resource);
		}
	}
	if (image->memory != nullptr)
	{
		Sums.imageMemory -= imageBytes(image);
		::_aligned_free(image->memory);
	}
	--Sums.images;
	delete image;
}

void R3DResource12::use(Image *image, D3D12_RESOURCE_STATES state)
{
	if (image->resource != nullptr && image->state != state && R3DDevice12::running())
	{
		barrier(image->resource, image->state, state, image->width, image->height);
		image->state = state;
	}
}

bool R3DResource12::copyToCard(Image *target, UINT face, UINT level, const RECT *rect, const unsigned char *pixels, UINT pitch)
{
	if (target->resource == nullptr || !R3DDevice12::running())
	{
		return false;
	}
	const Format &format = *target->format;
	RECT area = rect != nullptr ? *rect : wholeOf(target, level);
	UINT width = area.right - area.left, height = area.bottom - area.top;
	UINT rows = height, bytes = width * format.bytes;
	if (format.blocks)
	{
		width = (width + 3) & ~3u;
		height = (height + 3) & ~3u;
		rows = height / 4;
		bytes = width / 4 * format.bytes;
	}
	const UINT step = (bytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
	if (SentSince > SEND_LIMIT)
	{
		R3DDevice12::submit(true);
		SentSince = 0;
	}
	Scratch room;
	if (rows == 0 || bytes == 0 || !scratch(static_cast<size_t>(step) * rows, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, room))
	{
		return false;
	}
	for (UINT y = 0; y < rows; ++y)
	{
		memcpy(room.memory + static_cast<size_t>(y) * step, pixels + static_cast<size_t>(y) * pitch, bytes);
	}
	SentSince += static_cast<size_t>(step) * rows;
	use(target, D3D12_RESOURCE_STATE_COPY_DEST);
	D3D12_TEXTURE_COPY_LOCATION to = {};
	to.pResource = target->resource;
	to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	to.SubresourceIndex = level + face * target->levels;
	D3D12_TEXTURE_COPY_LOCATION from = {};
	from.pResource = room.resource;
	from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	from.PlacedFootprint.Offset = room.offset;
	from.PlacedFootprint.Footprint = { format.resource, width, height, 1, step };
	R3DDevice12::step(R3DDevice12::STEP_COPY, width, height, level, format.resource);
	R3DDevice12::list()->CopyTextureRegion(&to, area.left, area.top, 0, &from, nullptr);
	return true;
}

bool R3DResource12::readFromCard(Image *source, UINT face, UINT level, unsigned char *pixels, UINT pitch)
{
	if (source->resource == nullptr || source->samples > 1 || !R3DDevice12::running())
	{
		return false;
	}
	const D3D12_RESOURCE_DESC desc = source->resource->GetDesc();
	const UINT index = level + face * source->levels;
	D3D12_PLACED_SUBRESOURCE_FOOTPRINT place = {};
	UINT64 bytes = 0;
	R3DDevice12::device()->GetCopyableFootprints(&desc, index, 1, 0, &place, nullptr, nullptr, &bytes);
	ID3D12Resource *copy = makeBuffer(D3D12_HEAP_TYPE_READBACK, static_cast<size_t>(bytes));
	if (copy == nullptr)
	{
		return false;
	}
	D3D12_TEXTURE_COPY_LOCATION to = {};
	to.pResource = copy;
	to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	to.PlacedFootprint = place;
	D3D12_TEXTURE_COPY_LOCATION from = {};
	from.pResource = source->resource;
	from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	from.SubresourceIndex = index;
	const D3D12_RESOURCE_STATES before = source->state;
	use(source, D3D12_RESOURCE_STATE_COPY_SOURCE);
	R3DDevice12::list()->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
	use(source, before);
	R3DDevice12::submit(true);
	void *data = nullptr;
	bool done = false;
	if (R3DDevice12::running() && R3DDevice12::went(copy->Map(0, nullptr, &data), "the readback's Map"))
	{
		const UINT rowBytes = std::min<UINT>(levelPitch(source, level), place.Footprint.RowPitch);
		for (UINT y = 0; y < levelRows(source, level); ++y)
		{
			memcpy(pixels + static_cast<size_t>(y) * pitch, static_cast<const unsigned char *>(data) + static_cast<size_t>(y) * place.Footprint.RowPitch, std::min(rowBytes, pitch));
		}
		const D3D12_RANGE none = { 0, 0 };
		copy->Unmap(0, &none);
		done = true;
	}
	copy->Release();
	return done;
}

ID3D12DescriptorHeap *R3DResource12::viewHeap()
{
	return Views.heap;
}

D3D12_GPU_DESCRIPTOR_HANDLE R3DResource12::viewOf(unsigned slot)
{
	D3D12_GPU_DESCRIPTOR_HANDLE handle = Views.heap->GetGPUDescriptorHandleForHeapStart();
	handle.ptr += static_cast<UINT64>(slot == NO_SLOT ? 0 : slot) * Views.step;
	return handle;
}

D3D12_CPU_DESCRIPTOR_HANDLE R3DResource12::targetOf(unsigned slot)
{
	return Targets.at(slot);
}

D3D12_CPU_DESCRIPTOR_HANDLE R3DResource12::depthOf(unsigned slot)
{
	return Depths.at(slot);
}

bool R3DResource12::scratch(size_t bytes, size_t align, Scratch &out)
{
	if (!R3DDevice12::running())
	{
		return false;
	}
	size_t at = Pages.empty() ? 0 : (Pages.back().used + align - 1) / align * align;
	if (Pages.empty() || at + bytes > Pages.back().size)
	{
		// a page the card is done with, the smallest that holds it, else a new one
		size_t best = Pages.size();
		for (size_t i = 0; i + 1 < Pages.size(); ++i)
		{
			if (Pages[i].size >= bytes && (best == Pages.size() || Pages[i].size < Pages[best].size) && R3DDevice12::finished(Pages[i].work))
			{
				best = i;
			}
		}
		if (best < Pages.size())
		{
			std::rotate(Pages.begin() + best, Pages.begin() + best + 1, Pages.end());
		}
		else
		{
			Page page = {};
			page.size = std::max(bytes, PAGE);
			page.resource = makeUpload(page.size, page.memory);
			if (page.resource == nullptr)
			{
				return false;
			}
			page.address = page.resource->GetGPUVirtualAddress();
			Sums.pages += page.size;
			Pages.push_back(page);
		}
		Pages.back().used = 0;
		at = 0;
	}
	Page &page = Pages.back();
	page.used = at + bytes;
	page.work = R3DDevice12::recording();
	page.time = ::GetTickCount();
	Sums.uploaded += bytes;
	out.resource = page.resource;
	out.offset = at;
	out.memory = page.memory + at;
	out.address = page.address + at;
	return true;
}

R3DResource12::Data *R3DResource12::makeData(UINT bytes, DWORD usage, D3DPOOL pool)
{
	if (bytes == 0)
	{
		return nullptr;
	}
	R3DResource12::Data *data = new R3DResource12::Data();
	data->bytes = bytes;
	data->usage = usage;
	data->pool = pool;
	data->block = NO_SLOT;
	if (isDynamic(data))
	{
		if (!nextPiece(data) && R3DDevice12::running())
		{
			delete data;
			return nullptr;
		}
	}
	else
	{
		data->memory = static_cast<unsigned char *>(::_aligned_malloc(bytes, 16));
		if (data->memory == nullptr)
		{
			delete data;
			return nullptr;
		}
		memset(data->memory, 0, bytes);
		Sums.bufferMemory += bytes;
		data->dirtyTo = bytes;
	}
	link(Buffers, data);
	++Sums.buffers;
	return data;
}

void R3DResource12::freeData(R3DResource12::Data *data)
{
	if (data == nullptr)
	{
		return;
	}
	unlink(Buffers, data);
	dropPieces(data, true);
	givePlace(data);
	if (data->memory != nullptr)
	{
		Sums.bufferMemory -= data->bytes;
		::_aligned_free(data->memory);
	}
	--Sums.buffers;
	delete data;
}

void *R3DResource12::lockData(R3DResource12::Data *data, UINT offset, UINT bytes, DWORD flags)
{
	if (offset >= data->bytes)
	{
		return nullptr;
	}
	if (bytes == 0 || bytes > data->bytes - offset)
	{
		bytes = data->bytes - offset;
	}
	++data->locks;
	if (!isDynamic(data))
	{
		if ((flags & D3DLOCK_READONLY) == 0)
		{
			const bool clean = data->dirtyFrom >= data->dirtyTo;
			data->dirtyFrom = clean ? offset : std::min(data->dirtyFrom, offset);
			data->dirtyTo = clean ? offset + bytes : std::max(data->dirtyTo, offset + bytes);
		}
		return data->memory + offset;
	}
	if (!R3DDevice12::running() || (data->pieces.empty() && !nextPiece(data)))
	{
		return lockLost(data, offset);
	}
	if ((flags & (D3DLOCK_NOOVERWRITE | D3DLOCK_READONLY)) == 0 && !R3DDevice12::finished(data->pieces.back().work))
	{
		const unsigned char *old = data->pieces.back().memory;
		if (!nextPiece(data))
		{
			return lockLost(data, offset);
		}
		if ((flags & D3DLOCK_DISCARD) == 0)
		{
			// what is there must stay, and the card may be reading it
			memcpy(data->pieces.back().memory, old, data->bytes);
			++Sums.slowLocks;
		}
	}
	return data->pieces.back().memory + offset;
}

void R3DResource12::unlockData(R3DResource12::Data *data)
{
	if (data->locks > 0)
	{
		--data->locks;
	}
}

D3D12_GPU_VIRTUAL_ADDRESS R3DResource12::useData(R3DResource12::Data *data)
{
	if (!R3DDevice12::running())
	{
		return 0;
	}
	if (isDynamic(data))
	{
		if (data->pieces.empty() && !nextPiece(data))
		{
			return 0;
		}
		data->pieces.back().work = R3DDevice12::recording();
		return data->address;
	}
	if (data->block == NO_SLOT)
	{
		if (!takePlace(data))
		{
			return 0;
		}
		data->dirtyFrom = 0;
		data->dirtyTo = data->bytes;
		data->address = Blocks[data->block].resource->GetGPUVirtualAddress() + data->blockOffset;
	}
	Block &block = Blocks[data->block];
	if (data->dirtyFrom < data->dirtyTo)
	{
		Scratch room;
		const UINT bytes = data->dirtyTo - data->dirtyFrom;
		if (!scratch(bytes, 16, room))
		{
			return 0;
		}
		memcpy(room.memory, data->memory + data->dirtyFrom, bytes);
		setBlockState(block, D3D12_RESOURCE_STATE_COPY_DEST);
		R3DDevice12::step(R3DDevice12::STEP_COPY, bytes, 1, data->block, data->blockOffset + data->dirtyFrom);
		R3DDevice12::list()->CopyBufferRegion(block.resource, data->blockOffset + data->dirtyFrom, room.resource, room.offset, bytes);
		data->dirtyFrom = data->dirtyTo = 0;
	}
	setBlockState(block, BUFFER_READ);
	return data->address;
}

const Totals &R3DResource12::totals()
{
	return Sums;
}

// ---- the surface

R3DSurface12::R3DSurface12(IDirect3DDevice9 *device, IUnknown *owner, Image *image, UINT face, UINT level)
	: References(owner != nullptr ? 0 : 1), Device(device), Owner(owner), Picture(image), Face(face), Level(level), Target(NO_SLOT), TargetStart(0),
	Locked(false), LockedRect(), LockedFlags(0)
{
}

R3DSurface12::~R3DSurface12()
{
	forgetTarget();
	if (Owner == nullptr)
	{
		freeImage(Picture);
	}
}

unsigned R3DSurface12::target()
{
	if (Target != NO_SLOT && TargetStart == R3DDevice12::starts())
	{
		return Target;
	}
	Target = NO_SLOT;
	if (Picture->resource == nullptr || Picture->format->target == NONE || !R3DDevice12::running())
	{
		return NO_SLOT;
	}
	Heap &heap = Picture->format->depth ? Depths : Targets;
	Target = heap.take();
	TargetStart = R3DDevice12::starts();
	if (Target == NO_SLOT)
	{
		return NO_SLOT;
	}
	const bool many = Picture->samples > 1;
	if (Picture->format->depth)
	{
		D3D12_DEPTH_STENCIL_VIEW_DESC view = {};
		view.Format = Picture->format->target;
		view.ViewDimension = many ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
		view.Texture2D.MipSlice = many ? 0 : Level;
		R3DDevice12::device()->CreateDepthStencilView(Picture->resource, &view, heap.at(Target));
	}
	else
	{
		D3D12_RENDER_TARGET_VIEW_DESC view = {};
		view.Format = Picture->format->target;
		if (many)
		{
			view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
		}
		else if (Picture->faces > 1)
		{
			view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
			view.Texture2DArray.MipSlice = Level;
			view.Texture2DArray.FirstArraySlice = Face;
			view.Texture2DArray.ArraySize = 1;
		}
		else
		{
			view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
			view.Texture2D.MipSlice = Level;
		}
		R3DDevice12::device()->CreateRenderTargetView(Picture->resource, &view, heap.at(Target));
	}
	return Target;
}

void R3DSurface12::forgetTarget()
{
	if (Target != NO_SLOT && TargetStart == R3DDevice12::starts())
	{
		(Picture->format->depth ? Depths : Targets).give(Target);
	}
	Target = NO_SLOT;
}

HRESULT R3DSurface12::QueryInterface(REFIID id, void **object)
{
	if (object == nullptr)
	{
		return E_POINTER;
	}
	if (id == __uuidof(IUnknown) || id == __uuidof(IDirect3DResource9) || id == __uuidof(IDirect3DSurface9))
	{
		AddRef();
		*object = this;
		return S_OK;
	}
	*object = nullptr;
	return E_NOINTERFACE;
}

ULONG R3DSurface12::AddRef()
{
	return Owner != nullptr ? Owner->AddRef() : static_cast<ULONG>(::InterlockedIncrement(&References));
}

ULONG R3DSurface12::Release()
{
	if (Owner != nullptr)
	{
		return Owner->Release();
	}
	const LONG left = ::InterlockedDecrement(&References);
	if (left == 0)
	{
		delete this;
	}
	return static_cast<ULONG>(left);
}

HRESULT R3DSurface12::GetDevice(IDirect3DDevice9 **device)
{
	*device = Device;
	Device->AddRef();
	return D3D_OK;
}

HRESULT R3DSurface12::GetContainer(REFIID id, void **container)
{
	return Owner != nullptr ? Owner->QueryInterface(id, container) : Device->QueryInterface(id, container);
}

HRESULT R3DSurface12::GetDesc(D3DSURFACE_DESC *desc)
{
	desc->Format = Picture->gameFormat;
	desc->Type = D3DRTYPE_SURFACE;
	desc->Usage = Picture->usage;
	desc->Pool = Picture->pool;
	desc->MultiSampleType = Picture->samples > 1 ? static_cast<D3DMULTISAMPLE_TYPE>(Picture->samples) : D3DMULTISAMPLE_NONE;
	desc->MultiSampleQuality = 0;
	desc->Width = levelWidth(Picture, Level);
	desc->Height = levelHeight(Picture, Level);
	return D3D_OK;
}

HRESULT R3DSurface12::LockRect(D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags)
{
	const bool fresh = Picture->memory == nullptr;
	if (locked == nullptr || Locked || Picture->samples > 1 || !makeMemory(Picture))
	{
		return D3DERR_INVALIDCALL;
	}
	const bool onCard = Picture->pool != D3DPOOL_SYSTEMMEM && Picture->pool != D3DPOOL_SCRATCH;
	const UINT pitch = levelPitch(Picture, Level);
	unsigned char *memory = Picture->memory + levelOffset(Picture, Face, Level);
	// what a draw wrote is only on the card; so is what was there before the first lock
	const bool drawn = (Picture->usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) != 0 || Picture->borrowed;
	if (onCard && (fresh || drawn) && (flags & D3DLOCK_DISCARD) == 0 && !readFromCard(Picture, Face, Level, memory, pitch) && R3DDevice12::running())
	{
		return D3DERR_INVALIDCALL;
	}
	Locked = true;
	LockedFlags = flags;
	LockedRect = rect != nullptr ? *rect : wholeOf(Picture, Level);
	const Format &format = *Picture->format;
	locked->Pitch = static_cast<INT>(pitch);
	locked->pBits = memory + (format.blocks ? static_cast<size_t>(LockedRect.top / 4) * pitch + LockedRect.left / 4 * format.bytes
		: static_cast<size_t>(LockedRect.top) * pitch + LockedRect.left * format.bytes);
	if (!onCard && (flags & (D3DLOCK_READONLY | D3DLOCK_NO_DIRTY_UPDATE)) == 0)
	{
		const RECT all = wholeOf(Picture, 0);
		const RECT wide = { std::min(LockedRect.left << Level, all.right), std::min(LockedRect.top << Level, all.bottom),
			LockedRect.right >= static_cast<LONG>(levelWidth(Picture, Level)) ? all.right : LockedRect.right << Level,
			LockedRect.bottom >= static_cast<LONG>(levelHeight(Picture, Level)) ? all.bottom : LockedRect.bottom << Level };
		::UnionRect(&Picture->dirty, &Picture->dirty, &wide);
	}
	return D3D_OK;
}

HRESULT R3DSurface12::UnlockRect()
{
	if (!Locked)
	{
		return D3DERR_INVALIDCALL;
	}
	Locked = false;
	if (Picture->pool != D3DPOOL_SYSTEMMEM && Picture->pool != D3DPOOL_SCRATCH && (LockedFlags & D3DLOCK_READONLY) == 0)
	{
		const UINT pitch = levelPitch(Picture, Level);
		const Format &format = *Picture->format;
		RECT area = LockedRect;
		if (format.blocks)
		{
			area.left &= ~3;
			area.top &= ~3;
		}
		const unsigned char *memory = Picture->memory + levelOffset(Picture, Face, Level)
			+ (format.blocks ? static_cast<size_t>(area.top / 4) * pitch + area.left / 4 * format.bytes : static_cast<size_t>(area.top) * pitch + area.left * format.bytes);
		copyToCard(Picture, Face, Level, &area, memory, pitch);
	}
	return D3D_OK;
}

// ---- the textures

template <class I, D3DRESOURCETYPE T, UINT F> R3DTextureBase12<I, T, F>::R3DTextureBase12(IDirect3DDevice9 *device, Image *image)
	: Picture(image), References(1), Device(device), Priority(0), Lod(0)
{
}

template <class I, D3DRESOURCETYPE T, UINT F> R3DTextureBase12<I, T, F>::~R3DTextureBase12()
{
	for (R3DSurface12 *surface : Surfaces)
	{
		delete surface;
	}
	freeImage(Picture);
}

template <class I, D3DRESOURCETYPE T, UINT F> R3DSurface12 *R3DTextureBase12<I, T, F>::surface(UINT face, UINT level)
{
	if (face >= F || level >= Picture->levels)
	{
		return nullptr;
	}
	if (Surfaces.empty())
	{
		Surfaces.resize(static_cast<size_t>(F) * Picture->levels, nullptr);
	}
	R3DSurface12 *&one = Surfaces[static_cast<size_t>(face) * Picture->levels + level];
	if (one == nullptr)
	{
		one = new R3DSurface12(Device, this, Picture, face, level);
	}
	return one;
}

template <class I, D3DRESOURCETYPE T, UINT F> HRESULT R3DTextureBase12<I, T, F>::QueryInterface(REFIID id, void **object)
{
	if (object == nullptr)
	{
		return E_POINTER;
	}
	if (id == __uuidof(IUnknown) || id == __uuidof(IDirect3DResource9) || id == __uuidof(IDirect3DBaseTexture9) || id == __uuidof(I))
	{
		AddRef();
		*object = static_cast<I *>(this);
		return S_OK;
	}
	*object = nullptr;
	return E_NOINTERFACE;
}

template <class I, D3DRESOURCETYPE T, UINT F> ULONG R3DTextureBase12<I, T, F>::AddRef()
{
	return static_cast<ULONG>(::InterlockedIncrement(&References));
}

template <class I, D3DRESOURCETYPE T, UINT F> ULONG R3DTextureBase12<I, T, F>::Release()
{
	const LONG left = ::InterlockedDecrement(&References);
	if (left == 0)
	{
		delete this;
	}
	return static_cast<ULONG>(left);
}

template <class I, D3DRESOURCETYPE T, UINT F> HRESULT R3DTextureBase12<I, T, F>::GetDevice(IDirect3DDevice9 **device)
{
	*device = Device;
	Device->AddRef();
	return D3D_OK;
}

template class R3DTextureBase12<IDirect3DTexture9, D3DRTYPE_TEXTURE, 1>;
template class R3DTextureBase12<IDirect3DCubeTexture9, D3DRTYPE_CUBETEXTURE, 6>;

HRESULT R3DTexture12::GetLevelDesc(UINT level, D3DSURFACE_DESC *desc)
{
	R3DSurface12 *one = surface(0, level);
	return one != nullptr ? one->GetDesc(desc) : D3DERR_INVALIDCALL;
}

HRESULT R3DTexture12::GetSurfaceLevel(UINT level, IDirect3DSurface9 **out)
{
	*out = surface(0, level);
	if (*out == nullptr)
	{
		return D3DERR_INVALIDCALL;
	}
	(*out)->AddRef();
	return D3D_OK;
}

HRESULT R3DTexture12::LockRect(UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags)
{
	R3DSurface12 *one = surface(0, level);
	return one != nullptr ? one->LockRect(locked, rect, flags) : D3DERR_INVALIDCALL;
}

HRESULT R3DTexture12::UnlockRect(UINT level)
{
	R3DSurface12 *one = surface(0, level);
	return one != nullptr ? one->UnlockRect() : D3DERR_INVALIDCALL;
}

HRESULT R3DTexture12::AddDirtyRect(const RECT *rect)
{
	const RECT all = wholeOf(Picture, 0);
	::UnionRect(&Picture->dirty, &Picture->dirty, rect != nullptr ? rect : &all);
	return D3D_OK;
}

HRESULT R3DCube12::GetLevelDesc(UINT level, D3DSURFACE_DESC *desc)
{
	R3DSurface12 *one = surface(0, level);
	return one != nullptr ? one->GetDesc(desc) : D3DERR_INVALIDCALL;
}

HRESULT R3DCube12::GetCubeMapSurface(D3DCUBEMAP_FACES face, UINT level, IDirect3DSurface9 **out)
{
	*out = surface(face, level);
	if (*out == nullptr)
	{
		return D3DERR_INVALIDCALL;
	}
	(*out)->AddRef();
	return D3D_OK;
}

HRESULT R3DCube12::LockRect(D3DCUBEMAP_FACES face, UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags)
{
	R3DSurface12 *one = surface(face, level);
	return one != nullptr ? one->LockRect(locked, rect, flags) : D3DERR_INVALIDCALL;
}

HRESULT R3DCube12::UnlockRect(D3DCUBEMAP_FACES face, UINT level)
{
	R3DSurface12 *one = surface(face, level);
	return one != nullptr ? one->UnlockRect() : D3DERR_INVALIDCALL;
}

HRESULT R3DCube12::AddDirtyRect(D3DCUBEMAP_FACES, const RECT *rect)
{
	const RECT all = wholeOf(Picture, 0);
	::UnionRect(&Picture->dirty, &Picture->dirty, rect != nullptr ? rect : &all);
	return D3D_OK;
}

Image *R3DImageOf12(IDirect3DBaseTexture9 *texture)
{
	if (texture == nullptr)
	{
		return nullptr;
	}
	return texture->GetType() == D3DRTYPE_CUBETEXTURE ? static_cast<R3DCube12 *>(texture)->Picture : static_cast<R3DTexture12 *>(texture)->Picture;
}

// ---- the buffers

template <class I, D3DRESOURCETYPE T> R3DBufferBase12<I, T>::R3DBufferBase12(IDirect3DDevice9 *device, UINT bytes, DWORD usage, D3DPOOL pool)
	: Data(makeData(bytes, usage, pool)), References(1), Device(device)
{
}

template <class I, D3DRESOURCETYPE T> R3DBufferBase12<I, T>::~R3DBufferBase12()
{
	freeData(Data);
}

template <class I, D3DRESOURCETYPE T> HRESULT R3DBufferBase12<I, T>::QueryInterface(REFIID id, void **object)
{
	if (object == nullptr)
	{
		return E_POINTER;
	}
	if (id == __uuidof(IUnknown) || id == __uuidof(IDirect3DResource9) || id == __uuidof(I))
	{
		AddRef();
		*object = static_cast<I *>(this);
		return S_OK;
	}
	*object = nullptr;
	return E_NOINTERFACE;
}

template <class I, D3DRESOURCETYPE T> ULONG R3DBufferBase12<I, T>::AddRef()
{
	return static_cast<ULONG>(::InterlockedIncrement(&References));
}

template <class I, D3DRESOURCETYPE T> ULONG R3DBufferBase12<I, T>::Release()
{
	const LONG left = ::InterlockedDecrement(&References);
	if (left == 0)
	{
		delete this;
	}
	return static_cast<ULONG>(left);
}

template <class I, D3DRESOURCETYPE T> HRESULT R3DBufferBase12<I, T>::GetDevice(IDirect3DDevice9 **device)
{
	*device = Device;
	Device->AddRef();
	return D3D_OK;
}

template <class I, D3DRESOURCETYPE T> HRESULT R3DBufferBase12<I, T>::Lock(UINT offset, UINT bytes, void **data, DWORD flags)
{
	*data = lockData(Data, offset, bytes, flags);
	return *data != nullptr ? D3D_OK : D3DERR_INVALIDCALL;
}

template <class I, D3DRESOURCETYPE T> HRESULT R3DBufferBase12<I, T>::Unlock()
{
	unlockData(Data);
	return D3D_OK;
}

template class R3DBufferBase12<IDirect3DVertexBuffer9, D3DRTYPE_VERTEXBUFFER>;
template class R3DBufferBase12<IDirect3DIndexBuffer9, D3DRTYPE_INDEXBUFFER>;

HRESULT R3DVertexBuffer12::GetDesc(D3DVERTEXBUFFER_DESC *desc)
{
	desc->Format = D3DFMT_VERTEXDATA;
	desc->Type = D3DRTYPE_VERTEXBUFFER;
	desc->Usage = Data->usage;
	desc->Pool = Data->pool;
	desc->Size = Data->bytes;
	desc->FVF = Fvf;
	return D3D_OK;
}

HRESULT R3DIndexBuffer12::GetDesc(D3DINDEXBUFFER_DESC *desc)
{
	desc->Format = IndexFormat;
	desc->Type = D3DRTYPE_INDEXBUFFER;
	desc->Usage = Data->usage;
	desc->Pool = Data->pool;
	desc->Size = Data->bytes;
	return D3D_OK;
}
