/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the pass layer - what our passes ask of the GPU, behind one small interface (docs/PassLayer_Design.md).
*/

// Ronin @feature 23/12/2026 DX9: the pass layer on D3D9. Our passes call these, not the device; a D3D12 or bgfx
// version implements the same calls. Header-only while one pass uses it.
#pragma once

#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WW3D2/dx8wrapper.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include <d3dx9.h>

namespace R3DPass
{
	enum Stage		{ STAGE_VERTEX, STAGE_PIXEL };
	enum Primitive	{ PRIM_TRIANGLE_LIST, PRIM_TRIANGLE_STRIP };
	enum Blend		{ BLEND_ZERO, BLEND_ONE, BLEND_SRC_ALPHA, BLEND_INV_SRC_ALPHA };
	enum Compare	{ CMP_LESS_EQUAL, CMP_LESS, CMP_EQUAL, CMP_GREATER_EQUAL, CMP_ALWAYS };
	enum Cull		{ CULL_NONE, CULL_CW, CULL_CCW };
	enum			{ WRITE_R = 1, WRITE_G = 2, WRITE_B = 4, WRITE_A = 8, WRITE_RGB = 7, WRITE_RGBA = 15 };

	// Ronin @feature 23/12/2026 DX9: a pass's state, set whole. Blend adds, colour and alpha alike; alpha test, fog and
	// stencil stay off in a pass (an alpha test is clip() in its program).
	struct State
	{
		Bool		blend;
		Blend		src;
		Blend		dst;
		Bool		depthTest;
		Bool		depthWrite;
		Compare		depthFunc;
		float		depthBias;
		float		slopeBias;
		Cull		cull;
		UnsignedInt	colorWrite;
	};

	// Ronin @feature 23/12/2026 DX9: a vertex + pixel program and the vertex layout it reads.
	struct Program
	{
		IDirect3DVertexShader9	*vs;
		IDirect3DPixelShader9	*ps;
		DWORD					fvf;
	};

	// Ronin @feature 23/12/2026 DX9: the device states a pass may change: read at begin(), put back at end().
	static const D3DRENDERSTATETYPE PASS_STATES[] = {
		D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_SEPARATEALPHABLENDENABLE,
		D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_CULLMODE, D3DRS_ALPHATESTENABLE, D3DRS_FOGENABLE,
		D3DRS_COLORWRITEENABLE, D3DRS_STENCILENABLE, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS };
	enum { PASS_STATE_COUNT = sizeof(PASS_STATES) / sizeof(PASS_STATES[0]) };

	inline IDirect3DDevice9 *device(void) { return DX8Wrapper::_Get_D3D_Device8(); }

	inline DWORD *savedStates(void)
	{
		static DWORD saved[PASS_STATE_COUNT];
		return saved;
	}

	inline DWORD floatBits(float f) { return *(const DWORD *)&f; }

	inline DWORD blendOf(Blend b)
	{
		switch (b)
		{
			case BLEND_ZERO:			return D3DBLEND_ZERO;
			case BLEND_ONE:				return D3DBLEND_ONE;
			case BLEND_SRC_ALPHA:		return D3DBLEND_SRCALPHA;
			default:					return D3DBLEND_INVSRCALPHA;
		}
	}

	inline DWORD compareOf(Compare c)
	{
		switch (c)
		{
			case CMP_LESS:				return D3DCMP_LESS;
			case CMP_EQUAL:				return D3DCMP_EQUAL;
			case CMP_GREATER_EQUAL:		return D3DCMP_GREATEREQUAL;
			case CMP_ALWAYS:			return D3DCMP_ALWAYS;
			default:					return D3DCMP_LESSEQUAL;
		}
	}

	inline DWORD cullOf(Cull c) { return (c == CULL_CW) ? D3DCULL_CW : ((c == CULL_CCW) ? D3DCULL_CCW : D3DCULL_NONE); }

	// Ronin @feature 23/12/2026 DX9: both shaders, or NULL (nothing created). Files through readShaderFile: loose or a .big.
	inline Program *loadProgram(const char *vsFile, const char *psFile, DWORD fvf)
	{
		IDirect3DDevice9 *dev = device();
		if (dev == NULL)
			return NULL;
		IDirect3DVertexShader9 *vs = NULL;
		IDirect3DPixelShader9 *ps = NULL;
		DWORD *blob = W3DShaderManager::readShaderFile(vsFile);
		if (blob != NULL)
		{
			if (FAILED(dev->CreateVertexShader(blob, &vs)))
				vs = NULL;
			HeapFree(GetProcessHeap(), 0, blob);
		}
		blob = W3DShaderManager::readShaderFile(psFile);
		if (blob != NULL)
		{
			if (FAILED(dev->CreatePixelShader(blob, &ps)))
				ps = NULL;
			HeapFree(GetProcessHeap(), 0, blob);
		}
		if (vs == NULL || ps == NULL)
		{
			if (vs != NULL) vs->Release();
			if (ps != NULL) ps->Release();
			return NULL;
		}
		Program *p = new Program;
		p->vs = vs;
		p->ps = ps;
		p->fvf = fvf;
		return p;
	}

	inline void freeProgram(Program *&p)
	{
		if (p == NULL)
			return;
		p->vs->Release();
		p->ps->Release();
		delete p;
		p = NULL;
	}

	// Ronin @feature 23/12/2026 DX9: TRUE while a second target is bound - a pass inside another one (TAA's masks).
	inline Bool secondTargetBound(void)
	{
		IDirect3DSurface9 *rt1 = NULL;
		if (device() == NULL || FAILED(device()->GetRenderTarget(1, &rt1)) || rt1 == NULL)
			return FALSE;
		rt1->Release();
		return TRUE;
	}

	// Ronin @feature 23/12/2026 DX9: the scene's camera, TAA's jitter in it, as view x projection transposed (shader rows).
	inline void viewProjection(float out[16])
	{
		DX8Wrapper::Apply_Render_State_Changes();	// the wrapper's pending camera reaches the device first
		D3DMATRIX view, proj;
		device()->GetTransform(D3DTS_VIEW, &view);
		device()->GetTransform(D3DTS_PROJECTION, &proj);
		D3DXMATRIX vp;
		D3DXMatrixMultiply(&vp, (const D3DXMATRIX *)&view, (const D3DXMATRIX *)&proj);
		D3DXMatrixTranspose((D3DXMATRIX *)out, &vp);
	}

	// Ronin @feature 23/12/2026 DX9: FALSE without a device. Reads the states it may change from the device, not the
	// wrapper's cache (that holds a sentinel).
	inline Bool begin(void)
	{
		IDirect3DDevice9 *dev = device();
		if (dev == NULL)
			return FALSE;
		DWORD *saved = savedStates();
		for (Int i = 0; i < PASS_STATE_COUNT; ++i)
			dev->GetRenderState(PASS_STATES[i], &saved[i]);
		return TRUE;
	}

	// Ronin @feature 23/12/2026 DX9: the layout first - BindLayoutFVF clears the vertex shader.
	inline void setProgram(const Program *p)
	{
		DX8Wrapper::BindLayoutFVF(p->fvf, "R3DPass");
		device()->SetVertexShader(p->vs);
		device()->SetPixelShader(p->ps);
	}

	// Ronin @feature 23/12/2026 DX9: float4 registers from `reg`; on D3D9 a program's constant block is its register range.
	inline void setConstants(Stage stage, Int reg, const float *data, Int count)
	{
		if (stage == STAGE_VERTEX)
			device()->SetVertexShaderConstantF((UINT)reg, data, (UINT)count);
		else
			device()->SetPixelShaderConstantF((UINT)reg, data, (UINT)count);
	}

	inline void setState(const State &s)
	{
		IDirect3DDevice9 *dev = device();
		dev->SetRenderState(D3DRS_ALPHABLENDENABLE, s.blend ? TRUE : FALSE);
		dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
		dev->SetRenderState(D3DRS_SRCBLEND, blendOf(s.src));
		dev->SetRenderState(D3DRS_DESTBLEND, blendOf(s.dst));
		dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
		dev->SetRenderState(D3DRS_ZENABLE, s.depthTest ? D3DZB_TRUE : D3DZB_FALSE);
		dev->SetRenderState(D3DRS_ZWRITEENABLE, s.depthWrite ? TRUE : FALSE);
		dev->SetRenderState(D3DRS_ZFUNC, compareOf(s.depthFunc));
		dev->SetRenderState(D3DRS_CULLMODE, cullOf(s.cull));
		dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
		dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
		dev->SetRenderState(D3DRS_COLORWRITEENABLE, (DWORD)s.colorWrite);	// WRITE_* = D3DCOLORWRITEENABLE_* bits
		dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
		dev->SetRenderState(D3DRS_DEPTHBIAS, floatBits(s.depthBias));
		dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, floatBits(s.slopeBias));
	}

	// Ronin @feature 23/12/2026 DX9: vertices from memory (D3D9: an UP draw; D3D12 / bgfx: a transient buffer).
	inline void drawUP(Primitive prim, Int primitives, const void *vertices, Int stride)
	{
		device()->DrawPrimitiveUP((prim == PRIM_TRIANGLE_STRIP) ? D3DPT_TRIANGLESTRIP : D3DPT_TRIANGLELIST,
			(UINT)primitives, vertices, (UINT)stride);
	}

	// Ronin @feature 23/12/2026 DX9: the device back to the stock renderer: no programs, its states as they were, and
	// the wrapper's caches dropped (its stream too, after UP draws) so its next draws set their own.
	inline void end(void)
	{
		IDirect3DDevice9 *dev = device();
		dev->SetVertexShader(NULL);
		dev->SetPixelShader(NULL);
		const DWORD *saved = savedStates();
		for (Int i = 0; i < PASS_STATE_COUNT; ++i)
			dev->SetRenderState(PASS_STATES[i], saved[i]);
		DX8Wrapper::Invalidate_Cached_Render_States();
	}
}
