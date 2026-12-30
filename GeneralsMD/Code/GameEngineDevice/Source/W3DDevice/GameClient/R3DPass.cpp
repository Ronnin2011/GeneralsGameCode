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
#include "WW3D2/texturefilter.h"
#include "WW3D2/texture.h"
#include "WW3D2/formconv.h"
#include "WW3D2/shader.h"
#include "WW3D2/statistics.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include <d3dx9.h>
#include <string.h>

// Ronin @feature 23/12/2026 DX9: a named constant's last value, and the pass it was set in.
struct R3DPass::Uniform
{
	char		name[48];
	Int			perElement;		// float4s an element takes: vec4 1, mat4 4
	Int			float4s;		// room for this many (0: named by a program, not created by a pass yet)
	float		*data;
	Int			setFloat4s;		// how many the pass set
	UnsignedInt	version;		// counts its sets
	UnsignedInt	pass;			// the pass that set it last
};

// Ronin @feature 23/12/2026 DX9: where a program reads a uniform: its stage, first register and register count, from
// the shader's constant table (a matrix whose last row goes unread takes 3).
struct UniformBinding
{
	R3DPass::Uniform	*uniform;
	R3DPass::Stage		stage;
	UINT				reg;
	UINT				regCount;
	UnsignedInt			uploaded;	// the uniform's version on the device
};
enum { MAX_BINDINGS = 64, MAX_UNIFORMS = 512 };	// Ronin @feature 26/12/2026 DX9: the lights' program reads 52; all programs together name 255

struct R3DPass::Program
{
	IDirect3DVertexShader9	*vs;
	IDirect3DPixelShader9	*ps;
	DWORD					fvf;
	IDirect3DVertexDeclaration9	*decl;	// Ronin @feature 30/12/2026 DX9: for a layout no FVF code names (fvf 0)
	UniformBinding			bindings[MAX_BINDINGS];
	Int						bindingCount;
};

// Ronin @feature 24/12/2026 DX9: a vertex declaration; a pass's own vertex buffer in the wrapper's pool.
struct R3DPass::Layout
{
	IDirect3DVertexDeclaration9	*decl;
};

struct R3DPass::Buffer
{
	IDirect3DVertexBuffer9	*vb;
	IDirect3DIndexBuffer9	*ib;		// Ronin @feature 25/12/2026 DX9: one of the two
	Int						bytes;
	DWORD					usage;
	Int						cursor;		// Ronin @feature 26/12/2026 DX9: an instance ring's next free byte
};

static R3DPass::Uniform		s_uniforms[MAX_UNIFORMS];
static Int					s_uniformCount = 0;
static UnsignedInt			s_passSerial = 0;		// counts begin()s: a uniform set in an earlier pass is not uploaded
static R3DPass::Program		*s_program = NULL;		// the program setProgram bound
static Bool					s_uniformsSent = FALSE;		// Ronin @perf 26/12/2026 DX9: nothing set since the last draw: many draws of a batch
// Ronin @feature 24/12/2026 DX9: the frame's target as the pass found it, held while it draws elsewhere; its viewport.
static IDirect3DSurface9	*s_frameTarget = NULL;
static Bool					s_targetSwitched = FALSE;
static Bool					s_ownDepth = FALSE;			// setTarget's own depth buffer is bound
static D3DVIEWPORT9			s_frameViewport;
static Bool					s_haveViewport = FALSE;
static Bool					s_viewChanged = FALSE;		// setTarget set a viewport of its own
static RECT					s_frameScissor;				// Ronin @feature 25/12/2026 DX9: the frame's, once a pass sets its own
static Bool					s_scissorChanged = FALSE;
// Ronin @feature 24/12/2026 DX9: the frame's depth buffer and second target, off while a pass draws elsewhere.
static IDirect3DSurface9	*s_frameDepth = NULL;
static IDirect3DSurface9	*s_frameTarget1 = NULL;
static Bool					s_ownTarget1 = FALSE;		// setSecondTarget's is bound; the frame's write mask for it
static DWORD				s_savedWrite1 = 0;
// Ronin @feature 24/12/2026 DX9: the pixel constants of begin(TRUE): D3D9's registers are shared by every program.
enum { PS_CONSTANTS = 224 };
static float				s_savedConstants[PS_CONSTANTS][4];
static Bool					s_constantsKept = FALSE;

// Ronin @feature 23/12/2026 DX9: the device states a pass may change: read at begin(), put back at end().
static const D3DRENDERSTATETYPE PASS_STATES[] = {
	D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_SEPARATEALPHABLENDENABLE,
	D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_CULLMODE, D3DRS_ALPHATESTENABLE, D3DRS_FOGENABLE,
	D3DRS_COLORWRITEENABLE, D3DRS_STENCILENABLE, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS,
	D3DRS_SCISSORTESTENABLE, D3DRS_CLIPPLANEENABLE };	// Ronin @feature 24/12/2026 DX9: these two are setTarget's
enum { PASS_STATE_COUNT = sizeof(PASS_STATES) / sizeof(PASS_STATES[0]) };
static DWORD s_savedStates[PASS_STATE_COUNT];

// Ronin @feature 27/12/2026 DX9: what setStencil changes, read the first time a pass uses it.
static const D3DRENDERSTATETYPE STENCIL_STATES[] = {
	D3DRS_STENCILFUNC, D3DRS_STENCILREF, D3DRS_STENCILMASK, D3DRS_STENCILWRITEMASK, D3DRS_STENCILFAIL, D3DRS_STENCILZFAIL, D3DRS_STENCILPASS,
	D3DRS_TWOSIDEDSTENCILMODE, D3DRS_CCW_STENCILFUNC, D3DRS_CCW_STENCILFAIL, D3DRS_CCW_STENCILZFAIL, D3DRS_CCW_STENCILPASS };
enum { STENCIL_STATE_COUNT = sizeof(STENCIL_STATES) / sizeof(STENCIL_STATES[0]) };
static DWORD	s_savedStencil[STENCIL_STATE_COUNT];
static Bool		s_stencilSaved = FALSE;

// Ronin @feature 23/12/2026 DX9: a slot's sampler states, saved the first time a pass sets them; the slots it bound.
static const D3DSAMPLERSTATETYPE SAMPLER_STATES[] = {
	D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER };
enum { SAMPLER_STATE_COUNT = sizeof(SAMPLER_STATES) / sizeof(SAMPLER_STATES[0]) };
static DWORD		s_savedSamplers[R3DPass::MAX_SLOTS][SAMPLER_STATE_COUNT];
static UnsignedInt	s_samplerSlots = 0;
static UnsignedInt	s_textureSlots = 0;
static DWORD		s_savedAnisotropy[R3DPass::MAX_SLOTS];		// Ronin @feature 25/12/2026 DX9: the slots a pass set anisotropic
static UnsignedInt	s_anisotropySlots = 0;
static UnsignedInt	s_streams = 0;		// Ronin @feature 24/12/2026 DX9: the streams past 0 a pass bound, emptied at end()
// Ronin @feature 24/12/2026 DX9: the vertex program's slots, as the pixel ones; the stock per-draw buffers' first index.
enum { VERTEX_SLOTS = 4 };
static DWORD		s_savedVertexSamplers[VERTEX_SLOTS][SAMPLER_STATE_COUNT];
static UnsignedInt	s_vertexSamplerSlots = 0;
static UnsignedInt	s_vertexTextureSlots = 0;
static Int			s_indexOffset = 0;
static Int			s_instances = 0;		// Ronin @feature 26/12/2026 DX9: setInstances' copies a draw, 0 = a plain draw

static IDirect3DDevice9 *device(void) { return DX8Wrapper::_Get_D3D_Device8(); }

// Ronin @feature 29/12/2026 DX9: R3DPass::Texture is the D3D9 texture itself, named only here; d3dOf's callers have no cube.
static IDirect3DBaseTexture9 *d3dBaseOf(R3DPass::Texture *texture) { return reinterpret_cast<IDirect3DBaseTexture9 *>(texture); }
static IDirect3DTexture9 *d3dOf(R3DPass::Texture *texture) { return static_cast<IDirect3DTexture9 *>(d3dBaseOf(texture)); }
static R3DPass::Texture *handleOf(IDirect3DBaseTexture9 *d3d) { return reinterpret_cast<R3DPass::Texture *>(d3d); }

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
		case R3DPass::BLEND_DEST_ALPHA:		return D3DBLEND_DESTALPHA;		// Ronin @feature 24/12/2026 DX9: the water's soft edge
		case R3DPass::BLEND_INV_DEST_ALPHA:	return D3DBLEND_INVDESTALPHA;
		case R3DPass::BLEND_INV_SRC_COLOR:	return D3DBLEND_INVSRCCOLOR;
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
		case R3DPass::CMP_NEVER:			return D3DCMP_NEVER;
		case R3DPass::CMP_GREATER:			return D3DCMP_GREATER;
		case R3DPass::CMP_NOT_EQUAL:		return D3DCMP_NOTEQUAL;
		default:							return D3DCMP_LESSEQUAL;
	}
}

static DWORD cullOf(R3DPass::Cull c)
{
	return (c == R3DPass::CULL_CW) ? D3DCULL_CW : ((c == R3DPass::CULL_CCW) ? D3DCULL_CCW : D3DCULL_NONE);
}

static D3DFORMAT targetFormatOf(R3DPass::TargetFormat f)
{
	return (f == R3DPass::TARGET_RGBA16F) ? D3DFMT_A16B16G16R16F : D3DFMT_A8R8G8B8;
}

static D3DFORMAT pixelFormatOf(R3DPass::PixelFormat f)
{
	return (f == R3DPass::PIXEL_R32F) ? D3DFMT_R32F : ((f == R3DPass::PIXEL_R8) ? D3DFMT_L8 : D3DFMT_V8U8);
}

static D3DPRIMITIVETYPE primitiveOf(R3DPass::Primitive p)
{
	return (p == R3DPass::PRIM_TRIANGLE_STRIP) ? D3DPT_TRIANGLESTRIP : D3DPT_TRIANGLELIST;
}

static R3DPass::Uniform *uniformNamed(const char *name)
{
	for (Int i = 0; i < s_uniformCount; ++i)
		if (strcmp(s_uniforms[i].name, name) == 0)
			return &s_uniforms[i];
	if (s_uniformCount >= MAX_UNIFORMS || strlen(name) >= sizeof(s_uniforms[0].name))
		return NULL;
	R3DPass::Uniform &u = s_uniforms[s_uniformCount++];
	strcpy(u.name, name);
	u.perElement = 1;
	u.float4s = 0;
	u.data = NULL;
	u.setFloat4s = 0;
	u.version = 0;
	u.pass = 0;
	return &u;
}

// Ronin @feature 23/12/2026 DX9: the float4 constants a shader's table names, bound by name. FALSE without a table.
static Bool bindConstants(R3DPass::Program *p, const DWORD *code, R3DPass::Stage stage)
{
	ID3DXConstantTable *table = NULL;
	if (FAILED(D3DXGetShaderConstantTable(code, &table)) || table == NULL)
		return FALSE;
	D3DXCONSTANTTABLE_DESC desc;
	if (SUCCEEDED(table->GetDesc(&desc)))
	{
		for (UINT i = 0; i < desc.Constants && p->bindingCount < MAX_BINDINGS; ++i)
		{
			D3DXCONSTANT_DESC c;
			UINT n = 1;
			if (FAILED(table->GetConstantDesc(table->GetConstant(NULL, i), &c, &n)) || c.RegisterSet != D3DXRS_FLOAT4)
				continue;
			R3DPass::Uniform *u = uniformNamed(c.Name);
			if (u == NULL)
				continue;
			UniformBinding &b = p->bindings[p->bindingCount++];
			b.uniform = u;
			b.stage = stage;
			b.reg = c.RegisterIndex;
			b.regCount = c.RegisterCount;
			b.uploaded = 0;
		}
	}
	table->Release();
	return TRUE;
}

// Ronin @feature 24/12/2026 DX9: by register, so neighbours go up in one call.
static void sortBindings(R3DPass::Program *p)
{
	for (Int i = 1; i < p->bindingCount; ++i)
	{
		const UniformBinding b = p->bindings[i];
		Int k = i;
		for (; k > 0 && (p->bindings[k - 1].stage > b.stage || (p->bindings[k - 1].stage == b.stage && p->bindings[k - 1].reg > b.reg)); --k)
			p->bindings[k] = p->bindings[k - 1];
		p->bindings[k] = b;
	}
}

static void sendConstants(R3DPass::Stage stage, UINT reg, const float *data, UINT count)
{
	if (count == 0)
		return;
	if (stage == R3DPass::STAGE_VERTEX)
		device()->SetVertexShaderConstantF(reg, data, count);
	else
		device()->SetPixelShaderConstantF(reg, data, count);
}

// Ronin @feature 23/12/2026 DX9: the uniforms this pass set that the bound program reads and the device lacks.
static void uploadUniforms(void)
{
	if (s_program == NULL || s_uniformsSent)
		return;
	s_uniformsSent = TRUE;
	static float run[256][4];		// neighbouring registers, gathered
	R3DPass::Stage runStage = R3DPass::STAGE_VERTEX;
	UINT runReg = 0, runCount = 0;
	for (Int i = 0; i < s_program->bindingCount; ++i)
	{
		UniformBinding &b = s_program->bindings[i];
		const R3DPass::Uniform *u = b.uniform;
		if (u->pass != s_passSerial || u->version == b.uploaded || u->setFloat4s <= 0)
			continue;
		const UINT count = ((UINT)u->setFloat4s < b.regCount) ? (UINT)u->setFloat4s : b.regCount;
		if (runCount == 0 || b.stage != runStage || b.reg != runReg + runCount || runCount + count > 256)
		{
			sendConstants(runStage, runReg, &run[0][0], runCount);
			runStage = b.stage;
			runReg = b.reg;
			runCount = 0;
		}
		memcpy(run[runCount], u->data, sizeof(float) * 4 * count);
		runCount += count;
		b.uploaded = u->version;
	}
	sendConstants(runStage, runReg, &run[0][0], runCount);
}

// Ronin @feature 30/12/2026 DX9: the FVF code of a packed layout: the stock renderer keeps the layout a pass leaves as such a code, and its
// sorted draws read it back. 0 = none names it.
static DWORD fvfOf(const R3DPass::LayoutElement *elements, Int count)
{
	DWORD fvf = 0;
	Int offset = 0, coordinates = 0;
	for (Int i = 0; i < count; ++i)
	{
		const R3DPass::LayoutElement &e = elements[i];
		if (e.stream != 0 || e.offset != offset)
			return 0;
		if (i == 0 && e.usage == R3DPass::USAGE_POSITION && e.type == R3DPass::ELEMENT_FLOAT3 && e.index == 0)
			fvf = D3DFVF_XYZ;
		else if (i == 1 && e.usage == R3DPass::USAGE_NORMAL && e.type == R3DPass::ELEMENT_FLOAT3 && e.index == 0)
			fvf |= D3DFVF_NORMAL;
		else if (i > 0 && e.usage == R3DPass::USAGE_COLOR && e.type == R3DPass::ELEMENT_COLOR && e.index == 0 && coordinates == 0 && (fvf & D3DFVF_DIFFUSE) == 0)
			fvf |= D3DFVF_DIFFUSE;
		else if (i > 0 && e.usage == R3DPass::USAGE_TEXCOORD && e.type != R3DPass::ELEMENT_COLOR && e.index == coordinates && coordinates < 8)
		{
			const DWORD size = (e.type == R3DPass::ELEMENT_FLOAT2) ? D3DFVF_TEXTUREFORMAT2 :
				((e.type == R3DPass::ELEMENT_FLOAT3) ? D3DFVF_TEXTUREFORMAT3 : D3DFVF_TEXTUREFORMAT4);
			fvf |= size << (16 + 2 * coordinates++);
		}
		else
			return 0;
		offset += (e.type == R3DPass::ELEMENT_COLOR) ? 4 : ((e.type == R3DPass::ELEMENT_FLOAT2) ? 8 : ((e.type == R3DPass::ELEMENT_FLOAT3) ? 12 : 16));
	}
	return fvf | ((DWORD)coordinates << D3DFVF_TEXCOUNT_SHIFT);
}

// Ronin @feature 24/12/2026 DX9: a list as D3D9's declaration, NULL = refused.
static IDirect3DVertexDeclaration9 *declarationOf(const R3DPass::LayoutElement *elements, Int count)
{
	enum { MAX_ELEMENTS = 20 };
	if (device() == NULL || elements == NULL || count <= 0 || count > MAX_ELEMENTS)
		return NULL;
	D3DVERTEXELEMENT9 el[MAX_ELEMENTS + 1];
	for (Int i = 0; i < count; ++i)
	{
		const R3DPass::LayoutElement &e = elements[i];
		el[i].Stream = (WORD)e.stream;
		el[i].Offset = (WORD)e.offset;
		el[i].Type = (BYTE)((e.type == R3DPass::ELEMENT_FLOAT2) ? D3DDECLTYPE_FLOAT2 : ((e.type == R3DPass::ELEMENT_FLOAT3) ? D3DDECLTYPE_FLOAT3 :
			((e.type == R3DPass::ELEMENT_FLOAT4) ? D3DDECLTYPE_FLOAT4 : D3DDECLTYPE_D3DCOLOR)));
		el[i].Method = D3DDECLMETHOD_DEFAULT;
		el[i].Usage = (BYTE)((e.usage == R3DPass::USAGE_POSITION) ? D3DDECLUSAGE_POSITION : ((e.usage == R3DPass::USAGE_COLOR) ? D3DDECLUSAGE_COLOR :
			((e.usage == R3DPass::USAGE_NORMAL) ? D3DDECLUSAGE_NORMAL : D3DDECLUSAGE_TEXCOORD)));
		el[i].UsageIndex = (BYTE)e.index;
	}
	const D3DVERTEXELEMENT9 last = D3DDECL_END();
	el[count] = last;
	IDirect3DVertexDeclaration9 *decl = NULL;
	return SUCCEEDED(device()->CreateVertexDeclaration(el, &decl)) ? decl : NULL;
}

R3DPass::Program *R3DPass::loadProgram(const char *vsFile, const char *psFile, const LayoutElement *elements, Int count)
{
	IDirect3DDevice9 *dev = device();
	if (dev == NULL || elements == NULL)
		return NULL;
	Program *p = new Program;
	p->vs = NULL;
	p->ps = NULL;
	p->fvf = fvfOf(elements, count);
	p->decl = (p->fvf == 0) ? declarationOf(elements, count) : NULL;
	p->bindingCount = 0;
	Bool tables = TRUE;
	DWORD *blob = W3DShaderManager::readShaderFile(vsFile);
	if (blob != NULL)
	{
		if (FAILED(dev->CreateVertexShader(blob, &p->vs)))
			p->vs = NULL;
		tables = bindConstants(p, blob, STAGE_VERTEX) && tables;
		HeapFree(GetProcessHeap(), 0, blob);
	}
	blob = W3DShaderManager::readShaderFile(psFile);
	if (blob != NULL)
	{
		if (FAILED(dev->CreatePixelShader(blob, &p->ps)))
			p->ps = NULL;
		tables = bindConstants(p, blob, STAGE_PIXEL) && tables;
		HeapFree(GetProcessHeap(), 0, blob);
	}
	if (p->vs == NULL || p->ps == NULL || !tables || (p->fvf == 0 && p->decl == NULL))	// no table: its uniforms could not reach it
	{
		if (p->vs != NULL)
			p->vs->Release();
		if (p->ps != NULL)
			p->ps->Release();
		if (p->decl != NULL)
			p->decl->Release();
		delete p;
		return NULL;
	}
	sortBindings(p);
	return p;
}

R3DPass::Uniform *R3DPass::createUniform(const char *name, UniformType type, Int count)
{
	Uniform *u = uniformNamed(name);
	if (u == NULL || count <= 0)
		return u;
	if (u->data == NULL)
	{
		u->perElement = (type == UNIFORM_MAT4) ? 4 : 1;
		u->float4s = u->perElement * count;
		u->data = new float[u->float4s * 4];
		memset(u->data, 0, sizeof(float) * 4 * u->float4s);
	}
	return u;
}

void R3DPass::setUniform(Uniform *uniform, const float *data, Int count)
{
	if (uniform == NULL || uniform->data == NULL || data == NULL)
		return;
	Int float4s = uniform->perElement * count;
	if (float4s > uniform->float4s)
		float4s = uniform->float4s;
	memcpy(uniform->data, data, sizeof(float) * 4 * float4s);
	uniform->setFloat4s = float4s;
	++uniform->version;
	uniform->pass = s_passSerial;
	s_uniformsSent = FALSE;
}

void R3DPass::freeProgram(Program *&program)
{
	if (program == NULL)
		return;
	program->vs->Release();
	program->ps->Release();
	if (program->decl != NULL)
		program->decl->Release();
	delete program;
	program = NULL;
}

Bool R3DPass::ready(void)
{
	return (device() != NULL) ? TRUE : FALSE;
}

Bool R3DPass::frameInfo(FrameInfo &info)
{
	IDirect3DSurface9 *rt = NULL;
	D3DSURFACE_DESC d;
	if (device() == NULL || FAILED(device()->GetRenderTarget(0, &rt)) || rt == NULL)
		return FALSE;
	const Bool ok = (SUCCEEDED(rt->GetDesc(&d)) && d.Width > 0 && d.Height > 0) ? TRUE : FALSE;
	rt->Release();
	if (!ok)
		return FALSE;
	info.width = d.Width;
	info.height = d.Height;
	info.multisampled = (d.MultiSampleType != D3DMULTISAMPLE_NONE) ? TRUE : FALSE;
	info.isFloat = (d.Format == D3DFMT_A16B16G16R16F) ? TRUE : FALSE;
	info.target = rt;
	D3DVIEWPORT9 view = { 0, 0, d.Width, d.Height, 0.0f, 1.0f };
	device()->GetViewport(&view);
	info.viewX = view.X;
	info.viewY = view.Y;
	info.viewWidth = view.Width;
	info.viewHeight = view.Height;
	return TRUE;
}

Bool R3DPass::multisampling(void)
{
	return (DX8Wrapper::Get_Anti_Aliasing_Level() != 0) ? TRUE : FALSE;
}

void R3DPass::refreshStockStates(void)
{
	DX8Wrapper::Invalidate_Cached_Render_States();
}

Bool R3DPass::secondTargetBound(void)
{
	IDirect3DSurface9 *rt1 = NULL;
	if (device() == NULL || FAILED(device()->GetRenderTarget(1, &rt1)) || rt1 == NULL)
		return FALSE;
	rt1->Release();
	return TRUE;
}

// Ronin @feature 29/12/2026 DX9: frameInfo's view alone, FALSE without one.
Bool R3DPass::frameView(View &view)
{
	D3DVIEWPORT9 vp;
	if (device() == NULL || FAILED(device()->GetViewport(&vp)))
		return FALSE;
	view.X = vp.X;
	view.Y = vp.Y;
	view.Width = vp.Width;
	view.Height = vp.Height;
	return TRUE;
}

void R3DPass::setFrameView(const View &view)
{
	const D3DVIEWPORT9 vp = { view.X, view.Y, view.Width, view.Height, 0.0f, 1.0f };
	DX8Wrapper::Set_Viewport(&vp);
}

void R3DPass::setMipBias(float bias)
{
	for (DWORD slot = 0; device() != NULL && slot < MAX_SLOTS; ++slot)
		device()->SetSamplerState(slot, D3DSAMP_MIPMAPLODBIAS, floatBits(bias));
}

// Ronin @feature 29/12/2026 DX9: vertex programs 3.0 with a stream that steps once a copy, read from an offset of its own.
Bool R3DPass::instancing(void)
{
	D3DCAPS9 caps;
	return (device() != NULL && SUCCEEDED(device()->GetDeviceCaps(&caps)) && caps.VertexShaderVersion >= D3DVS_VERSION(3, 0) &&
			caps.PixelShaderVersion >= D3DPS_VERSION(2, 0) && (caps.DevCaps2 & D3DDEVCAPS2_STREAMOFFSET) != 0) ? TRUE : FALSE;
}

// Ronin @feature 25/12/2026 DX9: two render targets, with blending after the pixel shader into both.
Bool R3DPass::twoTargets(void)
{
	static Int s_can = -1;		// -1 = not asked yet
	if (s_can < 0 && device() != NULL)
	{
		D3DCAPS9 caps;
		s_can = (SUCCEEDED(device()->GetDeviceCaps(&caps)) && caps.NumSimultaneousRTs >= 2 &&
				 (caps.PrimitiveMiscCaps & D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING) != 0) ? 1 : 0;
	}
	return (s_can == 1) ? TRUE : FALSE;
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

void R3DPass::worldViewProjection(float out[16])
{
	DX8Wrapper::Apply_Render_State_Changes();
	D3DMATRIX world, view, proj;
	device()->GetTransform(D3DTS_WORLD, &world);
	device()->GetTransform(D3DTS_VIEW, &view);
	device()->GetTransform(D3DTS_PROJECTION, &proj);
	D3DXMATRIX wvp;
	D3DXMatrixMultiply(&wvp, (const D3DXMATRIX *)&world, (const D3DXMATRIX *)&view);
	D3DXMatrixMultiply(&wvp, &wvp, (const D3DXMATRIX *)&proj);
	D3DXMatrixTranspose((D3DXMATRIX *)out, &wvp);
}

// Ronin @feature 24/12/2026 DX9: the view's inverse's translation, as the wrapper applied it.
void R3DPass::eyePosition(float out[4])
{
	DX8Wrapper::Apply_Render_State_Changes();
	D3DXMATRIX view, inv;
	device()->GetTransform(D3DTS_VIEW, &view);
	D3DXMatrixInverse(&inv, NULL, &view);
	out[0] = inv._41;
	out[1] = inv._42;
	out[2] = inv._43;
	out[3] = 0.0f;
}

void R3DPass::view(float out[16])
{
	DX8Wrapper::Apply_Render_State_Changes();
	D3DXMATRIX view;
	device()->GetTransform(D3DTS_VIEW, &view);
	D3DXMatrixTranspose((D3DXMATRIX *)out, &view);
}

void R3DPass::projection(float out[16])
{
	DX8Wrapper::Apply_Render_State_Changes();
	D3DXMATRIX projection;
	device()->GetTransform(D3DTS_PROJECTION, &projection);
	D3DXMatrixTranspose((D3DXMATRIX *)out, &projection);
}

R3DPass::Layout *R3DPass::createLayout(const LayoutElement *elements, Int count)
{
	IDirect3DVertexDeclaration9 *decl = declarationOf(elements, count);
	if (decl == NULL)
		return NULL;
	Layout *layout = new Layout;
	layout->decl = decl;
	return layout;
}

void R3DPass::freeLayout(Layout *&layout)
{
	if (layout == NULL)
		return;
	layout->decl->Release();
	delete layout;
	layout = NULL;
}

static R3DPass::Buffer *newBuffer(IDirect3DVertexBuffer9 *vb, IDirect3DIndexBuffer9 *ib, Int bytes, DWORD usage)
{
	R3DPass::Buffer *buffer = new R3DPass::Buffer;
	buffer->vb = vb;
	buffer->ib = ib;
	buffer->bytes = bytes;
	buffer->usage = usage;
	buffer->cursor = 0;
	return buffer;
}

// Ronin @feature 24/12/2026 DX9: the wrapper's pool - 9Ex refuses MANAGED (default + dynamic there, kept over its reset).
R3DPass::Buffer *R3DPass::createVertexBuffer(Int bytes)
{
	if (device() == NULL || bytes <= 0)
		return NULL;
	DWORD usage = D3DUSAGE_WRITEONLY;
	const D3DPOOL pool = DX8Wrapper::_Get_Managed_Pool(D3DPOOL_MANAGED, &usage);
	IDirect3DVertexBuffer9 *vb = NULL;
	if (FAILED(device()->CreateVertexBuffer((UINT)bytes, usage, 0, pool, &vb, NULL)) || vb == NULL)
		return NULL;
	return newBuffer(vb, NULL, bytes, usage);
}

// Ronin @feature 25/12/2026 DX9: not dynamic on 9Ex either: written once, then only drawn.
R3DPass::Buffer *R3DPass::createVertexBuffer(const void *vertices, Int bytes)
{
	if (device() == NULL || vertices == NULL || bytes <= 0)
		return NULL;
	IDirect3DVertexBuffer9 *vb = NULL;
	void *p = NULL;
	if (FAILED(device()->CreateVertexBuffer((UINT)bytes, D3DUSAGE_WRITEONLY, 0, DX8Wrapper::_Get_Managed_Pool(D3DPOOL_MANAGED, NULL), &vb, NULL)) || vb == NULL)
		return NULL;
	if (FAILED(vb->Lock(0, 0, &p, 0)) || p == NULL)
	{
		vb->Release();
		return NULL;
	}
	memcpy(p, vertices, (size_t)bytes);
	vb->Unlock();
	return newBuffer(vb, NULL, bytes, D3DUSAGE_WRITEONLY);
}

R3DPass::Buffer *R3DPass::createIndexBuffer(const Int *indices, Int count)
{
	if (device() == NULL || indices == NULL || count <= 0)
		return NULL;
	Bool wide = FALSE;
	for (Int i = 0; i < count && !wide; ++i)
		wide = (indices[i] > 0xFFFF) ? TRUE : FALSE;
	const Int bytes = count * (Int)(wide ? sizeof(DWORD) : sizeof(WORD));
	IDirect3DIndexBuffer9 *ib = NULL;
	void *p = NULL;
	if (FAILED(device()->CreateIndexBuffer((UINT)bytes, D3DUSAGE_WRITEONLY, wide ? D3DFMT_INDEX32 : D3DFMT_INDEX16,
			DX8Wrapper::_Get_Managed_Pool(D3DPOOL_MANAGED, NULL), &ib, NULL)) || ib == NULL)
		return NULL;
	if (FAILED(ib->Lock(0, 0, &p, 0)) || p == NULL)
	{
		ib->Release();
		return NULL;
	}
	if (wide)
		memcpy(p, indices, (size_t)bytes);
	else
		for (Int i = 0; i < count; ++i)
			((WORD *)p)[i] = (WORD)indices[i];
	ib->Unlock();
	return newBuffer(NULL, ib, bytes, D3DUSAGE_WRITEONLY);
}

Bool R3DPass::updateBuffer(Buffer *buffer, const void *data, Int bytes)
{
	if (buffer == NULL || buffer->vb == NULL || data == NULL || bytes <= 0 || bytes > buffer->bytes)
		return FALSE;
	void *p = NULL;
	if (FAILED(buffer->vb->Lock(0, (UINT)bytes, &p, (buffer->usage & D3DUSAGE_DYNAMIC) ? D3DLOCK_DISCARD : 0)) || p == NULL)
		return FALSE;
	memcpy(p, data, (size_t)bytes);
	buffer->vb->Unlock();
	return TRUE;
}

// Ronin @feature 26/12/2026 DX9: dynamic, in the default pool: written past what the GPU still reads; a start from 0 takes a fresh buffer.
R3DPass::Buffer *R3DPass::createInstanceBuffer(Int bytes)
{
	const DWORD usage = D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY;
	IDirect3DVertexBuffer9 *vb = NULL;
	if (device() == NULL || bytes <= 0 || FAILED(device()->CreateVertexBuffer((UINT)bytes, usage, 0, D3DPOOL_DEFAULT, &vb, NULL)) || vb == NULL)
		return NULL;
	return newBuffer(vb, NULL, bytes, usage);
}

void *R3DPass::openInstances(Buffer *ring, Int stride, Int count, Int *offset)
{
	const Int bytes = stride * count;
	if (ring == NULL || ring->vb == NULL || offset == NULL || bytes <= 0 || bytes > ring->bytes)
		return NULL;
	if (ring->cursor + bytes > ring->bytes)
		ring->cursor = 0;
	void *p = NULL;
	if (FAILED(ring->vb->Lock((UINT)ring->cursor, (UINT)bytes, &p, (ring->cursor == 0) ? D3DLOCK_DISCARD : D3DLOCK_NOOVERWRITE)))
		return NULL;
	*offset = ring->cursor;
	ring->cursor += bytes;
	return p;
}

void R3DPass::closeInstances(Buffer *ring)
{
	ring->vb->Unlock();
}

void R3DPass::freeBuffer(Buffer *&buffer)
{
	if (buffer == NULL)
		return;
	if (buffer->vb != NULL)
		buffer->vb->Release();
	if (buffer->ib != NULL)
		buffer->ib->Release();
	delete buffer;
	buffer = NULL;
}

R3DPass::Texture *R3DPass::stockTexture(TextureClass *texture)
{
	if (texture == NULL)
		return NULL;
	if (!texture->Is_Initialized())
		texture->Init();
	return peekTexture(texture);
}

R3DPass::Texture *R3DPass::peekTexture(const TextureBaseClass *texture)
{
	return (texture != NULL) ? handleOf(texture->Peek_D3D_Base_Texture()) : NULL;
}

R3DPass::Texture *R3DPass::sceneColour(void)
{
	return handleOf(W3DShaderManager::getRenderTexture());
}

R3DPass::Texture *R3DPass::sceneDepth(void)
{
	return handleOf(DX8Wrapper::Peek_Scene_Depth_Texture());
}

// Ronin @feature 30/12/2026 DX9: the wrapper owns the depth texture: it lets it go before every device reset.
Bool R3DPass::sceneDepthSupport(void)	{ return DX8Wrapper::Is_Scene_Depth_Supported() ? TRUE : FALSE; }
Bool R3DPass::openSceneDepth(void)		{ return DX8Wrapper::Begin_Scene_Depth() ? TRUE : FALSE; }
void R3DPass::closeSceneDepth(void)		{ DX8Wrapper::End_Scene_Depth(); }
Bool R3DPass::suspendSceneDepth(void)	{ return DX8Wrapper::Suspend_Scene_Depth() ? TRUE : FALSE; }
void R3DPass::resumeSceneDepth(void)	{ DX8Wrapper::Resume_Scene_Depth(); }
Bool R3DPass::beginDepthPrepass(void)	{ return DX8Wrapper::Begin_Scene_Depth_Prepass() ? TRUE : FALSE; }
void R3DPass::freezeDepthPrepass(void)	{ DX8Wrapper::Freeze_Scene_Depth_Prepass(); }
void R3DPass::endDepthPrepass(void)		{ DX8Wrapper::End_Scene_Depth_Prepass(); }
Int R3DPass::depthPrepassTarget(void)	{ return DX8Wrapper::Get_Scene_Depth_Prepass_Target(); }

Bool R3DPass::remakeSceneColour(Bool isFloat)
{
	return W3DShaderManager::remakeRenderTexture(isFloat ? D3DFMT_A16B16G16R16F : D3DFMT_UNKNOWN);
}

void R3DPass::showTexture(TextureClass *texture, Texture *shown)
{
	texture->Set_D3D_Base_Texture(d3dBaseOf(shown));
}

// Ronin @feature 29/12/2026 DX9: the copy the CPU may lock: 9Ex refuses the texture itself.
Bool R3DPass::openPixels(TextureClass *texture, Pixels &pixels)
{
	IDirect3DTexture9 *d3d = (texture != NULL) ? texture->Peek_Lockable_Texture(false) : NULL;
	D3DSURFACE_DESC d;
	D3DLOCKED_RECT lock;
	if (d3d == NULL || FAILED(d3d->GetLevelDesc(0, &d)) || FAILED(d3d->LockRect(0, &lock, NULL, D3DLOCK_READONLY)))
		return FALSE;
	pixels.bits = lock.pBits;
	pixels.pitch = lock.Pitch;
	pixels.width = d.Width;
	pixels.height = d.Height;
	pixels.pixelBytes = Get_Bytes_Per_Pixel(D3DFormat_To_WW3DFormat(d.Format));
	return TRUE;
}

void R3DPass::closePixels(TextureClass *texture)
{
	texture->Peek_Lockable_Texture(false)->UnlockRect(0);
}

// Ronin @feature 24/12/2026 DX9: read through the lockable copy (9Ex: a default-pool texture cannot be read). The archives
// hold DXT; D3DX unpacks it.
UnsignedInt *R3DPass::readPixels(TextureClass *texture, Int *width, Int *height)
{
	*width = *height = 0;
	if (texture == NULL || device() == NULL)
		return NULL;
	if (!texture->Is_Initialized())
		texture->Init();
	IDirect3DTexture9 *d3d = texture->Is_Missing_Texture() ? NULL : texture->Peek_Lockable_Texture(false);
	IDirect3DSurface9 *src = NULL, *plain = NULL;
	D3DSURFACE_DESC desc;
	D3DLOCKED_RECT lock;
	UnsignedInt *argb = NULL;
	if (d3d != NULL && SUCCEEDED(d3d->GetSurfaceLevel(0, &src)) && SUCCEEDED(src->GetDesc(&desc)) &&
		SUCCEEDED(device()->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &plain, NULL)) &&
		SUCCEEDED(D3DXLoadSurfaceFromSurface(plain, NULL, NULL, src, NULL, NULL, D3DX_FILTER_NONE, 0)) &&
		SUCCEEDED(plain->LockRect(&lock, NULL, D3DLOCK_READONLY)))
	{
		argb = new UnsignedInt[desc.Width * desc.Height];
		for (UINT y = 0; y < desc.Height; ++y)
			memcpy(argb + y * desc.Width, (const char *)lock.pBits + y * lock.Pitch, desc.Width * sizeof(UnsignedInt));
		plain->UnlockRect();
		*width = (Int)desc.Width;
		*height = (Int)desc.Height;
	}
	if (plain != NULL)
		plain->Release();
	if (src != NULL)
		src->Release();
	return argb;
}

static void copyRows(const D3DLOCKED_RECT &lock, Int width, Int height, const UnsignedInt *argb)
{
	for (Int y = 0; y < height; ++y)
		memcpy((char *)lock.pBits + y * lock.Pitch, argb + y * width, (size_t)width * sizeof(UnsignedInt));
}

// Ronin @feature 24/12/2026 DX9: the wrapper's pool, as createVertexBuffer: a lockable default-pool texture on 9Ex.
Bool R3DPass::fillTexture(Texture *&texture, Int width, Int height, const UnsignedInt *argb)
{
	if (device() == NULL)
		return FALSE;
	DWORD usage = 0;
	const D3DPOOL pool = DX8Wrapper::_Get_Managed_Pool(D3DPOOL_MANAGED, &usage);
	IDirect3DTexture9 *d3d = d3dOf(texture);
	if (d3d == NULL && FAILED(device()->CreateTexture((UINT)width, (UINT)height, 1, usage, D3DFMT_A8R8G8B8, pool, &d3d, NULL)))
		d3d = NULL;
	texture = handleOf(d3d);
	D3DLOCKED_RECT lock;
	// Ronin @feature 25/12/2026 DX9: every texel is written: a dynamic texture (9Ex) is discarded, so nothing waits for the GPU.
	if (d3d == NULL || FAILED(d3d->LockRect(0, &lock, NULL, (usage & D3DUSAGE_DYNAMIC) ? D3DLOCK_DISCARD : 0)))
		return FALSE;
	copyRows(lock, width, height, argb);
	d3d->UnlockRect(0);
	return TRUE;
}

// Ronin @feature 25/12/2026 DX9: no discard: that is for a dynamic texture's top level alone.
Bool R3DPass::fillTexture(Texture *&texture, Int width, Int height, PixelFormat format, const void *pixels, Int levels)
{
	if (device() == NULL || pixels == NULL || width <= 0 || height <= 0 || levels <= 0)
		return FALSE;
	DWORD usage = 0;
	const D3DPOOL pool = DX8Wrapper::_Get_Managed_Pool(D3DPOOL_MANAGED, &usage);
	IDirect3DTexture9 *d3d = d3dOf(texture);
	if (d3d == NULL && FAILED(device()->CreateTexture((UINT)width, (UINT)height, (UINT)levels, usage, pixelFormatOf(format), pool, &d3d, NULL)))
		d3d = NULL;
	texture = handleOf(d3d);
	if (d3d == NULL)
		return FALSE;
	const size_t pixelBytes = (format == PIXEL_R32F) ? 4 : ((format == PIXEL_R8) ? 1 : 2);
	const char *from = (const char *)pixels;
	for (Int level = 0; level < levels; ++level)
	{
		D3DLOCKED_RECT lock;
		if (FAILED(d3d->LockRect((UINT)level, &lock, NULL, 0)))
			return FALSE;
		for (Int y = 0; y < height; ++y, from += (size_t)width * pixelBytes)
			memcpy((char *)lock.pBits + y * lock.Pitch, from, (size_t)width * pixelBytes);
		d3d->UnlockRect((UINT)level);
		width = (width > 1) ? width / 2 : 1;
		height = (height > 1) ? height / 2 : 1;
	}
	return TRUE;
}

Bool R3DPass::updateTexture(Texture *texture, Int x, Int y, Int width, Int height, const UnsignedInt *argb)
{
	const RECT part = { x, y, x + width, y + height };
	D3DLOCKED_RECT lock;
	if (texture == NULL || FAILED(d3dOf(texture)->LockRect(0, &lock, &part, 0)))
		return FALSE;
	copyRows(lock, width, height, argb);
	d3dOf(texture)->UnlockRect(0);
	return TRUE;
}

// Ronin @feature 24/12/2026 DX9: the smaller levels are D3DX's box filter; another backend makes its own.
Bool R3DPass::fillCube(Texture *&cube, Int size, const UnsignedInt *argb)
{
	if (device() == NULL)
		return FALSE;
	DWORD usage = 0;
	const D3DPOOL pool = DX8Wrapper::_Get_Managed_Pool(D3DPOOL_MANAGED, &usage);
	IDirect3DCubeTexture9 *d3d = static_cast<IDirect3DCubeTexture9 *>(d3dBaseOf(cube));
	if (d3d == NULL && FAILED(device()->CreateCubeTexture((UINT)size, 0, usage, D3DFMT_A8R8G8B8, pool, &d3d, NULL)))
		d3d = NULL;
	cube = handleOf(d3d);
	if (d3d == NULL)
		return FALSE;
	Bool ok = TRUE;
	for (Int face = 0; face < 6; ++face)
	{
		D3DLOCKED_RECT lock;
		if (FAILED(d3d->LockRect((D3DCUBEMAP_FACES)face, 0, &lock, NULL, 0)))
		{
			ok = FALSE;
			continue;
		}
		copyRows(lock, size, size, argb + face * size * size);
		d3d->UnlockRect((D3DCUBEMAP_FACES)face, 0);
	}
	return (SUCCEEDED(D3DXFilterTexture(d3d, NULL, 0, D3DX_FILTER_BOX)) && ok) ? TRUE : FALSE;
}

Bool R3DPass::createTarget(Texture *&texture, UnsignedInt width, UnsignedInt height, TargetFormat format)
{
	freeTexture(texture);
	IDirect3DTexture9 *d3d = NULL;
	if (device() == NULL || FAILED(device()->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, targetFormatOf(format), D3DPOOL_DEFAULT, &d3d, NULL)))
		d3d = NULL;
	texture = handleOf(d3d);
	return (texture != NULL) ? TRUE : FALSE;
}

static Bool formatUsable(D3DFORMAT format, DWORD usage, D3DRESOURCETYPE type = D3DRTYPE_TEXTURE)
{
	IDirect3D9 *d3d = NULL;
	if (device() == NULL || FAILED(device()->GetDirect3D(&d3d)) || d3d == NULL)
		return FALSE;
	D3DDEVICE_CREATION_PARAMETERS cp;
	D3DDISPLAYMODE mode;
	const Bool ok = (SUCCEEDED(device()->GetCreationParameters(&cp)) && SUCCEEDED(device()->GetDisplayMode(0, &mode)) &&
		SUCCEEDED(d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, mode.Format, usage, type, format))) ? TRUE : FALSE;
	d3d->Release();
	return ok;
}

static UnsignedInt formatSupport(D3DFORMAT format)
{
	static const struct { DWORD usage; UnsignedInt can; } ASK[] = {
		{ D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING, R3DPass::CAN_BLEND },
		{ D3DUSAGE_QUERY_FILTER, R3DPass::CAN_FILTER }, { D3DUSAGE_QUERY_VERTEXTEXTURE, R3DPass::CAN_VERTEX_READ } };
	UnsignedInt can = 0;
	for (Int i = 0; i < (Int)(sizeof(ASK) / sizeof(ASK[0])); ++i)
		if (formatUsable(format, ASK[i].usage))
			can |= ASK[i].can;
	return can;
}

// Ronin @feature 27/12/2026 DX9: D24S8, what the stock depth texture is made in; a size that is no power of two needs a GPU that takes one.
Bool R3DPass::shadowMapSupport(UnsignedInt size)
{
	D3DCAPS9 caps;
	if (!formatUsable(D3DFMT_D24S8, D3DUSAGE_DEPTHSTENCIL) || FAILED(device()->GetDeviceCaps(&caps)))
		return FALSE;
	return ((size & (size - 1)) == 0 || (caps.TextureCaps & D3DPTEXTURECAPS_POW2) == 0 || (caps.TextureCaps & D3DPTEXTURECAPS_NONPOW2CONDITIONAL) != 0) ? TRUE : FALSE;
}

UnsignedInt R3DPass::targetSupport(TargetFormat format)
{
	return formatSupport(targetFormatOf(format));
}

UnsignedInt R3DPass::textureSupport(PixelFormat format)
{
	return formatSupport(pixelFormatOf(format)) & (CAN_FILTER | CAN_VERTEX_READ);
}

void R3DPass::keepTexture(Texture *texture)
{
	if (texture != NULL)
		d3dBaseOf(texture)->AddRef();
}

void R3DPass::freeTexture(Texture *&texture)
{
	if (texture != NULL)
		d3dBaseOf(texture)->Release();
	texture = NULL;
}

// Ronin @feature 25/12/2026 DX9: ColorFill, not Clear: that one fills every bound target. The surface is let go.
static Bool fillSurface(IDirect3DSurface9 *surface, UnsignedInt argb)
{
	if (surface == NULL)
		return FALSE;
	const Bool ok = SUCCEEDED(device()->ColorFill(surface, NULL, (D3DCOLOR)argb)) ? TRUE : FALSE;
	surface->Release();
	return ok;
}

Bool R3DPass::fillTarget(TextureClass *target, UnsignedInt argb)
{
	return fillSurface((target != NULL && device() != NULL) ? target->Get_D3D_Surface_Level() : NULL, argb);
}

Bool R3DPass::fillTargetTexture(Texture *target, UnsignedInt argb)
{
	IDirect3DSurface9 *surface = NULL;
	if (target == NULL || device() == NULL || FAILED(d3dOf(target)->GetSurfaceLevel(0, &surface)))
		return FALSE;
	return fillSurface(surface, argb);
}

// Ronin @feature 27/12/2026 DX9: the wrapper's states, not a pass's: the stock renderer draws in between. The colour write is the frame's.
static Bool		s_depthScene = FALSE;
static DWORD	s_depthSceneWrite = 0;

// Ronin @perf 27/12/2026 DX9: D3D9 draws depth only beside a colour target of its size. 'NULL' is one without memory; a driver
// that has none gets a plain one, the same for every depth buffer.
static IDirect3DSurface9	*s_noColour = NULL;

void R3DPass::releaseNoColour(void)
{
	if (s_noColour != NULL)
		s_noColour->Release();
	s_noColour = NULL;
}

static IDirect3DSurface9 *noColour(UnsignedInt width, UnsignedInt height)
{
	D3DSURFACE_DESC desc;
	if (s_noColour != NULL && SUCCEEDED(s_noColour->GetDesc(&desc)) && desc.Width == width && desc.Height == height)
		return s_noColour;
	R3DPass::releaseNoColour();
	const D3DFORMAT none = (D3DFORMAT)MAKEFOURCC('N', 'U', 'L', 'L');
	if (!formatUsable(none, D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE) ||
		FAILED(device()->CreateRenderTarget(width, height, none, D3DMULTISAMPLE_NONE, 0, FALSE, &s_noColour, NULL)))
	{
		s_noColour = NULL;
		if (FAILED(device()->CreateRenderTarget(width, height, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_noColour, NULL)))
			s_noColour = NULL;
	}
	return s_noColour;
}

Bool R3DPass::beginDepthScene(ZTextureClass *depth)
{
	IDirect3DSurface9 *z = (device() != NULL && depth != NULL && depth->Peek_D3D_Base_Texture() != NULL) ? depth->Get_D3D_Surface_Level() : NULL;
	if (z == NULL)
		return FALSE;
	D3DSURFACE_DESC desc;
	IDirect3DSurface9 *colour = SUCCEEDED(z->GetDesc(&desc)) ? noColour(desc.Width, desc.Height) : NULL;
	if (colour == NULL)
	{
		z->Release();
		return FALSE;
	}
	if (!s_depthScene)
		device()->GetRenderState(D3DRS_COLORWRITEENABLE, &s_depthSceneWrite);
	else
		DX8Wrapper::Set_Render_Target((IDirect3DSurface8 *)NULL);		// the wrapper binds nothing while the colour target stays the same
	s_depthScene = TRUE;
	DX8Wrapper::Set_Render_Target(colour, z);
	z->Release();

	// Ronin @bugfix 16/08/2026 DX9: §29h-11 ROOT CAUSE. This pass runs BEFORE WW3D::Begin_Render, on
	// whatever state the projected-shadow render targets left on the device. With Z off there and the
	// wrapper cache believing it is on, every Set_DX8_Render_State(ZWRITEENABLE,TRUE) inside the scene
	// render is a silent no-op: colour rasterises perfectly, the depth surface keeps the clear value,
	// and the receiver reads "nothing occludes here" on every map. Invalidate so the cache is forced
	// to re-assert against the device (§12a), then state the three Z modes this pass requires.
	DX8Wrapper::Invalidate_Cached_Render_States();
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE,      D3DZB_TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,        D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0);
	// Ronin @bugfix 17/08/2026 §29h-6 DX9: NO rasteriser bias — four sites zero
	// D3DRS_SLOPESCALEDEPTHBIAS from inside the scene render, so it cannot survive. The bias lives on
	// the RECEIVER instead (getDepthBias). Doc §10.
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SLOPESCALEDEPTHBIAS, 0);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DEPTHBIAS,           0);

	// Far plane everywhere = "nothing occludes here". NOTE the 4th arg is dest_alpha, z is 5th.
	DX8Wrapper::Clear(false, true, Vector3(1.0f, 1.0f, 1.0f), 0.0f, 1.0f);
	return TRUE;
}

void R3DPass::endDepthScene(void)
{
	if (!s_depthScene)
		return;
	s_depthScene = FALSE;
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SLOPESCALEDEPTHBIAS, 0);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DEPTHBIAS,           0);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, s_depthSceneWrite);
	// Restores the back buffer AND the default depth buffer — the same call the water reflection
	// pass uses to come back (W3DWater.cpp:1521).
	DX8Wrapper::Set_Render_Target((IDirect3DSurface8 *)NULL);
}

// Ronin @diagnostic 27/12/2026 DX9: a timer has a set of queries for each frame the card may still be working on.
enum { TIMER_FRAMES = 4, MAX_TIMERS = 4 };
struct TimerFrame
{
	IDirect3DQuery9	*disjoint;							// TRUE = the card changed its clock: the frame's times are worth nothing
	IDirect3DQuery9	*frequency;
	IDirect3DQuery9	*marks[R3DPass::TIMER_MARKS];
	Bool			set[R3DPass::TIMER_MARKS];
	Bool			issued;
};
struct R3DPass::Timer
{
	TimerSpan	spans[TIMER_SPANS];
	Int			spanCount;
	float		ms[TIMER_SPANS];
	TimerFrame	frames[TIMER_FRAMES];
	Int			frame;
	Bool		made;
	Bool		tried;			// asked for once; again after releaseTimers
	Bool		open;			// between beginTimer and endTimer
};
static R3DPass::Timer	s_timers[MAX_TIMERS];
static Int				s_timerCount = 0;

R3DPass::Timer *R3DPass::createTimer(const TimerSpan *spans, Int count)
{
	if (s_timerCount >= MAX_TIMERS || count > TIMER_SPANS)
		return NULL;
	Timer *t = &s_timers[s_timerCount++];
	t->spanCount = count;
	for (Int i = 0; i < count; ++i)
	{
		t->spans[i] = spans[i];
		t->ms[i] = -1.0f;
	}
	return t;
}

static void releaseTimer(R3DPass::Timer &t)
{
	for (Int i = 0; i < TIMER_FRAMES; ++i)
	{
		TimerFrame &f = t.frames[i];
		if (f.disjoint != NULL)
			f.disjoint->Release();
		if (f.frequency != NULL)
			f.frequency->Release();
		for (Int m = 0; m < R3DPass::TIMER_MARKS; ++m)
			if (f.marks[m] != NULL)
				f.marks[m]->Release();
		memset(&f, 0, sizeof(f));
	}
	t.made = FALSE;
	t.open = FALSE;
}

void R3DPass::releaseTimers(void)
{
	for (Int i = 0; i < s_timerCount; ++i)
	{
		releaseTimer(s_timers[i]);
		s_timers[i].tried = FALSE;
	}
}

static void makeTimer(R3DPass::Timer &t)
{
	IDirect3DDevice9 *dev = device();
	if (t.tried || dev == NULL)
		return;
	t.tried = TRUE;
	t.made = TRUE;
	for (Int i = 0; i < TIMER_FRAMES && t.made; ++i)
	{
		TimerFrame &f = t.frames[i];
		t.made = (SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &f.disjoint)) &&
				  SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &f.frequency))) ? TRUE : FALSE;
		for (Int m = 0; m < R3DPass::TIMER_MARKS && t.made; ++m)
			t.made = SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &f.marks[m])) ? TRUE : FALSE;
	}
	if (!t.made)
		releaseTimer(t);
}

// Ronin @diagnostic 27/12/2026 DX9: a frame of TIMER_FRAMES ago into the spans, if the card has finished it; else it is let go.
static void readTimer(R3DPass::Timer &t, const TimerFrame &f)
{
	BOOL disjoint = TRUE;
	UINT64 frequency = 0, at[R3DPass::TIMER_MARKS] = { 0 };
	if (f.disjoint->GetData(&disjoint, sizeof(disjoint), 0) != S_OK || f.frequency->GetData(&frequency, sizeof(frequency), 0) != S_OK)
		return;
	for (Int m = 0; m < R3DPass::TIMER_MARKS; ++m)
		if (f.set[m] && f.marks[m]->GetData(&at[m], sizeof(at[m]), 0) != S_OK)
			return;
	if (disjoint || frequency == 0)
		return;
	for (Int i = 0; i < t.spanCount; ++i)
	{
		const Int from = t.spans[i].from, to = t.spans[i].to;
		if (!f.set[from] || !f.set[to] || at[to] < at[from])
		{
			t.ms[i] = -1.0f;
			continue;
		}
		const float ms = (float)((double)(at[to] - at[from]) * 1000.0 / (double)frequency);
		t.ms[i] = (t.ms[i] < 0.0f) ? ms : (t.ms[i] * 0.9f + ms * 0.1f);
	}
}

void R3DPass::beginTimer(Timer *t)
{
	if (t == NULL)
		return;
	endTimer(t);			// one left open
	makeTimer(*t);
	if (!t->made)
		return;
	TimerFrame &f = t->frames[t->frame];
	if (f.issued)
		readTimer(*t, f);
	f.issued = FALSE;
	for (Int m = 0; m < TIMER_MARKS; ++m)
		f.set[m] = FALSE;
	f.disjoint->Issue(D3DISSUE_BEGIN);
	t->open = TRUE;
	markTimer(t, 0);
}

void R3DPass::markTimer(Timer *t, Int mark)
{
	if (t == NULL || !t->open)
		return;
	TimerFrame &f = t->frames[t->frame];
	f.marks[mark]->Issue(D3DISSUE_END);
	f.set[mark] = TRUE;
}

void R3DPass::endTimer(Timer *t)
{
	if (t == NULL || !t->open)
		return;
	TimerFrame &f = t->frames[t->frame];
	f.frequency->Issue(D3DISSUE_END);
	f.disjoint->Issue(D3DISSUE_END);
	f.issued = TRUE;
	t->open = FALSE;
	t->frame = (t->frame + 1) % TIMER_FRAMES;
}

float R3DPass::timerMs(const Timer *t, Int span)
{
	return (t != NULL && t->made) ? t->ms[span] : -1.0f;
}

// Ronin @feature 23/12/2026 DX9: the states from the device, not the wrapper's cache (that holds a sentinel).
Bool R3DPass::begin(Bool keepConstants)
{
	IDirect3DDevice9 *dev = device();
	if (dev == NULL)
		return FALSE;
	for (Int i = 0; i < PASS_STATE_COUNT; ++i)
		dev->GetRenderState(PASS_STATES[i], &s_savedStates[i]);
	s_samplerSlots = 0;
	s_anisotropySlots = 0;
	s_textureSlots = 0;
	s_streams = 0;
	s_vertexSamplerSlots = 0;
	s_vertexTextureSlots = 0;
	s_indexOffset = 0;
	s_instances = 0;
	++s_passSerial;
	s_program = NULL;
	s_frameTarget = NULL;
	s_frameDepth = NULL;
	s_frameTarget1 = NULL;
	s_ownTarget1 = FALSE;
	s_targetSwitched = FALSE;
	s_ownDepth = FALSE;
	s_viewChanged = FALSE;
	s_scissorChanged = FALSE;
	s_stencilSaved = FALSE;
	s_haveViewport = SUCCEEDED(dev->GetViewport(&s_frameViewport)) ? TRUE : FALSE;
	s_constantsKept = (keepConstants && SUCCEEDED(dev->GetPixelShaderConstantF(0, &s_savedConstants[0][0], PS_CONSTANTS))) ? TRUE : FALSE;
	return TRUE;
}

static IDirect3DSurface9 *frameTarget(void)
{
	if (s_frameTarget == NULL && (FAILED(device()->GetRenderTarget(0, &s_frameTarget)) || s_frameTarget == NULL))
		s_frameTarget = NULL;
	return s_frameTarget;
}

// Ronin @feature 24/12/2026 DX9: the pass's second target off, target 1's write mask back.
static void ownTarget1Off(void)
{
	if (!s_ownTarget1)
		return;
	device()->SetRenderTarget(1, NULL);
	device()->SetRenderState(D3DRS_COLORWRITEENABLE1, s_savedWrite1);
	s_ownTarget1 = FALSE;
}

// Ronin @feature 25/12/2026 DX9: bound as target 1; the surface is let go.
static Bool bindTarget1(IDirect3DSurface9 *surface, UnsignedInt colorWrite)
{
	const Bool ok = (surface != NULL && SUCCEEDED(device()->SetRenderTarget(1, surface))) ? TRUE : FALSE;
	if (surface != NULL)
		surface->Release();
	if (!ok)
		return FALSE;
	if (!s_ownTarget1)
		device()->GetRenderState(D3DRS_COLORWRITEENABLE1, &s_savedWrite1);
	s_ownTarget1 = TRUE;
	device()->SetRenderState(D3DRS_COLORWRITEENABLE1, (DWORD)colorWrite);	// WRITE_* = D3DCOLORWRITEENABLE_* bits
	return TRUE;
}

Bool R3DPass::setSecondTarget(TextureClass *target, UnsignedInt colorWrite)
{
	if (target == NULL)
	{
		ownTarget1Off();
		return TRUE;
	}
	return bindTarget1(target->Get_D3D_Surface_Level(), colorWrite);
}

void R3DPass::setSecondTargetWrite(UnsignedInt colorWrite)
{
	if (s_ownTarget1)
		device()->SetRenderState(D3DRS_COLORWRITEENABLE1, (DWORD)colorWrite);
}

Bool R3DPass::setSecondTargetTexture(Texture *target, UnsignedInt colorWrite)
{
	if (target == NULL)
	{
		ownTarget1Off();
		return TRUE;
	}
	IDirect3DSurface9 *surface = NULL;
	if (FAILED(d3dOf(target)->GetSurfaceLevel(0, &surface)))
		return FALSE;
	return bindTarget1(surface, colorWrite);
}

// Ronin @feature 24/12/2026 DX9: the frame's own targets and depth back, as the pass found them.
static void frameTargetsBack(void)
{
	ownTarget1Off();
	if (!s_targetSwitched)
		return;
	IDirect3DDevice9 *dev = device();
	dev->SetRenderTarget(0, s_frameTarget);
	if (s_frameTarget1 != NULL)
	{
		dev->SetRenderTarget(1, s_frameTarget1);
		s_frameTarget1->Release();
		s_frameTarget1 = NULL;
	}
	dev->SetDepthStencilSurface(s_frameDepth);
	if (s_frameDepth != NULL)
	{
		s_frameDepth->Release();
		s_frameDepth = NULL;
	}
	s_targetSwitched = FALSE;
	s_ownDepth = FALSE;
}

// Ronin @feature 24/12/2026 DX9: the draws cover the whole of a target: its size as the viewport, no scissor or clip plane.
static void wholeTarget(IDirect3DSurface9 *surface)
{
	D3DSURFACE_DESC d;
	if (FAILED(surface->GetDesc(&d)))
		return;
	R3DPass::setView(0, 0, d.Width, d.Height);
}

void R3DPass::setView(UnsignedInt x, UnsignedInt y, UnsignedInt width, UnsignedInt height)
{
	const D3DVIEWPORT9 vp = { x, y, width, height, 0.0f, 1.0f };
	device()->SetViewport(&vp);
	device()->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
	device()->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
	s_viewChanged = TRUE;
}

// Ronin @bugfix 25/12/2026 DX9: the frame's scissor, for end(): read before a pass sets its own or binds another target
// (D3D9 resets it then).
static void keepScissor(void)
{
	if (!s_scissorChanged)
		s_scissorChanged = SUCCEEDED(device()->GetScissorRect(&s_frameScissor)) ? TRUE : FALSE;
}

void R3DPass::setScissor(UnsignedInt x, UnsignedInt y, UnsignedInt width, UnsignedInt height)
{
	keepScissor();
	const RECT part = { (LONG)x, (LONG)y, (LONG)(x + width), (LONG)(y + height) };
	device()->SetScissorRect(&part);
	device()->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
}

void R3DPass::clearScissor(void)
{
	device()->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
}

// Ronin @feature 24/12/2026 DX9: D3D9's Clear stops at the viewport, so at setView's part.
void R3DPass::clear(UnsignedInt argb)
{
	device()->Clear(0, NULL, D3DCLEAR_TARGET, (D3DCOLOR)argb, 1.0f, 0);
}

void R3DPass::clearDepth(void)
{
	device()->Clear(0, NULL, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
}

// Ronin @feature 24/12/2026 DX9: the frame's depth buffer (multisampled at times) and second target are the frame's size: both
// come off for another target.
static Bool bindTarget(IDirect3DSurface9 *surface, IDirect3DSurface9 *depth = NULL)
{
	IDirect3DDevice9 *dev = device();
	if (surface == NULL || frameTarget() == NULL)
		return FALSE;
	ownTarget1Off();
	if (!s_targetSwitched)
	{
		keepScissor();
		if (FAILED(dev->GetDepthStencilSurface(&s_frameDepth)))
			s_frameDepth = NULL;
		if (FAILED(dev->GetRenderTarget(1, &s_frameTarget1)))
			s_frameTarget1 = NULL;
		dev->SetDepthStencilSurface(NULL);
		if (s_frameTarget1 != NULL)
			dev->SetRenderTarget(1, NULL);
		s_targetSwitched = TRUE;
	}
	if (s_ownDepth)
		dev->SetDepthStencilSurface(NULL);
	s_ownDepth = FALSE;
	if (FAILED(dev->SetRenderTarget(0, surface)))
		return FALSE;
	if (depth != NULL)
	{
		if (FAILED(dev->SetDepthStencilSurface(depth)))
			return FALSE;
		s_ownDepth = TRUE;
	}
	wholeTarget(surface);
	return TRUE;
}

Bool R3DPass::setTarget(TextureClass *target)
{
	if (target == NULL)
	{
		if (frameTarget() == NULL)
			return FALSE;
		frameTargetsBack();
		wholeTarget(s_frameTarget);
		return TRUE;
	}
	IDirect3DSurface9 *surface = target->Get_D3D_Surface_Level();
	const Bool ok = bindTarget(surface);
	if (surface != NULL)
		surface->Release();
	return ok;
}

Bool R3DPass::setTarget(TextureClass *target, ZTextureClass *depth)
{
	IDirect3DSurface9 *surface = (target != NULL) ? target->Get_D3D_Surface_Level() : NULL;
	IDirect3DSurface9 *z = (depth != NULL) ? depth->Get_D3D_Surface_Level() : NULL;
	const Bool ok = (surface != NULL && z != NULL) ? bindTarget(surface, z) : FALSE;
	if (surface != NULL)
		surface->Release();
	if (z != NULL)
		z->Release();
	return ok;
}

Bool R3DPass::setTargetTexture(Texture *target)
{
	IDirect3DSurface9 *surface = NULL;
	if (target == NULL || FAILED(d3dOf(target)->GetSurfaceLevel(0, &surface)))
		return FALSE;
	const Bool ok = bindTarget(surface);
	surface->Release();
	return ok;
}

Bool R3DPass::setTargetWithFrameDepth(Texture *target)
{
	if (!setTargetTexture(target) || s_frameDepth == NULL || FAILED(device()->SetDepthStencilSurface(s_frameDepth)))
		return FALSE;
	s_ownDepth = TRUE;		// off again with the next target
	return TRUE;
}

Bool R3DPass::frameSize(UnsignedInt *width, UnsignedInt *height)
{
	IDirect3DSurface9 *frame = frameTarget();
	D3DSURFACE_DESC d;
	if (frame == NULL || FAILED(frame->GetDesc(&d)))
		return FALSE;
	*width = d.Width;
	*height = d.Height;
	return TRUE;
}

// Ronin @feature 24/12/2026 DX9: StretchRect resolves a multisampled frame.
static Bool copySurface(IDirect3DSurface9 *source, TextureClass *&copy)
{
	D3DSURFACE_DESC fd;
	if (source == NULL || FAILED(source->GetDesc(&fd)))
		return FALSE;
	WW3DFormat format = D3DFormat_To_WW3DFormat(fd.Format);
	if (format == WW3D_FORMAT_UNKNOWN)
		format = WW3D_FORMAT_A8R8G8B8;
	D3DSURFACE_DESC cd;
	IDirect3DTexture9 *have = (copy != NULL) ? copy->Peek_D3D_Texture() : NULL;
	if (have == NULL || FAILED(have->GetLevelDesc(0, &cd)) || cd.Width != fd.Width || cd.Height != fd.Height ||
		cd.Format != WW3DFormat_To_D3DFormat(format))
	{
		REF_PTR_RELEASE(copy);
		copy = NEW_REF(TextureClass, (fd.Width, fd.Height, format, MIP_LEVELS_1, TextureClass::POOL_DEFAULT, true));
		if (copy->Peek_D3D_Base_Texture() == NULL)
		{
			REF_PTR_RELEASE(copy);	// a macro with its own if - keep the braces
			return FALSE;
		}
	}
	IDirect3DSurface9 *dst = copy->Get_D3D_Surface_Level();
	const Bool ok = (dst != NULL && SUCCEEDED(device()->StretchRect(source, NULL, dst, NULL, D3DTEXF_NONE))) ? TRUE : FALSE;
	if (dst != NULL)
		dst->Release();
	return ok;
}

Bool R3DPass::copyFrame(TextureClass *&copy)
{
	return copySurface(frameTarget(), copy);
}

// Ronin @feature 25/12/2026 DX9: asks the device itself, not frameTarget: that one is held until end().
Bool R3DPass::copyFrame(Texture *&copy)
{
	IDirect3DSurface9 *frame = NULL, *dst = NULL;
	D3DSURFACE_DESC fd, cd;
	if (device() == NULL || FAILED(device()->GetRenderTarget(0, &frame)) || frame == NULL)
		return FALSE;
	Bool ok = SUCCEEDED(frame->GetDesc(&fd)) ? TRUE : FALSE;
	if (ok && (copy == NULL || FAILED(d3dOf(copy)->GetLevelDesc(0, &cd)) || cd.Width != fd.Width || cd.Height != fd.Height || cd.Format != fd.Format))
	{
		freeTexture(copy);
		IDirect3DTexture9 *d3d = NULL;
		if (FAILED(device()->CreateTexture(fd.Width, fd.Height, 1, D3DUSAGE_RENDERTARGET, fd.Format, D3DPOOL_DEFAULT, &d3d, NULL)))
			d3d = NULL;
		copy = handleOf(d3d);
	}
	ok = (ok && copy != NULL && SUCCEEDED(d3dOf(copy)->GetSurfaceLevel(0, &dst)) && SUCCEEDED(device()->StretchRect(frame, NULL, dst, NULL, D3DTEXF_NONE))) ? TRUE : FALSE;
	if (dst != NULL)
		dst->Release();
	frame->Release();
	return ok;
}

Bool R3DPass::copyTexture(TextureClass *&copy, Texture *source)
{
	IDirect3DSurface9 *surface = NULL;
	if (source == NULL || FAILED(d3dOf(source)->GetSurfaceLevel(0, &surface)))
		return FALSE;
	const Bool ok = copySurface(surface, copy);
	surface->Release();
	return ok;
}

Bool R3DPass::textureInfo(Texture *texture, TextureInfo &info)
{
	D3DSURFACE_DESC d;
	if (texture == NULL || FAILED(d3dOf(texture)->GetLevelDesc(0, &d)))
		return FALSE;
	info.width = d.Width;
	info.height = d.Height;
	info.levels = (Int)d3dOf(texture)->GetLevelCount();
	info.isFloat = (d.Format == D3DFMT_A16B16G16R16F) ? TRUE : FALSE;
	return TRUE;
}

Bool R3DPass::textureSize(Texture *texture, UnsignedInt *width, UnsignedInt *height)
{
	TextureInfo info;
	if (!textureInfo(texture, info))
		return FALSE;
	*width = info.width;
	*height = info.height;
	return TRUE;
}

// Ronin @feature 30/12/2026 DX9: the program's own. A code first in either case: the wrapper skips a declaration it takes for bound.
static void bindOwnLayout(const R3DPass::Program *program)
{
	DX8Wrapper::BindLayoutFVF((program->fvf != 0) ? program->fvf : D3DFVF_XYZ, "R3DPass");
	if (program->decl != NULL)
		DX8Wrapper::BindLayoutDecl(program->decl, "R3DPass");
}

// Ronin @feature 23/12/2026 DX9: the layout first - BindLayoutFVF clears the vertex shader.
void R3DPass::setProgram(const Program *program)
{
	bindOwnLayout(program);
	device()->SetVertexShader(program->vs);
	device()->SetPixelShader(program->ps);
	s_program = const_cast<Program *>(program);
	for (Int i = 0; i < s_program->bindingCount; ++i)
		s_program->bindings[i].uploaded = 0;	// a program bound anew takes its uniforms again
	s_uniformsSent = FALSE;
}

// Ronin @feature 26/12/2026 DX9: a state as begin() found it: the frame's.
static DWORD frameState(D3DRENDERSTATETYPE state)
{
	for (Int i = 0; i < PASS_STATE_COUNT; ++i)
		if (PASS_STATES[i] == state)
			return s_savedStates[i];
	return 0;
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
	dev->SetRenderState(D3DRS_COLORWRITEENABLE, s.frameOwn ? frameState(D3DRS_COLORWRITEENABLE) : (DWORD)s.colorWrite);	// WRITE_* = D3DCOLORWRITEENABLE_* bits
	dev->SetRenderState(D3DRS_STENCILENABLE, s.frameOwn ? frameState(D3DRS_STENCILENABLE) : FALSE);
	dev->SetRenderState(D3DRS_DEPTHBIAS, s.frameOwn ? frameState(D3DRS_DEPTHBIAS) : floatBits(s.depthBias));
	dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, s.frameOwn ? frameState(D3DRS_SLOPESCALEDEPTHBIAS) : floatBits(s.slopeBias));
}

// Ronin @feature 27/12/2026 DX9: D3D9 tells the two faces apart in its two-sided mode; a depth test that fails keeps the bits.
static DWORD stencilOpOf(R3DPass::StencilOp op)
{
	switch (op)
	{
		case R3DPass::STENCIL_UP:		return D3DSTENCILOP_INCR;
		case R3DPass::STENCIL_DOWN:		return D3DSTENCILOP_DECR;
		case R3DPass::STENCIL_REPLACE:	return D3DSTENCILOP_REPLACE;
		case R3DPass::STENCIL_ZERO:		return D3DSTENCILOP_ZERO;
		default:						return D3DSTENCILOP_KEEP;
	}
}

void R3DPass::setStencil(const Stencil &s)
{
	IDirect3DDevice9 *dev = device();
	if (!s_stencilSaved)
		for (Int i = 0; i < STENCIL_STATE_COUNT; ++i)
			dev->GetRenderState(STENCIL_STATES[i], &s_savedStencil[i]);
	s_stencilSaved = TRUE;
	dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
	dev->SetRenderState(D3DRS_TWOSIDEDSTENCILMODE, TRUE);
	dev->SetRenderState(D3DRS_STENCILREF, (DWORD)s.reference);
	dev->SetRenderState(D3DRS_STENCILMASK, (DWORD)s.readMask);
	dev->SetRenderState(D3DRS_STENCILWRITEMASK, (DWORD)s.writeMask);
	dev->SetRenderState(D3DRS_STENCILFUNC, compareOf(s.func));
	dev->SetRenderState(D3DRS_STENCILFAIL, stencilOpOf(s.fail));
	dev->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
	dev->SetRenderState(D3DRS_STENCILPASS, stencilOpOf(s.passCW));
	dev->SetRenderState(D3DRS_CCW_STENCILFUNC, compareOf(s.func));
	dev->SetRenderState(D3DRS_CCW_STENCILFAIL, stencilOpOf(s.fail));
	dev->SetRenderState(D3DRS_CCW_STENCILZFAIL, D3DSTENCILOP_KEEP);
	dev->SetRenderState(D3DRS_CCW_STENCILPASS, stencilOpOf(s.passCCW));
}

static void saveSampler(Int slot)
{
	const UnsignedInt bit = 1u << slot;
	if ((s_samplerSlots & bit) != 0)
		return;
	for (Int i = 0; i < SAMPLER_STATE_COUNT; ++i)
		device()->GetSamplerState((DWORD)slot, SAMPLER_STATES[i], &s_savedSamplers[slot][i]);
	s_samplerSlots |= bit;
}

void R3DPass::setSampler(Int slot, const Sampler &s)
{
	if (slot < 0 || slot >= MAX_SLOTS)
		return;
	IDirect3DDevice9 *dev = device();
	saveSampler(slot);
	const DWORD address = (s.address == ADDRESS_CLAMP) ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP;
	dev->SetSamplerState((DWORD)slot, D3DSAMP_ADDRESSU, address);
	dev->SetSamplerState((DWORD)slot, D3DSAMP_ADDRESSV, address);
	dev->SetSamplerState((DWORD)slot, D3DSAMP_MINFILTER,
		(s.minFilter == FILTER_POINT) ? D3DTEXF_POINT : ((s.minFilter == FILTER_ANISOTROPIC) ? D3DTEXF_ANISOTROPIC : D3DTEXF_LINEAR));
	if (s.minFilter == FILTER_ANISOTROPIC)
	{
		const UnsignedInt bit = 1u << slot;
		if ((s_anisotropySlots & bit) == 0)
			dev->GetSamplerState((DWORD)slot, D3DSAMP_MAXANISOTROPY, &s_savedAnisotropy[slot]);
		s_anisotropySlots |= bit;
		dev->SetSamplerState((DWORD)slot, D3DSAMP_MAXANISOTROPY, (s.maxAnisotropy > 1) ? (DWORD)s.maxAnisotropy : 1);
	}
	dev->SetSamplerState((DWORD)slot, D3DSAMP_MAGFILTER, (s.magFilter == FILTER_POINT) ? D3DTEXF_POINT : D3DTEXF_LINEAR);
	dev->SetSamplerState((DWORD)slot, D3DSAMP_MIPFILTER,
		(s.mip == MIP_LINEAR) ? D3DTEXF_LINEAR : ((s.mip == MIP_POINT) ? D3DTEXF_POINT : D3DTEXF_NONE));
}

// Ronin @feature 24/12/2026 DX9: the stock filter sets its own states (through the wrapper, as the stock draws do).
void R3DPass::setSampler(Int slot, TextureFilterClass &filter)
{
	if (slot < 0 || slot >= MAX_SLOTS)
		return;
	saveSampler(slot);
	filter.Apply((unsigned int)slot);
}

void R3DPass::setTexture(Int slot, Texture *texture)
{
	if (slot < 0 || slot >= MAX_SLOTS)
		return;
	device()->SetTexture((DWORD)slot, d3dBaseOf(texture));
	s_textureSlots |= 1u << slot;
}

// Ronin @feature 24/12/2026 DX9: vs_3_0's samplers sit at D3DVERTEXTEXTURESAMPLER0 and up, outside the wrapper's stages.
void R3DPass::setVertexSampler(Int slot, const Sampler &s)
{
	if (slot < 0 || slot >= VERTEX_SLOTS)
		return;
	IDirect3DDevice9 *dev = device();
	const DWORD stage = D3DVERTEXTEXTURESAMPLER0 + (DWORD)slot;
	const UnsignedInt bit = 1u << slot;
	if ((s_vertexSamplerSlots & bit) == 0)
	{
		for (Int i = 0; i < SAMPLER_STATE_COUNT; ++i)
			dev->GetSamplerState(stage, SAMPLER_STATES[i], &s_savedVertexSamplers[slot][i]);
		s_vertexSamplerSlots |= bit;
	}
	const DWORD address = (s.address == ADDRESS_CLAMP) ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP;
	dev->SetSamplerState(stage, D3DSAMP_ADDRESSU, address);
	dev->SetSamplerState(stage, D3DSAMP_ADDRESSV, address);
	dev->SetSamplerState(stage, D3DSAMP_MINFILTER, (s.minFilter == FILTER_POINT) ? D3DTEXF_POINT : D3DTEXF_LINEAR);
	dev->SetSamplerState(stage, D3DSAMP_MAGFILTER, (s.magFilter == FILTER_POINT) ? D3DTEXF_POINT : D3DTEXF_LINEAR);
	dev->SetSamplerState(stage, D3DSAMP_MIPFILTER,
		(s.mip == MIP_LINEAR) ? D3DTEXF_LINEAR : ((s.mip == MIP_POINT) ? D3DTEXF_POINT : D3DTEXF_NONE));
}

void R3DPass::setVertexTexture(Int slot, Texture *texture)
{
	if (slot < 0 || slot >= VERTEX_SLOTS)
		return;
	device()->SetTexture(D3DVERTEXTEXTURESAMPLER0 + (DWORD)slot, d3dBaseOf(texture));
	s_vertexTextureSlots |= 1u << slot;
}

void R3DPass::setBuffers(DX8VertexBufferClass *vertices, Int stride, DX8IndexBufferClass *indices)
{
	device()->SetStreamSource(0, vertices->Get_DX8_Vertex_Buffer(), 0, (UINT)stride);
	device()->SetIndices(indices->Get_DX8_Index_Buffer());
	s_indexOffset = 0;
}

// Ronin @feature 24/12/2026 DX9: as the wrapper binds them - the vertices at their offset in bytes, the indices' offset added
// at the draw.
void R3DPass::setBuffers(const DynamicVBAccessClass &vertices, const DynamicIBAccessClass &indices)
{
	const UINT stride = vertices.Get_Stride();
	device()->SetStreamSource(0, vertices.Get_D3D_VB(), (UINT)vertices.Get_VB_Offset() * stride, stride);
	device()->SetIndices(indices.Get_D3D_IB());
	s_indexOffset = (Int)indices.Get_IB_Offset();
}

void R3DPass::setBuffers(const Buffer *vertices, Int stride, const Buffer *indices)
{
	device()->SetStreamSource(0, vertices->vb, 0, (UINT)stride);
	device()->SetIndices(indices->ib);
	s_indexOffset = 0;
}

// Ronin @feature 26/12/2026 DX9: they are on the device already; their indices count from the buffer's start.
void R3DPass::setStockBuffers(void)
{
	s_indexOffset = 0;
}

// Ronin @feature 24/12/2026 DX9: the layout bind clears the vertex shader: the bound program's goes back on.
void R3DPass::setLayout(const Layout *layout)
{
	if (s_program == NULL)
		return;
	if (layout != NULL)
		DX8Wrapper::BindLayoutDecl(layout->decl, "R3DPass");
	else
		bindOwnLayout(s_program);
	device()->SetVertexShader(s_program->vs);
}

void R3DPass::setStream(Int stream, const Buffer *buffer, Int stride)
{
	if (stream < 1 || stream >= 16)
		return;
	device()->SetStreamSource((UINT)stream, (buffer != NULL) ? buffer->vb : NULL, 0, (UINT)stride);
	s_streams |= 1u << stream;
}

// Ronin @feature 26/12/2026 DX9: D3D9 repeats stream 0's indices once per copy and steps stream 1 a record a copy.
void R3DPass::setInstances(const Buffer *ring, Int offset, Int stride, Int count)
{
	IDirect3DDevice9 *dev = device();
	if (ring == NULL || count <= 0)
	{
		if (s_instances > 0)
		{
			dev->SetStreamSourceFreq(0, 1);
			dev->SetStreamSourceFreq(1, 1);
			dev->SetStreamSource(1, NULL, 0, 0);
		}
		s_instances = 0;
		return;
	}
	if (s_instances != count)
		dev->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | (UINT)count);
	if (s_instances == 0)
		dev->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
	dev->SetStreamSource(1, ring->vb, (UINT)offset, (UINT)stride);
	s_instances = count;
}

// Ronin @diagnostic 25/12/2026 DX9: the passes' draws in the panel's [DRAW] row too, under the caller's tag.
static void countDraw(Int primitives, Int vertices)
{
	Debug_Statistics::Record_DX8_Polys_And_Vertices(primitives, vertices, ShaderClass::_PresetOpaqueShader);
}

// Ronin @feature 23/12/2026 DX9: D3D9's UP draw; on D3D12 or bgfx a transient buffer.
void R3DPass::drawUP(Primitive prim, Int primitives, const void *vertices, Int stride)
{
	uploadUniforms();
	device()->DrawPrimitiveUP(primitiveOf(prim), (UINT)primitives, vertices, (UINT)stride);
	countDraw(primitives, (prim == PRIM_TRIANGLE_STRIP) ? primitives + 2 : primitives * 3);
}

void R3DPass::drawIndexedUP(Primitive prim, Int vertexCount, Int primitives, const UnsignedShort *indices, const void *vertices, Int stride)
{
	uploadUniforms();
	device()->DrawIndexedPrimitiveUP(primitiveOf(prim), 0, (UINT)vertexCount, (UINT)primitives, indices, D3DFMT_INDEX16, vertices, (UINT)stride);
	countDraw(primitives, vertexCount);
}

void R3DPass::drawIndexed(Primitive prim, Int baseVertex, Int vertexCount, Int startIndex, Int primitives, Int firstVertex)
{
	uploadUniforms();
	const Int first = startIndex + s_indexOffset;
	device()->DrawIndexedPrimitive(primitiveOf(prim), baseVertex, (UINT)firstVertex, (UINT)vertexCount, (UINT)first, (UINT)primitives);
	if (s_instances > 0)	// Ronin @feature 26/12/2026 DX9: one draw, all its copies' triangles
		Debug_Statistics::Record_Instanced_Draw(primitives * s_instances, vertexCount * s_instances);
	else
		countDraw(primitives, vertexCount);
}

// Ronin @feature 23/12/2026 DX9: no programs, the bound slots empty, its states and samplers as they were, and the
// wrapper's caches dropped (its stream too) so its next draws set their own.
void R3DPass::end(void)
{
	IDirect3DDevice9 *dev = device();
	setInstances(NULL, 0, 0, 0);
	dev->SetVertexShader(NULL);
	dev->SetPixelShader(NULL);
	for (Int i = 0; i < PASS_STATE_COUNT; ++i)
		dev->SetRenderState(PASS_STATES[i], s_savedStates[i]);
	if (s_stencilSaved)		// Ronin @feature 27/12/2026 DX9: likewise
		for (Int i = 0; i < STENCIL_STATE_COUNT; ++i)
			dev->SetRenderState(STENCIL_STATES[i], s_savedStencil[i]);
	s_stencilSaved = FALSE;
	for (Int slot = 0; slot < MAX_SLOTS; ++slot)
	{
		const UnsignedInt bit = 1u << slot;
		if ((s_textureSlots & bit) != 0)
			dev->SetTexture((DWORD)slot, NULL);
		if ((s_samplerSlots & bit) != 0)
			for (Int i = 0; i < SAMPLER_STATE_COUNT; ++i)
				dev->SetSamplerState((DWORD)slot, SAMPLER_STATES[i], s_savedSamplers[slot][i]);
		if ((s_anisotropySlots & bit) != 0)
			dev->SetSamplerState((DWORD)slot, D3DSAMP_MAXANISOTROPY, s_savedAnisotropy[slot]);
	}
	for (Int slot = 0; slot < VERTEX_SLOTS; ++slot)
	{
		const UnsignedInt bit = 1u << slot;
		const DWORD stage = D3DVERTEXTEXTURESAMPLER0 + (DWORD)slot;
		if ((s_vertexTextureSlots & bit) != 0)
			dev->SetTexture(stage, NULL);
		if ((s_vertexSamplerSlots & bit) != 0)
			for (Int i = 0; i < SAMPLER_STATE_COUNT; ++i)
				dev->SetSamplerState(stage, SAMPLER_STATES[i], s_savedVertexSamplers[slot][i]);
	}
	for (Int stream = 1; stream < 16; ++stream)
		if ((s_streams & (1u << stream)) != 0)
			dev->SetStreamSource((UINT)stream, NULL, 0, 0);
	frameTargetsBack();
	if (s_viewChanged && s_haveViewport)
		dev->SetViewport(&s_frameViewport);
	s_viewChanged = FALSE;
	if (s_scissorChanged)		// after the targets: binding one resets it
		dev->SetScissorRect(&s_frameScissor);
	s_scissorChanged = FALSE;
	if (s_constantsKept)
		dev->SetPixelShaderConstantF(0, &s_savedConstants[0][0], PS_CONSTANTS);
	s_constantsKept = FALSE;
	if (s_frameTarget != NULL)
	{
		s_frameTarget->Release();
		s_frameTarget = NULL;
	}
	s_samplerSlots = 0;
	s_anisotropySlots = 0;
	s_textureSlots = 0;
	s_streams = 0;
	s_vertexSamplerSlots = 0;
	s_vertexTextureSlots = 0;
	s_indexOffset = 0;
	s_program = NULL;
	DX8Wrapper::Invalidate_Cached_Render_States();
}
