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

// FILE: R3DDevice12.cpp
// Author: Ronin, December 2026

#include "R3DDevice12.h"

#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "R3DPresent12.h"

namespace
{
	const unsigned SLOTS = 3;				// frames the processor may be ahead with
	const unsigned WINDOW_BUFFERS = 6;		// Windows keeps one for two refreshes of a framed window: room for 2.5 frames a refresh
	const unsigned MAX_LATENCY = 2;			// finished frames that may wait for the screen, with VSync
	const DWORD RATE_MS = 5000;				// the monitor's refresh rate is asked again after so long
	const DWORD RETRY_MS = 1000;			// between two tries to start again after the driver stopped
	const DXGI_FORMAT COLOR_FORMAT = DXGI_FORMAT_B8G8R8A8_UNORM;	// the byte order of D3DFMT_A8R8G8B8
	const DXGI_FORMAT DEPTH_FORMAT = DXGI_FORMAT_D24_UNORM_S8_UINT;

	template <class T> void drop(T *&object)
	{
		if (object != nullptr)
		{
			object->Release();
			object = nullptr;
		}
	}

	struct Slot
	{
		ID3D12CommandAllocator		*allocator;
		UINT64						fence;		// passed = the card is done with this slot
		std::vector<IUnknown *>		dead;		// released then
	};

	struct Library
	{
		HMODULE						d3d12;
		HMODULE						dxgi;
		PFN_D3D12_CREATE_DEVICE		createDevice;
		PFN_D3D12_GET_DEBUG_INTERFACE	getDebug;
		HRESULT (WINAPI *createFactory)(UINT, REFIID, void **);
	};

	Library						Dll;
	R3DDevice12::Settings		Wanted;
	bool						Started;			// start() went well and stop() has not come
	bool						Lost;
	DWORD						LastTry;
	unsigned					Starts;
	unsigned					Messages;

	IDXGIFactory4				*Factory;
	ID3D12Device				*Device;
	ID3D12CommandQueue			*Queue;
	ID3D12GraphicsCommandList	*Commands;			// the second thread's; all others write into Recorder
	R3DList12					Recorder;
	ID3D12Fence					*Fence;
	HANDLE						FenceEvent;
	UINT64						FenceValue;			// the last one written for the second thread to signal
	UINT64						ShownWork;			// the last frame handed to the window
	unsigned					ListCount;
	unsigned					BindCount;
	unsigned					CardMemory;
	Slot						Slots[SLOTS];
	unsigned					Current;			// the slot the list records into
	bool						InFrame;

	IDXGISwapChain3				*Chain;
	HANDLE						ChainReady;			// free again when a finished frame has reached the screen
	UINT						ChainFlags;
	bool						Tearing;
	HMONITOR					Monitor;			// the window's, as Rate was asked for
	double						Rate;				// its refreshes a second
	DWORD						RateTime;
	double						Room;				// frames the window has room for now
	LONGLONG					RoomTime;
	unsigned					Stops;				// how often the driver has stopped in this session
	ID3D12Resource				*Buffers[WINDOW_BUFFERS];
	ID3D12DescriptorHeap		*TargetHeap;		// the window's buffers, then the picture
	ID3D12DescriptorHeap		*DepthHeap;
	ID3D12DescriptorHeap		*PictureHeap;		// what the last pass reads
	UINT						TargetStep;
	ID3D12Resource				*Picture;
	ID3D12Resource				*Depth;
	ID3D12RootSignature			*PresentRoot;
	ID3D12PipelineState			*PresentState;
	float						Brightness[5] = { 1.0f, 0.0f, 1.0f, 0.0f, 0.0f };	// Present12.hlsl's constants
	ID3D12InfoQueue				*Checker;

	void say(const char *format, ...)
	{
		if (Wanted.log == nullptr)
		{
			return;
		}
		char text[512];
		va_list arguments;
		va_start(arguments, format);
		vsnprintf(text, sizeof(text), format, arguments);
		va_end(arguments);
		Wanted.log(text);
	}

	// Ronin @feature 28/12/2026 DX12: both dlls load here, so the exe still starts on a Windows without them
	bool loadLibraries()
	{
		if (Dll.d3d12 == nullptr)
		{
			Dll.d3d12 = ::LoadLibraryA("d3d12.dll");
			Dll.dxgi = ::LoadLibraryA("dxgi.dll");
			if (Dll.d3d12 != nullptr && Dll.dxgi != nullptr)
			{
				Dll.createDevice = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(::GetProcAddress(Dll.d3d12, "D3D12CreateDevice"));
				Dll.getDebug = reinterpret_cast<PFN_D3D12_GET_DEBUG_INTERFACE>(::GetProcAddress(Dll.d3d12, "D3D12GetDebugInterface"));
				Dll.createFactory = reinterpret_cast<HRESULT (WINAPI *)(UINT, REFIID, void **)>(::GetProcAddress(Dll.dxgi, "CreateDXGIFactory2"));
			}
		}
		return Dll.createDevice != nullptr && Dll.createFactory != nullptr;
	}

	// Ronin @feature 28/12/2026 DX12: the fastest real card of feature level 11_0 (a laptop has two); Windows' own software card does not count
	IDXGIAdapter1 *pickCard(IDXGIFactory4 *factory)
	{
		IDXGIFactory6 *byPower = nullptr;
		factory->QueryInterface(IID_PPV_ARGS(&byPower));
		IDXGIAdapter1 *card = nullptr;
		for (UINT i = 0; card == nullptr; ++i)
		{
			IDXGIAdapter1 *next = nullptr;
			const HRESULT hr = byPower != nullptr ? byPower->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&next))
				: factory->EnumAdapters1(i, &next);
			if (FAILED(hr))
			{
				break;
			}
			DXGI_ADAPTER_DESC1 desc = {};
			if (SUCCEEDED(next->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0
				&& SUCCEEDED(Dll.createDevice(next, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr)))
			{
				card = next;
			}
			else
			{
				next->Release();
			}
		}
		drop(byPower);
		return card;
	}

	bool isLostResult(HRESULT hr)
	{
		return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
	}

	// ---- what the card did last

	// Ronin @diagnostic 28/12/2026 DX12: the card itself writes how far it came, into memory of ours that outlives the device: after a stop the
	// log names the steps it was in. On while Direct3D 12 is being tested.
	const unsigned LISTS_KEPT = 16;
	struct Step
	{
		R3DDevice12::StepKind	kind;
		unsigned				number[4];
		unsigned long long		vertex, pixel;
	};
	struct Trail
	{
		bool						on;
		volatile UINT				*memory;		// two for each list: the steps begun, the steps done
		ID3D12Heap					*heap;
		ID3D12Resource				*buffer;
		ID3D12GraphicsCommandList2	*list;
		std::vector<Step>			kept[LISTS_KEPT];
		unsigned					now;
	};
	Trail						Path;

	void startTrail()
	{
		ID3D12Device3 *device = nullptr;
		if (Path.memory == nullptr)
		{
			Path.memory = static_cast<volatile UINT *>(::VirtualAlloc(nullptr, 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
		}
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = 65536;
		desc.Height = 1;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.SampleDesc.Count = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER;
		Path.on = Path.memory != nullptr && SUCCEEDED(Device->QueryInterface(IID_PPV_ARGS(&device)))
			&& SUCCEEDED(device->OpenExistingHeapFromAddress(const_cast<UINT *>(Path.memory), IID_PPV_ARGS(&Path.heap)))
			&& SUCCEEDED(Device->CreatePlacedResource(Path.heap, 0, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&Path.buffer)))
			&& SUCCEEDED(Commands->QueryInterface(IID_PPV_ARGS(&Path.list)));
		drop(device);
		if (Path.memory != nullptr)
		{
			memset(const_cast<UINT *>(Path.memory), 0, LISTS_KEPT * 2 * sizeof(UINT));
		}
	}

	void dropTrail()
	{
		drop(Path.list);
		drop(Path.buffer);
		drop(Path.heap);
		for (std::vector<Step> &steps : Path.kept)
		{
			std::vector<Step>().swap(steps);
		}
		Path.on = false;
	}

	// the card notes these numbers as it comes by: `begun` when it reads the list there, `done` once all before it is through
	void mark(size_t begun, size_t done)
	{
		Recorder.put([now = Path.now, begun = static_cast<UINT>(begun), done = static_cast<UINT>(done)](ID3D12GraphicsCommandList *)
		{
			const D3D12_GPU_VIRTUAL_ADDRESS at = Path.buffer->GetGPUVirtualAddress() + now * 2 * sizeof(UINT);
			const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER what[] = { { at, begun }, { at + sizeof(UINT), done } };
			const D3D12_WRITEBUFFERIMMEDIATE_MODE how[] = { D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_IN, D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_OUT };
			Path.list->WriteBufferImmediate(_countof(what), what, how);
		});
	}

	void nextTrail()
	{
		if (Path.on)
		{
			Path.now = (Path.now + 1) % LISTS_KEPT;
			Path.kept[Path.now].clear();
			Path.memory[Path.now * 2] = Path.memory[Path.now * 2 + 1] = 0;
		}
	}

	void tellTrail()
	{
		static const char *const kinds[] = { "draw", "own pass", "clear", "copy", "state", "time" };
		for (unsigned n = 1; n <= LISTS_KEPT; ++n)
		{
			const unsigned list = (Path.now + n) % LISTS_KEPT;		// the oldest first
			const std::vector<Step> &steps = Path.kept[list];
			const size_t begun = Path.memory[list * 2], done = Path.memory[list * 2 + 1];
			if (steps.empty() || done >= steps.size())
			{
				continue;
			}
			say("[RENDER] d3d12: a list of %u steps: the card had begun %u and finished %u", static_cast<unsigned>(steps.size()), static_cast<unsigned>(begun),
				static_cast<unsigned>(done));
			for (size_t i = done > 2 ? done - 2 : 0, told = 0; i < steps.size() && i < begun + 3 && told < 16; ++i, ++told)
			{
				const Step &step = steps[i];
				say("[RENDER] d3d12:   step %u, %s: %s %u %u %u %u, vertex %016llx pixel %016llx", static_cast<unsigned>(i), i < done ? "finished" : i < begun ? "BEGUN" : "next",
					kinds[step.kind], step.number[0], step.number[1], step.number[2], step.number[3], step.vertex, step.pixel);
			}
		}
	}

	void askForFaults()
	{
		ID3D12DeviceRemovedExtendedDataSettings *settings = nullptr;
		if (Dll.getDebug != nullptr && SUCCEEDED(Dll.getDebug(IID_PPV_ARGS(&settings))))
		{
			settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
			settings->Release();
		}
	}

	void tellAllocations(const D3D12_DRED_ALLOCATION_NODE *node, const char *what)
	{
		for (int i = 0; node != nullptr && i < 12; node = node->pNext, ++i)
		{
			say("[RENDER] d3d12:   %s: %ls (kind %d)", what, node->ObjectNameW != nullptr ? node->ObjectNameW : L"no name", static_cast<int>(node->AllocationType));
		}
	}

	void tellStop()
	{
		if (Path.on)
		{
			tellTrail();
		}
		ID3D12DeviceRemovedExtendedData *data = nullptr;
		if (Device == nullptr || FAILED(Device->QueryInterface(IID_PPV_ARGS(&data))))
		{
			return;
		}
		D3D12_DRED_PAGE_FAULT_OUTPUT fault = {};
		if (SUCCEEDED(data->GetPageFaultAllocationOutput(&fault)) && fault.PageFaultVA != 0)
		{
			say("[RENDER] d3d12: it reached for memory that is not there, at 0x%llX", fault.PageFaultVA);
			tellAllocations(fault.pHeadExistingAllocationNode, "there");
			tellAllocations(fault.pHeadRecentFreedAllocationNode, "freed");
		}
		data->Release();
	}

	void markLost()
	{
		Lost = true;
		++Stops;
		LastTry = ::GetTickCount() - RETRY_MS;	// the first try comes at once
	}

	// true = went well. A lost device is only marked here; beginFrame starts it again.
	bool went(HRESULT hr, const char *what)
	{
		if (SUCCEEDED(hr))
		{
			return true;
		}
		if (Device != nullptr && !Lost && (isLostResult(hr) || FAILED(Device->GetDeviceRemovedReason())))
		{
			markLost();
			say("[RENDER] d3d12: the graphics driver stopped at %s hr=0x%08lX reason=0x%08lX", what, static_cast<unsigned long>(hr),
				static_cast<unsigned long>(Device->GetDeviceRemovedReason()));
			tellStop();
		}
		else if (!Lost)
		{
			say("[RENDER] d3d12: %s failed hr=0x%08lX", what, static_cast<unsigned long>(hr));
		}
		return false;
	}

	void readChecker()
	{
		if (Checker == nullptr)
		{
			return;
		}
		const UINT64 count = Checker->GetNumStoredMessages();
		std::vector<char> room;
		for (UINT64 i = 0; i < count; ++i)
		{
			SIZE_T size = 0;
			if (FAILED(Checker->GetMessage(i, nullptr, &size)))
			{
				continue;
			}
			room.resize(size);
			D3D12_MESSAGE *message = reinterpret_cast<D3D12_MESSAGE *>(room.data());
			if (SUCCEEDED(Checker->GetMessage(i, message, &size)) && message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
			{
				if (++Messages <= 64)
				{
					say("[D3D12] %s", message->pDescription);
				}
			}
		}
		Checker->ClearStoredMessages();
	}

	// ---- the second thread

	// Ronin @perf 31/12/2026 DX12: it makes the calls R3DList12 holds on the real list and hands the work and the frames to the driver, in the order
	// they were written. It logs nothing, frees nothing and waits for the card alone: all else is the game's thread's.
	const unsigned RING = 4 * 1024 * 1024;	// bytes of calls written and not yet made
	const unsigned PART = 32 * 1024;		// it gets them in such parts
	const int SPINS = 1000;					// it looks so often for the next part before it sleeps
	unsigned char				*Ring;				// stays for the session
	bool						Working;			// the ring is in use
	HANDLE						Second;				// nullptr = no thread: the game's own makes the calls
	HANDLE						Wake;
	HANDLE						Passed;				// the fence's event for this thread
	bool						Over;
	alignas(64) std::atomic<unsigned>	Written;		// bytes in the ring, counted on and on
	alignas(64) std::atomic<unsigned>	Made;			// and those it is through with
	alignas(64) std::atomic<bool>		Asleep;
	std::atomic<bool>			Broken;				// a call failed after which nothing more can go to the card
	std::atomic<bool>			Failed;				// a call failed, and hear() has not told it
	HRESULT						FailedResult;
	const char					*FailedCall;

	void play(unsigned from, unsigned to)
	{
		while (from != to)
		{
			const R3DList12::Head *head = reinterpret_cast<const R3DList12::Head *>(Ring + from % RING);
			if (head->play != nullptr && (head->always || !Broken.load(std::memory_order_relaxed)))
			{
				head->play(Commands, head + 1);
			}
			from += head->size;
		}
	}

	DWORD WINAPI workOf12(void *)
	{
		for (unsigned made = 0; !Over; )
		{
			unsigned written = Written.load(std::memory_order_acquire);
			for (int i = 0; written == made && i < SPINS; ++i)
			{
				YieldProcessor();
				written = Written.load(std::memory_order_acquire);
			}
			if (written != made)
			{
				play(made, written);
				made = written;
				Made.store(made, std::memory_order_release);
				continue;
			}
			Asleep.store(true);
			if (Written.load() == made)
			{
				::WaitForSingleObject(Wake, INFINITE);
			}
			Asleep.store(false);
		}
		return 0;
	}

	// The second thread may be in a call that asks this one's window something: every two seconds it gets its answer.
	void answer()
	{
		MSG message;
		::PeekMessageA(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
	}

	void waitMade(unsigned bytes)
	{
		DWORD since = ::GetTickCount();
		for (unsigned i = 0; static_cast<int>(Made.load(std::memory_order_acquire) - bytes) < 0; ++i)
		{
			if (i < 200)
			{
				YieldProcessor();
				continue;
			}
			::Sleep(i < 400 ? 0 : 1);
			if (::GetTickCount() - since > 2000)
			{
				since = ::GetTickCount();
				answer();
			}
		}
	}

	// All calls written so far are made; nothing they name is in use but by the card.
	void drain()
	{
		if (Working)
		{
			Recorder.send();
			waitMade(Written.load(std::memory_order_relaxed));
		}
	}

	// on the second thread
	void failed(HRESULT hr, const char *call, bool broken)
	{
		if (!Failed.load(std::memory_order_acquire))
		{
			FailedResult = hr;
			FailedCall = call;
			Failed.store(true, std::memory_order_release);
		}
		if (broken)
		{
			Broken.store(true);
		}
	}

	// What went wrong there is told here: the log and the lost device are the game's thread's.
	void hear()
	{
		if (Failed.load(std::memory_order_acquire))
		{
			const HRESULT hr = FailedResult;
			const char *call = FailedCall;
			Failed.store(false, std::memory_order_release);
			went(hr, call);
		}
		if (Broken.load() && !Lost)
		{
			markLost();
		}
	}

	void signalDone()
	{
		const UINT64 value = ++FenceValue;
		Recorder.put([value](ID3D12GraphicsCommandList *)
		{
			const HRESULT hr = Queue->Signal(Fence, value);
			if (FAILED(hr))
			{
				failed(hr, "Signal", true);
				Fence->Signal(value);		// so that nobody waits for it in vain
			}
		}, true);
	}

	bool startSecond()
	{
		if (Ring == nullptr)
		{
			Ring = static_cast<unsigned char *>(::VirtualAlloc(nullptr, RING, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
		}
		Wake = ::CreateEventA(nullptr, FALSE, FALSE, nullptr);
		Passed = ::CreateEventA(nullptr, FALSE, FALSE, nullptr);
		Recorder = R3DList12();
		Written = Made = 0;
		Over = false;
		Asleep = Broken = Failed = false;
		Working = Ring != nullptr && Wake != nullptr && Passed != nullptr;
		if (!Working)
		{
			say("[RENDER] d3d12: no memory for the second thread");
			return false;
		}
		Second = ::CreateThread(nullptr, 1024 * 1024, workOf12, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
		return true;
	}

	void stopSecond()
	{
		if (Working)
		{
			signalDone();
			Recorder.put([](ID3D12GraphicsCommandList *) { Over = true; }, true);
			Recorder.send();
			while (Second != nullptr && ::WaitForSingleObject(Second, 2000) == WAIT_TIMEOUT)
			{
				answer();
			}
			Working = Broken = Failed = false;
		}
		for (HANDLE *handle : { &Second, &Wake, &Passed })
		{
			if (*handle != nullptr)
			{
				::CloseHandle(*handle);
				*handle = nullptr;
			}
		}
	}

	// The card's own progress: waits until it has passed `value`; a lost card has passed them all.
	void waitFor(UINT64 value)
	{
		if (Fence != nullptr && Fence->GetCompletedValue() < value && SUCCEEDED(Fence->SetEventOnCompletion(value, FenceEvent)))
		{
			while (::WaitForSingleObject(FenceEvent, 2000) == WAIT_TIMEOUT && SUCCEEDED(Device->GetDeviceRemovedReason()))
			{
				say("[RENDER] d3d12: still waiting for the graphics card");
				answer();
			}
		}
	}

	void buryDead(Slot &slot)
	{
		for (IUnknown *object : slot.dead)
		{
			object->Release();
		}
		std::vector<IUnknown *>().swap(slot.dead);	// the engine's memory manager is gone before the last destructors run
	}

	void barrier(ID3D12Resource *resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
	{
		D3D12_RESOURCE_BARRIER change = {};
		change.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		change.Transition.pResource = resource;
		change.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		change.Transition.StateBefore = from;
		change.Transition.StateAfter = to;
		R3DDevice12::step(R3DDevice12::STEP_CHANGE, from, to);
		Recorder.ResourceBarrier(1, &change);
	}

	D3D12_CPU_DESCRIPTOR_HANDLE target(unsigned index)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE handle = TargetHeap->GetCPUDescriptorHandleForHeapStart();
		handle.ptr += static_cast<SIZE_T>(index) * TargetStep;
		return handle;
	}

	// Ronin @perf 31/12/2026 DX12: which of the window's buffers is next is known once the last frame is shown, so the second thread asks
	void windowBarrier(D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
	{
		R3DDevice12::step(R3DDevice12::STEP_CHANGE, from, to);
		Recorder.put([from, to](ID3D12GraphicsCommandList *list)
		{
			D3D12_RESOURCE_BARRIER change = {};
			change.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			change.Transition.pResource = Buffers[Chain->GetCurrentBackBufferIndex()];
			change.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			change.Transition.StateBefore = from;
			change.Transition.StateAfter = to;
			list->ResourceBarrier(1, &change);
		});
	}

	void bindPicture()
	{
		++ListCount;
		++BindCount;
		const D3D12_CPU_DESCRIPTOR_HANDLE color = target(WINDOW_BUFFERS);
		const D3D12_CPU_DESCRIPTOR_HANDLE depth = DepthHeap->GetCPUDescriptorHandleForHeapStart();
		Recorder.OMSetRenderTargets(1, &color, FALSE, &depth);
		const D3D12_VIEWPORT view = { 0.0f, 0.0f, static_cast<float>(Wanted.width), static_cast<float>(Wanted.height), 0.0f, 1.0f };
		const D3D12_RECT all = { 0, 0, static_cast<LONG>(Wanted.width), static_cast<LONG>(Wanted.height) };
		Recorder.RSSetViewports(1, &view);
		Recorder.RSSetScissorRects(1, &all);
	}

	ID3D12Resource *makeTarget(DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE &clear)
	{
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = Wanted.width;
		desc.Height = Wanted.height;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = format;
		desc.SampleDesc.Count = 1;
		desc.Flags = flags;
		ID3D12Resource *resource = nullptr;
		if (!went(Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, &clear, IID_PPV_ARGS(&resource)), "a frame texture"))
		{
			drop(resource);
		}
		return resource;
	}

	bool makeBuffers()
	{
		for (unsigned i = 0; i < WINDOW_BUFFERS; ++i)
		{
			if (!went(Chain->GetBuffer(i, IID_PPV_ARGS(&Buffers[i])), "GetBuffer"))
			{
				return false;
			}
			Device->CreateRenderTargetView(Buffers[i], nullptr, target(i));
		}
		return true;
	}

	bool makePicture()
	{
		D3D12_CLEAR_VALUE black = {};
		black.Format = COLOR_FORMAT;
		Picture = makeTarget(COLOR_FORMAT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RENDER_TARGET, black);
		D3D12_CLEAR_VALUE distant = {};
		distant.Format = DEPTH_FORMAT;
		distant.DepthStencil.Depth = 1.0f;
		Depth = makeTarget(DXGI_FORMAT_R24G8_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, D3D12_RESOURCE_STATE_DEPTH_WRITE, distant);
		if (Picture == nullptr || Depth == nullptr)
		{
			return false;
		}
		Device->CreateRenderTargetView(Picture, nullptr, target(WINDOW_BUFFERS));
		D3D12_DEPTH_STENCIL_VIEW_DESC view = {};
		view.Format = DEPTH_FORMAT;
		view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
		Device->CreateDepthStencilView(Depth, &view, DepthHeap->GetCPUDescriptorHandleForHeapStart());
		Device->CreateShaderResourceView(Picture, nullptr, PictureHeap->GetCPUDescriptorHandleForHeapStart());
		bindPicture();
		return true;
	}

	void dropFrame()
	{
		for (unsigned i = 0; i < WINDOW_BUFFERS; ++i)
		{
			drop(Buffers[i]);
		}
		drop(Picture);
		drop(Depth);
	}

	bool makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count, bool forShaders, ID3D12DescriptorHeap *&heap)
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc = {};
		desc.Type = type;
		desc.NumDescriptors = count;
		desc.Flags = forShaders ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		return went(Device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)), "CreateDescriptorHeap");
	}

	bool makePresentPass()
	{
		if (!went(Device->CreateRootSignature(0, R3DPresent12_vs, sizeof(R3DPresent12_vs), IID_PPV_ARGS(&PresentRoot)), "CreateRootSignature"))
		{
			return false;
		}
		D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
		desc.pRootSignature = PresentRoot;
		desc.VS = { R3DPresent12_vs, sizeof(R3DPresent12_vs) };
		desc.PS = { R3DPresent12_ps, sizeof(R3DPresent12_ps) };
		desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		desc.SampleMask = UINT_MAX;
		desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
		desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		desc.RasterizerState.DepthClipEnable = TRUE;
		desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		desc.NumRenderTargets = 1;
		desc.RTVFormats[0] = COLOR_FORMAT;
		desc.SampleDesc.Count = 1;
		return went(Device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&PresentState)), "the last pass");
	}

	double refreshRate()
	{
		const HMONITOR monitor = ::MonitorFromWindow(Wanted.window, MONITOR_DEFAULTTONEAREST);
		if (monitor != Monitor || ::GetTickCount() - RateTime > RATE_MS)
		{
			MONITORINFOEXA info = {};
			info.cbSize = sizeof(info);
			DEVMODEA mode = {};
			mode.dmSize = sizeof(mode);
			const bool known = ::GetMonitorInfoA(monitor, &info) && ::EnumDisplaySettingsA(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1;
			Rate = known ? mode.dmDisplayFrequency : 60.0;
			Monitor = monitor;
			RateTime = ::GetTickCount();
		}
		return Rate;
	}

	// Ronin @bugfix 28/12/2026 DX12: without VSync the card must never wait for the window: a framed one gives its buffers back at the monitor's
	// rate (165 fps, where Direct3D 9 had 350). So it gets two frames a refresh at most; the others are drawn, but not shown.
	bool windowHasRoom()
	{
		LARGE_INTEGER now, second;
		::QueryPerformanceCounter(&now);
		::QueryPerformanceFrequency(&second);
		Room = std::min(2.0, Room + static_cast<double>(now.QuadPart - RoomTime) / second.QuadPart * refreshRate() * 2.0);
		RoomTime = now.QuadPart;
		if (Room < 1.0)
		{
			return false;
		}
		Room -= 1.0;
		return true;
	}

	bool makeChain()
	{
		BOOL tearing = FALSE;
		IDXGIFactory5 *factory5 = nullptr;
		if (SUCCEEDED(Factory->QueryInterface(IID_PPV_ARGS(&factory5))))
		{
			factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing));
			factory5->Release();
		}
		Tearing = tearing != FALSE;
		ChainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (Tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);

		DXGI_SWAP_CHAIN_DESC1 desc = {};
		desc.Width = Wanted.width;
		desc.Height = Wanted.height;
		desc.Format = COLOR_FORMAT;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = WINDOW_BUFFERS;
		desc.Scaling = DXGI_SCALING_STRETCH;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
		desc.Flags = ChainFlags;
		IDXGISwapChain1 *chain = nullptr;
		if (!went(Factory->CreateSwapChainForHwnd(Queue, Wanted.window, &desc, nullptr, nullptr, &chain), "CreateSwapChainForHwnd"))
		{
			return false;
		}
		const HRESULT hr = chain->QueryInterface(IID_PPV_ARGS(&Chain));
		chain->Release();
		if (!went(hr, "IDXGISwapChain3"))
		{
			return false;
		}
		// the game places its own window: no Alt+Enter from DXGI
		Factory->MakeWindowAssociation(Wanted.window, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
		Chain->SetMaximumFrameLatency(MAX_LATENCY);
		ChainReady = Chain->GetFrameLatencyWaitableObject();
		return true;
	}

	bool create()
	{
		if (Wanted.checker && Dll.getDebug != nullptr)
		{
			ID3D12Debug *debug = nullptr;
			if (SUCCEEDED(Dll.getDebug(IID_PPV_ARGS(&debug))))
			{
				debug->EnableDebugLayer();
				debug->Release();
			}
			else
			{
				say("[RENDER] d3d12: this Windows has no error checker (the Graphics Tools feature)");
			}
		}
		askForFaults();
		if (FAILED(Dll.createFactory(0, IID_PPV_ARGS(&Factory))))
		{
			say("[RENDER] d3d12: no DXGI factory");
			return false;
		}
		IDXGIAdapter1 *card = pickCard(Factory);
		if (card == nullptr)
		{
			say("[RENDER] d3d12: no card with a Direct3D 12 driver");
			return false;
		}
		const HRESULT hr = Dll.createDevice(card, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&Device));
		DXGI_ADAPTER_DESC1 about = {};
		card->GetDesc1(&about);
		CardMemory = static_cast<unsigned>(about.DedicatedVideoMemory >> 20);
		card->Release();
		if (!went(hr, "D3D12CreateDevice"))
		{
			return false;
		}
		if (Wanted.checker && SUCCEEDED(Device->QueryInterface(IID_PPV_ARGS(&Checker))))
		{
			// one optimized clear value fits one colour; the game clears to its fog colour. And a shadow map's pass writes no colour.
			D3D12_MESSAGE_ID quiet[] = { D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE, D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE,
				D3D12_MESSAGE_ID_CREATEGRAPHICSPIPELINESTATE_RENDERTARGETVIEW_NOT_SET };
			D3D12_INFO_QUEUE_FILTER filter = {};
			filter.DenyList.NumIDs = _countof(quiet);
			filter.DenyList.pIDList = quiet;
			Checker->AddStorageFilterEntries(&filter);
		}

		D3D12_COMMAND_QUEUE_DESC queue = {};
		queue.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		if (!went(Device->CreateCommandQueue(&queue, IID_PPV_ARGS(&Queue)), "CreateCommandQueue")
			|| !went(Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&Fence)), "CreateFence"))
		{
			return false;
		}
		FenceValue = 0;
		ShownWork = 0;
		FenceEvent = ::CreateEventA(nullptr, FALSE, FALSE, nullptr);
		for (Slot &slot : Slots)
		{
			slot.fence = 0;
			if (!went(Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator)), "CreateCommandAllocator"))
			{
				return false;
			}
		}
		Current = 0;
		InFrame = false;
		if (!went(Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, Slots[0].allocator, nullptr, IID_PPV_ARGS(&Commands)), "CreateCommandList"))
		{
			return false;
		}
		startTrail();
		if (!startSecond())
		{
			return false;
		}
		TargetStep = Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
		return makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, WINDOW_BUFFERS + 1, false, TargetHeap)
			&& makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, false, DepthHeap)
			&& makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, true, PictureHeap)
			&& makePresentPass()
			&& makePicture();
	}

	void destroy()
	{
		stopSecond();
		waitFor(FenceValue);
		readChecker();
		dropFrame();
		if (ChainReady != nullptr)
		{
			::CloseHandle(ChainReady);
			ChainReady = nullptr;
		}
		drop(Chain);
		drop(PresentState);
		drop(PresentRoot);
		drop(PictureHeap);
		drop(DepthHeap);
		drop(TargetHeap);
		dropTrail();
		drop(Commands);
		for (Slot &slot : Slots)
		{
			buryDead(slot);
			drop(slot.allocator);
		}
		drop(Fence);
		if (FenceEvent != nullptr)
		{
			::CloseHandle(FenceEvent);
			FenceEvent = nullptr;
		}
		drop(Queue);
		drop(Checker);
		if (Device != nullptr)
		{
			const ULONG left = Device->Release();
			Device = nullptr;
			if (left != 0)
			{
				say("[RENDER] d3d12: %lu objects still hold the device that goes", static_cast<unsigned long>(left));
			}
		}
		drop(Factory);
	}

	bool startAgain()
	{
		if (::GetTickCount() - LastTry < RETRY_MS)
		{
			return false;
		}
		LastTry = ::GetTickCount();
		if (Device != nullptr)
		{
			drain();
			if (Wanted.owners != nullptr)
			{
				Wanted.owners(true);
			}
			destroy();
		}
		Lost = false;
		if (!create() || !makeChain() || !makeBuffers())
		{
			destroy();
			Lost = true;
			say("[RENDER] d3d12: no new device yet, next try in %lu ms", static_cast<unsigned long>(RETRY_MS));
			return false;
		}
		++Starts;
		say("[RENDER] d3d12: the device is back (number %u)", Starts);
		if (Wanted.owners != nullptr)
		{
			Wanted.owners(false);
		}
		return true;
	}

	// Closes the list and hands it to the card.
	void execute()
	{
		if (Path.on)
		{
			mark(Path.kept[Path.now].size() + 1, Path.kept[Path.now].size());
		}
		Recorder.put([shown = ShownWork](ID3D12GraphicsCommandList *list)
		{
			const HRESULT hr = list->Close();
			if (FAILED(hr))
			{
				failed(hr, "Close", true);
				return;
			}
			// Ronin @bugfix 28/12/2026 DX12: no work is queued behind a shown frame the card is still busy with; at
			// hundreds of frames a second the driver stopped the card there (0x887A0006), most often on the stats page
			if (Fence->GetCompletedValue() < shown && SUCCEEDED(Fence->SetEventOnCompletion(shown, Passed)))
			{
				while (::WaitForSingleObject(Passed, 2000) == WAIT_TIMEOUT && SUCCEEDED(Device->GetDeviceRemovedReason()))
				{
				}
			}
			ID3D12CommandList *lists[] = { list };
			Queue->ExecuteCommandLists(1, lists);
		});
		nextTrail();
	}

	// Opens it again. `fresh` = the card is done with all the allocator holds.
	void reopen(ID3D12CommandAllocator *allocator, bool fresh)
	{
		Recorder.put([allocator, fresh](ID3D12GraphicsCommandList *list)
		{
			const HRESULT first = fresh ? allocator->Reset() : S_OK;
			const HRESULT hr = SUCCEEDED(first) ? list->Reset(allocator, nullptr) : first;
			if (FAILED(hr))
			{
				failed(hr, FAILED(first) ? "the allocator's Reset" : "the list's Reset", true);
			}
		});
	}
}

// ---- the list

// Ronin @perf 31/12/2026 DX12: the store is a locked one, which also brings what this thread wrote into the card's upload memory there
void R3DList12::send()
{
	const unsigned from = Written.load(std::memory_order_relaxed), to = End - Left;
	if (from == to)
	{
		return;
	}
	Written.store(to);
	if (Second == nullptr)
	{
		play(from, to);
		Made.store(to);
	}
	else if (Asleep.exchange(false))
	{
		::SetEvent(Wake);
	}
}

// The next part of the ring, once the second thread is through with what lies there.
void R3DList12::more(unsigned size)
{
	send();
	unsigned start = End - Left;
	const unsigned rest = RING - start % RING;
	if (rest < size)
	{
		waitMade(start + rest - RING);
		Head *head = reinterpret_cast<Head *>(Ring + start % RING);
		head->play = nullptr;
		head->size = rest;
		head->always = 0;
		start += rest;
	}
	const unsigned part = std::min(PART, RING - start % RING);
	waitMade(start + part - RING);
	Next = Ring + start % RING;
	Left = part;
	End = start + part;
}

bool R3DDevice12::findCard(char *text, size_t size)
{
	if (!loadLibraries())
	{
		snprintf(text, size, "this Windows has no Direct3D 12");
		return false;
	}
	IDXGIFactory4 *factory = nullptr;
	const HRESULT hr = Dll.createFactory(0, IID_PPV_ARGS(&factory));
	if (FAILED(hr))
	{
		snprintf(text, size, "no DXGI factory (0x%08lx)", static_cast<unsigned long>(hr));
		return false;
	}
	IDXGIAdapter1 *card = pickCard(factory);
	if (card != nullptr)
	{
		DXGI_ADAPTER_DESC1 desc = {};
		card->GetDesc1(&desc);
		snprintf(text, size, "%ls", desc.Description);
	}
	else
	{
		snprintf(text, size, "no card with a Direct3D 12 driver");
	}
	const bool found = card != nullptr;
	drop(card);
	factory->Release();
	return found;
}

bool R3DDevice12::start(const Settings &settings)
{
	if (Started || !loadLibraries() || settings.width == 0 || settings.height == 0)
	{
		return false;
	}
	Wanted = settings;
	Lost = false;
	Messages = 0;
	if (!create())
	{
		destroy();
		Lost = false;
		return false;
	}
	Started = true;
	++Starts;
	return true;
}

bool R3DDevice12::openWindow()
{
	return running() && makeChain() && makeBuffers();
}

void R3DDevice12::stop()
{
	if (Started)
	{
		destroy();
		Started = false;
		Lost = false;
	}
}

bool R3DDevice12::running()
{
	return Started && !Lost && Device != nullptr;
}

unsigned R3DDevice12::starts()
{
	return Starts;
}

bool R3DDevice12::resize(unsigned width, unsigned height)
{
	if (!Started || width == 0 || height == 0)
	{
		return false;
	}
	if (width == Wanted.width && height == Wanted.height)
	{
		return true;
	}
	Wanted.width = width;
	Wanted.height = height;
	if (!running())
	{
		return true;
	}
	// the list stays closed while its targets change: it may not name one that is gone
	execute();
	signalDone();
	drain();
	waitFor(FenceValue);
	hear();
	if (!Lost)
	{
		dropFrame();
		if (went(Chain->ResizeBuffers(WINDOW_BUFFERS, width, height, COLOR_FORMAT, ChainFlags), "ResizeBuffers"))
		{
			reopen(Slots[Current].allocator, false);
			if (makePicture() && makeBuffers())
			{
				return true;
			}
		}
	}
	// half a frame is none: the next frame starts a new device, in the new size
	if (!Lost)
	{
		markLost();
	}
	return true;
}

void R3DDevice12::setVSync(bool on)
{
	Wanted.vsync = on;
}

bool R3DDevice12::vsync()
{
	return Wanted.vsync;
}

void R3DDevice12::setBrightness(float gamma, float bright, float contrast, bool useLimit)
{
	gamma = std::clamp(gamma, 0.6f, 6.0f);
	bright = std::clamp(bright, -0.5f, 0.5f);
	contrast = std::clamp(contrast, 0.5f, 2.0f);
	Brightness[0] = 1.0f / gamma;
	Brightness[1] = bright;
	Brightness[2] = contrast;
	Brightness[3] = useLimit ? (contrast - 1.0f) / 2.0f * contrast : 0.0f;
	Brightness[4] = gamma != 1.0f || bright != 0.0f || contrast != 1.0f ? 1.0f : 0.0f;
}

bool R3DDevice12::beginFrame()
{
	if (!Started || (Lost && !startAgain()))
	{
		return false;
	}
	if (!InFrame)
	{
		if (Wanted.vsync)
		{
			// a hidden window may show no frame: that costs one second once, not every frame
			static bool shows = true;
			shows = ::WaitForSingleObjectEx(ChainReady, shows ? 1000 : 0, FALSE) == WAIT_OBJECT_0;
		}
		InFrame = true;
	}
	return true;
}

void R3DDevice12::clear(bool color, const float rgba[4], bool depth, float z, bool stencil, unsigned value)
{
	if (!running())
	{
		return;
	}
	if (color)
	{
		Recorder.ClearRenderTargetView(target(WINDOW_BUFFERS), rgba, 0, nullptr);
	}
	if (depth || stencil)
	{
		const D3D12_CLEAR_FLAGS which = (depth ? D3D12_CLEAR_FLAG_DEPTH : static_cast<D3D12_CLEAR_FLAGS>(0))
			| (stencil ? D3D12_CLEAR_FLAG_STENCIL : static_cast<D3D12_CLEAR_FLAGS>(0));
		Recorder.ClearDepthStencilView(DepthHeap->GetCPUDescriptorHandleForHeapStart(), which, z, static_cast<UINT8>(value), 0, nullptr);
	}
}

void R3DDevice12::endFrame()
{
	if (!running())
	{
		return;
	}
	const bool show = Wanted.vsync || windowHasRoom();
	if (show)
	{
		barrier(Picture, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		windowBarrier(D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
		Recorder.put([](ID3D12GraphicsCommandList *list)
		{
			const D3D12_CPU_DESCRIPTOR_HANDLE window = target(Chain->GetCurrentBackBufferIndex());
			list->OMSetRenderTargets(1, &window, FALSE, nullptr);
		});
		const D3D12_VIEWPORT view = { 0.0f, 0.0f, static_cast<float>(Wanted.width), static_cast<float>(Wanted.height), 0.0f, 1.0f };
		const D3D12_RECT all = { 0, 0, static_cast<LONG>(Wanted.width), static_cast<LONG>(Wanted.height) };
		Recorder.RSSetViewports(1, &view);
		Recorder.RSSetScissorRects(1, &all);
		Recorder.SetDescriptorHeaps(1, &PictureHeap);
		Recorder.SetGraphicsRootSignature(PresentRoot);
		Recorder.SetPipelineState(PresentState);
		Recorder.SetGraphicsRoot32BitConstants(0, _countof(Brightness), Brightness, 0);
		Recorder.SetGraphicsRootDescriptorTable(1, PictureHeap->GetGPUDescriptorHandleForHeapStart());
		Recorder.IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		step(STEP_PASS, Wanted.width, Wanted.height);
		Recorder.DrawInstanced(3, 1, 0, 0);
		windowBarrier(D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
		barrier(Picture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
	}

	InFrame = false;
	execute();
	if (show)
	{
		Recorder.put([wait = Wanted.vsync ? 1u : 0u, flags = !Wanted.vsync && Tearing ? DXGI_PRESENT_ALLOW_TEARING : 0u](ID3D12GraphicsCommandList *)
		{
			const HRESULT hr = Chain->Present(wait, flags);
			if (FAILED(hr))
			{
				failed(hr, "Present", false);
			}
		});
	}
	const UINT64 shownBefore = ShownWork;
	signalDone();
	ShownWork = show ? FenceValue : ShownWork;
	Recorder.send();

	// The next slot, once the card is done with it. And the game is not further ahead of the screen than without the second thread.
	Slots[Current].fence = FenceValue;
	Current = (Current + 1) % SLOTS;
	Slot &slot = Slots[Current];
	waitFor(std::max(slot.fence, shownBefore));
	hear();
	if (Checker != nullptr)
	{
		drain();		// none of its messages slips through
		readChecker();
	}
	if (Lost)
	{
		return;
	}
	buryDead(slot);
	reopen(slot.allocator, true);
	bindPicture();
}

void R3DDevice12::submit(bool wait)
{
	if (!running())
	{
		drain();
		return;
	}
	execute();
	signalDone();
	reopen(Slots[Current].allocator, false);
	bindPicture();
	Recorder.send();
	if (wait)
	{
		waitFor(FenceValue);
		hear();
	}
}

bool R3DDevice12::readFrame(void *bgra, unsigned pitch)
{
	if (!running())
	{
		return false;
	}
	D3D12_RESOURCE_DESC picture = Picture->GetDesc();
	D3D12_PLACED_SUBRESOURCE_FOOTPRINT place = {};
	UINT64 bytes = 0;
	Device->GetCopyableFootprints(&picture, 0, 1, 0, &place, nullptr, nullptr, &bytes);
	D3D12_HEAP_PROPERTIES heap = {};
	heap.Type = D3D12_HEAP_TYPE_READBACK;
	D3D12_RESOURCE_DESC desc = {};
	desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
	desc.Width = bytes;
	desc.Height = 1;
	desc.DepthOrArraySize = 1;
	desc.MipLevels = 1;
	desc.SampleDesc.Count = 1;
	desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	ID3D12Resource *copy = nullptr;
	if (!went(Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&copy)), "a readback buffer"))
	{
		return false;
	}

	D3D12_TEXTURE_COPY_LOCATION to = {};
	to.pResource = copy;
	to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	to.PlacedFootprint = place;
	D3D12_TEXTURE_COPY_LOCATION from = {};
	from.pResource = Picture;
	from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	barrier(Picture, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
	Recorder.CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
	barrier(Picture, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
	submit(true);

	void *data = nullptr;
	bool done = false;
	if (!Lost && went(copy->Map(0, nullptr, &data), "the readback's Map"))
	{
		for (unsigned y = 0; y < Wanted.height; ++y)
		{
			memcpy(static_cast<char *>(bgra) + static_cast<size_t>(y) * pitch, static_cast<const char *>(data) + static_cast<size_t>(y) * place.Footprint.RowPitch,
				static_cast<size_t>(Wanted.width) * 4);
		}
		const D3D12_RANGE none = { 0, 0 };
		copy->Unmap(0, &none);
		done = true;
	}
	copy->Release();
	return done;
}

ID3D12Device *R3DDevice12::device()
{
	return Device;
}

R3DList12 *R3DDevice12::list()
{
	return &Recorder;
}

void R3DDevice12::releaseLater(IUnknown *object)
{
	if (object == nullptr)
	{
		return;
	}
	if (running())
	{
		Slots[Current].dead.push_back(object);
	}
	else
	{
		drain();
		object->Release();
	}
}

unsigned long long R3DDevice12::recording()
{
	return FenceValue + 1;
}

bool R3DDevice12::finished(unsigned long long work)
{
	return Fence == nullptr || Fence->GetCompletedValue() >= work;
}

unsigned long long R3DDevice12::timerFrequency()
{
	UINT64 ticks = 0;
	return Queue != nullptr && SUCCEEDED(Queue->GetTimestampFrequency(&ticks)) ? ticks : 0;
}

unsigned R3DDevice12::lists()
{
	return ListCount;
}

unsigned R3DDevice12::binds()
{
	return BindCount;
}

void R3DDevice12::touched()
{
	++BindCount;
}

void R3DDevice12::step(StepKind kind, unsigned a, unsigned b, unsigned c, unsigned d, unsigned long long vertex, unsigned long long pixel)
{
	if (Path.on)
	{
		std::vector<Step> &steps = Path.kept[Path.now];
		mark(steps.size() + 1, steps.size());
		steps.push_back({ kind, { a, b, c, d }, vertex, pixel });
	}
}

unsigned R3DDevice12::cardMemory()
{
	return CardMemory;
}

ID3D12Resource *R3DDevice12::picture()
{
	return Picture;
}

ID3D12Resource *R3DDevice12::depth()
{
	return Depth;
}

void R3DDevice12::say(const char *format, ...)
{
	if (Wanted.log != nullptr)
	{
		char text[512];
		va_list arguments;
		va_start(arguments, format);
		vsnprintf(text, sizeof(text), format, arguments);
		va_end(arguments);
		Wanted.log(text);
	}
}

bool R3DDevice12::went(long result, const char *what)
{
	return ::went(result, what);
}

unsigned R3DDevice12::checkerMessages()
{
	return Messages;
}

