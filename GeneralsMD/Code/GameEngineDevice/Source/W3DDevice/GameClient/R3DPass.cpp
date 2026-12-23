/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the pass layer on Direct3D 9 (docs/PassLayer_Design.md). See R3DPass.h.
*/

// Ronin @feature 23/12/2026 DX9: the calls our passes made on the device themselves, behind R3DPass.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include <d3dx9.h>

struct R3DPass::Program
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
static DWORD s_savedStates[PASS_STATE_COUNT];

// Ronin @feature 23/12/2026 DX9: a slot's sampler states, saved the first time a pass sets them; the slots it bound.
static const D3DSAMPLERSTATETYPE SAMPLER_STATES[] = {
	D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER };
enum { SAMPLER_STATE_COUNT = sizeof(SAMPLER_STATES) / sizeof(SAMPLER_STATES[0]) };
static DWORD		s_savedSamplers[R3DPass::MAX_SLOTS][SAMPLER_STATE_COUNT];
static UnsignedInt	s_samplerSlots = 0;
static UnsignedInt	s_textureSlots = 0;

static IDirect3DDevice9 *device(void) { return DX8Wrapper::_Get_D3D_Device8(); }

static DWORD floatBits(float f) { return *(const DWORD *)&f; }

static DWORD blendOf(R3DPass::Blend b)
{
	switch (b)
	{
		case R3DPass::BLEND_ZERO:			return D3DBLEND_ZERO;
		case R3DPass::BLEND_ONE:			return D3DBLEND_ONE;
		case R3DPass::BLEND_SRC_ALPHA:		return D3DBLEND_SRCALPHA;
		case R3DPass::BLEND_SRC_COLOR:		return D3DBLEND_SRCCOLOR;
		case R3DPass::BLEND_DEST_COLOR:		return D3DBLEND_DESTCOLOR;
		default:							return D3DBLEND_INVSRCALPHA;
	}
}

static DWORD compareOf(R3DPass::Compare c)
{
	switch (c)
	{
		case R3DPass::CMP_LESS:				return D3DCMP_LESS;
		case R3DPass::CMP_EQUAL:			return D3DCMP_EQUAL;
		case R3DPass::CMP_GREATER_EQUAL:	return D3DCMP_GREATEREQUAL;
		case R3DPass::CMP_ALWAYS:			return D3DCMP_ALWAYS;
		default:							return D3DCMP_LESSEQUAL;
	}
}

static DWORD cullOf(R3DPass::Cull c)
{
	return (c == R3DPass::CULL_CW) ? D3DCULL_CW : ((c == R3DPass::CULL_CCW) ? D3DCULL_CCW : D3DCULL_NONE);
}

static D3DPRIMITIVETYPE primitiveOf(R3DPass::Primitive p)
{
	return (p == R3DPass::PRIM_TRIANGLE_STRIP) ? D3DPT_TRIANGLESTRIP : D3DPT_TRIANGLELIST;
}

R3DPass::Program *R3DPass::loadProgram(const char *vsFile, const char *psFile, UnsignedInt fvf)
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
		if (vs != NULL)
			vs->Release();
		if (ps != NULL)
			ps->Release();
		return NULL;
	}
	Program *p = new Program;
	p->vs = vs;
	p->ps = ps;
	p->fvf = (DWORD)fvf;
	return p;
}

void R3DPass::freeProgram(Program *&program)
{
	if (program == NULL)
		return;
	program->vs->Release();
	program->ps->Release();
	delete program;
	program = NULL;
}

Bool R3DPass::ready(void)
{
	return (device() != NULL) ? TRUE : FALSE;
}

Bool R3DPass::secondTargetBound(void)
{
	IDirect3DSurface9 *rt1 = NULL;
	if (device() == NULL || FAILED(device()->GetRenderTarget(1, &rt1)) || rt1 == NULL)
		return FALSE;
	rt1->Release();
	return TRUE;
}

void R3DPass::viewProjection(float out[16])
{
	DX8Wrapper::Apply_Render_State_Changes();	// the wrapper's pending camera reaches the device first
	D3DMATRIX view, proj;
	device()->GetTransform(D3DTS_VIEW, &view);
	device()->GetTransform(D3DTS_PROJECTION, &proj);
	D3DXMATRIX vp;
	D3DXMatrixMultiply(&vp, (const D3DXMATRIX *)&view, (const D3DXMATRIX *)&proj);
	D3DXMatrixTranspose((D3DXMATRIX *)out, &vp);
}

void R3DPass::worldViewProjection(const Matrix3D &world, float out[16])
{
	DX8Wrapper::Apply_Render_State_Changes();
	D3DMATRIX view, proj;
	device()->GetTransform(D3DTS_VIEW, &view);
	device()->GetTransform(D3DTS_PROJECTION, &proj);
	const D3DMATRIX w = To_D3DMATRIX(Matrix4x4(world));
	D3DXMATRIX wvp;
	D3DXMatrixMultiply(&wvp, (const D3DXMATRIX *)&w, (const D3DXMATRIX *)&view);
	D3DXMatrixMultiply(&wvp, &wvp, (const D3DXMATRIX *)&proj);
	D3DXMatrixTranspose((D3DXMATRIX *)out, &wvp);
}

// Ronin @feature 23/12/2026 DX9: the states from the device, not the wrapper's cache (that holds a sentinel).
Bool R3DPass::begin(void)
{
	IDirect3DDevice9 *dev = device();
	if (dev == NULL)
		return FALSE;
	for (Int i = 0; i < PASS_STATE_COUNT; ++i)
		dev->GetRenderState(PASS_STATES[i], &s_savedStates[i]);
	s_samplerSlots = 0;
	s_textureSlots = 0;
	return TRUE;
}

// Ronin @feature 23/12/2026 DX9: the layout first - BindLayoutFVF clears the vertex shader.
void R3DPass::setProgram(const Program *program)
{
	DX8Wrapper::BindLayoutFVF(program->fvf, "R3DPass");
	device()->SetVertexShader(program->vs);
	device()->SetPixelShader(program->ps);
}

void R3DPass::setConstants(Stage stage, Int reg, const float *data, Int count)
{
	if (stage == STAGE_VERTEX)
		device()->SetVertexShaderConstantF((UINT)reg, data, (UINT)count);
	else
		device()->SetPixelShaderConstantF((UINT)reg, data, (UINT)count);
}

void R3DPass::setState(const State &s)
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

void R3DPass::setSampler(Int slot, const Sampler &s)
{
	if (slot < 0 || slot >= MAX_SLOTS)
		return;
	IDirect3DDevice9 *dev = device();
	const UnsignedInt bit = 1u << slot;
	if ((s_samplerSlots & bit) == 0)
	{
		for (Int i = 0; i < SAMPLER_STATE_COUNT; ++i)
			dev->GetSamplerState((DWORD)slot, SAMPLER_STATES[i], &s_savedSamplers[slot][i]);
		s_samplerSlots |= bit;
	}
	const DWORD address = (s.address == ADDRESS_CLAMP) ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP;
	dev->SetSamplerState((DWORD)slot, D3DSAMP_ADDRESSU, address);
	dev->SetSamplerState((DWORD)slot, D3DSAMP_ADDRESSV, address);
	dev->SetSamplerState((DWORD)slot, D3DSAMP_MINFILTER, (s.minFilter == FILTER_POINT) ? D3DTEXF_POINT : D3DTEXF_LINEAR);
	dev->SetSamplerState((DWORD)slot, D3DSAMP_MAGFILTER, (s.magFilter == FILTER_POINT) ? D3DTEXF_POINT : D3DTEXF_LINEAR);
	dev->SetSamplerState((DWORD)slot, D3DSAMP_MIPFILTER,
		(s.mip == MIP_LINEAR) ? D3DTEXF_LINEAR : ((s.mip == MIP_POINT) ? D3DTEXF_POINT : D3DTEXF_NONE));
}

void R3DPass::setTexture(Int slot, IDirect3DBaseTexture9 *texture)
{
	if (slot < 0 || slot >= MAX_SLOTS)
		return;
	device()->SetTexture((DWORD)slot, texture);
	s_textureSlots |= 1u << slot;
}

void R3DPass::setBuffers(DX8VertexBufferClass *vertices, Int stride, DX8IndexBufferClass *indices)
{
	device()->SetStreamSource(0, vertices->Get_DX8_Vertex_Buffer(), 0, (UINT)stride);
	device()->SetIndices(indices->Get_DX8_Index_Buffer());
}

// Ronin @feature 23/12/2026 DX9: D3D9's UP draw; on D3D12 or bgfx a transient buffer.
void R3DPass::drawUP(Primitive prim, Int primitives, const void *vertices, Int stride)
{
	device()->DrawPrimitiveUP(primitiveOf(prim), (UINT)primitives, vertices, (UINT)stride);
}

void R3DPass::drawIndexed(Primitive prim, Int baseVertex, Int vertexCount, Int startIndex, Int primitives)
{
	device()->DrawIndexedPrimitive(primitiveOf(prim), baseVertex, 0, (UINT)vertexCount, (UINT)startIndex, (UINT)primitives);
}

// Ronin @feature 23/12/2026 DX9: no programs, the bound slots empty, its states and samplers as they were, and the
// wrapper's caches dropped (its stream too) so its next draws set their own.
void R3DPass::end(void)
{
	IDirect3DDevice9 *dev = device();
	dev->SetVertexShader(NULL);
	dev->SetPixelShader(NULL);
	for (Int i = 0; i < PASS_STATE_COUNT; ++i)
		dev->SetRenderState(PASS_STATES[i], s_savedStates[i]);
	for (Int slot = 0; slot < MAX_SLOTS; ++slot)
	{
		const UnsignedInt bit = 1u << slot;
		if ((s_textureSlots & bit) != 0)
			dev->SetTexture((DWORD)slot, NULL);
		if ((s_samplerSlots & bit) != 0)
			for (Int i = 0; i < SAMPLER_STATE_COUNT; ++i)
				dev->SetSamplerState((DWORD)slot, SAMPLER_STATES[i], s_savedSamplers[slot][i]);
	}
	s_samplerSlots = 0;
	s_textureSlots = 0;
	DX8Wrapper::Invalidate_Cached_Render_States();
}
