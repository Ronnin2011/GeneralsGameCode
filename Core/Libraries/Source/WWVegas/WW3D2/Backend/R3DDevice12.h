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

// FILE: R3DDevice12.h
// Author: Ronin, December 2026

// Ronin @feature 28/12/2026 DX12: the Direct3D 12 device: the card, the window's buffers, the frame, and a new start after the
// driver stopped. No engine headers here: a small test program runs this file alone.

#pragma once

#include <windows.h>
#include <d3d12.h>
#include <cstring>
#include <type_traits>

// Ronin @perf 31/12/2026 DX12: a command list's calls, written down here and made on the real list by a second thread: so the driver's part of a
// draw is off the game's thread. What a call points at is copied; an object it names must live until the card is done with the frame.
class R3DList12
{
public:
	struct Head
	{
		void		(*play)(ID3D12GraphicsCommandList *list, const void *call);		// nullptr = nothing, the ring starts anew
		unsigned	size : 31, always : 1;
	};

	// any other call in its turn; `always` = even after one that failed
	template <class CALL> void put(const CALL &call, bool always = false)
	{
		static_assert(std::is_trivially_copyable<CALL>::value && alignof(CALL) <= 8, "it is kept as plain bytes");
		const unsigned size = static_cast<unsigned>((sizeof(Head) + sizeof(CALL) + sizeof(Head) - 1) / sizeof(Head) * sizeof(Head));
		if (size > Left)
		{
			more(size);
		}
		Head *head = reinterpret_cast<Head *>(Next);
		head->play = [](ID3D12GraphicsCommandList *list, const void *what) { (*static_cast<const CALL *>(what))(list); };
		head->size = size;
		head->always = always;
		memcpy(head + 1, &call, sizeof(CALL));
		Next += size;
		Left -= size;
	}
	void send();		// what is written so far goes to the second thread

	void OMSetRenderTargets(UINT count, const D3D12_CPU_DESCRIPTOR_HANDLE *colors, BOOL inRow, const D3D12_CPU_DESCRIPTOR_HANDLE *depth)
	{
		struct { D3D12_CPU_DESCRIPTOR_HANDLE color[D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT], depth; } all = {};
		for (UINT i = 0; i < count; ++i)
		{
			all.color[i] = colors[i];
		}
		const bool hasDepth = depth != nullptr;
		all.depth = hasDepth ? *depth : all.depth;
		put([=](ID3D12GraphicsCommandList *list) { list->OMSetRenderTargets(count, count != 0 ? all.color : nullptr, inRow, hasDepth ? &all.depth : nullptr); });
	}
	void RSSetViewports(UINT, const D3D12_VIEWPORT *views)			// one
	{
		put([view = *views](ID3D12GraphicsCommandList *list) { list->RSSetViewports(1, &view); });
	}
	void RSSetScissorRects(UINT, const D3D12_RECT *rects)			// one
	{
		put([rect = *rects](ID3D12GraphicsCommandList *list) { list->RSSetScissorRects(1, &rect); });
	}
	void SetDescriptorHeaps(UINT count, ID3D12DescriptorHeap *const *heaps)
	{
		put([count, first = heaps[0], second = count > 1 ? heaps[1] : nullptr](ID3D12GraphicsCommandList *list)
		{
			ID3D12DescriptorHeap *const both[2] = { first, second };
			list->SetDescriptorHeaps(count, both);
		});
	}
	void SetGraphicsRootSignature(ID3D12RootSignature *root)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->SetGraphicsRootSignature(root); });
	}
	void SetPipelineState(ID3D12PipelineState *state)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->SetPipelineState(state); });
	}
	template <size_t COUNT> void SetGraphicsRoot32BitConstants(UINT place, UINT count, const float (&values)[COUNT], UINT first)
	{
		struct { float value[COUNT]; } all;
		memcpy(all.value, values, sizeof(all.value));
		put([=](ID3D12GraphicsCommandList *list) { list->SetGraphicsRoot32BitConstants(place, count, all.value, first); });
	}
	void SetGraphicsRootDescriptorTable(UINT place, D3D12_GPU_DESCRIPTOR_HANDLE table)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->SetGraphicsRootDescriptorTable(place, table); });
	}
	void SetGraphicsRootConstantBufferView(UINT place, D3D12_GPU_VIRTUAL_ADDRESS address)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->SetGraphicsRootConstantBufferView(place, address); });
	}
	void IASetPrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY topology)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->IASetPrimitiveTopology(topology); });
	}
	void IASetVertexBuffers(UINT place, UINT, const D3D12_VERTEX_BUFFER_VIEW *views)		// one
	{
		put([place, view = *views](ID3D12GraphicsCommandList *list) { list->IASetVertexBuffers(place, 1, &view); });
	}
	void IASetIndexBuffer(const D3D12_INDEX_BUFFER_VIEW *views)
	{
		put([view = *views](ID3D12GraphicsCommandList *list) { list->IASetIndexBuffer(&view); });
	}
	void OMSetStencilRef(UINT value)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->OMSetStencilRef(value); });
	}
	void OMSetBlendFactor(const float (&factor)[4])
	{
		struct { float value[4]; } all;
		memcpy(all.value, factor, sizeof(all.value));
		put([=](ID3D12GraphicsCommandList *list) { list->OMSetBlendFactor(all.value); });
	}
	void DrawInstanced(UINT corners, UINT instances, UINT first, UINT firstInstance)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->DrawInstanced(corners, instances, first, firstInstance); });
	}
	void DrawIndexedInstanced(UINT corners, UINT instances, UINT first, INT base, UINT firstInstance)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->DrawIndexedInstanced(corners, instances, first, base, firstInstance); });
	}
	void ClearRenderTargetView(D3D12_CPU_DESCRIPTOR_HANDLE target, const float *rgba, UINT count, const D3D12_RECT *rects)
	{
		struct { float value[4]; } color;
		memcpy(color.value, rgba, sizeof(color.value));
		if (count == 0)
		{
			put([=](ID3D12GraphicsCommandList *list) { list->ClearRenderTargetView(target, color.value, 0, nullptr); });
		}
		for (UINT i = 0; i < count; ++i)
		{
			put([target, color, rect = rects[i]](ID3D12GraphicsCommandList *list) { list->ClearRenderTargetView(target, color.value, 1, &rect); });
		}
	}
	void ClearDepthStencilView(D3D12_CPU_DESCRIPTOR_HANDLE target, D3D12_CLEAR_FLAGS which, float z, UINT8 stencil, UINT count, const D3D12_RECT *rects)
	{
		if (count == 0)
		{
			put([=](ID3D12GraphicsCommandList *list) { list->ClearDepthStencilView(target, which, z, stencil, 0, nullptr); });
		}
		for (UINT i = 0; i < count; ++i)
		{
			put([target, which, z, stencil, rect = rects[i]](ID3D12GraphicsCommandList *list) { list->ClearDepthStencilView(target, which, z, stencil, 1, &rect); });
		}
	}
	void ResourceBarrier(UINT, const D3D12_RESOURCE_BARRIER *barriers)		// one
	{
		put([barrier = *barriers](ID3D12GraphicsCommandList *list) { list->ResourceBarrier(1, &barrier); });
	}
	void CopyTextureRegion(const D3D12_TEXTURE_COPY_LOCATION *to, UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION *from, const D3D12_BOX *box)
	{
		put([target = *to, x, y, z, source = *from, whole = box == nullptr, part = box != nullptr ? *box : D3D12_BOX()](ID3D12GraphicsCommandList *list)
		{
			list->CopyTextureRegion(&target, x, y, z, &source, whole ? nullptr : &part);
		});
	}
	void CopyBufferRegion(ID3D12Resource *to, UINT64 toOffset, ID3D12Resource *from, UINT64 fromOffset, UINT64 bytes)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->CopyBufferRegion(to, toOffset, from, fromOffset, bytes); });
	}
	void CopyResource(ID3D12Resource *to, ID3D12Resource *from)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->CopyResource(to, from); });
	}
	void ResolveSubresource(ID3D12Resource *to, UINT toIndex, ID3D12Resource *from, UINT fromIndex, DXGI_FORMAT format)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->ResolveSubresource(to, toIndex, from, fromIndex, format); });
	}
	void EndQuery(ID3D12QueryHeap *heap, D3D12_QUERY_TYPE type, UINT index)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->EndQuery(heap, type, index); });
	}
	void ResolveQueryData(ID3D12QueryHeap *heap, D3D12_QUERY_TYPE type, UINT first, UINT count, ID3D12Resource *to, UINT64 offset)
	{
		put([=](ID3D12GraphicsCommandList *list) { list->ResolveQueryData(heap, type, first, count, to, offset); });
	}

private:
	void more(unsigned size);

	unsigned char	*Next = nullptr;
	unsigned		Left = 0;		// bytes at Next
	unsigned		End = 0;		// of them, counted from the start of the thread
};

namespace R3DDevice12
{
	typedef void (*LogFunction)(const char *text);
	// Ronin @feature 28/12/2026 DX12: TRUE before the lost device goes, FALSE once the new one stands: for all who own things on the card
	typedef void (*OwnerFunction)(bool lost);

	struct Settings
	{
		HWND			window;
		unsigned		width;			// the game's picture; the window may be another size, the last pass scales
		unsigned		height;
		bool			vsync;
		bool			checker;		// Direct3D's own error checker: slow, for tests
		LogFunction		log;			// may be nullptr
		OwnerFunction	owners;			// may be nullptr
	};

	// Ronin @feature 28/12/2026 DX12: the card the device would take, or in `text` why there is none
	bool	findCard(char *text, size_t size);

	bool	start(const Settings &settings);
	// Ronin @feature 28/12/2026 DX12: the last step of a start. Until then the window is untouched, and Direct3D 9 can still take it.
	bool	openWindow();
	void	stop();
	bool	running();						// false while the device is lost, too
	unsigned	starts();					// how many devices there were; another number = everything on the card is gone

	bool	resize(unsigned width, unsigned height);
	void	setVSync(bool on);
	bool	vsync();
	// Ronin @feature 28/12/2026 DX12: DX8Wrapper::Set_Gamma's values, drawn by the last pass; 1, 0, 1 = the picture as it is
	void	setBrightness(float gamma, float bright, float contrast, bool useLimit);

	// Ronin @feature 28/12/2026 DX12: a frame: beginFrame waits for the card where it is behind and brings a lost device back.
	// FALSE = no device this time, draw nothing.
	bool	beginFrame();
	void	clear(bool color, const float rgba[4], bool depth, float z, bool stencil, unsigned value);
	void	endFrame();						// the last pass, then the window shows it
	bool	readFrame(void *bgra, unsigned pitch);	// the picture so far, rows from the top; waits for the card

	ID3D12Device				*device();
	R3DList12	*list();						// open between start and stop, in a frame or not
	void	submit(bool wait);				// what the list holds goes to the card now; the list stays open. After a wait nothing uses what it named.
	void	releaseLater(IUnknown *object);		// once the card is done with the frames that may use it

	// Ronin @feature 28/12/2026 DX12: the work being recorded has a number; finished() tells when the card has done all up to one
	unsigned long long	recording();
	unsigned long long	timerFrequency();		// of the card's clock, ticks a second
	bool	finished(unsigned long long work);
	unsigned	lists();						// another number = a fresh list
	unsigned	binds();						// another number = targets, pipeline and all else are to be bound again
	void	touched();						// a pass of its own has bound things
	unsigned	cardMemory();					// MB
	ID3D12Resource	*picture();					// the game's picture (render target between two calls) and its depth buffer (depth write)
	ID3D12Resource	*depth();
	void	say(const char *format, ...);			// a line for the log
	bool	went(long result, const char *what);	// a failed call: logs it, and marks a lost device

	unsigned	checkerMessages();			// how many the error checker had since the start
	// Ronin @diagnostic 28/12/2026 DX12: what the card is about to get, for the log after a stop; the numbers are told as they are
	enum StepKind { STEP_DRAW, STEP_PASS, STEP_CLEAR, STEP_COPY, STEP_CHANGE, STEP_TIME };
	void	step(StepKind kind, unsigned a = 0, unsigned b = 0, unsigned c = 0, unsigned d = 0, unsigned long long vertex = 0, unsigned long long pixel = 0);
}

