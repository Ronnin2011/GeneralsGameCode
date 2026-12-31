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

#include "R3DCalls12.h"
#include "R3DDevice12.h"
#include "R3DDraw12.h"
#include "R3DCopy12.h"

#include <float.h>
#include <algorithm>
#include <cstring>
#include <new>

using namespace R3DResource12;

namespace
{
	void				(*Log)(const char *text);
	bool				Checker;
	R3DCalls12::Counts	Count;
	void (*WatchFrame)(unsigned draws) = nullptr;	// Ronin @feature 29/12/2026 DX12: the start guard's
	void (*WatchEnd)() = nullptr;
	unsigned WatchedDraws = 0;

	unsigned long long numberOf(const void *data, size_t size)
	{
		unsigned long long number = 14695981039346656037ull;
		for (size_t i = 0; i < size; ++i)
		{
			number = (number ^ static_cast<const unsigned char *>(data)[i]) * 1099511628211ull;
		}
		return number;
	}

	// The length of Direct3D 9 shader code. It goes from instruction to instruction: a number inside one can look like the end mark.
	size_t codeLength(const DWORD *code)
	{
		const bool lengths = ((code[0] >> 8) & 0xff) >= 2;		// an instruction tells its own since shader model 2
		size_t at = 1;
		while (code[at] != 0x0000ffff)
		{
			at += (code[at] & 0xffff) == 0xfffe ? ((code[at] >> 16) & 0x7fff) + 1 : lengths ? ((code[at] >> 24) & 0xf) + 1 : 1;
		}
		return at + 1;
	}

	void dropClock();

	template <class T> void hold(T *&place, T *object)
	{
		if (place == object)
		{
			return;
		}
		if (object != nullptr)
		{
			object->AddRef();
		}
		if (place != nullptr)
		{
			place->Release();
		}
		place = object;
	}

	bool noAlpha(D3DFORMAT format)
	{
		return format == D3DFMT_X8R8G8B8 || format == D3DFMT_X8B8G8R8 || format == D3DFMT_X1R5G5B5 || format == D3DFMT_R5G6B5;
	}

	RECT sizeOf(const R3DSurface12 *surface)
	{
		const RECT all = { 0, 0, static_cast<LONG>(levelWidth(surface->image(), surface->level())), static_cast<LONG>(levelHeight(surface->image(), surface->level())) };
		return all;
	}

	void addElement(std::vector<D3DVERTEXELEMENT9> &list, WORD &offset, BYTE type, WORD size, BYTE usage, BYTE index)
	{
		list.push_back({ 0, offset, type, D3DDECLMETHOD_DEFAULT, usage, index });
		offset = static_cast<WORD>(offset + size);
	}

	// Ronin @feature 28/12/2026 DX12: a flexible vertex format as the elements it stands for
	std::vector<D3DVERTEXELEMENT9> elementsOf(DWORD fvf)
	{
		std::vector<D3DVERTEXELEMENT9> list;
		WORD offset = 0;
		const DWORD position = fvf & D3DFVF_POSITION_MASK;
		if (position == D3DFVF_XYZRHW)
		{
			addElement(list, offset, D3DDECLTYPE_FLOAT4, 16, D3DDECLUSAGE_POSITIONT, 0);
		}
		else if (position == D3DFVF_XYZW)
		{
			addElement(list, offset, D3DDECLTYPE_FLOAT4, 16, D3DDECLUSAGE_POSITION, 0);
		}
		else if (position != 0)
		{
			addElement(list, offset, D3DDECLTYPE_FLOAT3, 12, D3DDECLUSAGE_POSITION, 0);
			unsigned weights = position >= D3DFVF_XYZB1 ? (position - D3DFVF_XYZB1) / 2 + 1 : 0;
			const bool packed = weights != 0 && (fvf & (D3DFVF_LASTBETA_UBYTE4 | D3DFVF_LASTBETA_D3DCOLOR)) != 0;
			weights -= packed ? 1 : 0;
			if (weights != 0)
			{
				addElement(list, offset, static_cast<BYTE>(D3DDECLTYPE_FLOAT1 + weights - 1), static_cast<WORD>(weights * 4), D3DDECLUSAGE_BLENDWEIGHT, 0);
			}
			if (packed)
			{
				addElement(list, offset, static_cast<BYTE>((fvf & D3DFVF_LASTBETA_UBYTE4) != 0 ? D3DDECLTYPE_UBYTE4 : D3DDECLTYPE_D3DCOLOR), 4, D3DDECLUSAGE_BLENDINDICES, 0);
			}
		}
		if ((fvf & D3DFVF_NORMAL) != 0)
		{
			addElement(list, offset, D3DDECLTYPE_FLOAT3, 12, D3DDECLUSAGE_NORMAL, 0);
		}
		if ((fvf & D3DFVF_PSIZE) != 0)
		{
			addElement(list, offset, D3DDECLTYPE_FLOAT1, 4, D3DDECLUSAGE_PSIZE, 0);
		}
		if ((fvf & D3DFVF_DIFFUSE) != 0)
		{
			addElement(list, offset, D3DDECLTYPE_D3DCOLOR, 4, D3DDECLUSAGE_COLOR, 0);
		}
		if ((fvf & D3DFVF_SPECULAR) != 0)
		{
			addElement(list, offset, D3DDECLTYPE_D3DCOLOR, 4, D3DDECLUSAGE_COLOR, 1);
		}
		const unsigned coordinates = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
		static const BYTE types[4] = { D3DDECLTYPE_FLOAT2, D3DDECLTYPE_FLOAT3, D3DDECLTYPE_FLOAT4, D3DDECLTYPE_FLOAT1 };
		static const WORD sizes[4] = { 8, 12, 16, 4 };
		for (unsigned i = 0; i < coordinates; ++i)
		{
			const unsigned kind = (fvf >> (16 + i * 2)) & 3;
			addElement(list, offset, types[kind], sizes[kind], D3DDECLUSAGE_TEXCOORD, static_cast<BYTE>(i));
		}
		list.push_back(D3DDECL_END());
		return list;
	}

	// ---- a copy that changes the size or the format: one triangle

	struct CopyPass
	{
		ID3D12RootSignature		*root;
		struct Kind				{ DXGI_FORMAT format; ID3D12PipelineState *state; };
		std::vector<Kind>		kinds;
	};
	CopyPass Copy;

	void dropCopy()
	{
		for (CopyPass::Kind &kind : Copy.kinds)
		{
			kind.state->Release();
		}
		std::vector<CopyPass::Kind>().swap(Copy.kinds);
		if (Copy.root != nullptr)
		{
			Copy.root->Release();
			Copy.root = nullptr;
		}
	}

	ID3D12PipelineState *copyState(DXGI_FORMAT format)
	{
		for (const CopyPass::Kind &kind : Copy.kinds)
		{
			if (kind.format == format)
			{
				return kind.state;
			}
		}
		ID3D12Device *device = R3DDevice12::device();
		if (Copy.root == nullptr && !R3DDevice12::went(device->CreateRootSignature(0, R3DCopy12_vs, sizeof(R3DCopy12_vs), IID_PPV_ARGS(&Copy.root)), "the copy's root signature"))
		{
			return nullptr;
		}
		D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
		desc.pRootSignature = Copy.root;
		desc.VS = { R3DCopy12_vs, sizeof(R3DCopy12_vs) };
		desc.PS = { R3DCopy12_ps, sizeof(R3DCopy12_ps) };
		desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		desc.SampleMask = UINT_MAX;
		desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
		desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		desc.NumRenderTargets = 1;
		desc.RTVFormats[0] = format;
		desc.SampleDesc.Count = 1;
		CopyPass::Kind kind = { format, nullptr };
		if (!R3DDevice12::went(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&kind.state)), "the copy's pipeline"))
		{
			return nullptr;
		}
		Copy.kinds.push_back(kind);
		return kind.state;
	}
}

// ---- shaders and vertex layouts

template <class I> R3DShader12<I>::R3DShader12(IDirect3DDevice9 *device, const DWORD *code)
	: Code(code, code + codeLength(code)), Number(0), Twin(), References(1), Device(device)
{
	Number = numberOf(Code.data(), Code.size() * sizeof(DWORD));
	struct Head
	{
		UINT	version, constants, textures, compared, cubes, outputs, bytes[2];
	} head;
	for (size_t at = 1; (Code[at] & 0xffff) == 0xfffe; at += ((Code[at] >> 16) & 0x7fff) + 1)
	{
		const size_t length = (Code[at] >> 16) & 0x7fff;
		if (length > 1 && Code[at + 1] == MAKEFOURCC('D', 'X', '1', '2'))		// long code comes in several blocks
		{
			TwinCode.insert(TwinCode.end(), Code.begin() + at + 2, Code.begin() + at + 1 + length);
		}
	}
	if (TwinCode.size() * sizeof(DWORD) > sizeof(head))
	{
		memcpy(&head, TwinCode.data(), sizeof(head));
		const size_t first = sizeof(head) / sizeof(DWORD), second = first + (head.bytes[0] + 3) / sizeof(DWORD);
		if (head.version == 1 && second + (head.bytes[1] + 3) / sizeof(DWORD) <= TwinCode.size())
		{
			Twin.code[0] = &TwinCode[first];
			Twin.size[0] = head.bytes[0];
			Twin.code[1] = head.bytes[1] != 0 ? &TwinCode[second] : nullptr;
			Twin.size[1] = head.bytes[1];
			Twin.number = Number;
			Twin.constants = head.constants;
			Twin.textures = head.textures;
			Twin.compared = head.compared;
			Twin.cubes = head.cubes;
			Twin.outputs = head.outputs;
			Twin.readInputs();
		}
	}
	else if (const R3DCode12 *stock = R3DDraw12::stockShader(Number))
	{
		Twin = *stock;
	}
}

template <class I> HRESULT R3DShader12<I>::QueryInterface(REFIID id, void **object)
{
	if (id == __uuidof(IUnknown) || id == __uuidof(I))
	{
		AddRef();
		*object = this;
		return S_OK;
	}
	*object = nullptr;
	return E_NOINTERFACE;
}

template <class I> ULONG R3DShader12<I>::Release()
{
	const LONG left = ::InterlockedDecrement(&References);
	if (left == 0)
	{
		delete this;
	}
	return static_cast<ULONG>(left);
}

template <class I> HRESULT R3DShader12<I>::GetDevice(IDirect3DDevice9 **device)
{
	*device = Device;
	Device->AddRef();
	return D3D_OK;
}

template <class I> HRESULT R3DShader12<I>::GetFunction(void *data, UINT *size)
{
	const UINT bytes = static_cast<UINT>(Code.size() * sizeof(DWORD));
	if (data != nullptr)
	{
		if (*size < bytes)
		{
			return D3DERR_INVALIDCALL;
		}
		memcpy(data, Code.data(), bytes);
	}
	*size = bytes;
	return D3D_OK;
}

template class R3DShader12<IDirect3DVertexShader9>;
template class R3DShader12<IDirect3DPixelShader9>;

R3DLayout12::R3DLayout12(IDirect3DDevice9 *device, const D3DVERTEXELEMENT9 *elements) : Number(0), References(1), Device(device)
{
	while (elements->Stream != 0xff)
	{
		Elements.push_back(*elements++);
	}
	Number = numberOf(Elements.data(), Elements.size() * sizeof(D3DVERTEXELEMENT9));
}

HRESULT R3DLayout12::QueryInterface(REFIID id, void **object)
{
	if (id == __uuidof(IUnknown) || id == __uuidof(IDirect3DVertexDeclaration9))
	{
		AddRef();
		*object = this;
		return S_OK;
	}
	*object = nullptr;
	return E_NOINTERFACE;
}

ULONG R3DLayout12::Release()
{
	const LONG left = ::InterlockedDecrement(&References);
	if (left == 0)
	{
		delete this;
	}
	return static_cast<ULONG>(left);
}

HRESULT R3DLayout12::GetDevice(IDirect3DDevice9 **device)
{
	*device = Device;
	Device->AddRef();
	return D3D_OK;
}

HRESULT R3DLayout12::GetDeclaration(D3DVERTEXELEMENT9 *elements, UINT *count)
{
	if (elements != nullptr)
	{
		std::copy(Elements.begin(), Elements.end(), elements);
		elements[Elements.size()] = D3DDECL_END();
	}
	*count = static_cast<UINT>(Elements.size()) + 1;
	return D3D_OK;
}

// ---- the device

namespace
{
	// a call the game does not make: the log names it once, should that change
	#define NOT_MADE(name) { static bool told; if (!told) { told = true; R3DDevice12::say("[RENDER] d3d12: %s is not written", name); } return D3DERR_INVALIDCALL; }

	class Calls final : public IDirect3DDevice9Ex
	{
	public:
		Calls(IDirect3D9 *direct3d, UINT adapter, HWND window, DWORD flags);
		~Calls();
		bool	open(D3DPRESENT_PARAMETERS *present);
		void	pictureGone();
		void	pictureBack();

		// IUnknown
		STDMETHOD(QueryInterface)(REFIID id, void **object) override;
		STDMETHOD_(ULONG, AddRef)() override { return static_cast<ULONG>(::InterlockedIncrement(&References)); }
		STDMETHOD_(ULONG, Release)() override;

		// the device
		STDMETHOD(TestCooperativeLevel)() override { return R3DDevice12::running() ? D3D_OK : D3DERR_DEVICENOTRESET; }
		STDMETHOD_(UINT, GetAvailableTextureMem)() override { return std::min(R3DDevice12::cardMemory(), 4095u) << 20; }
		STDMETHOD(EvictManagedResources)() override { return D3D_OK; }
		STDMETHOD(GetDirect3D)(IDirect3D9 **direct3d) override { *direct3d = Direct3D; Direct3D->AddRef(); return D3D_OK; }
		STDMETHOD(GetDeviceCaps)(D3DCAPS9 *caps) override { return Direct3D->GetDeviceCaps(Adapter, D3DDEVTYPE_HAL, caps); }
		STDMETHOD(GetDisplayMode)(UINT, D3DDISPLAYMODE *mode) override { return Direct3D->GetAdapterDisplayMode(Adapter, mode); }
		STDMETHOD(GetCreationParameters)(D3DDEVICE_CREATION_PARAMETERS *parameters) override;
		STDMETHOD(SetCursorProperties)(UINT, UINT, IDirect3DSurface9 *) override NOT_MADE("SetCursorProperties")
		STDMETHOD_(void, SetCursorPosition)(int x, int y, DWORD) override { ::SetCursorPos(x, y); }
		STDMETHOD_(BOOL, ShowCursor)(BOOL) override { return FALSE; }
		STDMETHOD(CreateAdditionalSwapChain)(D3DPRESENT_PARAMETERS *, IDirect3DSwapChain9 **) override NOT_MADE("CreateAdditionalSwapChain")
		STDMETHOD(GetSwapChain)(UINT, IDirect3DSwapChain9 **) override NOT_MADE("GetSwapChain")
		STDMETHOD_(UINT, GetNumberOfSwapChains)() override { return 1; }
		STDMETHOD(Reset)(D3DPRESENT_PARAMETERS *present) override;
		STDMETHOD(Present)(const RECT *, const RECT *, HWND, const RGNDATA *) override;
		STDMETHOD(GetBackBuffer)(UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9 **surface) override;
		STDMETHOD(GetRasterStatus)(UINT, D3DRASTER_STATUS *) override NOT_MADE("GetRasterStatus")
		STDMETHOD(SetDialogBoxMode)(BOOL) override { return D3D_OK; }
		STDMETHOD_(void, SetGammaRamp)(UINT, DWORD, const D3DGAMMARAMP *) override {}
		STDMETHOD_(void, GetGammaRamp)(UINT, D3DGAMMARAMP *) override {}

		// what it makes
		STDMETHOD(CreateTexture)(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9 **texture, HANDLE *) override;
		STDMETHOD(CreateVolumeTexture)(UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DVolumeTexture9 **, HANDLE *) override NOT_MADE("CreateVolumeTexture")
		STDMETHOD(CreateCubeTexture)(UINT edge, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DCubeTexture9 **texture, HANDLE *) override;
		STDMETHOD(CreateVertexBuffer)(UINT bytes, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9 **buffer, HANDLE *) override;
		STDMETHOD(CreateIndexBuffer)(UINT bytes, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer9 **buffer, HANDLE *) override;
		STDMETHOD(CreateRenderTarget)(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD, BOOL, IDirect3DSurface9 **surface, HANDLE *) override;
		STDMETHOD(CreateDepthStencilSurface)(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD, BOOL, IDirect3DSurface9 **surface, HANDLE *) override;
		STDMETHOD(CreateOffscreenPlainSurface)(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, IDirect3DSurface9 **surface, HANDLE *) override;
		STDMETHOD(CreateVertexDeclaration)(const D3DVERTEXELEMENT9 *elements, IDirect3DVertexDeclaration9 **layout) override;
		STDMETHOD(CreateVertexShader)(const DWORD *code, IDirect3DVertexShader9 **shader) override;
		STDMETHOD(CreatePixelShader)(const DWORD *code, IDirect3DPixelShader9 **shader) override;
		STDMETHOD(CreateStateBlock)(D3DSTATEBLOCKTYPE, IDirect3DStateBlock9 **) override NOT_MADE("CreateStateBlock")
		STDMETHOD(BeginStateBlock)() override NOT_MADE("BeginStateBlock")
		STDMETHOD(EndStateBlock)(IDirect3DStateBlock9 **) override NOT_MADE("EndStateBlock")
		STDMETHOD(CreateQuery)(D3DQUERYTYPE type, IDirect3DQuery9 **query) override;

		// copies
		STDMETHOD(UpdateSurface)(IDirect3DSurface9 *source, const RECT *rect, IDirect3DSurface9 *target, const POINT *point) override;
		STDMETHOD(UpdateTexture)(IDirect3DBaseTexture9 *source, IDirect3DBaseTexture9 *target) override;
		STDMETHOD(GetRenderTargetData)(IDirect3DSurface9 *source, IDirect3DSurface9 *target) override;
		STDMETHOD(GetFrontBufferData)(UINT, IDirect3DSurface9 *target) override;
		STDMETHOD(StretchRect)(IDirect3DSurface9 *source, const RECT *from, IDirect3DSurface9 *target, const RECT *to, D3DTEXTUREFILTERTYPE filter) override;
		STDMETHOD(ColorFill)(IDirect3DSurface9 *surface, const RECT *rect, D3DCOLOR color) override;

		// the frame and its targets
		STDMETHOD(SetRenderTarget)(DWORD index, IDirect3DSurface9 *surface) override;
		STDMETHOD(GetRenderTarget)(DWORD index, IDirect3DSurface9 **surface) override;
		STDMETHOD(SetDepthStencilSurface)(IDirect3DSurface9 *surface) override { hold(State.depth, static_cast<R3DSurface12 *>(surface)); return D3D_OK; }
		STDMETHOD(GetDepthStencilSurface)(IDirect3DSurface9 **surface) override;
		STDMETHOD(BeginScene)() override;
		STDMETHOD(EndScene)() override;
		STDMETHOD(Clear)(DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override;
		STDMETHOD(SetViewport)(const D3DVIEWPORT9 *viewport) override { State.viewport = *viewport; return D3D_OK; }
		STDMETHOD(GetViewport)(D3DVIEWPORT9 *viewport) override { *viewport = State.viewport; return D3D_OK; }
		STDMETHOD(SetScissorRect)(const RECT *rect) override { State.scissor = *rect; return D3D_OK; }
		STDMETHOD(GetScissorRect)(RECT *rect) override { *rect = State.scissor; return D3D_OK; }

		// states
		STDMETHOD(SetTransform)(D3DTRANSFORMSTATETYPE which, const D3DMATRIX *matrix) override;
		STDMETHOD(GetTransform)(D3DTRANSFORMSTATETYPE which, D3DMATRIX *matrix) override;
		STDMETHOD(MultiplyTransform)(D3DTRANSFORMSTATETYPE, const D3DMATRIX *) override NOT_MADE("MultiplyTransform")
		STDMETHOD(SetMaterial)(const D3DMATERIAL9 *material) override { State.material = *material; return D3D_OK; }
		STDMETHOD(GetMaterial)(D3DMATERIAL9 *material) override { *material = State.material; return D3D_OK; }
		STDMETHOD(SetLight)(DWORD index, const D3DLIGHT9 *light) override;
		STDMETHOD(GetLight)(DWORD index, D3DLIGHT9 *light) override;
		STDMETHOD(LightEnable)(DWORD index, BOOL on) override;
		STDMETHOD(GetLightEnable)(DWORD index, BOOL *on) override;
		STDMETHOD(SetClipPlane)(DWORD index, const float *plane) override;
		STDMETHOD(GetClipPlane)(DWORD index, float *plane) override;
		STDMETHOD(SetRenderState)(D3DRENDERSTATETYPE state, DWORD value) override;
		STDMETHOD(GetRenderState)(D3DRENDERSTATETYPE state, DWORD *value) override;
		STDMETHOD(SetClipStatus)(const D3DCLIPSTATUS9 *) override { return D3D_OK; }
		STDMETHOD(GetClipStatus)(D3DCLIPSTATUS9 *) override NOT_MADE("GetClipStatus")
		STDMETHOD(GetTexture)(DWORD stage, IDirect3DBaseTexture9 **texture) override;
		STDMETHOD(SetTexture)(DWORD stage, IDirect3DBaseTexture9 *texture) override;
		STDMETHOD(GetTextureStageState)(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD *value) override;
		STDMETHOD(SetTextureStageState)(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) override;
		STDMETHOD(GetSamplerState)(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD *value) override;
		STDMETHOD(SetSamplerState)(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) override;
		STDMETHOD(ValidateDevice)(DWORD *passes) override { *passes = 1; return D3D_OK; }
		STDMETHOD(SetPaletteEntries)(UINT, const PALETTEENTRY *) override { return D3D_OK; }
		STDMETHOD(GetPaletteEntries)(UINT, PALETTEENTRY *) override NOT_MADE("GetPaletteEntries")
		STDMETHOD(SetCurrentTexturePalette)(UINT) override { return D3D_OK; }
		STDMETHOD(GetCurrentTexturePalette)(UINT *number) override { *number = 0; return D3D_OK; }
		STDMETHOD(SetSoftwareVertexProcessing)(BOOL) override { return D3D_OK; }
		STDMETHOD_(BOOL, GetSoftwareVertexProcessing)() override { return FALSE; }
		STDMETHOD(SetNPatchMode)(float) override { return D3D_OK; }
		STDMETHOD_(float, GetNPatchMode)() override { return 0.0f; }
		STDMETHOD(SetVertexDeclaration)(IDirect3DVertexDeclaration9 *layout) override;
		STDMETHOD(GetVertexDeclaration)(IDirect3DVertexDeclaration9 **layout) override;
		STDMETHOD(SetFVF)(DWORD fvf) override;
		STDMETHOD(GetFVF)(DWORD *fvf) override { *fvf = State.fvf; return D3D_OK; }
		STDMETHOD(SetVertexShader)(IDirect3DVertexShader9 *shader) override { hold(State.vertexShader, static_cast<R3DVertexShader12 *>(shader)); return D3D_OK; }
		STDMETHOD(GetVertexShader)(IDirect3DVertexShader9 **shader) override;
		STDMETHOD(SetPixelShader)(IDirect3DPixelShader9 *shader) override { hold(State.pixelShader, static_cast<R3DPixelShader12 *>(shader)); return D3D_OK; }
		STDMETHOD(GetPixelShader)(IDirect3DPixelShader9 **shader) override;
		STDMETHOD(SetVertexShaderConstantF)(UINT first, const float *data, UINT count) override;
		STDMETHOD(GetVertexShaderConstantF)(UINT first, float *data, UINT count) override;
		STDMETHOD(SetPixelShaderConstantF)(UINT first, const float *data, UINT count) override;
		STDMETHOD(GetPixelShaderConstantF)(UINT first, float *data, UINT count) override;
		STDMETHOD(SetVertexShaderConstantI)(UINT, const int *, UINT) override NOT_MADE("SetVertexShaderConstantI")
		STDMETHOD(GetVertexShaderConstantI)(UINT, int *, UINT) override NOT_MADE("GetVertexShaderConstantI")
		STDMETHOD(SetVertexShaderConstantB)(UINT, const BOOL *, UINT) override NOT_MADE("SetVertexShaderConstantB")
		STDMETHOD(GetVertexShaderConstantB)(UINT, BOOL *, UINT) override NOT_MADE("GetVertexShaderConstantB")
		STDMETHOD(SetPixelShaderConstantI)(UINT, const int *, UINT) override NOT_MADE("SetPixelShaderConstantI")
		STDMETHOD(GetPixelShaderConstantI)(UINT, int *, UINT) override NOT_MADE("GetPixelShaderConstantI")
		STDMETHOD(SetPixelShaderConstantB)(UINT, const BOOL *, UINT) override NOT_MADE("SetPixelShaderConstantB")
		STDMETHOD(GetPixelShaderConstantB)(UINT, BOOL *, UINT) override NOT_MADE("GetPixelShaderConstantB")
		STDMETHOD(SetStreamSource)(UINT index, IDirect3DVertexBuffer9 *buffer, UINT offset, UINT stride) override;
		STDMETHOD(GetStreamSource)(UINT index, IDirect3DVertexBuffer9 **buffer, UINT *offset, UINT *stride) override;
		STDMETHOD(SetStreamSourceFreq)(UINT index, UINT setting) override;
		STDMETHOD(GetStreamSourceFreq)(UINT index, UINT *setting) override;
		STDMETHOD(SetIndices)(IDirect3DIndexBuffer9 *buffer) override { hold(State.indices, static_cast<R3DIndexBuffer12 *>(buffer)); return D3D_OK; }
		STDMETHOD(GetIndices)(IDirect3DIndexBuffer9 **buffer) override;

		// draws
		STDMETHOD(DrawPrimitive)(D3DPRIMITIVETYPE type, UINT first, UINT primitives) override;
		STDMETHOD(DrawIndexedPrimitive)(D3DPRIMITIVETYPE type, INT base, UINT lowest, UINT vertices, UINT first, UINT primitives) override;
		STDMETHOD(DrawPrimitiveUP)(D3DPRIMITIVETYPE type, UINT primitives, const void *data, UINT stride) override;
		STDMETHOD(DrawIndexedPrimitiveUP)(D3DPRIMITIVETYPE type, UINT lowest, UINT vertices, UINT primitives, const void *indices, D3DFORMAT format,
			const void *data, UINT stride) override;
		STDMETHOD(ProcessVertices)(UINT, UINT, UINT, IDirect3DVertexBuffer9 *, IDirect3DVertexDeclaration9 *, DWORD) override NOT_MADE("ProcessVertices")
		STDMETHOD(DrawRectPatch)(UINT, const float *, const D3DRECTPATCH_INFO *) override NOT_MADE("DrawRectPatch")
		STDMETHOD(DrawTriPatch)(UINT, const float *, const D3DTRIPATCH_INFO *) override NOT_MADE("DrawTriPatch")
		STDMETHOD(DeletePatch)(UINT) override NOT_MADE("DeletePatch")

		// IDirect3DDevice9Ex
		STDMETHOD(SetConvolutionMonoKernel)(UINT, UINT, float *, float *) override NOT_MADE("SetConvolutionMonoKernel")
		STDMETHOD(ComposeRects)(IDirect3DSurface9 *, IDirect3DSurface9 *, IDirect3DVertexBuffer9 *, UINT, IDirect3DVertexBuffer9 *, D3DCOMPOSERECTSOP, int, int) override NOT_MADE("ComposeRects")
		STDMETHOD(PresentEx)(const RECT *source, const RECT *target, HWND window, const RGNDATA *dirty, DWORD) override { return Present(source, target, window, dirty); }
		STDMETHOD(GetGPUThreadPriority)(INT *priority) override { *priority = 0; return D3D_OK; }
		STDMETHOD(SetGPUThreadPriority)(INT) override { return D3D_OK; }
		STDMETHOD(WaitForVBlank)(UINT) override NOT_MADE("WaitForVBlank")
		STDMETHOD(CheckResourceResidency)(IDirect3DResource9 **, UINT32) override { return S_OK; }
		STDMETHOD(SetMaximumFrameLatency)(UINT) override { return D3D_OK; }
		STDMETHOD(GetMaximumFrameLatency)(UINT *latency) override { *latency = 2; return D3D_OK; }
		STDMETHOD(CheckDeviceState)(HWND) override { return R3DDevice12::running() ? D3D_OK : D3DERR_DEVICEHUNG; }
		STDMETHOD(CreateRenderTargetEx)(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD quality, BOOL lockable, IDirect3DSurface9 **surface, HANDLE *shared, DWORD) override
			{ return CreateRenderTarget(width, height, format, samples, quality, lockable, surface, shared); }
		STDMETHOD(CreateOffscreenPlainSurfaceEx)(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, IDirect3DSurface9 **surface, HANDLE *shared, DWORD) override
			{ return CreateOffscreenPlainSurface(width, height, format, pool, surface, shared); }
		STDMETHOD(CreateDepthStencilSurfaceEx)(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD quality, BOOL discard, IDirect3DSurface9 **surface, HANDLE *shared, DWORD) override
			{ return CreateDepthStencilSurface(width, height, format, samples, quality, discard, surface, shared); }
		STDMETHOD(ResetEx)(D3DPRESENT_PARAMETERS *present, D3DDISPLAYMODEEX *) override { return Reset(present); }
		STDMETHOD(GetDisplayModeEx)(UINT, D3DDISPLAYMODEEX *, D3DDISPLAYROTATION *) override NOT_MADE("GetDisplayModeEx")

	private:
		void	setDefaults();
		void	unbindAll();
		void	unbindTargets();
		void	closeFrame();
		bool	openFrame();
		bool	hasFormats();
		void	sizeFromWindow(D3DPRESENT_PARAMETERS *present) const;
		HRESULT	makeSurface(UINT width, UINT height, D3DFORMAT format, UINT samples, DWORD usage, D3DPOOL pool, IDirect3DSurface9 **surface);
		bool	resolve(Image *source, Image *target);
		bool	drawCopy(Image *source, UINT level, const RECT &from, R3DSurface12 *target, const RECT &to, bool smooth);

		LONG					References;
		IDirect3D9				*Direct3D;
		UINT					Adapter;
		HWND					Window;
		DWORD					Flags;
		D3DPRESENT_PARAMETERS	Parameters;
		R3DState12				State;
		Image					*Frame;			// the device's picture
		R3DSurface12			*Back;			// the back buffer: the picture, or a multisampled one that goes into it at Present
		R3DSurface12			*BackDepth;
		struct NamedLayout		{ DWORD fvf; R3DLayout12 *layout; };
		std::vector<NamedLayout>	Layouts;	// of the flexible vertex formats
	};

	Calls *Only;		// the game has one device

	void ownersOf12(bool lost)
	{
		if (lost)
		{
			dropCopy();
			dropClock();
			R3DDraw12::stop();
			if (Only != nullptr)
			{
				Only->pictureGone();
			}
			R3DResource12::lost();
		}
		else
		{
			R3DResource12::restored();
			R3DDraw12::start();
			if (Only != nullptr)
			{
				Only->pictureBack();
			}
		}
	}
}

Calls::Calls(IDirect3D9 *direct3d, UINT adapter, HWND window, DWORD flags)
	: References(1), Direct3D(direct3d), Adapter(adapter), Window(window), Flags(flags), Parameters(), State(), Frame(nullptr), Back(nullptr), BackDepth(nullptr)
{
	Direct3D->AddRef();
	Only = this;
}

Calls::~Calls()
{
	unbindAll();
	for (const NamedLayout &one : Layouts)
	{
		one.layout->Release();
	}
	std::vector<NamedLayout>().swap(Layouts);
	closeFrame();
	dropCopy();
	if (R3DDevice12::running())
	{
		R3DDevice12::submit(true);
	}
	dropClock();
	R3DDraw12::stop();
	R3DResource12::stop();
	R3DDevice12::stop();
	Direct3D->Release();
	Only = nullptr;
	if (WatchEnd != nullptr)
	{
		WatchEnd();
	}
}

// Ronin @feature 28/12/2026 DX12: a size of 0 in a window means the window's own, as in Direct3D 9
void Calls::sizeFromWindow(D3DPRESENT_PARAMETERS *present) const
{
	RECT client = {};
	::GetClientRect(Window, &client);
	if (present->BackBufferWidth == 0)
	{
		present->BackBufferWidth = std::max<LONG>(client.right, 1);
	}
	if (present->BackBufferHeight == 0)
	{
		present->BackBufferHeight = std::max<LONG>(client.bottom, 1);
	}
	if (present->BackBufferFormat == D3DFMT_UNKNOWN)
	{
		present->BackBufferFormat = D3DFMT_X8R8G8B8;
	}
	present->BackBufferCount = std::max(present->BackBufferCount, 1u);
}

bool Calls::open(D3DPRESENT_PARAMETERS *present)
{
	sizeFromWindow(present);
	R3DDevice12::Settings settings = {};
	settings.window = Window;
	settings.width = present->BackBufferWidth;
	settings.height = present->BackBufferHeight;
	settings.vsync = present->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE;
	settings.checker = Checker;
	settings.log = Log;
	settings.owners = ownersOf12;
	if (!R3DDevice12::start(settings))
	{
		return false;
	}
	Parameters = *present;
	if (!R3DResource12::start() || !hasFormats() || !R3DDraw12::start() || !openFrame() || !R3DDevice12::openWindow())
	{
		return false;
	}
	setDefaults();
	return true;
}

// Ronin @feature 28/12/2026 DX12: the game asks Direct3D 9 what the card can do, so Direct3D 12 must have it too
bool Calls::hasFormats()
{
	const D3DFORMAT missing = R3DResource12::missingFormat(Direct3D, Adapter);
	if (missing != D3DFMT_UNKNOWN)
	{
		R3DDevice12::say("[RENDER] d3d12: the card has no format %u there, which it has in Direct3D 9", static_cast<unsigned>(missing));
		return false;
	}
	return true;
}

bool Calls::openFrame()
{
	const D3DPRESENT_PARAMETERS &p = Parameters;
	const UINT samples = p.MultiSampleType > D3DMULTISAMPLE_NONMASKABLE ? static_cast<UINT>(p.MultiSampleType) : 1;
	const D3DFORMAT format = noAlpha(p.BackBufferFormat) ? D3DFMT_X8R8G8B8 : D3DFMT_A8R8G8B8;
	Frame = borrowImage(R3DDevice12::picture(), format, p.BackBufferWidth, p.BackBufferHeight, D3DUSAGE_RENDERTARGET, D3D12_RESOURCE_STATE_RENDER_TARGET);
	Image *back = Frame;
	if (samples > 1)
	{
		back = makeImage(format, p.BackBufferWidth, p.BackBufferHeight, 1, 1, samples, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT);
		if (back == nullptr)
		{
			return false;
		}
	}
	Back = new R3DSurface12(this, nullptr, back, 0, 0);
	if (p.EnableAutoDepthStencil)
	{
		Image *depth = makeImage(p.AutoDepthStencilFormat, p.BackBufferWidth, p.BackBufferHeight, 1, 1, samples, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT);
		if (depth == nullptr)
		{
			return false;
		}
		BackDepth = new R3DSurface12(this, nullptr, depth, 0, 0);
	}
	return true;
}

// Whoever still holds the old back buffer keeps an empty one.
void Calls::closeFrame()
{
	if (Back != nullptr)
	{
		if (Back->image() != Frame)
		{
			freeImage(Frame);
		}
		else
		{
			Frame->resource = nullptr;
		}
		Back->forgetTarget();
		Back->Release();
	}
	else
	{
		freeImage(Frame);
	}
	if (BackDepth != nullptr)
	{
		BackDepth->Release();
	}
	Frame = nullptr;
	Back = BackDepth = nullptr;
}

void Calls::pictureGone()
{
	if (Frame != nullptr)
	{
		Frame->resource = nullptr;
	}
}

void Calls::pictureBack()
{
	if (Frame != nullptr)
	{
		Frame->resource = R3DDevice12::picture();
		Frame->state = D3D12_RESOURCE_STATE_RENDER_TARGET;
	}
}

void Calls::unbindTargets()
{
	for (R3DSurface12 *&target : State.target)
	{
		hold(target, static_cast<R3DSurface12 *>(nullptr));
	}
	hold(State.depth, static_cast<R3DSurface12 *>(nullptr));
}

void Calls::unbindAll()
{
	for (IDirect3DBaseTexture9 *&texture : State.texture)
	{
		hold(texture, static_cast<IDirect3DBaseTexture9 *>(nullptr));
	}
	for (R3DState12::Stream &stream : State.stream)
	{
		hold(stream.buffer, static_cast<R3DVertexBuffer12 *>(nullptr));
		stream.offset = stream.stride = 0;
	}
	unbindTargets();
	hold(State.indices, static_cast<R3DIndexBuffer12 *>(nullptr));
	hold(State.layout, static_cast<R3DLayout12 *>(nullptr));
	hold(State.vertexShader, static_cast<R3DVertexShader12 *>(nullptr));
	hold(State.pixelShader, static_cast<R3DPixelShader12 *>(nullptr));
	State.fvf = 0;
}

// Ronin @feature 28/12/2026 DX12: the values a fresh Direct3D 9 device has
void Calls::setDefaults()
{
	unbindAll();
	static const struct { D3DRENDERSTATETYPE state; DWORD value; } renders[] =
	{
		{ D3DRS_FILLMODE, D3DFILL_SOLID }, { D3DRS_SHADEMODE, D3DSHADE_GOURAUD }, { D3DRS_ZWRITEENABLE, TRUE }, { D3DRS_LASTPIXEL, TRUE },
		{ D3DRS_SRCBLEND, D3DBLEND_ONE }, { D3DRS_CULLMODE, D3DCULL_CCW }, { D3DRS_ZFUNC, D3DCMP_LESSEQUAL }, { D3DRS_ALPHAFUNC, D3DCMP_ALWAYS },
		{ D3DRS_DESTBLEND, D3DBLEND_ZERO }, { D3DRS_FOGEND, 0x3f800000 }, { D3DRS_FOGDENSITY, 0x3f800000 }, { D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP },
		{ D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP }, { D3DRS_STENCILPASS, D3DSTENCILOP_KEEP }, { D3DRS_STENCILFUNC, D3DCMP_ALWAYS },
		{ D3DRS_STENCILMASK, 0xffffffff }, { D3DRS_STENCILWRITEMASK, 0xffffffff }, { D3DRS_TEXTUREFACTOR, 0xffffffff }, { D3DRS_CLIPPING, TRUE },
		{ D3DRS_LIGHTING, TRUE }, { D3DRS_COLORVERTEX, TRUE }, { D3DRS_LOCALVIEWER, TRUE }, { D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1 },
		{ D3DRS_SPECULARMATERIALSOURCE, D3DMCS_COLOR2 }, { D3DRS_POINTSIZE, 0x3f800000 }, { D3DRS_POINTSIZE_MIN, 0x3f800000 },
		{ D3DRS_POINTSCALE_A, 0x3f800000 }, { D3DRS_MULTISAMPLEANTIALIAS, TRUE }, { D3DRS_MULTISAMPLEMASK, 0xffffffff }, { D3DRS_POINTSIZE_MAX, 0x42800000 },
		{ D3DRS_COLORWRITEENABLE, 0xf }, { D3DRS_BLENDOP, D3DBLENDOP_ADD }, { D3DRS_POSITIONDEGREE, D3DDEGREE_CUBIC }, { D3DRS_NORMALDEGREE, D3DDEGREE_LINEAR },
		{ D3DRS_MINTESSELLATIONLEVEL, 0x3f800000 }, { D3DRS_MAXTESSELLATIONLEVEL, 0x3f800000 }, { D3DRS_ADAPTIVETESS_Z, 0x3f800000 },
		{ D3DRS_CCW_STENCILFAIL, D3DSTENCILOP_KEEP }, { D3DRS_CCW_STENCILZFAIL, D3DSTENCILOP_KEEP }, { D3DRS_CCW_STENCILPASS, D3DSTENCILOP_KEEP },
		{ D3DRS_CCW_STENCILFUNC, D3DCMP_ALWAYS }, { D3DRS_COLORWRITEENABLE1, 0xf }, { D3DRS_COLORWRITEENABLE2, 0xf }, { D3DRS_COLORWRITEENABLE3, 0xf },
		{ D3DRS_BLENDFACTOR, 0xffffffff }, { D3DRS_SRCBLENDALPHA, D3DBLEND_ONE }, { D3DRS_DESTBLENDALPHA, D3DBLEND_ZERO }, { D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD },
	};
	memset(State.render, 0, sizeof(State.render));
	for (const auto &one : renders)
	{
		State.render[one.state] = one.value;
	}
	State.render[D3DRS_ZENABLE] = Parameters.EnableAutoDepthStencil ? D3DZB_TRUE : D3DZB_FALSE;

	memset(State.stage, 0, sizeof(State.stage));
	for (DWORD i = 0; i < R3DState12::STAGES; ++i)
	{
		DWORD *stage = State.stage[i];
		stage[D3DTSS_COLOROP] = i == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
		stage[D3DTSS_ALPHAOP] = i == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
		stage[D3DTSS_COLORARG1] = stage[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
		stage[D3DTSS_COLORARG2] = stage[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
		stage[D3DTSS_COLORARG0] = stage[D3DTSS_ALPHAARG0] = stage[D3DTSS_RESULTARG] = D3DTA_CURRENT;
		stage[D3DTSS_TEXCOORDINDEX] = i;
	}
	memset(State.sampler, 0, sizeof(State.sampler));
	for (DWORD (&sampler)[14] : State.sampler)
	{
		sampler[D3DSAMP_ADDRESSU] = sampler[D3DSAMP_ADDRESSV] = sampler[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
		sampler[D3DSAMP_MAGFILTER] = sampler[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
		sampler[D3DSAMP_MAXANISOTROPY] = 1;
	}
	for (R3DState12::Stream &stream : State.stream)
	{
		stream.frequency = 1;
	}
	memset(State.vertexConstant, 0, sizeof(State.vertexConstant));
	memset(State.pixelConstant, 0, sizeof(State.pixelConstant));
	D3DMATRIX one = {};
	one._11 = one._22 = one._33 = one._44 = 1.0f;
	State.world = State.view = State.projection = one;
	std::fill(std::begin(State.textureMatrix), std::end(State.textureMatrix), one);
	memset(&State.material, 0, sizeof(State.material));
	memset(State.light, 0, sizeof(State.light));
	memset(State.lightOn, 0, sizeof(State.lightOn));
	memset(State.plane, 0, sizeof(State.plane));
	SetRenderTarget(0, Back);
	SetDepthStencilSurface(BackDepth);
}

HRESULT Calls::QueryInterface(REFIID id, void **object)
{
	if (object == nullptr)
	{
		return E_POINTER;
	}
	if (id == __uuidof(IUnknown) || id == __uuidof(IDirect3DDevice9) || id == __uuidof(IDirect3DDevice9Ex))
	{
		AddRef();
		*object = this;
		return S_OK;
	}
	*object = nullptr;
	return E_NOINTERFACE;
}

ULONG Calls::Release()
{
	const LONG left = ::InterlockedDecrement(&References);
	if (left == 0)
	{
		delete this;
	}
	return static_cast<ULONG>(left);
}

HRESULT Calls::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS *parameters)
{
	parameters->AdapterOrdinal = Adapter;
	parameters->DeviceType = D3DDEVTYPE_HAL;
	parameters->hFocusWindow = Window;
	parameters->BehaviorFlags = Flags;
	return D3D_OK;
}

// Ronin @feature 28/12/2026 DX12: as ResetEx: what the game made survives, and so does all it has set but the targets, the view and the scissor.
// It also brings a lost device back.
HRESULT Calls::Reset(D3DPRESENT_PARAMETERS *present)
{
	if (!R3DDevice12::beginFrame())
	{
		return D3DERR_DEVICELOST;
	}
	sizeFromWindow(present);
	Parameters = *present;
	unbindTargets();
	closeFrame();
	R3DDevice12::setVSync(present->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE);
	const bool sized = R3DDevice12::resize(present->BackBufferWidth, present->BackBufferHeight);
	if (!sized || !R3DDevice12::running() || !openFrame())
	{
		return R3DDevice12::running() ? D3DERR_INVALIDCALL : D3DERR_DEVICELOST;
	}
	// Ronin @bugfix 28/12/2026 DX12: the rest stays set, as measured on Direct3D 9Ex: the game does not set it again
	const float nearest = State.viewport.MinZ, farthest = State.viewport.MaxZ;
	SetRenderTarget(0, Back);
	State.viewport.MinZ = nearest;
	State.viewport.MaxZ = farthest;
	SetDepthStencilSurface(BackDepth);
	return D3D_OK;
}

HRESULT Calls::BeginScene()
{
	// Ronin @bugfix 31/12/2026 DX12: a lost device comes back in Reset alone, which loads the textures again; until then the calls do nothing
	if (R3DDevice12::running())
	{
		R3DDevice12::beginFrame();
	}
	return D3D_OK;
}

HRESULT Calls::EndScene()
{
	return D3D_OK;
}

HRESULT Calls::Present(const RECT *, const RECT *, HWND, const RGNDATA *)
{
	if (R3DDevice12::running())
	{
		if (Back->image() != Frame)
		{
			resolve(Back->image(), Frame);
		}
		use(Frame, D3D12_RESOURCE_STATE_RENDER_TARGET);
		R3DDevice12::endFrame();
		R3DResource12::tidy();
		++Count.frames;
		if (WatchFrame != nullptr)
		{
			WatchFrame(Count.draws - WatchedDraws);
			WatchedDraws = Count.draws;
		}
	}
	return R3DDevice12::running() ? D3D_OK : D3DERR_DEVICEHUNG;
}

HRESULT Calls::GetBackBuffer(UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9 **surface)
{
	*surface = Back;
	Back->AddRef();
	return D3D_OK;
}

// ---- what it makes

HRESULT Calls::CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9 **texture, HANDLE *)
{
	*texture = nullptr;
	Image *image = makeImage(format, width, height, levels, 1, 1, usage, pool);
	if (image == nullptr)
	{
		return R3DDevice12::running() ? D3DERR_INVALIDCALL : D3DERR_DEVICELOST;
	}
	*texture = new R3DTexture12(this, image);
	return D3D_OK;
}

HRESULT Calls::CreateCubeTexture(UINT edge, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DCubeTexture9 **texture, HANDLE *)
{
	*texture = nullptr;
	Image *image = makeImage(format, edge, edge, levels, 6, 1, usage, pool);
	if (image == nullptr)
	{
		return R3DDevice12::running() ? D3DERR_INVALIDCALL : D3DERR_DEVICELOST;
	}
	*texture = new R3DCube12(this, image);
	return D3D_OK;
}

HRESULT Calls::CreateVertexBuffer(UINT bytes, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9 **buffer, HANDLE *)
{
	R3DVertexBuffer12 *made = new R3DVertexBuffer12(this, bytes, usage, fvf, pool);
	*buffer = made;
	if (made->Data == nullptr)
	{
		delete made;
		*buffer = nullptr;
		return bytes == 0 ? D3DERR_INVALIDCALL : E_OUTOFMEMORY;
	}
	return D3D_OK;
}

HRESULT Calls::CreateIndexBuffer(UINT bytes, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer9 **buffer, HANDLE *)
{
	R3DIndexBuffer12 *made = new R3DIndexBuffer12(this, bytes, usage, format, pool);
	*buffer = made;
	if (made->Data == nullptr)
	{
		delete made;
		*buffer = nullptr;
		return bytes == 0 ? D3DERR_INVALIDCALL : E_OUTOFMEMORY;
	}
	return D3D_OK;
}

HRESULT Calls::makeSurface(UINT width, UINT height, D3DFORMAT format, UINT samples, DWORD usage, D3DPOOL pool, IDirect3DSurface9 **surface)
{
	*surface = nullptr;
	Image *image = makeImage(format, width, height, 1, 1, samples > 1 ? samples : 1, usage, pool);
	if (image == nullptr)
	{
		return R3DDevice12::running() ? D3DERR_INVALIDCALL : D3DERR_DEVICELOST;
	}
	*surface = new R3DSurface12(this, nullptr, image, 0, 0);
	return D3D_OK;
}

HRESULT Calls::CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD, BOOL, IDirect3DSurface9 **surface, HANDLE *)
{
	return makeSurface(width, height, format, samples, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, surface);
}

HRESULT Calls::CreateDepthStencilSurface(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD, BOOL, IDirect3DSurface9 **surface, HANDLE *)
{
	return makeSurface(width, height, format, samples, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, surface);
}

HRESULT Calls::CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, IDirect3DSurface9 **surface, HANDLE *)
{
	return makeSurface(width, height, format, 1, 0, pool, surface);
}

HRESULT Calls::CreateVertexDeclaration(const D3DVERTEXELEMENT9 *elements, IDirect3DVertexDeclaration9 **layout)
{
	*layout = new R3DLayout12(this, elements);
	return D3D_OK;
}

HRESULT Calls::CreateVertexShader(const DWORD *code, IDirect3DVertexShader9 **shader)
{
	*shader = nullptr;
	if (code == nullptr || (code[0] >> 16) != 0xfffe)
	{
		return D3DERR_INVALIDCALL;
	}
	*shader = new R3DVertexShader12(this, code);
	return D3D_OK;
}

HRESULT Calls::CreatePixelShader(const DWORD *code, IDirect3DPixelShader9 **shader)
{
	*shader = nullptr;
	if (code == nullptr || (code[0] >> 16) != 0xffff)
	{
		return D3DERR_INVALIDCALL;
	}
	*shader = new R3DPixelShader12(this, code);
	return D3D_OK;
}

// ---- the card's clock

namespace
{
	// Ronin @feature 28/12/2026 DX12: the times the card writes, read back from memory it copies them to
	struct Clock
	{
		enum { MARKS = 4096 };
		ID3D12QueryHeap		*heap;
		ID3D12Resource		*copy;
		const UINT64		*times;
		unsigned			start;			// R3DDevice12::starts() it was made for
		std::vector<bool>	taken;
	} Marks;

	void dropClock()
	{
		if (Marks.copy != nullptr)
		{
			Marks.copy->Release();
		}
		if (Marks.heap != nullptr)
		{
			Marks.heap->Release();
		}
		Marks.copy = nullptr;
		Marks.heap = nullptr;
		Marks.times = nullptr;
	}

	bool startClock()
	{
		if (Marks.heap != nullptr && Marks.start == R3DDevice12::starts())
		{
			return Marks.times != nullptr;
		}
		dropClock();
		Marks.start = R3DDevice12::starts();
		D3D12_QUERY_HEAP_DESC desc = {};
		desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		desc.Count = Clock::MARKS;
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_READBACK;
		D3D12_RESOURCE_DESC buffer = {};
		buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		buffer.Width = Clock::MARKS * sizeof(UINT64);
		buffer.Height = 1;
		buffer.DepthOrArraySize = 1;
		buffer.MipLevels = 1;
		buffer.SampleDesc.Count = 1;
		buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		void *times = nullptr;
		if (R3DDevice12::went(R3DDevice12::device()->CreateQueryHeap(&desc, IID_PPV_ARGS(&Marks.heap)), "the clock's heap")
			&& R3DDevice12::went(R3DDevice12::device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
				IID_PPV_ARGS(&Marks.copy)), "the clock's memory")
			&& R3DDevice12::went(Marks.copy->Map(0, nullptr, &times), "the clock's Map"))
		{
			Marks.times = static_cast<const UINT64 *>(times);
		}
		return Marks.times != nullptr;
	}

	class R3DQuery12 final : public IDirect3DQuery9
	{
	public:
		R3DQuery12(IDirect3DDevice9 *device, D3DQUERYTYPE type, UINT slot) : References(1), Device(device), Type(type), Slot(slot), Work(0), Start(0) {}

		STDMETHOD(QueryInterface)(REFIID id, void **object) override
		{
			*object = id == __uuidof(IUnknown) || id == __uuidof(IDirect3DQuery9) ? this : nullptr;
			if (*object != nullptr)
			{
				AddRef();
			}
			return *object != nullptr ? S_OK : E_NOINTERFACE;
		}
		STDMETHOD_(ULONG, AddRef)() override { return static_cast<ULONG>(::InterlockedIncrement(&References)); }
		STDMETHOD_(ULONG, Release)() override
		{
			const LONG left = ::InterlockedDecrement(&References);
			if (left == 0)
			{
				if (Type == D3DQUERYTYPE_TIMESTAMP)
				{
					Marks.taken[Slot] = false;
				}
				delete this;
			}
			return static_cast<ULONG>(left);
		}
		STDMETHOD(GetDevice)(IDirect3DDevice9 **device) override
		{
			Device->AddRef();
			*device = Device;
			return D3D_OK;
		}
		STDMETHOD_(D3DQUERYTYPE, GetType)() override { return Type; }
		STDMETHOD_(DWORD, GetDataSize)() override { return Type == D3DQUERYTYPE_TIMESTAMPDISJOINT ? sizeof(BOOL) : sizeof(UINT64); }
		STDMETHOD(Issue)(DWORD flags) override
		{
			if (flags != D3DISSUE_END || Type != D3DQUERYTYPE_TIMESTAMP || !R3DDevice12::running() || !startClock())
			{
				return D3D_OK;
			}
			R3DDevice12::step(R3DDevice12::STEP_TIME, Slot);
			R3DDevice12::list()->EndQuery(Marks.heap, D3D12_QUERY_TYPE_TIMESTAMP, Slot);
			R3DDevice12::list()->ResolveQueryData(Marks.heap, D3D12_QUERY_TYPE_TIMESTAMP, Slot, 1, Marks.copy, Slot * sizeof(UINT64));
			Work = R3DDevice12::recording();
			Start = R3DDevice12::starts();
			return D3D_OK;
		}
		STDMETHOD(GetData)(void *data, DWORD size, DWORD) override
		{
			if (Type == D3DQUERYTYPE_TIMESTAMP && Start == R3DDevice12::starts() && !R3DDevice12::finished(Work))
			{
				return S_FALSE;
			}
			const UINT64 time = Type == D3DQUERYTYPE_TIMESTAMPFREQ ? R3DDevice12::timerFrequency()
				: Type == D3DQUERYTYPE_TIMESTAMP && Work != 0 && Start == R3DDevice12::starts() && Marks.start == Start && Marks.times != nullptr ? Marks.times[Slot] : 0;
			if (data != nullptr)
			{
				memcpy(data, &time, std::min<size_t>(size, GetDataSize()));		// TIMESTAMPDISJOINT: 0, the clock never changes its pace here
			}
			return S_OK;
		}
	private:
		~R3DQuery12() {}
		LONG				References;
		IDirect3DDevice9	*Device;
		D3DQUERYTYPE		Type;
		UINT				Slot;
		unsigned long long	Work;
		unsigned			Start;
	};
}

HRESULT Calls::CreateQuery(D3DQUERYTYPE type, IDirect3DQuery9 **query)
{
	if (type != D3DQUERYTYPE_TIMESTAMP && type != D3DQUERYTYPE_TIMESTAMPDISJOINT && type != D3DQUERYTYPE_TIMESTAMPFREQ)
	{
		return D3DERR_NOTAVAILABLE;
	}
	if (query == nullptr)
	{
		return D3D_OK;		// only asked
	}
	*query = nullptr;
	UINT slot = 0;
	if (type == D3DQUERYTYPE_TIMESTAMP)
	{
		Marks.taken.resize(Clock::MARKS);
		while (slot < Clock::MARKS && Marks.taken[slot])
		{
			++slot;
		}
		if (slot == Clock::MARKS)
		{
			return D3DERR_NOTAVAILABLE;
		}
		Marks.taken[slot] = true;
	}
	*query = new R3DQuery12(this, type, slot);
	return D3D_OK;
}

// ---- copies

HRESULT Calls::UpdateSurface(IDirect3DSurface9 *source, const RECT *rect, IDirect3DSurface9 *target, const POINT *point)
{
	R3DSurface12 *from = static_cast<R3DSurface12 *>(source), *to = static_cast<R3DSurface12 *>(target);
	if (from == nullptr || to == nullptr || from->image()->memory == nullptr || from->image()->gameFormat != to->image()->gameFormat)
	{
		return D3DERR_INVALIDCALL;
	}
	const RECT area = rect != nullptr ? *rect : sizeOf(from);
	const LONG x = point != nullptr ? point->x : 0, y = point != nullptr ? point->y : 0;
	const RECT place = { x, y, x + area.right - area.left, y + area.bottom - area.top };
	const Format &format = *from->image()->format;
	const UINT pitch = levelPitch(from->image(), from->level());
	const UINT cell = format.blocks ? 4 : 1;
	const unsigned char *pixels = from->image()->memory + levelOffset(from->image(), from->face(), from->level())
		+ static_cast<size_t>(area.top / cell) * pitch + static_cast<size_t>(area.left / cell) * format.bytes;
	++Count.copies;
	return copyToCard(to->image(), to->face(), to->level(), &place, pixels, pitch) || !R3DDevice12::running() ? D3D_OK : D3DERR_INVALIDCALL;
}

// Ronin @feature 28/12/2026 DX12: the part of the memory texture that changed goes to the card. The levels are matched by size: the target may lack the largest.
HRESULT Calls::UpdateTexture(IDirect3DBaseTexture9 *source, IDirect3DBaseTexture9 *target)
{
	Image *from = R3DImageOf12(source), *to = R3DImageOf12(target);
	if (from == nullptr || to == nullptr || from->memory == nullptr || from->format->resource != to->format->resource || from->faces != to->faces || from->levels < to->levels)
	{
		return D3DERR_INVALIDCALL;
	}
	const UINT skip = from->levels - to->levels;
	if (levelWidth(from, skip) != to->width || levelHeight(from, skip) != to->height)
	{
		return D3DERR_INVALIDCALL;
	}
	if (from->dirty.left >= from->dirty.right || from->dirty.top >= from->dirty.bottom || !R3DDevice12::running())
	{
		return D3D_OK;
	}
	const Format &format = *from->format;
	const UINT cell = format.blocks ? 4 : 1;
	for (UINT face = 0; face < to->faces; ++face)
	{
		for (UINT level = 0; level < to->levels; ++level)
		{
			const UINT own = level + skip;
			const LONG width = levelWidth(from, own), height = levelHeight(from, own);
			const LONG round = (1 << own) - 1;
			RECT area = { from->dirty.left >> own, from->dirty.top >> own, (from->dirty.right + round) >> own, (from->dirty.bottom + round) >> own };
			area.left = std::min<LONG>(area.left, width - 1) / cell * cell;
			area.top = std::min<LONG>(area.top, height - 1) / cell * cell;
			area.right = std::clamp<LONG>(area.right, area.left + 1, width);
			area.bottom = std::clamp<LONG>(area.bottom, area.top + 1, height);
			const UINT pitch = levelPitch(from, own);
			const size_t offset = static_cast<size_t>(area.top / cell) * pitch + static_cast<size_t>(area.left / cell) * format.bytes;
			copyToCard(to, face, level, &area, from->memory + levelOffset(from, face, own) + offset, pitch);
			if (to->memory != nullptr)
			{
				memcpy(to->memory + levelOffset(to, face, level), from->memory + levelOffset(from, face, own), static_cast<size_t>(pitch) * levelRows(from, own));
			}
		}
	}
	from->dirty = {};
	++Count.copies;
	return D3D_OK;
}

HRESULT Calls::GetRenderTargetData(IDirect3DSurface9 *source, IDirect3DSurface9 *target)
{
	R3DSurface12 *from = static_cast<R3DSurface12 *>(source), *to = static_cast<R3DSurface12 *>(target);
	if (from == nullptr || to == nullptr || to->image()->memory == nullptr || from->image()->format->resource != to->image()->format->resource)
	{
		return D3DERR_INVALIDCALL;
	}
	const RECT a = sizeOf(from), b = sizeOf(to);
	if (a.right != b.right || a.bottom != b.bottom)
	{
		return D3DERR_INVALIDCALL;
	}
	const bool done = readFromCard(from->image(), from->face(), from->level(), to->image()->memory + levelOffset(to->image(), to->face(), to->level()),
		levelPitch(to->image(), to->level()));
	return done ? D3D_OK : R3DDevice12::running() ? D3DERR_INVALIDCALL : D3DERR_DEVICELOST;
}

// Ronin @feature 28/12/2026 DX12: the whole screen as Windows shows it
HRESULT Calls::GetFrontBufferData(UINT, IDirect3DSurface9 *target)
{
	R3DSurface12 *to = static_cast<R3DSurface12 *>(target);
	if (to == nullptr || to->image()->memory == nullptr || to->image()->format->bytes != 4)
	{
		return D3DERR_INVALIDCALL;
	}
	MONITORINFO monitor = {};
	monitor.cbSize = sizeof(monitor);
	::GetMonitorInfoA(::MonitorFromWindow(Window, MONITOR_DEFAULTTOPRIMARY), &monitor);
	const int width = static_cast<int>(to->image()->width), height = static_cast<int>(to->image()->height);
	BITMAPINFO info = {};
	info.bmiHeader.biSize = sizeof(info.bmiHeader);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	HDC screen = ::GetDC(nullptr);
	HDC memory = ::CreateCompatibleDC(screen);
	void *bits = nullptr;
	HBITMAP bitmap = ::CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
	bool done = false;
	if (bitmap != nullptr)
	{
		HGDIOBJ old = ::SelectObject(memory, bitmap);
		done = ::BitBlt(memory, 0, 0, width, height, screen, monitor.rcMonitor.left, monitor.rcMonitor.top, SRCCOPY) != FALSE;
		::GdiFlush();
		const DWORD *from = static_cast<const DWORD *>(bits);
		DWORD *pixels = reinterpret_cast<DWORD *>(to->image()->memory);
		for (size_t i = 0; done && i < static_cast<size_t>(width) * height; ++i)
		{
			pixels[i] = from[i] | 0xff000000u;
		}
		::SelectObject(memory, old);
		::DeleteObject(bitmap);
	}
	::DeleteDC(memory);
	::ReleaseDC(nullptr, screen);
	return done ? D3D_OK : D3DERR_INVALIDCALL;
}

// A multisampled image into a plain one of its size.
bool Calls::resolve(Image *source, Image *target)
{
	if (source->resource == nullptr || target->resource == nullptr || source->width != target->width || source->height != target->height)
	{
		return false;
	}
	use(source, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
	use(target, D3D12_RESOURCE_STATE_RESOLVE_DEST);
	R3DDevice12::step(R3DDevice12::STEP_COPY, source->width, source->height, source->samples, target->format->view);
	R3DDevice12::list()->ResolveSubresource(target->resource, 0, source->resource, 0, target->format->view);
	return true;
}

bool Calls::drawCopy(Image *source, UINT level, const RECT &from, R3DSurface12 *target, const RECT &to, bool smooth)
{
	Image *image = target->image();
	ID3D12PipelineState *state = source != image ? copyState(image->format->target) : nullptr;
	if (state == nullptr || source->view == NO_SLOT || image->format->depth || image->samples > 1 || (image->usage & D3DUSAGE_RENDERTARGET) == 0 || target->target() == NO_SLOT)
	{
		return false;
	}
	use(source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	use(image, D3D12_RESOURCE_STATE_RENDER_TARGET);
	ID3D12GraphicsCommandList *list = R3DDevice12::list();
	const float width = static_cast<float>(levelWidth(source, level)), height = static_cast<float>(levelHeight(source, level));
	const float constants[6] = { (from.right - from.left) / width, (from.bottom - from.top) / height, from.left / width, from.top / height,
		static_cast<float>(level), smooth ? 1.0f : 0.0f };
	const D3D12_CPU_DESCRIPTOR_HANDLE handle = targetOf(target->target());
	const D3D12_VIEWPORT view = { static_cast<float>(to.left), static_cast<float>(to.top), static_cast<float>(to.right - to.left), static_cast<float>(to.bottom - to.top), 0.0f, 1.0f };
	ID3D12DescriptorHeap *heap = viewHeap();
	list->OMSetRenderTargets(1, &handle, FALSE, nullptr);
	list->RSSetViewports(1, &view);
	list->RSSetScissorRects(1, &to);
	list->SetDescriptorHeaps(1, &heap);
	list->SetGraphicsRootSignature(Copy.root);
	list->SetPipelineState(state);
	list->SetGraphicsRoot32BitConstants(0, _countof(constants), constants, 0);
	list->SetGraphicsRootDescriptorTable(1, viewOf(source->view));
	list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	R3DDevice12::step(R3DDevice12::STEP_PASS);
	list->DrawInstanced(3, 1, 0, 0);
	R3DDevice12::touched();			// a draw binds all of its own again
	return true;
}

HRESULT Calls::StretchRect(IDirect3DSurface9 *source, const RECT *from, IDirect3DSurface9 *target, const RECT *to, D3DTEXTUREFILTERTYPE filter)
{
	R3DSurface12 *a = static_cast<R3DSurface12 *>(source), *b = static_cast<R3DSurface12 *>(target);
	if (a == nullptr || b == nullptr || a->image() == b->image())
	{
		return D3DERR_INVALIDCALL;
	}
	if (!R3DDevice12::running())
	{
		return D3D_OK;
	}
	Image *image = a->image();
	if (image->resource == nullptr || b->image()->resource == nullptr)
	{
		return D3DERR_INVALIDCALL;
	}
	++Count.copies;
	const RECT allA = sizeOf(a), allB = sizeOf(b);
	const RECT areaA = from != nullptr ? *from : allA, areaB = to != nullptr ? *to : allB;
	const bool sameSize = areaA.right - areaA.left == areaB.right - areaB.left && areaA.bottom - areaA.top == areaB.bottom - areaB.top;
	const bool sameFormat = image->format->resource == b->image()->format->resource;
	Image *plain = nullptr;
	if (image->samples > 1)
	{
		if (image->samples == b->image()->samples && sameFormat && ::EqualRect(&areaA, &allA) && ::EqualRect(&areaB, &allB) && sameSize)
		{
			use(image, D3D12_RESOURCE_STATE_COPY_SOURCE);
			use(b->image(), D3D12_RESOURCE_STATE_COPY_DEST);
			R3DDevice12::step(R3DDevice12::STEP_COPY, image->width, image->height, image->samples, image->format->resource);
			R3DDevice12::list()->CopyResource(b->image()->resource, image->resource);
			return D3D_OK;
		}
		if (sameFormat && !image->format->depth && ::EqualRect(&areaA, &allA) && ::EqualRect(&areaB, &allB) && sameSize && b->image()->levels == 1 && b->image()->faces == 1)
		{
			return resolve(image, b->image()) ? D3D_OK : D3DERR_INVALIDCALL;
		}
		plain = image->format->depth ? nullptr : makeImage(image->gameFormat, image->width, image->height, 1, 1, 1, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT);
		if (plain == nullptr || !resolve(image, plain))
		{
			freeImage(plain);
			return D3DERR_INVALIDCALL;
		}
		image = plain;
	}
	bool done = false;
	if (sameSize && sameFormat && b->image()->samples == 1)
	{
		use(image, D3D12_RESOURCE_STATE_COPY_SOURCE);
		use(b->image(), D3D12_RESOURCE_STATE_COPY_DEST);
		D3D12_TEXTURE_COPY_LOCATION in = {}, out = {};
		in.pResource = image->resource;
		in.SubresourceIndex = plain != nullptr ? 0 : a->level() + a->face() * image->levels;
		out.pResource = b->image()->resource;
		out.SubresourceIndex = b->level() + b->face() * b->image()->levels;
		const D3D12_BOX box = { static_cast<UINT>(areaA.left), static_cast<UINT>(areaA.top), 0, static_cast<UINT>(areaA.right), static_cast<UINT>(areaA.bottom), 1 };
		const bool whole = ::EqualRect(&areaA, &allA) != FALSE;		// a depth buffer goes as a whole
		R3DDevice12::step(R3DDevice12::STEP_COPY, image->width, image->height, 1, image->format->resource);
		R3DDevice12::list()->CopyTextureRegion(&out, areaB.left, areaB.top, 0, &in, whole ? nullptr : &box);
		done = true;
	}
	else if (image->faces == 1)
	{
		done = drawCopy(image, plain != nullptr ? 0 : a->level(), areaA, b, areaB, filter == D3DTEXF_LINEAR);
	}
	freeImage(plain);
	if (!done)
	{
		R3DDevice12::say("[RENDER] d3d12: no such copy: format %u to %u, %ldx%ld to %ldx%ld", static_cast<unsigned>(a->image()->gameFormat), static_cast<unsigned>(b->image()->gameFormat),
			areaA.right - areaA.left, areaA.bottom - areaA.top, areaB.right - areaB.left, areaB.bottom - areaB.top);
	}
	return done ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT Calls::ColorFill(IDirect3DSurface9 *surface, const RECT *rect, D3DCOLOR color)
{
	R3DSurface12 *to = static_cast<R3DSurface12 *>(surface);
	if (to == nullptr)
	{
		return D3DERR_INVALIDCALL;
	}
	if (!R3DDevice12::running())
	{
		return D3D_OK;
	}
	const unsigned slot = (to->image()->usage & D3DUSAGE_RENDERTARGET) != 0 ? to->target() : NO_SLOT;
	if (slot == NO_SLOT)
	{
		return D3DERR_INVALIDCALL;
	}
	use(to->image(), D3D12_RESOURCE_STATE_RENDER_TARGET);
	const float rgba[4] = { ((color >> 16) & 0xff) / 255.0f, ((color >> 8) & 0xff) / 255.0f, (color & 0xff) / 255.0f, noAlpha(to->image()->gameFormat) ? 1.0f : (color >> 24) / 255.0f };
	R3DDevice12::step(R3DDevice12::STEP_CLEAR, to->image()->width, to->image()->height);
	R3DDevice12::list()->ClearRenderTargetView(targetOf(slot), rgba, rect != nullptr ? 1 : 0, rect);
	return D3D_OK;
}

// ---- the frame and its targets

HRESULT Calls::SetRenderTarget(DWORD index, IDirect3DSurface9 *surface)
{
	if (index >= R3DState12::TARGETS || (index == 0 && surface == nullptr))
	{
		return D3DERR_INVALIDCALL;
	}
	hold(State.target[index], static_cast<R3DSurface12 *>(surface));
	if (index == 0)
	{
		State.scissor = sizeOf(State.target[0]);
		const D3DVIEWPORT9 all = { 0, 0, static_cast<DWORD>(State.scissor.right), static_cast<DWORD>(State.scissor.bottom), 0.0f, 1.0f };
		State.viewport = all;
	}
	return D3D_OK;
}

HRESULT Calls::GetRenderTarget(DWORD index, IDirect3DSurface9 **surface)
{
	*surface = index < R3DState12::TARGETS ? State.target[index] : nullptr;
	if (*surface == nullptr)
	{
		return index < R3DState12::TARGETS ? D3DERR_NOTFOUND : D3DERR_INVALIDCALL;
	}
	(*surface)->AddRef();
	return D3D_OK;
}

HRESULT Calls::GetDepthStencilSurface(IDirect3DSurface9 **surface)
{
	*surface = State.depth;
	if (State.depth == nullptr)
	{
		return D3DERR_NOTFOUND;
	}
	State.depth->AddRef();
	return D3D_OK;
}

// Ronin @feature 28/12/2026 DX12: within the viewport, and the scissor when it is on, as Direct3D 9 clears; all bound targets
HRESULT Calls::Clear(DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	if (!R3DDevice12::running())
	{
		return D3D_OK;
	}
	RECT area = { static_cast<LONG>(State.viewport.X), static_cast<LONG>(State.viewport.Y), static_cast<LONG>(State.viewport.X + State.viewport.Width),
		static_cast<LONG>(State.viewport.Y + State.viewport.Height) };
	if (State.render[D3DRS_SCISSORTESTENABLE] != FALSE && !::IntersectRect(&area, &area, &State.scissor))
	{
		return D3D_OK;
	}
	std::vector<RECT> areas;
	for (DWORD i = 0; i < count && rects != nullptr; ++i)
	{
		const RECT one = { rects[i].x1, rects[i].y1, rects[i].x2, rects[i].y2 };
		RECT both;
		if (::IntersectRect(&both, &one, &area))
		{
			areas.push_back(both);
		}
	}
	if (rects == nullptr || count == 0)
	{
		areas.push_back(area);
	}
	if (areas.empty())
	{
		return D3D_OK;
	}
	++Count.clears;
	ID3D12GraphicsCommandList *list = R3DDevice12::list();
	if ((flags & D3DCLEAR_TARGET) != 0)
	{
		for (R3DSurface12 *target : State.target)
		{
			const unsigned slot = target != nullptr ? target->target() : NO_SLOT;
			if (slot != NO_SLOT)
			{
				const float rgba[4] = { ((color >> 16) & 0xff) / 255.0f, ((color >> 8) & 0xff) / 255.0f, (color & 0xff) / 255.0f,
					noAlpha(target->image()->gameFormat) ? 1.0f : (color >> 24) / 255.0f };
				use(target->image(), D3D12_RESOURCE_STATE_RENDER_TARGET);
				R3DDevice12::step(R3DDevice12::STEP_CLEAR, static_cast<unsigned>(areas.size()), 0, slot);
				list->ClearRenderTargetView(targetOf(slot), rgba, static_cast<UINT>(areas.size()), areas.data());
			}
		}
	}
	if ((flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) != 0 && State.depth != nullptr)
	{
		const unsigned slot = State.depth->target();
		const DXGI_FORMAT format = State.depth->image()->format->target;
		D3D12_CLEAR_FLAGS which = static_cast<D3D12_CLEAR_FLAGS>(0);
		which |= (flags & D3DCLEAR_ZBUFFER) != 0 ? D3D12_CLEAR_FLAG_DEPTH : which;
		which |= (flags & D3DCLEAR_STENCIL) != 0 && format == DXGI_FORMAT_D24_UNORM_S8_UINT ? D3D12_CLEAR_FLAG_STENCIL : static_cast<D3D12_CLEAR_FLAGS>(0);
		if (slot != NO_SLOT && which != 0)
		{
			use(State.depth->image(), D3D12_RESOURCE_STATE_DEPTH_WRITE);
			R3DDevice12::step(R3DDevice12::STEP_CLEAR, static_cast<unsigned>(areas.size()), which, slot);
			list->ClearDepthStencilView(depthOf(slot), which, std::clamp(z, 0.0f, 1.0f), static_cast<UINT8>(stencil), static_cast<UINT>(areas.size()), areas.data());
		}
	}
	return D3D_OK;
}

// ---- states

HRESULT Calls::SetTransform(D3DTRANSFORMSTATETYPE which, const D3DMATRIX *matrix)
{
	D3DMATRIX *place = which == D3DTS_VIEW ? &State.view : which == D3DTS_PROJECTION ? &State.projection : which == D3DTS_WORLD ? &State.world
		: which >= D3DTS_TEXTURE0 && which <= D3DTS_TEXTURE7 ? &State.textureMatrix[which - D3DTS_TEXTURE0] : nullptr;
	if (place == nullptr)
	{
		return D3DERR_INVALIDCALL;
	}
	*place = *matrix;
	return D3D_OK;
}

HRESULT Calls::GetTransform(D3DTRANSFORMSTATETYPE which, D3DMATRIX *matrix)
{
	const D3DMATRIX *place = which == D3DTS_VIEW ? &State.view : which == D3DTS_PROJECTION ? &State.projection : which == D3DTS_WORLD ? &State.world
		: which >= D3DTS_TEXTURE0 && which <= D3DTS_TEXTURE7 ? &State.textureMatrix[which - D3DTS_TEXTURE0] : nullptr;
	if (place == nullptr)
	{
		return D3DERR_INVALIDCALL;
	}
	*matrix = *place;
	return D3D_OK;
}

HRESULT Calls::SetLight(DWORD index, const D3DLIGHT9 *light)
{
	if (index >= R3DState12::LIGHTS)
	{
		return D3DERR_INVALIDCALL;
	}
	State.light[index] = *light;
	return D3D_OK;
}

HRESULT Calls::GetLight(DWORD index, D3DLIGHT9 *light)
{
	if (index >= R3DState12::LIGHTS)
	{
		return D3DERR_INVALIDCALL;
	}
	*light = State.light[index];
	return D3D_OK;
}

HRESULT Calls::LightEnable(DWORD index, BOOL on)
{
	if (index >= R3DState12::LIGHTS)
	{
		return on ? D3DERR_INVALIDCALL : D3D_OK;
	}
	State.lightOn[index] = on;
	return D3D_OK;
}

HRESULT Calls::GetLightEnable(DWORD index, BOOL *on)
{
	*on = index < R3DState12::LIGHTS ? State.lightOn[index] : FALSE;
	return D3D_OK;
}

HRESULT Calls::SetClipPlane(DWORD index, const float *plane)
{
	if (index >= R3DState12::CLIP_PLANES)
	{
		return D3DERR_INVALIDCALL;
	}
	memcpy(State.plane[index], plane, sizeof(State.plane[index]));
	return D3D_OK;
}

HRESULT Calls::GetClipPlane(DWORD index, float *plane)
{
	if (index >= R3DState12::CLIP_PLANES)
	{
		return D3DERR_INVALIDCALL;
	}
	memcpy(plane, State.plane[index], sizeof(State.plane[index]));
	return D3D_OK;
}

HRESULT Calls::SetRenderState(D3DRENDERSTATETYPE state, DWORD value)
{
	if (static_cast<unsigned>(state) >= _countof(State.render))
	{
		return D3DERR_INVALIDCALL;
	}
	State.render[state] = value;
	return D3D_OK;
}

HRESULT Calls::GetRenderState(D3DRENDERSTATETYPE state, DWORD *value)
{
	if (static_cast<unsigned>(state) >= _countof(State.render))
	{
		return D3DERR_INVALIDCALL;
	}
	*value = State.render[state];
	return D3D_OK;
}

static DWORD placeOfTexture(DWORD stage)
{
	return stage >= D3DVERTEXTEXTURESAMPLER0 && stage <= D3DVERTEXTEXTURESAMPLER3 ? R3DState12::VERTEX_TEXTURE + stage - D3DVERTEXTEXTURESAMPLER0
		: stage < R3DState12::VERTEX_TEXTURE ? stage : R3DState12::TEXTURES;
}

HRESULT Calls::GetTexture(DWORD stage, IDirect3DBaseTexture9 **texture)
{
	const DWORD place = placeOfTexture(stage);
	*texture = place < R3DState12::TEXTURES ? State.texture[place] : nullptr;
	if (*texture != nullptr)
	{
		(*texture)->AddRef();
	}
	return place < R3DState12::TEXTURES ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT Calls::SetTexture(DWORD stage, IDirect3DBaseTexture9 *texture)
{
	const DWORD place = placeOfTexture(stage);
	if (place >= R3DState12::TEXTURES)
	{
		return D3DERR_INVALIDCALL;
	}
	hold(State.texture[place], texture);
	return D3D_OK;
}

HRESULT Calls::GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD *value)
{
	if (stage >= R3DState12::STAGES || static_cast<unsigned>(type) >= _countof(State.stage[0]))
	{
		return D3DERR_INVALIDCALL;
	}
	*value = State.stage[stage][type];
	return D3D_OK;
}

HRESULT Calls::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
	if (stage >= R3DState12::STAGES || static_cast<unsigned>(type) >= _countof(State.stage[0]))
	{
		return D3DERR_INVALIDCALL;
	}
	State.stage[stage][type] = value;
	return D3D_OK;
}

HRESULT Calls::GetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD *value)
{
	const DWORD place = placeOfTexture(sampler);
	if (place >= R3DState12::TEXTURES || static_cast<unsigned>(type) >= _countof(State.sampler[0]))
	{
		return D3DERR_INVALIDCALL;
	}
	*value = State.sampler[place][type];
	return D3D_OK;
}

HRESULT Calls::SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value)
{
	const DWORD place = placeOfTexture(sampler);
	if (place >= R3DState12::TEXTURES || static_cast<unsigned>(type) >= _countof(State.sampler[0]))
	{
		return D3DERR_INVALIDCALL;
	}
	State.sampler[place][type] = value;
	return D3D_OK;
}

HRESULT Calls::SetVertexDeclaration(IDirect3DVertexDeclaration9 *layout)
{
	hold(State.layout, static_cast<R3DLayout12 *>(layout));
	State.fvf = 0;
	return D3D_OK;
}

HRESULT Calls::GetVertexDeclaration(IDirect3DVertexDeclaration9 **layout)
{
	*layout = State.layout;
	if (State.layout != nullptr)
	{
		State.layout->AddRef();
	}
	return D3D_OK;
}

HRESULT Calls::SetFVF(DWORD fvf)
{
	if (fvf == 0)
	{
		return D3D_OK;
	}
	if (fvf == State.fvf)
	{
		return D3D_OK;
	}
	R3DLayout12 *layout = nullptr;
	for (const NamedLayout &one : Layouts)
	{
		if (one.fvf == fvf)
		{
			layout = one.layout;
		}
	}
	if (layout == nullptr)
	{
		layout = new R3DLayout12(this, elementsOf(fvf).data());
		Layouts.push_back({ fvf, layout });
	}
	hold(State.layout, layout);
	State.fvf = fvf;
	return D3D_OK;
}

HRESULT Calls::GetVertexShader(IDirect3DVertexShader9 **shader)
{
	*shader = State.vertexShader;
	if (State.vertexShader != nullptr)
	{
		State.vertexShader->AddRef();
	}
	return D3D_OK;
}

HRESULT Calls::GetPixelShader(IDirect3DPixelShader9 **shader)
{
	*shader = State.pixelShader;
	if (State.pixelShader != nullptr)
	{
		State.pixelShader->AddRef();
	}
	return D3D_OK;
}

HRESULT Calls::SetVertexShaderConstantF(UINT first, const float *data, UINT count)
{
	if (first + count > R3DState12::VERTEX_CONSTANTS)
	{
		return D3DERR_INVALIDCALL;
	}
	const size_t bytes = count * sizeof(State.vertexConstant[0]);
	if (memcmp(State.vertexConstant[first], data, bytes) != 0)
	{
		memcpy(State.vertexConstant[first], data, bytes);
		++State.vertexSets;
	}
	return D3D_OK;
}

HRESULT Calls::GetVertexShaderConstantF(UINT first, float *data, UINT count)
{
	if (first + count > R3DState12::VERTEX_CONSTANTS)
	{
		return D3DERR_INVALIDCALL;
	}
	memcpy(data, State.vertexConstant[first], count * sizeof(State.vertexConstant[0]));
	return D3D_OK;
}

HRESULT Calls::SetPixelShaderConstantF(UINT first, const float *data, UINT count)
{
	if (first + count > R3DState12::PIXEL_CONSTANTS)
	{
		return D3DERR_INVALIDCALL;
	}
	const size_t bytes = count * sizeof(State.pixelConstant[0]);
	if (memcmp(State.pixelConstant[first], data, bytes) != 0)
	{
		memcpy(State.pixelConstant[first], data, bytes);
		++State.pixelSets;
	}
	return D3D_OK;
}

HRESULT Calls::GetPixelShaderConstantF(UINT first, float *data, UINT count)
{
	if (first + count > R3DState12::PIXEL_CONSTANTS)
	{
		return D3DERR_INVALIDCALL;
	}
	memcpy(data, State.pixelConstant[first], count * sizeof(State.pixelConstant[0]));
	return D3D_OK;
}

HRESULT Calls::SetStreamSource(UINT index, IDirect3DVertexBuffer9 *buffer, UINT offset, UINT stride)
{
	if (index >= R3DState12::STREAMS)
	{
		return D3DERR_INVALIDCALL;
	}
	R3DState12::Stream &stream = State.stream[index];
	hold(stream.buffer, static_cast<R3DVertexBuffer12 *>(buffer));
	stream.offset = offset;
	stream.stride = stride;
	return D3D_OK;
}

HRESULT Calls::GetStreamSource(UINT index, IDirect3DVertexBuffer9 **buffer, UINT *offset, UINT *stride)
{
	if (index >= R3DState12::STREAMS)
	{
		return D3DERR_INVALIDCALL;
	}
	const R3DState12::Stream &stream = State.stream[index];
	*buffer = stream.buffer;
	*offset = stream.offset;
	*stride = stream.stride;
	if (stream.buffer != nullptr)
	{
		stream.buffer->AddRef();
	}
	return D3D_OK;
}

HRESULT Calls::SetStreamSourceFreq(UINT index, UINT setting)
{
	if (index >= R3DState12::STREAMS)
	{
		return D3DERR_INVALIDCALL;
	}
	State.stream[index].frequency = setting;
	return D3D_OK;
}

HRESULT Calls::GetStreamSourceFreq(UINT index, UINT *setting)
{
	if (index >= R3DState12::STREAMS)
	{
		return D3DERR_INVALIDCALL;
	}
	*setting = State.stream[index].frequency;
	return D3D_OK;
}

HRESULT Calls::GetIndices(IDirect3DIndexBuffer9 **buffer)
{
	*buffer = State.indices;
	if (State.indices != nullptr)
	{
		State.indices->AddRef();
	}
	return D3D_OK;
}

// ---- draws

HRESULT Calls::DrawPrimitive(D3DPRIMITIVETYPE type, UINT first, UINT primitives)
{
	R3DDraw12::Call call = {};
	call.type = type;
	call.primitives = primitives;
	call.base = static_cast<INT>(first);
	R3DDraw12::draw(State, call);
	++Count.draws;
	return D3D_OK;
}

HRESULT Calls::DrawIndexedPrimitive(D3DPRIMITIVETYPE type, INT base, UINT, UINT, UINT first, UINT primitives)
{
	R3DDraw12::Call call = {};
	call.type = type;
	call.primitives = primitives;
	call.indexed = true;
	call.base = base;
	call.first = first;
	R3DDraw12::draw(State, call);
	++Count.draws;
	return D3D_OK;
}

HRESULT Calls::DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT primitives, const void *data, UINT stride)
{
	R3DDraw12::Call call = {};
	call.type = type;
	call.primitives = primitives;
	call.vertices = data;
	call.vertexCount = type == D3DPT_TRIANGLELIST ? primitives * 3 : type == D3DPT_LINELIST ? primitives * 2 : type == D3DPT_LINESTRIP ? primitives + 1
		: type == D3DPT_POINTLIST ? primitives : primitives + 2;
	call.stride = stride;
	R3DDraw12::draw(State, call);
	hold(State.stream[0].buffer, static_cast<R3DVertexBuffer12 *>(nullptr));	// as Direct3D 9 leaves it
	State.stream[0].offset = State.stream[0].stride = 0;
	++Count.draws;
	return D3D_OK;
}

HRESULT Calls::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT lowest, UINT vertices, UINT primitives, const void *indices, D3DFORMAT format, const void *data, UINT stride)
{
	R3DDraw12::Call call = {};
	call.type = type;
	call.primitives = primitives;
	call.indexed = true;
	call.vertices = data;
	call.vertexCount = lowest + vertices;
	call.stride = stride;
	call.indices = indices;
	call.indexFormat = format;
	R3DDraw12::draw(State, call);
	hold(State.stream[0].buffer, static_cast<R3DVertexBuffer12 *>(nullptr));
	State.stream[0].offset = State.stream[0].stride = 0;
	hold(State.indices, static_cast<R3DIndexBuffer12 *>(nullptr));
	++Count.draws;
	return D3D_OK;
}

// ----

void R3DCalls12::setLog(void (*log)(const char *text), bool checker)
{
	Log = log;
	Checker = checker;
}

void R3DCalls12::setWatch(void (*frame)(unsigned draws), void (*end)())
{
	WatchFrame = frame;
	WatchEnd = end;
}

HRESULT R3DCalls12::makeDevice(IDirect3D9 *direct3d, UINT adapter, HWND window, DWORD flags, D3DPRESENT_PARAMETERS *present, IDirect3DDevice9 **device)
{
	*device = nullptr;
	if (Only != nullptr)
	{
		return D3DERR_INVALIDCALL;
	}
	Calls *made = new Calls(direct3d, adapter, window, flags);
	if (!made->open(present))
	{
		made->Release();
		return D3DERR_NOTAVAILABLE;
	}
#if defined(_M_IX86)
	// Direct3D 9 leaves the processor at single precision unless told not to; the game was built around that
	if ((flags & D3DCREATE_FPU_PRESERVE) == 0)
	{
		unsigned int control = 0;
		::_controlfp_s(&control, _PC_24, _MCW_PC);
	}
#endif
	*device = made;
	return D3D_OK;
}

const R3DCalls12::Counts &R3DCalls12::counts()
{
	return Count;
}
