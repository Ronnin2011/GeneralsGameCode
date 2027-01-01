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

// FILE: R3DDraw12.cpp
// Author: Ronin, December 2026

#include "R3DDraw12.h"
#include "R3DDevice12.h"
#include "R3DFixed12.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <unordered_map>

using namespace R3DResource12;

namespace
{
	const unsigned SAMPLERS = 2048;				// the most a shader-visible heap holds
	const unsigned MOST_STAGES = 4;				// of the fixed pipeline; the game uses two
	const unsigned SPARE_STREAM = R3DState12::STREAMS - 1;		// what a vertex lacks comes from here

	// the root signature's places, Root12.hlsli
	enum { ROOT_VERTEX, ROOT_PIXEL, ROOT_AROUND, ROOT_TEXTURE, ROOT_SAMPLER = ROOT_TEXTURE + 20 };

	// ---- Fixed12.hlsl's and Root12.hlsli's constants

	struct Light
	{
		float	diffuse[4], specular[4], ambient[4], position[4], direction[4], fade[4], cone[4];
	};
	struct FixedVertex
	{
		D3DMATRIX	world, worldView, worldViewProjection, normal, texture[8];
		UINT		coordinate[8][4];
		float		diffuse[4], ambient[4], specular[4], emissive[4];
		UINT		source[4], lighting[4], kind[4];
		float		sceneAmbient[4], fog[4], window[4];
		Light		light[8];
	};
	struct Stage
	{
		UINT		color[4], alpha[4], more[4];
		float		constant[4], bump[4], bumpLight[4];
	};
	struct FixedPixel
	{
		UINT		pixel[4];
		float		factor[4], fogColor[4];
		Stage		stage[8];
	};
	struct Around
	{
		UINT		alphaFunc, alphaRef, clipPlanes, unused;
		float		clipPlane[4][4];
	};

	R3DCode12	FixedVertexShader;
	R3DCode12	FixedPixelShader[3];		// 1, 2 or 4 stages

	// Ronin @feature 28/12/2026 DX12: all that a pipeline is made of. Zeroed first, so equal states are equal bytes.
	struct Key
	{
		unsigned long long	vertex, pixel, layout;		// their numbers
		UINT				steps;			// per stream two bits: per vertex, per instance
		BYTE				clip, test, none[2];		// the shaders' second kinds
		BYTE				blend, source, target, operation, sourceAlpha, targetAlpha, operationAlpha, topology;
		BYTE				mask[R3DState12::TARGETS];
		BYTE				depth, depthWrite, depthFunc, stencil;
		BYTE				front[4], back[4];			// fail, depth fail, pass, func
		BYTE				readMask, writeMask, cull, fill;
		INT					bias;
		float				slope;
		DXGI_FORMAT			formats[R3DState12::TARGETS];
		DXGI_FORMAT			depthFormat;
		UINT				samples;
	};
	struct KeyHash
	{
		size_t operator()(const Key &key) const
		{
			const UINT *words = reinterpret_cast<const UINT *>(&key);
			size_t number = 2166136261u;
			for (size_t i = 0; i < sizeof(Key) / sizeof(UINT); ++i)
			{
				number = (number ^ words[i]) * 16777619u;
			}
			return number ^ (number >> 15);
		}
	};
	struct KeyEqual
	{
		bool operator()(const Key &a, const Key &b) const { return memcmp(&a, &b, sizeof(Key)) == 0; }
	};

	struct SamplerKey
	{
		DWORD	value[9];
	};

	typedef std::unordered_map<Key, ID3D12PipelineState *, KeyHash, KeyEqual> PipelineMap;

	ID3D12RootSignature			*Root;
	ID3D12DescriptorHeap		*SamplerHeap;
	UINT						SamplerStep;
	std::vector<SamplerKey>		SamplerKeys;
	PipelineMap					*Pipelines;
	R3DDraw12::Totals			Sums;

	// ---- what the list has bound
	struct Bound
	{
		unsigned				binds;			// R3DDevice12::binds() then
		ID3D12PipelineState		*pipeline;
		UINT					topology;
		unsigned				view[R3DState12::TEXTURES], sampler[R3DState12::TEXTURES];
		unsigned				target[R3DState12::TARGETS], targets, depth;
		D3D12_VERTEX_BUFFER_VIEW	stream[R3DState12::STREAMS];
		D3D12_INDEX_BUFFER_VIEW	indices;
		D3D12_VIEWPORT			viewport;
		RECT					scissor;
		UINT					stencil;
		DWORD					factor;
		enum Constants { NONE, FIXED, SHADER };
		Constants				vertexKind, pixelKind;
		bool					aroundKnown;
		size_t					vertexSize, pixelSize;
		unsigned				vertexSets, pixelSets;		// R3DState12's then
	};
	Bound						Now;
	FixedVertex					LastVertex;
	FixedPixel					LastPixel;
	Around						LastAround;
	D3D12_VERTEX_BUFFER_VIEW	Spare;			// white, then zero

	double milliseconds()
	{
		static double step = 0.0;
		LARGE_INTEGER time;
		if (step == 0.0)
		{
			::QueryPerformanceFrequency(&time);
			step = 1000.0 / static_cast<double>(time.QuadPart);
		}
		::QueryPerformanceCounter(&time);
		return static_cast<double>(time.QuadPart) * step;
	}

	float asFloat(DWORD value)
	{
		float number;
		memcpy(&number, &value, sizeof(number));
		return number;
	}

	void setColor(float (&out)[4], const D3DCOLORVALUE &color)
	{
		out[0] = color.r;
		out[1] = color.g;
		out[2] = color.b;
		out[3] = color.a;
	}

	void setColor(float (&out)[4], D3DCOLOR color)
	{
		out[0] = ((color >> 16) & 0xff) / 255.0f;
		out[1] = ((color >> 8) & 0xff) / 255.0f;
		out[2] = (color & 0xff) / 255.0f;
		out[3] = (color >> 24) / 255.0f;
	}

	D3DMATRIX multiply(const D3DMATRIX &a, const D3DMATRIX &b)
	{
		D3DMATRIX out;
		for (int row = 0; row < 4; ++row)
		{
			for (int column = 0; column < 4; ++column)
			{
				out.m[row][column] = a.m[row][0] * b.m[0][column] + a.m[row][1] * b.m[1][column] + a.m[row][2] * b.m[2][column] + a.m[row][3] * b.m[3][column];
			}
		}
		return out;
	}

	// The inverse transpose of the upper three rows and columns: normals stay square on their surface under any scale.
	D3DMATRIX normalMatrix(const D3DMATRIX &a)
	{
		D3DMATRIX out = {};
		const float (&m)[4][4] = a.m;
		const float c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
		const float size = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
		const float one = size != 0.0f ? 1.0f / size : 0.0f;
		out.m[0][0] = c00 * one;
		out.m[0][1] = c01 * one;
		out.m[0][2] = c02 * one;
		out.m[1][0] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * one;
		out.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * one;
		out.m[1][2] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * one;
		out.m[2][0] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * one;
		out.m[2][1] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * one;
		out.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * one;
		out.m[3][3] = 1.0f;
		return out;
	}

	void turn(float (&out)[4], const D3DVECTOR &v, const D3DMATRIX &m, float w)
	{
		for (int i = 0; i < 3; ++i)
		{
			out[i] = v.x * m.m[0][i] + v.y * m.m[1][i] + v.z * m.m[2][i] + w * m.m[3][i];
		}
	}

	// ---- shaders

	void setFixed(R3DCode12 &shader, unsigned long long number, const unsigned char *plain, size_t plainSize, const unsigned char *second, size_t secondSize)
	{
		shader = R3DCode12();
		shader.code[0] = plain;
		shader.size[0] = plainSize;
		shader.code[1] = second;
		shader.size[1] = secondSize;
		shader.number = number;
		shader.outputs = 1;
	}

	const char *nameOf(BYTE usage)
	{
		static const char *const names[] = { "POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD", "TANGENT", "BINORMAL", "TESSFACTOR", "POSITION",
			"COLOR", "FOG", "DEPTH", "SAMPLE" };		// POSITIONT is a position, too
		return usage < _countof(names) ? names[usage] : "";
	}

	DXGI_FORMAT formatOf(BYTE type)
	{
		static const DXGI_FORMAT formats[] = { DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32B32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT,
			DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UINT, DXGI_FORMAT_R16G16_SINT, DXGI_FORMAT_R16G16B16A16_SINT, DXGI_FORMAT_R8G8B8A8_UNORM,
			DXGI_FORMAT_R16G16_SNORM, DXGI_FORMAT_R16G16B16A16_SNORM, DXGI_FORMAT_R16G16_UNORM, DXGI_FORMAT_R16G16B16A16_UNORM, DXGI_FORMAT_UNKNOWN,
			DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT };
		return type < _countof(formats) ? formats[type] : DXGI_FORMAT_UNKNOWN;
	}

	// ---- pipelines

	ID3D12PipelineState *makePipeline(const Key &key, const R3DCode12 &vertex, const R3DCode12 &pixel, const R3DLayout12 &layout)
	{
		const double begun = milliseconds();
		D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
		std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
		for (const R3DCode12::Input &input : vertex.inputs)
		{
			D3D12_INPUT_ELEMENT_DESC element = {};
			element.SemanticName = input.name;
			element.SemanticIndex = input.index;
			element.InputSlot = SPARE_STREAM;
			element.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
			element.AlignedByteOffset = strcmp(input.name, "COLOR") == 0 && input.index == 0 ? 0 : 16;
			for (const D3DVERTEXELEMENT9 &one : layout.Elements)
			{
				if (one.UsageIndex == input.index && strcmp(nameOf(one.Usage), input.name) == 0 && formatOf(one.Type) != DXGI_FORMAT_UNKNOWN)
				{
					element.InputSlot = one.Stream;
					element.Format = formatOf(one.Type);
					element.AlignedByteOffset = one.Offset;
					const bool each = ((key.steps >> (one.Stream * 2)) & 2) != 0;
					element.InputSlotClass = each ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
					element.InstanceDataStepRate = each ? 1 : 0;
				}
			}
			elements.push_back(element);
		}
		desc.InputLayout = { elements.data(), static_cast<UINT>(elements.size()) };
		desc.pRootSignature = Root;
		desc.VS = { vertex.code[key.clip], vertex.size[key.clip] };
		desc.PS = { pixel.code[key.test], pixel.size[key.test] };
		desc.SampleMask = UINT_MAX;
		desc.SampleDesc.Count = key.samples;
		desc.PrimitiveTopologyType = static_cast<D3D12_PRIMITIVE_TOPOLOGY_TYPE>(key.topology);

		desc.BlendState.IndependentBlendEnable = TRUE;
		for (unsigned i = 0; i < R3DState12::TARGETS; ++i)
		{
			desc.RTVFormats[i] = key.formats[i];
			desc.NumRenderTargets = key.formats[i] != DXGI_FORMAT_UNKNOWN ? i + 1 : desc.NumRenderTargets;
			D3D12_RENDER_TARGET_BLEND_DESC &blend = desc.BlendState.RenderTarget[i];
			blend.RenderTargetWriteMask = key.mask[i];
			blend.BlendEnable = key.blend;
			blend.SrcBlend = static_cast<D3D12_BLEND>(key.source);
			blend.DestBlend = static_cast<D3D12_BLEND>(key.target);
			blend.BlendOp = static_cast<D3D12_BLEND_OP>(key.operation);
			blend.SrcBlendAlpha = static_cast<D3D12_BLEND>(key.sourceAlpha);
			blend.DestBlendAlpha = static_cast<D3D12_BLEND>(key.targetAlpha);
			blend.BlendOpAlpha = static_cast<D3D12_BLEND_OP>(key.operationAlpha);
		}

		desc.RasterizerState.FillMode = static_cast<D3D12_FILL_MODE>(key.fill);
		desc.RasterizerState.CullMode = static_cast<D3D12_CULL_MODE>(key.cull);
		desc.RasterizerState.DepthBias = key.bias;
		desc.RasterizerState.SlopeScaledDepthBias = key.slope;
		desc.RasterizerState.DepthClipEnable = TRUE;
		desc.RasterizerState.MultisampleEnable = key.samples > 1;

		D3D12_DEPTH_STENCIL_DESC &depth = desc.DepthStencilState;
		desc.DSVFormat = key.depthFormat;
		depth.DepthEnable = key.depth;
		depth.DepthWriteMask = key.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
		depth.DepthFunc = static_cast<D3D12_COMPARISON_FUNC>(key.depthFunc);
		depth.StencilEnable = key.stencil;
		depth.StencilReadMask = key.readMask;
		depth.StencilWriteMask = key.writeMask;
		const BYTE (*const faces[2])[4] = { &key.front, &key.back };
		D3D12_DEPTH_STENCILOP_DESC *const places[2] = { &depth.FrontFace, &depth.BackFace };
		for (int i = 0; i < 2; ++i)
		{
			const BYTE (&face)[4] = *faces[i];
			*places[i] = { static_cast<D3D12_STENCIL_OP>(face[0]), static_cast<D3D12_STENCIL_OP>(face[1]), static_cast<D3D12_STENCIL_OP>(face[2]), static_cast<D3D12_COMPARISON_FUNC>(face[3]) };
		}

		ID3D12PipelineState *pipeline = nullptr;
		if (!R3DDevice12::went(R3DDevice12::device()->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline)), "a pipeline"))
		{
			pipeline = nullptr;
		}
		++Sums.pipelines;
		Sums.pipelineTime += milliseconds() - begun;
		return pipeline;
	}

	bool hasStencil(DXGI_FORMAT format)
	{
		return format == DXGI_FORMAT_D24_UNORM_S8_UINT;
	}

	DWORD blendOf(DWORD blend, bool alpha, bool opaque)
	{
		if (opaque && (blend == D3DBLEND_DESTALPHA || blend == D3DBLEND_INVDESTALPHA))
		{
			return blend == D3DBLEND_DESTALPHA ? D3D12_BLEND_ONE : D3D12_BLEND_ZERO;	// a target without alpha has 1 there
		}
		if (alpha && blend >= D3DBLEND_SRCCOLOR && blend <= D3DBLEND_INVDESTCOLOR)
		{
			switch (blend)
			{
				case D3DBLEND_SRCCOLOR: return D3D12_BLEND_SRC_ALPHA;
				case D3DBLEND_INVSRCCOLOR: return D3D12_BLEND_INV_SRC_ALPHA;
				case D3DBLEND_DESTCOLOR: return opaque ? D3D12_BLEND_ONE : D3D12_BLEND_DEST_ALPHA;
				case D3DBLEND_INVDESTCOLOR: return opaque ? D3D12_BLEND_ZERO : D3D12_BLEND_INV_DEST_ALPHA;
			}
		}
		return blend >= D3DBLEND_ZERO && blend <= D3DBLEND_INVBLENDFACTOR ? blend : D3DBLEND_ONE;	// the numbers are the same
	}

	void setKey(Key &key, const R3DState12 &s, const R3DCode12 &vertex, const R3DCode12 &pixel, D3DPRIMITIVETYPE type, bool instanced)
	{
		const DWORD *r = s.render;
		memset(&key, 0, sizeof(key));
		key.vertex = vertex.number;
		key.pixel = pixel.number;
		key.layout = s.layout->Number;
		for (unsigned i = 0; instanced && i < R3DState12::STREAMS; ++i)
		{
			key.steps |= (s.stream[i].frequency & D3DSTREAMSOURCE_INSTANCEDATA) != 0 ? 2u << (i * 2) : 0u;
		}
		key.topology = static_cast<BYTE>(type == D3DPT_POINTLIST ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT : type == D3DPT_LINELIST || type == D3DPT_LINESTRIP ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE
			: D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
		key.samples = 1;
		bool opaque = false;
		static const D3DRENDERSTATETYPE masks[R3DState12::TARGETS] = { D3DRS_COLORWRITEENABLE, D3DRS_COLORWRITEENABLE1, D3DRS_COLORWRITEENABLE2, D3DRS_COLORWRITEENABLE3 };
		for (unsigned i = 0; i < R3DState12::TARGETS; ++i)
		{
			const Image *image = s.target[i] != nullptr ? s.target[i]->image() : nullptr;
			if (image == nullptr)
			{
				continue;
			}
			key.samples = image->samples;
			key.formats[i] = image->format->target;
			key.mask[i] = image->format->target != DXGI_FORMAT_UNKNOWN && (pixel.outputs & (1u << i)) != 0 ? static_cast<BYTE>(r[masks[i]] & 15) : 0;
			opaque = i == 0 ? image->format->mapping != D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING : opaque;
		}
		key.blend = r[D3DRS_ALPHABLENDENABLE] != FALSE;
		key.source = key.sourceAlpha = D3D12_BLEND_ONE;
		key.target = key.targetAlpha = D3D12_BLEND_ZERO;
		key.operation = key.operationAlpha = D3D12_BLEND_OP_ADD;
		if (key.blend)
		{
			DWORD from = r[D3DRS_SRCBLEND], to = r[D3DRS_DESTBLEND];
			to = from == D3DBLEND_BOTHSRCALPHA ? D3DBLEND_INVSRCALPHA : from == D3DBLEND_BOTHINVSRCALPHA ? D3DBLEND_SRCALPHA : to;
			from = from == D3DBLEND_BOTHSRCALPHA ? D3DBLEND_SRCALPHA : from == D3DBLEND_BOTHINVSRCALPHA ? D3DBLEND_INVSRCALPHA : from;
			const bool apart = r[D3DRS_SEPARATEALPHABLENDENABLE] != FALSE;
			key.source = static_cast<BYTE>(blendOf(from, false, opaque));
			key.target = static_cast<BYTE>(blendOf(to, false, opaque));
			key.operation = static_cast<BYTE>(r[D3DRS_BLENDOP]);
			key.sourceAlpha = static_cast<BYTE>(blendOf(apart ? r[D3DRS_SRCBLENDALPHA] : from, true, opaque));
			key.targetAlpha = static_cast<BYTE>(blendOf(apart ? r[D3DRS_DESTBLENDALPHA] : to, true, opaque));
			key.operationAlpha = static_cast<BYTE>(apart ? r[D3DRS_BLENDOPALPHA] : r[D3DRS_BLENDOP]);
			if (key.operation >= D3D12_BLEND_OP_MIN)		// the factors do not count then
			{
				key.source = key.target = D3D12_BLEND_ONE;
			}
			if (key.operationAlpha >= D3D12_BLEND_OP_MIN)
			{
				key.sourceAlpha = key.targetAlpha = D3D12_BLEND_ONE;
			}
		}

		key.depthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
		for (int i = 0; i < 3; ++i)
		{
			key.front[i] = key.back[i] = D3D12_STENCIL_OP_KEEP;
		}
		key.front[3] = key.back[3] = D3D12_COMPARISON_FUNC_ALWAYS;
		if (s.depth != nullptr)
		{
			key.depthFormat = s.depth->image()->format->target;
			key.samples = s.depth->image()->samples;
			key.depth = r[D3DRS_ZENABLE] != D3DZB_FALSE;
			key.depthWrite = key.depth && r[D3DRS_ZWRITEENABLE] != FALSE;
			key.depthFunc = key.depth ? static_cast<BYTE>(r[D3DRS_ZFUNC]) : key.depthFunc;
			if (r[D3DRS_STENCILENABLE] != FALSE && hasStencil(key.depthFormat))
			{
				key.stencil = 1;
				key.readMask = static_cast<BYTE>(r[D3DRS_STENCILMASK]);
				key.writeMask = static_cast<BYTE>(r[D3DRS_STENCILWRITEMASK]);
				key.front[0] = static_cast<BYTE>(r[D3DRS_STENCILFAIL]);
				key.front[1] = static_cast<BYTE>(r[D3DRS_STENCILZFAIL]);
				key.front[2] = static_cast<BYTE>(r[D3DRS_STENCILPASS]);
				key.front[3] = static_cast<BYTE>(r[D3DRS_STENCILFUNC]);
				const bool two = r[D3DRS_TWOSIDEDSTENCILMODE] != FALSE;
				key.back[0] = two ? static_cast<BYTE>(r[D3DRS_CCW_STENCILFAIL]) : key.front[0];
				key.back[1] = two ? static_cast<BYTE>(r[D3DRS_CCW_STENCILZFAIL]) : key.front[1];
				key.back[2] = two ? static_cast<BYTE>(r[D3DRS_CCW_STENCILPASS]) : key.front[2];
				key.back[3] = two ? static_cast<BYTE>(r[D3DRS_CCW_STENCILFUNC]) : key.front[3];
			}
			// Direct3D 9 gives the bias in depth, Direct3D 12 in steps of the buffer
			const float steps = key.depthFormat == DXGI_FORMAT_D16_UNORM ? 65535.0f : 16777215.0f;
			key.bias = static_cast<INT>(std::lround(asFloat(r[D3DRS_DEPTHBIAS]) * steps));
			key.slope = asFloat(r[D3DRS_SLOPESCALEDEPTHBIAS]) + 0.0f;		// no negative zero in the key
		}
		// front faces turn clockwise in both
		key.cull = static_cast<BYTE>(r[D3DRS_CULLMODE] == D3DCULL_CW ? D3D12_CULL_MODE_FRONT : r[D3DRS_CULLMODE] == D3DCULL_CCW ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE);
		key.fill = static_cast<BYTE>(r[D3DRS_FILLMODE] == D3DFILL_WIREFRAME ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID);
	}

	// ---- samplers

	unsigned samplerOf(const DWORD (&s)[14], bool compared)
	{
		SamplerKey key = { { s[D3DSAMP_ADDRESSU], s[D3DSAMP_ADDRESSV], s[D3DSAMP_ADDRESSW], s[D3DSAMP_BORDERCOLOR], s[D3DSAMP_MAGFILTER], s[D3DSAMP_MINFILTER],
			s[D3DSAMP_MIPFILTER], s[D3DSAMP_MIPMAPLODBIAS], s[D3DSAMP_MAXMIPLEVEL] | (s[D3DSAMP_MAXANISOTROPY] << 16) | (compared ? 0x80000000u : 0u) } };
		for (size_t i = SamplerKeys.size(); i-- > 0; )
		{
			if (memcmp(&SamplerKeys[i], &key, sizeof(key)) == 0)
			{
				return static_cast<unsigned>(i);
			}
		}
		if (SamplerKeys.size() == SAMPLERS)
		{
			return 0;
		}
		D3D12_SAMPLER_DESC desc = {};
		const bool sharp = s[D3DSAMP_MINFILTER] == D3DTEXF_ANISOTROPIC || s[D3DSAMP_MAGFILTER] == D3DTEXF_ANISOTROPIC;
		desc.Filter = sharp ? D3D12_FILTER_ANISOTROPIC : D3D12_ENCODE_BASIC_FILTER(s[D3DSAMP_MINFILTER] >= D3DTEXF_LINEAR ? 1 : 0, s[D3DSAMP_MAGFILTER] >= D3DTEXF_LINEAR ? 1 : 0,
			s[D3DSAMP_MIPFILTER] >= D3DTEXF_LINEAR ? 1 : 0, 0);
		if (compared)		// a shadow map: the card compares, then filters the answers
		{
			desc.Filter = s[D3DSAMP_MAGFILTER] >= D3DTEXF_LINEAR ? D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
		}
		D3D12_TEXTURE_ADDRESS_MODE *const modes[3] = { &desc.AddressU, &desc.AddressV, &desc.AddressW };
		for (int i = 0; i < 3; ++i)
		{
			const DWORD mode = key.value[i];
			*modes[i] = static_cast<D3D12_TEXTURE_ADDRESS_MODE>(mode >= D3DTADDRESS_WRAP && mode <= D3DTADDRESS_MIRRORONCE ? mode : D3DTADDRESS_WRAP);	// the numbers are the same
		}
		setColor(desc.BorderColor, static_cast<D3DCOLOR>(s[D3DSAMP_BORDERCOLOR]));
		desc.MipLODBias = std::clamp(asFloat(s[D3DSAMP_MIPMAPLODBIAS]), -15.99f, 15.99f);
		desc.MaxAnisotropy = std::clamp<UINT>(s[D3DSAMP_MAXANISOTROPY], 1, 16);
		desc.ComparisonFunc = compared ? D3D12_COMPARISON_FUNC_LESS_EQUAL : D3D12_COMPARISON_FUNC_NEVER;
		// Without mips Direct3D 9 reads the first level, whatever MAXMIPLEVEL says; a quarter above it, so shrinking still takes the shrinking filter
		desc.MinLOD = s[D3DSAMP_MIPFILTER] == D3DTEXF_NONE ? 0.0f : static_cast<float>(s[D3DSAMP_MAXMIPLEVEL]);
		desc.MaxLOD = s[D3DSAMP_MIPFILTER] == D3DTEXF_NONE ? 0.25f : D3D12_FLOAT32_MAX;
		D3D12_CPU_DESCRIPTOR_HANDLE place = SamplerHeap->GetCPUDescriptorHandleForHeapStart();
		place.ptr += SamplerKeys.size() * SamplerStep;
		R3DDevice12::device()->CreateSampler(&desc, place);
		SamplerKeys.push_back(key);
		++Sums.samplers;
		return static_cast<unsigned>(SamplerKeys.size() - 1);
	}

	// ---- constants

	void setFixedVertex(FixedVertex &v, const R3DState12 &s, unsigned &lights)
	{
		const DWORD *r = s.render;
		memset(&v, 0, offsetof(FixedVertex, light));
		bool colors[2] = { false, false }, screen = false;
		UINT values[8] = {};
		for (const D3DVERTEXELEMENT9 &one : s.layout->Elements)
		{
			screen = screen || one.Usage == D3DDECLUSAGE_POSITIONT;
			if (one.Usage == D3DDECLUSAGE_COLOR && one.UsageIndex < 2)
			{
				colors[one.UsageIndex] = true;
			}
			if (one.Usage == D3DDECLUSAGE_TEXCOORD && one.UsageIndex < 8)
			{
				values[one.UsageIndex] = one.Type <= D3DDECLTYPE_FLOAT4 ? one.Type + 1u : 4u;
			}
		}
		v.world = s.world;
		v.worldView = multiply(s.world, s.view);
		const D3DMATRIX all = multiply(v.worldView, s.projection);
		for (int row = 0; row < 4; ++row)
		{
			for (int column = 0; column < 4; ++column)
			{
				v.worldViewProjection.m[row][column] = all.m[column][row];
			}
		}
		v.normal = normalMatrix(v.worldView);
		for (unsigned i = 0; i < R3DState12::STAGES; ++i)
		{
			const DWORD index = s.stage[i][D3DTSS_TEXCOORDINDEX], flags = screen ? 0 : s.stage[i][D3DTSS_TEXTURETRANSFORMFLAGS];
			v.coordinate[i][0] = index & 7;
			v.coordinate[i][1] = screen ? 0 : index >> 16;
			v.coordinate[i][2] = flags & 7;
			v.coordinate[i][3] = std::max(values[index & 7], 1u);
			if ((flags & 7) != 0)
			{
				v.texture[i] = s.textureMatrix[i];
			}
		}
		setColor(v.diffuse, s.material.Diffuse);
		setColor(v.ambient, s.material.Ambient);
		setColor(v.specular, s.material.Specular);
		setColor(v.emissive, s.material.Emissive);
		v.emissive[3] = s.material.Power;
		static const D3DRENDERSTATETYPE sources[4] = { D3DRS_DIFFUSEMATERIALSOURCE, D3DRS_SPECULARMATERIALSOURCE, D3DRS_AMBIENTMATERIALSOURCE, D3DRS_EMISSIVEMATERIALSOURCE };
		for (int i = 0; i < 4; ++i)
		{
			const DWORD source = r[D3DRS_COLORVERTEX] != FALSE ? r[sources[i]] : D3DMCS_MATERIAL;
			v.source[i] = source != D3DMCS_MATERIAL && source <= D3DMCS_COLOR2 && colors[source - 1] ? source : D3DMCS_MATERIAL;
		}
		lights = 0;
		if (r[D3DRS_LIGHTING] != FALSE && !screen)
		{
			for (unsigned i = 0; i < R3DState12::LIGHTS; ++i)
			{
				if (s.lightOn[i] == FALSE)
				{
					continue;
				}
				const D3DLIGHT9 &from = s.light[i];
				Light &to = v.light[lights++];
				setColor(to.diffuse, from.Diffuse);
				setColor(to.specular, from.Specular);
				setColor(to.ambient, from.Ambient);
				turn(to.position, from.Position, s.view, 1.0f);
				to.position[3] = static_cast<float>(from.Type);
				turn(to.direction, from.Direction, s.view, 0.0f);
				const float size = std::sqrt(to.direction[0] * to.direction[0] + to.direction[1] * to.direction[1] + to.direction[2] * to.direction[2]);
				for (int k = 0; k < 3 && size > 0.0f; ++k)
				{
					to.direction[k] /= size;
				}
				to.direction[3] = from.Range;
				to.fade[0] = from.Attenuation0;
				to.fade[1] = from.Attenuation1;
				to.fade[2] = from.Attenuation2;
				to.fade[3] = from.Falloff;
				to.cone[0] = std::cos(from.Theta * 0.5f);
				to.cone[1] = std::cos(from.Phi * 0.5f);
				to.cone[2] = to.cone[3] = 0.0f;
			}
			v.lighting[0] = 1;
			v.lighting[1] = lights;
			v.lighting[2] = r[D3DRS_NORMALIZENORMALS] != FALSE;
			v.lighting[3] = r[D3DRS_LOCALVIEWER] != FALSE;
		}
		v.kind[0] = screen;
		v.kind[1] = r[D3DRS_SPECULARENABLE] != FALSE;
		if (r[D3DRS_FOGENABLE] != FALSE)
		{
			v.kind[2] = r[D3DRS_FOGTABLEMODE] != D3DFOG_NONE ? r[D3DRS_FOGTABLEMODE] : r[D3DRS_FOGVERTEXMODE];
			v.kind[3] = r[D3DRS_RANGEFOGENABLE] != FALSE;
			v.fog[0] = asFloat(r[D3DRS_FOGSTART]);
			v.fog[1] = asFloat(r[D3DRS_FOGEND]);
			v.fog[2] = asFloat(r[D3DRS_FOGDENSITY]);
		}
		setColor(v.sceneAmbient, static_cast<D3DCOLOR>(r[D3DRS_AMBIENT]));
		const float width = static_cast<float>(std::max<DWORD>(s.viewport.Width, 1)), height = static_cast<float>(std::max<DWORD>(s.viewport.Height, 1));
		v.window[0] = 2.0f / width;
		v.window[1] = -2.0f / height;
		v.window[2] = -1.0f - static_cast<float>(s.viewport.X) * v.window[0];
		v.window[3] = 1.0f - static_cast<float>(s.viewport.Y) * v.window[1];
	}

	// Does the colour of this stage read its texture?
	bool readsTexture(const DWORD *stage)
	{
		const DWORD operation = stage[D3DTSS_COLOROP];
		const bool first = (stage[D3DTSS_COLORARG1] & D3DTA_SELECTMASK) == D3DTA_TEXTURE, second = (stage[D3DTSS_COLORARG2] & D3DTA_SELECTMASK) == D3DTA_TEXTURE;
		switch (operation)
		{
			case D3DTOP_SELECTARG1: return first;
			case D3DTOP_SELECTARG2: return second;
			case D3DTOP_BLENDTEXTUREALPHA:
			case D3DTOP_BLENDTEXTUREALPHAPM:
			case D3DTOP_BUMPENVMAP:
			case D3DTOP_BUMPENVMAPLUMINANCE: return true;
			case D3DTOP_MULTIPLYADD:
			case D3DTOP_LERP: return first || second || (stage[D3DTSS_COLORARG0] & D3DTA_SELECTMASK) == D3DTA_TEXTURE;
		}
		return first || second;
	}

	// A stage whose colour reads a texture that is not there ends the stages, as on the card with Direct3D 9.
	unsigned stagesOf(const R3DState12 &s)
	{
		unsigned stages = 0;
		while (stages < MOST_STAGES && s.stage[stages][D3DTSS_COLOROP] != D3DTOP_DISABLE && (s.texture[stages] != nullptr || !readsTexture(s.stage[stages])))
		{
			++stages;
		}
		return stages;
	}

	void setFixedPixel(FixedPixel &p, const R3DState12 &s, unsigned stages)
	{
		const DWORD *r = s.render;
		memset(&p, 0, offsetof(FixedPixel, stage) + stages * sizeof(Stage));
		p.pixel[0] = stages;
		p.pixel[1] = r[D3DRS_SPECULARENABLE] != FALSE;
		p.pixel[2] = r[D3DRS_FOGENABLE] != FALSE;
		for (unsigned i = 0; i < stages; ++i)
		{
			p.pixel[3] |= s.texture[i] == nullptr ? 1u << i : 0u;
		}
		setColor(p.factor, static_cast<D3DCOLOR>(r[D3DRS_TEXTUREFACTOR]));
		setColor(p.fogColor, static_cast<D3DCOLOR>(r[D3DRS_FOGCOLOR]));
		for (unsigned i = 0; i < stages; ++i)
		{
			const DWORD *from = s.stage[i];
			Stage &to = p.stage[i];
			const UINT color[4] = { from[D3DTSS_COLOROP], from[D3DTSS_COLORARG1], from[D3DTSS_COLORARG2], from[D3DTSS_COLORARG0] };
			const UINT alpha[4] = { from[D3DTSS_ALPHAOP], from[D3DTSS_ALPHAARG1], from[D3DTSS_ALPHAARG2], from[D3DTSS_ALPHAARG0] };
			memcpy(to.color, color, sizeof(color));
			memcpy(to.alpha, alpha, sizeof(alpha));
			const DWORD flags = from[D3DTSS_TEXTURETRANSFORMFLAGS];
			to.more[0] = (from[D3DTSS_RESULTARG] & D3DTA_SELECTMASK) == D3DTA_TEMP;
			to.more[1] = (flags & D3DTTFF_PROJECTED) != 0 ? std::max<UINT>(flags & 7, 3) : 0;
			setColor(to.constant, static_cast<D3DCOLOR>(from[D3DTSS_CONSTANT]));
			to.bump[0] = asFloat(from[D3DTSS_BUMPENVMAT00]);
			to.bump[1] = asFloat(from[D3DTSS_BUMPENVMAT01]);
			to.bump[2] = asFloat(from[D3DTSS_BUMPENVMAT10]);
			to.bump[3] = asFloat(from[D3DTSS_BUMPENVMAT11]);
			to.bumpLight[0] = asFloat(from[D3DTSS_BUMPENVLSCALE]);
			to.bumpLight[1] = asFloat(from[D3DTSS_BUMPENVLOFFSET]);
		}
	}

	bool sendConstants(UINT place, const void *data, size_t size)
	{
		Scratch room;
		if (!scratch((size + 255) & ~static_cast<size_t>(255), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT, room))
		{
			return false;
		}
		memcpy(room.memory, data, size);
		R3DDevice12::list()->SetGraphicsRootConstantBufferView(place, room.address);
		return true;
	}

	// A shader's own constants, up to the last one it reads, when one changed.
	template <size_t COUNT> bool sendShaderConstants(UINT place, const float (&from)[COUNT][4], UINT count, unsigned sets,
		Bound::Constants &kind, size_t &size, unsigned &lastSets)
	{
		const size_t bytes = std::min<size_t>(count, COUNT) * sizeof(from[0]);
		if (bytes == 0 || (kind == Bound::SHADER && size >= bytes && lastSets == sets))
		{
			return true;
		}
		if (!sendConstants(place, from, bytes))
		{
			return false;
		}
		kind = Bound::SHADER;
		size = bytes;
		lastSets = sets;
		return true;
	}

	// ---- binding

	// A fresh list knows nothing of the last one.
	bool bindAll()
	{
		R3DList12 *list = R3DDevice12::list();
		memset(&Now, 0, sizeof(Now));
		Now.binds = R3DDevice12::binds();
		Now.depth = NO_SLOT;
		Now.targets = NO_SLOT;
		Now.scissor.right = -1;
		Now.stencil = ~0u;
		std::fill(std::begin(Now.sampler), std::end(Now.sampler), NO_SLOT);
		std::fill(std::begin(Now.view), std::end(Now.view), 0u);
		ID3D12DescriptorHeap *heaps[2] = { viewHeap(), SamplerHeap };
		list->SetDescriptorHeaps(2, heaps);
		list->SetGraphicsRootSignature(Root);
		for (UINT i = 0; i < R3DState12::TEXTURES; ++i)
		{
			list->SetGraphicsRootDescriptorTable(ROOT_TEXTURE + i, viewOf(0));
			list->SetGraphicsRootDescriptorTable(ROOT_SAMPLER + i, SamplerHeap->GetGPUDescriptorHandleForHeapStart());
		}
		Scratch room;
		if (!scratch(32, 16, room))
		{
			return false;
		}
		static const float spare[8] = { 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
		memcpy(room.memory, spare, sizeof(spare));
		Spare = { room.address, sizeof(spare), 0 };
		list->IASetVertexBuffers(SPARE_STREAM, 1, &Spare);
		return true;
	}

	bool bindTargets(const R3DState12 &s)
	{
		unsigned target[R3DState12::TARGETS] = {}, count = 0;
		for (unsigned i = 0; i < R3DState12::TARGETS; ++i)
		{
			target[i] = NO_SLOT;
			if (s.target[i] != nullptr && s.target[i]->image()->format->target != DXGI_FORMAT_UNKNOWN)
			{
				target[i] = s.target[i]->target();
				if (target[i] == NO_SLOT || count != i)
				{
					return false;		// no image, or a gap before it
				}
				use(s.target[i]->image(), D3D12_RESOURCE_STATE_RENDER_TARGET);
				count = i + 1;
			}
		}
		unsigned depth = NO_SLOT;
		if (s.depth != nullptr)
		{
			depth = s.depth->target();
			if (depth == NO_SLOT)
			{
				return false;
			}
			use(s.depth->image(), D3D12_RESOURCE_STATE_DEPTH_WRITE);
		}
		if (count == Now.targets && depth == Now.depth && memcmp(target, Now.target, sizeof(target)) == 0)
		{
			return true;
		}
		D3D12_CPU_DESCRIPTOR_HANDLE handles[R3DState12::TARGETS] = {}, depthHandle = {};
		for (unsigned i = 0; i < count; ++i)
		{
			handles[i] = targetOf(target[i]);
		}
		if (depth != NO_SLOT)
		{
			depthHandle = depthOf(depth);
		}
		R3DDevice12::list()->OMSetRenderTargets(count, count != 0 ? handles : nullptr, FALSE, depth != NO_SLOT ? &depthHandle : nullptr);
		memcpy(Now.target, target, sizeof(target));
		Now.targets = count;
		Now.depth = depth;
		return true;
	}

	bool bindView(const R3DState12 &s)
	{
		// Direct3D 9 counts pixels by their centres, Direct3D 12 by their corners
		const D3DVIEWPORT9 &from = s.viewport;
		const D3D12_VIEWPORT view = { from.X + 0.5f, from.Y + 0.5f, static_cast<float>(from.Width), static_cast<float>(from.Height), from.MinZ, from.MaxZ };
		if (memcmp(&view, &Now.viewport, sizeof(view)) != 0)
		{
			R3DDevice12::list()->RSSetViewports(1, &view);
			Now.viewport = view;
		}
		RECT area = { static_cast<LONG>(from.X), static_cast<LONG>(from.Y), static_cast<LONG>(from.X + from.Width), static_cast<LONG>(from.Y + from.Height) };
		if (s.render[D3DRS_SCISSORTESTENABLE] != FALSE && !::IntersectRect(&area, &area, &s.scissor))
		{
			return false;
		}
		if (memcmp(&area, &Now.scissor, sizeof(area)) != 0)
		{
			R3DDevice12::list()->RSSetScissorRects(1, &area);
			Now.scissor = area;
		}
		return area.right > area.left && area.bottom > area.top;
	}

	void bindTexture(const R3DState12 &s, unsigned place, bool compared, bool cube)
	{
		Image *image = R3DImageOf12(s.texture[place]);
		unsigned view = compared ? EMPTY_SHADOW : cube ? EMPTY_CUBE : EMPTY_FLAT;
		if (image != nullptr && image->view != NO_SLOT && image->resource != nullptr && (image->faces == 6) == cube && (image->format->depth || !compared))
		{
			bool written = s.depth != nullptr && s.depth->image() == image;
			for (const R3DSurface12 *target : s.target)
			{
				written = written || (target != nullptr && target->image() == image);
			}
			if (!written)
			{
				view = image->view;
				use(image, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			}
			else
			{
				static bool told = false;
				if (!told)
				{
					told = true;
					R3DDevice12::say("[RENDER] d3d12: a draw reads texture %u while it draws into it", place);
				}
			}
		}
		if (view != Now.view[place])
		{
			R3DDevice12::list()->SetGraphicsRootDescriptorTable(ROOT_TEXTURE + place, viewOf(view));
			Now.view[place] = view;
		}
		static struct
		{
			DWORD		state[14];
			bool		compared;
			unsigned	slot;
		} last[R3DState12::TEXTURES];		// a slot stays with its sampler as long as the heap lives, so with Now.sampler known the last answer holds
		if (Now.sampler[place] == NO_SLOT || last[place].compared != compared || memcmp(last[place].state, s.sampler[place], sizeof(last[place].state)) != 0)
		{
			memcpy(last[place].state, s.sampler[place], sizeof(last[place].state));
			last[place].compared = compared;
			last[place].slot = samplerOf(s.sampler[place], compared);
		}
		const unsigned sampler = last[place].slot;
		if (sampler != Now.sampler[place])
		{
			D3D12_GPU_DESCRIPTOR_HANDLE handle = SamplerHeap->GetGPUDescriptorHandleForHeapStart();
			handle.ptr += static_cast<UINT64>(sampler) * SamplerStep;
			R3DDevice12::list()->SetGraphicsRootDescriptorTable(ROOT_SAMPLER + place, handle);
			Now.sampler[place] = sampler;
		}
	}

	bool bindStreams(const R3DState12 &s, const R3DDraw12::Call &call)
	{
		UINT used = 0;
		for (const D3DVERTEXELEMENT9 &one : s.layout->Elements)
		{
			used |= 1u << one.Stream;
		}
		for (UINT i = 0; i < SPARE_STREAM; ++i)
		{
			if ((used & (1u << i)) == 0)
			{
				continue;
			}
			D3D12_VERTEX_BUFFER_VIEW view = {};
			if (call.vertices != nullptr && i == 0)
			{
				Scratch room;
				const size_t bytes = static_cast<size_t>(call.vertexCount) * call.stride;
				if (bytes == 0 || !scratch(bytes, 16, room))
				{
					return false;
				}
				memcpy(room.memory, call.vertices, bytes);
				view = { room.address, static_cast<UINT>(bytes), call.stride };
			}
			else if (s.stream[i].buffer != nullptr)
			{
				R3DResource12::Data *data = s.stream[i].buffer->Data;
				const D3D12_GPU_VIRTUAL_ADDRESS address = useData(data);
				if (address == 0 || s.stream[i].offset >= data->bytes)
				{
					return false;
				}
				view = { address + s.stream[i].offset, data->bytes - s.stream[i].offset, s.stream[i].stride };
			}
			if (memcmp(&view, &Now.stream[i], sizeof(view)) != 0)
			{
				R3DDevice12::list()->IASetVertexBuffers(i, 1, &view);
				Now.stream[i] = view;
			}
		}
		return true;
	}

	bool bindIndices(const R3DState12 &s, const R3DDraw12::Call &call, UINT count)
	{
		D3D12_INDEX_BUFFER_VIEW view = {};
		if (call.indices != nullptr)
		{
			Scratch room;
			const UINT bytes = count * (call.indexFormat == D3DFMT_INDEX32 ? 4 : 2);
			if (!scratch(bytes, 16, room))
			{
				return false;
			}
			memcpy(room.memory, call.indices, bytes);
			view = { room.address, bytes, call.indexFormat == D3DFMT_INDEX32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT };
		}
		else
		{
			const D3D12_GPU_VIRTUAL_ADDRESS address = s.indices != nullptr ? useData(s.indices->Data) : 0;
			if (address == 0)
			{
				return false;
			}
			view = { address, s.indices->Data->bytes, s.indices->IndexFormat == D3DFMT_INDEX32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT };
		}
		if (memcmp(&view, &Now.indices, sizeof(view)) != 0)
		{
			R3DDevice12::list()->IASetIndexBuffer(&view);
			Now.indices = view;
		}
		return true;
	}

	bool bindPipeline(const Key &key, const R3DCode12 &vertex, const R3DCode12 &pixel, const R3DLayout12 &layout)
	{
		static Key last;
		static ID3D12PipelineState *pipeline = nullptr;
		if (Now.pipeline == nullptr || memcmp(&key, &last, sizeof(key)) != 0)
		{
			PipelineMap::iterator found = Pipelines->find(key);
			if (found == Pipelines->end())
			{
				found = Pipelines->emplace(key, makePipeline(key, vertex, pixel, layout)).first;
			}
			last = key;
			pipeline = found->second;
		}
		if (pipeline == nullptr)
		{
			return false;
		}
		if (pipeline != Now.pipeline)
		{
			R3DDevice12::list()->SetPipelineState(pipeline);
			Now.pipeline = pipeline;
		}
		return true;
	}

	UINT cornersOf(D3DPRIMITIVETYPE type, UINT primitives)
	{
		return type == D3DPT_TRIANGLELIST ? primitives * 3 : type == D3DPT_TRIANGLESTRIP || type == D3DPT_TRIANGLEFAN ? primitives + 2 : type == D3DPT_LINELIST ? primitives * 2
			: type == D3DPT_LINESTRIP ? primitives + 1 : primitives;
	}
}

bool R3DDraw12::start()
{
	setFixed(FixedVertexShader, 1, R3DFixed12_vs, sizeof(R3DFixed12_vs), R3DFixed12_vs_clip, sizeof(R3DFixed12_vs_clip));
	setFixed(FixedPixelShader[0], 2, R3DFixed12_ps_1, sizeof(R3DFixed12_ps_1), R3DFixed12_ps_1_test, sizeof(R3DFixed12_ps_1_test));
	setFixed(FixedPixelShader[1], 3, R3DFixed12_ps_2, sizeof(R3DFixed12_ps_2), R3DFixed12_ps_2_test, sizeof(R3DFixed12_ps_2_test));
	setFixed(FixedPixelShader[2], 4, R3DFixed12_ps_4, sizeof(R3DFixed12_ps_4), R3DFixed12_ps_4_test, sizeof(R3DFixed12_ps_4_test));
	FixedVertexShader.readInputs();
	ID3D12Device *device = R3DDevice12::device();
	D3D12_DESCRIPTOR_HEAP_DESC desc = {};
	desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
	desc.NumDescriptors = SAMPLERS;
	desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	if (!R3DDevice12::went(device->CreateRootSignature(0, R3DFixed12_vs, sizeof(R3DFixed12_vs), IID_PPV_ARGS(&Root)), "the draws' root signature")
		|| !R3DDevice12::went(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&SamplerHeap)), "the sampler heap"))
	{
		return false;
	}
	SamplerStep = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
	Pipelines = new PipelineMap();
	memset(&Now, 0, sizeof(Now));
	DWORD plain[14] = {};
	plain[D3DSAMP_ADDRESSU] = plain[D3DSAMP_ADDRESSV] = plain[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
	plain[D3DSAMP_MAXANISOTROPY] = 1;
	samplerOf(plain, false);		// the first: for the places a shader does not read
	return true;
}

const R3DCode12 *R3DDraw12::stockShader(unsigned long long number)
{
	#define GAME12(number, kind) { number, R3DFixed12_game_##kind, sizeof(R3DFixed12_game_##kind), R3DFixed12_game_##kind##_test, sizeof(R3DFixed12_game_##kind##_test) }
	static const struct
	{
		unsigned long long	number;
		const unsigned char	*plain;
		size_t				plainSize;
		const unsigned char	*test;
		size_t				testSize;
	} files[] =
	{
		GAME12(0xe69ba5f59201039bull, 19),		// terrain.pso
		GAME12(0x8ed819c99eb43118ull, 23),		// terrainnoise.pso
		GAME12(0x6a89080721511d2bull, 31),		// terrainnoise2.pso
		GAME12(0xaa7a5f885c0645d8ull, 7),		// roadnoise2.pso
		GAME12(0x79742164967d0d9bull, 3),		// fterrain.pso
		GAME12(0x3f657b6eaf54df46ull, 2),		// fterrain0.pso
		GAME12(0xf91094df3983a048ull, 7),		// fterrainnoise.pso
		GAME12(0xd7750a10681292dbull, 15),		// fterrainnoise2.pso
	};
	#undef GAME12
	static R3DCode12 shader;
	for (const auto &file : files)
	{
		if (file.number == number)
		{
			setFixed(shader, number, file.plain, file.plainSize, file.test, file.testSize);
			shader.stock = true;
			return &shader;
		}
	}
	return nullptr;
}

void R3DDraw12::stop()
{
	if (Pipelines != nullptr)
	{
		for (PipelineMap::value_type &one : *Pipelines)
		{
			if (one.second != nullptr)
			{
				one.second->Release();
			}
		}
		delete Pipelines;
		Pipelines = nullptr;
	}
	if (SamplerHeap != nullptr)
	{
		SamplerHeap->Release();
		SamplerHeap = nullptr;
	}
	if (Root != nullptr)
	{
		Root->Release();
		Root = nullptr;
	}
	std::vector<SamplerKey>().swap(SamplerKeys);
	memset(&Now, 0, sizeof(Now));
	std::vector<R3DCode12::Input>().swap(FixedVertexShader.inputs);
}

void R3DDraw12::draw(R3DState12 &s, const Call &call)
{
	if (!R3DDevice12::running() || Root == nullptr || s.layout == nullptr || call.primitives == 0)
	{
		return;
	}
	const bool stock = s.pixelShader != nullptr && s.pixelShader->Twin.stock, fixed = s.pixelShader == nullptr || stock;
	const unsigned stages = stock ? 4 : stagesOf(s);
	const R3DCode12 &vertex = s.vertexShader != nullptr ? s.vertexShader->Twin : FixedVertexShader;
	const R3DCode12 &pixel = s.pixelShader != nullptr ? s.pixelShader->Twin : FixedPixelShader[stages <= 1 ? 0 : stages == 2 ? 1 : 2];
	if (vertex.code[0] == nullptr || pixel.code[0] == nullptr)
	{
		if (Sums.skipped++ == 0)
		{
			R3DDevice12::say("[RENDER] d3d12: a shader file has no Direct3D 12 code in it (vertex %016llx, pixel %016llx); what it draws is missing",
				s.vertexShader != nullptr ? s.vertexShader->Number : 0ull, s.pixelShader != nullptr ? s.pixelShader->Number : 0ull);
		}
		return;
	}
	if ((Now.binds != R3DDevice12::binds() && !bindAll()) || !bindView(s) || !bindTargets(s))
	{
		return;
	}

	Around around = {};
	const bool test = s.render[D3DRS_ALPHATESTENABLE] != FALSE && s.render[D3DRS_ALPHAFUNC] != D3DCMP_ALWAYS;
	if (test)
	{
		around.alphaFunc = s.render[D3DRS_ALPHAFUNC];
		around.alphaRef = s.render[D3DRS_ALPHAREF] & 0xff;
	}
	for (unsigned i = 0; i < R3DState12::CLIP_PLANES; ++i)
	{
		if ((s.render[D3DRS_CLIPPLANEENABLE] & (1u << i)) != 0 && around.clipPlanes < _countof(around.clipPlane))
		{
			memcpy(around.clipPlane[around.clipPlanes++], s.plane[i], sizeof(around.clipPlane[0]));
		}
	}

	const bool instanced = call.indexed && call.indices == nullptr && (s.stream[0].frequency & D3DSTREAMSOURCE_INDEXEDDATA) != 0;
	Key key;
	setKey(key, s, vertex, pixel, call.type, instanced);
	key.clip = around.clipPlanes != 0 && vertex.code[1] != nullptr;
	key.test = test && pixel.code[1] != nullptr;
	if (!bindPipeline(key, vertex, pixel, *s.layout))
	{
		return;
	}

	if (fixed)
	{
		for (unsigned i = 0; i < stages; ++i)
		{
			bindTexture(s, i, false, false);
		}
		static FixedPixel p;
		setFixedPixel(p, s, stages);
		const size_t size = offsetof(FixedPixel, stage) + stages * sizeof(Stage);
		if (Now.pixelKind != Bound::FIXED || Now.pixelSize != size || memcmp(&p, &LastPixel, size) != 0)
		{
			if (!sendConstants(ROOT_PIXEL, &p, size))
			{
				return;
			}
			memcpy(&LastPixel, &p, size);
			Now.pixelKind = Bound::FIXED;
			Now.pixelSize = size;
		}
	}
	else
	{
		for (unsigned i = 0; (pixel.textures >> i) != 0; ++i)
		{
			if ((pixel.textures & (1u << i)) != 0)
			{
				bindTexture(s, i, (pixel.compared & (1u << i)) != 0, (pixel.cubes & (1u << i)) != 0);
			}
		}
		if (!sendShaderConstants(ROOT_PIXEL, s.pixelConstant, pixel.constants, s.pixelSets, Now.pixelKind, Now.pixelSize, Now.pixelSets))
		{
			return;
		}
	}
	if (s.vertexShader == nullptr)
	{
		unsigned lights = 0;
		static FixedVertex v;
		setFixedVertex(v, s, lights);
		const size_t size = offsetof(FixedVertex, light) + lights * sizeof(Light);
		if (Now.vertexKind != Bound::FIXED || Now.vertexSize != size || memcmp(&v, &LastVertex, size) != 0)
		{
			if (!sendConstants(ROOT_VERTEX, &v, size))
			{
				return;
			}
			memcpy(&LastVertex, &v, size);
			Now.vertexKind = Bound::FIXED;
			Now.vertexSize = size;
		}
	}
	else
	{
		for (unsigned i = 0; i < R3DState12::TEXTURES - R3DState12::VERTEX_TEXTURE; ++i)
		{
			if ((vertex.textures & (1u << i)) != 0)
			{
				bindTexture(s, R3DState12::VERTEX_TEXTURE + i, false, false);
			}
		}
		if (!sendShaderConstants(ROOT_VERTEX, s.vertexConstant, vertex.constants, s.vertexSets, Now.vertexKind, Now.vertexSize, Now.vertexSets))
		{
			return;
		}
	}
	if (!Now.aroundKnown || memcmp(&around, &LastAround, sizeof(around)) != 0)
	{
		if (!sendConstants(ROOT_AROUND, &around, sizeof(around)))
		{
			return;
		}
		LastAround = around;
		Now.aroundKnown = true;
	}

	R3DList12 *list = R3DDevice12::list();
	if (key.stencil && Now.stencil != (s.render[D3DRS_STENCILREF] & 0xff))
	{
		Now.stencil = s.render[D3DRS_STENCILREF] & 0xff;
		list->OMSetStencilRef(Now.stencil);
	}
	if (key.blend && Now.factor != s.render[D3DRS_BLENDFACTOR])
	{
		Now.factor = s.render[D3DRS_BLENDFACTOR];
		float factor[4];
		setColor(factor, static_cast<D3DCOLOR>(Now.factor));
		list->OMSetBlendFactor(factor);
	}
	static const D3D_PRIMITIVE_TOPOLOGY topologies[] = { D3D_PRIMITIVE_TOPOLOGY_UNDEFINED, D3D_PRIMITIVE_TOPOLOGY_POINTLIST, D3D_PRIMITIVE_TOPOLOGY_LINELIST,
		D3D_PRIMITIVE_TOPOLOGY_LINESTRIP, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP };
	if (call.type >= _countof(topologies))
	{
		return;		// a fan: the game draws none
	}
	if (Now.topology != static_cast<UINT>(call.type))
	{
		Now.topology = call.type;
		list->IASetPrimitiveTopology(topologies[call.type]);
	}
	const UINT corners = cornersOf(call.type, call.primitives);
	if (!bindStreams(s, call) || (call.indexed && !bindIndices(s, call, corners)))
	{
		return;
	}
	const UINT instances = instanced ? s.stream[0].frequency & 0x3fffffff : 1;
	const Image *target = s.target[0] != nullptr ? s.target[0]->image() : nullptr;
	R3DDevice12::step(R3DDevice12::STEP_DRAW, corners, instances, call.first, target != nullptr ? target->width : 0, vertex.number, pixel.number);
	if (call.indexed)
	{
		list->DrawIndexedInstanced(corners, instances, call.first, call.base, 0);
	}
	else
	{
		list->DrawInstanced(corners, 1, call.base, 0);
	}
	++Sums.draws;
}

// The input signature in the shader's own code: the "ISGN" part.
void R3DCode12::readInputs()
{
	const unsigned char *bytes = static_cast<const unsigned char *>(code[0]);
	UINT parts;
	memcpy(&parts, bytes + 28, 4);
	for (UINT i = 0; i < parts; ++i)
	{
		UINT at, count;
		memcpy(&at, bytes + 32 + i * 4, 4);
		if (memcmp(bytes + at, "ISGN", 4) != 0)
		{
			continue;
		}
		const unsigned char *part = bytes + at + 8;
		memcpy(&count, part, 4);
		for (UINT k = 0; k < count; ++k)
		{
			UINT element[6];
			memcpy(element, part + 8 + k * 24, sizeof(element));
			Input input = {};
			input.index = element[1];
			strncpy(input.name, reinterpret_cast<const char *>(part + element[0]), sizeof(input.name) - 1);
			if (element[2] == 0)		// not one of the system's own
			{
				inputs.push_back(input);
			}
		}
	}
}

const R3DDraw12::Totals &R3DDraw12::totals()
{
	return Sums;
}
