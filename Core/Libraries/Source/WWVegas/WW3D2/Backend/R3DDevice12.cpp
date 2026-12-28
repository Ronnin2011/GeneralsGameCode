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

#include "R3DDevice12.h"

#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

#include "R3DPresent12.h"

namespace
{
	const unsigned SLOTS = 3;				// frames the processor may be ahead with, and the window's buffers
	const unsigned MAX_LATENCY = 2;			// finished frames that may wait for the screen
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
	ID3D12GraphicsCommandList	*Commands;
	ID3D12Fence					*Fence;
	HANDLE						FenceEvent;
	UINT64						FenceValue;			// the last one signalled
	Slot						Slots[SLOTS];
	unsigned					Current;			// the slot the list records into
	bool						InFrame;

	IDXGISwapChain3				*Chain;
	HANDLE						ChainReady;			// free again when a finished frame has reached the screen
	UINT						ChainFlags;
	bool						Tearing;
	ID3D12Resource				*Buffers[SLOTS];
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

	void markLost()
	{
		Lost = true;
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

	// The card's own progress: waits until it has passed `value`; a lost card has passed them all.
	void waitFor(UINT64 value)
	{
		if (Fence != nullptr && Fence->GetCompletedValue() < value && SUCCEEDED(Fence->SetEventOnCompletion(value, FenceEvent)))
		{
			while (::WaitForSingleObject(FenceEvent, 2000) == WAIT_TIMEOUT && SUCCEEDED(Device->GetDeviceRemovedReason()))
			{
				say("[RENDER] d3d12: still waiting for the graphics card");
			}
		}
	}

	void signalDone()
	{
		if (went(Queue->Signal(Fence, FenceValue + 1), "Signal"))
		{
			++FenceValue;
		}
	}

	void buryDead(Slot &slot)
	{
		for (IUnknown *object : slot.dead)
		{
			object->Release();
		}
		slot.dead.clear();
	}

	void barrier(ID3D12Resource *resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
	{
		D3D12_RESOURCE_BARRIER change = {};
		change.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		change.Transition.pResource = resource;
		change.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		change.Transition.StateBefore = from;
		change.Transition.StateAfter = to;
		Commands->ResourceBarrier(1, &change);
	}

	D3D12_CPU_DESCRIPTOR_HANDLE target(unsigned index)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE handle = TargetHeap->GetCPUDescriptorHandleForHeapStart();
		handle.ptr += static_cast<SIZE_T>(index) * TargetStep;
		return handle;
	}

	void bindPicture()
	{
		const D3D12_CPU_DESCRIPTOR_HANDLE color = target(SLOTS);
		const D3D12_CPU_DESCRIPTOR_HANDLE depth = DepthHeap->GetCPUDescriptorHandleForHeapStart();
		Commands->OMSetRenderTargets(1, &color, FALSE, &depth);
		const D3D12_VIEWPORT view = { 0.0f, 0.0f, static_cast<float>(Wanted.width), static_cast<float>(Wanted.height), 0.0f, 1.0f };
		const D3D12_RECT all = { 0, 0, static_cast<LONG>(Wanted.width), static_cast<LONG>(Wanted.height) };
		Commands->RSSetViewports(1, &view);
		Commands->RSSetScissorRects(1, &all);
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
		went(Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, &clear, IID_PPV_ARGS(&resource)), "a frame texture");
		return resource;
	}

	bool makeBuffers()
	{
		for (unsigned i = 0; i < SLOTS; ++i)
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
		Device->CreateRenderTargetView(Picture, nullptr, target(SLOTS));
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
		for (unsigned i = 0; i < SLOTS; ++i)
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
		desc.BufferCount = SLOTS;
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
		card->Release();
		if (!went(hr, "D3D12CreateDevice"))
		{
			return false;
		}
		if (Wanted.checker && SUCCEEDED(Device->QueryInterface(IID_PPV_ARGS(&Checker))))
		{
			// one optimized clear value fits one colour; the game clears to its fog colour
			D3D12_MESSAGE_ID quiet[] = { D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE, D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE };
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
		TargetStep = Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
		return makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, SLOTS + 1, false, TargetHeap)
			&& makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, false, DepthHeap)
			&& makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, true, PictureHeap)
			&& makePresentPass()
			&& makePicture()
			&& makeChain()		// last: what fails before it leaves the window as it was, for the Direct3D 9 renderer
			&& makeBuffers();
	}

	void destroy()
	{
		if (Queue != nullptr && Fence != nullptr && !Lost)
		{
			signalDone();
			waitFor(FenceValue);
		}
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
			if (Wanted.owners != nullptr)
			{
				Wanted.owners(true);
			}
			destroy();
		}
		Lost = false;
		if (!create())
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

	// Closes the list and hands it to the card. false = the card is lost.
	bool execute()
	{
		if (!went(Commands->Close(), "Close"))
		{
			return false;
		}
		ID3D12CommandList *lists[] = { Commands };
		Queue->ExecuteCommandLists(1, lists);
		return true;
	}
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
	if (execute())
	{
		signalDone();
		waitFor(FenceValue);
		dropFrame();
		if (went(Chain->ResizeBuffers(SLOTS, width, height, COLOR_FORMAT, ChainFlags), "ResizeBuffers")
			&& went(Commands->Reset(Slots[Current].allocator, nullptr), "the list's Reset"))
		{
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
		// one second at most: a hidden window shows no frame
		::WaitForSingleObjectEx(ChainReady, 1000, FALSE);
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
		Commands->ClearRenderTargetView(target(SLOTS), rgba, 0, nullptr);
	}
	if (depth || stencil)
	{
		const D3D12_CLEAR_FLAGS which = (depth ? D3D12_CLEAR_FLAG_DEPTH : static_cast<D3D12_CLEAR_FLAGS>(0))
			| (stencil ? D3D12_CLEAR_FLAG_STENCIL : static_cast<D3D12_CLEAR_FLAGS>(0));
		Commands->ClearDepthStencilView(DepthHeap->GetCPUDescriptorHandleForHeapStart(), which, z, static_cast<UINT8>(value), 0, nullptr);
	}
}

void R3DDevice12::endFrame()
{
	if (!running())
	{
		return;
	}
	const UINT shown = Chain->GetCurrentBackBufferIndex();
	barrier(Picture, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	barrier(Buffers[shown], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
	const D3D12_CPU_DESCRIPTOR_HANDLE window = target(shown);
	Commands->OMSetRenderTargets(1, &window, FALSE, nullptr);
	const D3D12_VIEWPORT view = { 0.0f, 0.0f, static_cast<float>(Wanted.width), static_cast<float>(Wanted.height), 0.0f, 1.0f };
	const D3D12_RECT all = { 0, 0, static_cast<LONG>(Wanted.width), static_cast<LONG>(Wanted.height) };
	Commands->RSSetViewports(1, &view);
	Commands->RSSetScissorRects(1, &all);
	Commands->SetDescriptorHeaps(1, &PictureHeap);
	Commands->SetGraphicsRootSignature(PresentRoot);
	Commands->SetPipelineState(PresentState);
	Commands->SetGraphicsRoot32BitConstants(0, _countof(Brightness), Brightness, 0);
	Commands->SetGraphicsRootDescriptorTable(1, PictureHeap->GetGPUDescriptorHandleForHeapStart());
	Commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	Commands->DrawInstanced(3, 1, 0, 0);
	barrier(Buffers[shown], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
	barrier(Picture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);

	InFrame = false;
	if (!execute())
	{
		return;
	}
	went(Chain->Present(Wanted.vsync ? 1 : 0, !Wanted.vsync && Tearing ? DXGI_PRESENT_ALLOW_TEARING : 0), "Present");
	if (!Lost)
	{
		signalDone();
	}
	readChecker();
	if (Lost)
	{
		return;
	}

	// the next slot, once the card is done with it
	Slots[Current].fence = FenceValue;
	Current = (Current + 1) % SLOTS;
	Slot &slot = Slots[Current];
	waitFor(slot.fence);
	buryDead(slot);
	if (went(slot.allocator->Reset(), "the allocator's Reset") && went(Commands->Reset(slot.allocator, nullptr), "the list's Reset"))
	{
		bindPicture();
	}
	else if (!Lost)
	{
		markLost();
	}
}

void R3DDevice12::submit(bool wait)
{
	if (!running() || !execute())
	{
		return;
	}
	signalDone();
	if (wait)
	{
		waitFor(FenceValue);
	}
	if (went(Commands->Reset(Slots[Current].allocator, nullptr), "the list's Reset"))
	{
		bindPicture();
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
	Commands->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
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

ID3D12GraphicsCommandList *R3DDevice12::list()
{
	return Commands;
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
		object->Release();
	}
}

unsigned R3DDevice12::checkerMessages()
{
	return Messages;
}
