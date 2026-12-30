/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the pass layer - what our passes ask of the GPU, behind one small interface (docs/PassLayer_Design.md).
*/

// Ronin @feature 23/12/2026 DX9: the pass layer. Our passes call these, not the device; R3DPass.cpp is the D3D9
// version, and a D3D12 or bgfx version implements the same calls.
#pragma once

#include "Lib/BaseType.h"

class TextureBaseClass;
class TextureClass;
class ZTextureClass;
class DX8VertexBufferClass;
class DX8IndexBufferClass;
class DynamicVBAccessClass;
class DynamicIBAccessClass;
class Matrix3D;
class TextureFilterClass;

namespace R3DPass
{
	enum Stage		{ STAGE_VERTEX, STAGE_PIXEL };
	enum Primitive	{ PRIM_TRIANGLE_LIST, PRIM_TRIANGLE_STRIP };
	enum Blend		{ BLEND_ZERO, BLEND_ONE, BLEND_SRC_ALPHA, BLEND_INV_SRC_ALPHA, BLEND_SRC_COLOR, BLEND_DEST_COLOR,
					  BLEND_DEST_ALPHA, BLEND_INV_DEST_ALPHA, BLEND_INV_SRC_COLOR };
	enum Compare	{ CMP_LESS_EQUAL, CMP_LESS, CMP_EQUAL, CMP_GREATER_EQUAL, CMP_ALWAYS, CMP_NEVER, CMP_GREATER, CMP_NOT_EQUAL };
	enum Cull		{ CULL_NONE, CULL_CW, CULL_CCW };
	enum Filter		{ FILTER_POINT, FILTER_LINEAR, FILTER_ANISOTROPIC };	// Ronin @feature 25/12/2026 DX9: the last one for minFilter alone
	enum Mip		{ MIP_NONE, MIP_POINT, MIP_LINEAR };
	enum Address	{ ADDRESS_WRAP, ADDRESS_CLAMP };
	enum UniformType	{ UNIFORM_VEC4, UNIFORM_MAT4 };
	enum TargetFormat	{ TARGET_RGBA8, TARGET_RGBA16F };
	enum PixelFormat	{ PIXEL_R32F, PIXEL_R8, PIXEL_RG8S };	// Ronin @feature 25/12/2026 DX9: a float; a byte; two signed bytes
	enum ElementType	{ ELEMENT_FLOAT2, ELEMENT_FLOAT3, ELEMENT_COLOR, ELEMENT_FLOAT4 };
	enum ElementUsage	{ USAGE_POSITION, USAGE_COLOR, USAGE_TEXCOORD, USAGE_NORMAL };
	enum			{ WRITE_R = 1, WRITE_G = 2, WRITE_B = 4, WRITE_A = 8, WRITE_RGB = 7, WRITE_RGBA = 15 };
	enum			{ MAX_SLOTS = 16 };

	// Ronin @feature 23/12/2026 DX9: a pass's state, set whole. Blend adds, colour and alpha alike; alpha test and fog
	// stay off in a pass (an alpha test is clip() in its program), the stencil too without setStencil.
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
		// Ronin @feature 26/12/2026 DX9: TRUE = the colour write, the depth bias and the stencil stay the frame's (begin() found them): for a pass
		// that draws the scene's own objects, in its depth passes and its stencil marks too. Left out = FALSE.
		Bool		frameOwn;
	};

	// Ronin @feature 27/12/2026 DX9: the 8 bits a pixel keeps beside its depth: a test and a count, for a pass that marks pixels first and colours
	// the marked ones after. Both faces of a triangle at once, by the way they turn on the screen.
	enum StencilOp	{ STENCIL_KEEP, STENCIL_UP, STENCIL_DOWN, STENCIL_REPLACE, STENCIL_ZERO };	// one more, one less (past the end it goes round), the reference, 0
	struct Stencil
	{
		Compare		func;			// the reference against the pixel's bits, readMask's of both: CMP_LESS_EQUAL = reference <= pixel
		UnsignedInt	reference;
		UnsignedInt	readMask;
		UnsignedInt	writeMask;		// the bits a count may change
		StencilOp	passCW;			// where this test and the depth test both pass
		StencilOp	passCCW;
		StencilOp	fail;			// where this test fails, both faces; where the depth test alone does the bits stay
	};

	// Ronin @feature 23/12/2026 DX9: how a texture slot samples: its filters, the mip filter, wrap or clamp (u and v alike).
	struct Sampler
	{
		Filter		minFilter;
		Filter		magFilter;
		Mip			mip;
		Address		address;
		Int			maxAnisotropy;		// Ronin @feature 25/12/2026 DX9: FILTER_ANISOTROPIC's; left out = 0, not read
	};

	// Ronin @feature 24/12/2026 DX9: one attribute of a vertex layout: its stream, byte offset, type, usage and index.
	struct LayoutElement
	{
		Int				stream;
		Int				offset;
		ElementType		type;
		ElementUsage	usage;
		Int				index;
	};

	// Ronin @feature 30/12/2026 DX9: the vertices most passes draw, packed on stream 0: a place, then what the name says, in its order.
	const LayoutElement LAYOUT_XYZ[] = { { 0, 0, ELEMENT_FLOAT3, USAGE_POSITION, 0 } };
	const LayoutElement LAYOUT_XYZ_UV[] = { { 0, 0, ELEMENT_FLOAT3, USAGE_POSITION, 0 }, { 0, 12, ELEMENT_FLOAT2, USAGE_TEXCOORD, 0 } };
	const LayoutElement LAYOUT_XYZ_COLOR_UV[] = { { 0, 0, ELEMENT_FLOAT3, USAGE_POSITION, 0 }, { 0, 12, ELEMENT_COLOR, USAGE_COLOR, 0 },
		{ 0, 16, ELEMENT_FLOAT2, USAGE_TEXCOORD, 0 } };
	const LayoutElement LAYOUT_XYZ_COLOR_UV2[] = { { 0, 0, ELEMENT_FLOAT3, USAGE_POSITION, 0 }, { 0, 12, ELEMENT_COLOR, USAGE_COLOR, 0 },
		{ 0, 16, ELEMENT_FLOAT2, USAGE_TEXCOORD, 0 }, { 0, 24, ELEMENT_FLOAT2, USAGE_TEXCOORD, 1 } };
	const LayoutElement LAYOUT_XYZ_NORMAL_UV[] = { { 0, 0, ELEMENT_FLOAT3, USAGE_POSITION, 0 }, { 0, 12, ELEMENT_FLOAT3, USAGE_NORMAL, 0 },
		{ 0, 24, ELEMENT_FLOAT2, USAGE_TEXCOORD, 0 } };
	const LayoutElement LAYOUT_XYZ_NORMAL_COLOR_UV[] = { { 0, 0, ELEMENT_FLOAT3, USAGE_POSITION, 0 }, { 0, 12, ELEMENT_FLOAT3, USAGE_NORMAL, 0 },
		{ 0, 24, ELEMENT_COLOR, USAGE_COLOR, 0 }, { 0, 28, ELEMENT_FLOAT2, USAGE_TEXCOORD, 0 } };
	const LayoutElement LAYOUT_XYZ_NORMAL_COLOR_UV2[] = { { 0, 0, ELEMENT_FLOAT3, USAGE_POSITION, 0 }, { 0, 12, ELEMENT_FLOAT3, USAGE_NORMAL, 0 },
		{ 0, 24, ELEMENT_COLOR, USAGE_COLOR, 0 }, { 0, 28, ELEMENT_FLOAT2, USAGE_TEXCOORD, 0 }, { 0, 36, ELEMENT_FLOAT2, USAGE_TEXCOORD, 1 } };

	// Ronin @feature 23/12/2026 DX9: a vertex + pixel program and the vertex layout it reads (the backend's own).
	struct Program;

	// Ronin @feature 29/12/2026 DX9: a texture as the backend holds it: a picture, a cube, a target or a depth texture. A pass keeps the pointer
	// and hands it to these calls, nothing else. NULL = none.
	struct Texture;

	// Ronin @feature 24/12/2026 DX9: a vertex layout over several streams, for a draw that reads more than its program's
	// own; and a pass's own vertex buffer, filled from the CPU and kept over a device reset.
	struct Layout;
	struct Buffer;
	Layout	*createLayout(const LayoutElement *elements, Int count);
	void	freeLayout(Layout *&layout);
	Buffer	*createVertexBuffer(Int bytes);
	// Ronin @feature 25/12/2026 DX9: made once from the CPU and never filled again; indices go 16-bit where they fit. In a pass or not.
	Buffer	*createVertexBuffer(const void *vertices, Int bytes);
	Buffer	*createIndexBuffer(const Int *indices, Int count);
	Bool	updateBuffer(Buffer *buffer, const void *data, Int bytes);
	void	freeBuffer(Buffer *&buffer);
	// Ronin @feature 26/12/2026 DX9: many copies of a mesh in one draw (setInstances), each reading a record of its own: its place, its light. The
	// records go into a ring, its owner's to free before a device reset: room for `count` of them and their offset, NULL = none.
	Buffer	*createInstanceBuffer(Int bytes);
	void	*openInstances(Buffer *ring, Int stride, Int count, Int *offset);
	void	closeInstances(Buffer *ring);

	// Ronin @feature 23/12/2026 DX9: a shader constant by its name in the program, as bgfx has them: vec4s or mat4s. One
	// per name, kept for the game's life. A mat4 = the 4 float4s the program reads (viewProjection's layout).
	struct Uniform;
	Uniform	*createUniform(const char *name, UniformType type, Int count);

	// Ronin @feature 23/12/2026 DX9: both programs, or NULL (nothing created). Files through readShaderFile: loose or in
	// a .big. Ronin @feature 30/12/2026 DX9: its vertices as a list, one of the LAYOUT_ ones or the pass's own.
	Program	*loadProgram(const char *vsFile, const char *psFile, const LayoutElement *elements, Int count);
	template <Int N> Program *loadProgram(const char *vsFile, const char *psFile, const LayoutElement (&elements)[N])
	{
		return loadProgram(vsFile, psFile, elements, N);
	}
	void	freeProgram(Program *&program);

	// Ronin @feature 24/12/2026 DX9: textures a pass makes on the CPU, outside begin() / end(). Pixels are ARGB, 8 bits each,
	// rows from the top. fill makes the texture when it is NULL; FALSE = not filled.
	// Ronin @bugfix 25/12/2026 DX9: a stock texture's own, loaded again when a device reset has let it go. NULL = none.
	Texture	*stockTexture(TextureClass *texture);
	Texture	*peekTexture(const TextureBaseClass *texture);		// Ronin @feature 29/12/2026 DX9: likewise as it stands, a depth texture's too: nothing is loaded
	// Ronin @feature 29/12/2026 DX9: the picture the scene is redirected into; the scene's depth while no draw tests against it, NULL else.
	Texture	*sceneColour(void);
	Texture	*sceneDepth(void);
	// Ronin @feature 30/12/2026 DX9: the scene's depth a program can read. One owner opens it before the scene draws and closes it after the last
	// reader. FALSE = the GPU cannot, it is open already, or the frame is multisampled.
	Bool	sceneDepthSupport(void);
	Bool	openSceneDepth(void);
	void	closeSceneDepth(void);
	// Ronin @feature 30/12/2026 DX9: sceneDepth() has it from suspend to resume, and no draw tests against it. FALSE = none to read: no resume.
	Bool	suspendSceneDepth(void);
	void	resumeSceneDepth(void);
	// Ronin @feature 30/12/2026 DX9: a multisampled frame's: the scene drawn once more between begin and end, for this depth alone; after freeze a
	// draw leaves it as it is. FALSE = not multisampled, or not possible. The target beside it, for a readout: 0 none, 1 takes no memory, 2 a real one.
	Bool	beginDepthPrepass(void);
	void	freezeDepthPrepass(void);
	void	endDepthPrepass(void);
	Int		depthPrepassTarget(void);
	Bool	remakeSceneColour(Bool isFloat);					// in HDR's 16-bit float, or the frame's own format again; FALSE = refused
	void	showTexture(TextureClass *texture, Texture *shown);	// Ronin @feature 29/12/2026 DX9: a stock texture draws with this one from now on; it takes a reference
	// Ronin @feature 29/12/2026 DX9: a stock texture's top level as the CPU may read it, in its own format, from open to close.
	struct Pixels	{ const void *bits; Int pitch; UnsignedInt width, height, pixelBytes; };
	Bool	openPixels(TextureClass *texture, Pixels &pixels);
	void	closePixels(TextureClass *texture);
	UnsignedInt	*readPixels(TextureClass *texture, Int *width, Int *height);	// a stock texture's top level, delete [] it; NULL = missing
	Bool	fillTexture(Texture *&texture, Int width, Int height, const UnsignedInt *argb);	// one level
	Bool	updateTexture(Texture *texture, Int x, Int y, Int width, Int height, const UnsignedInt *argb);	// part of one fillTexture made
	// Ronin @feature 25/12/2026 DX9: pixels of another kind; `levels` sizes one after the other, each half the one before.
	Bool	fillTexture(Texture *&texture, Int width, Int height, PixelFormat format, const void *pixels, Int levels = 1);
	Bool	fillCube(Texture *&cube, Int size, const UnsignedInt *argb);	// +x -x +y -y +z -z in a row; makes the smaller levels
	// Ronin @feature 24/12/2026 DX9: a pass's own render target. Not rebuilt over a reset: its owner frees it before one.
	Bool	createTarget(Texture *&texture, UnsignedInt width, UnsignedInt height, TargetFormat format);
	// Ronin @feature 25/12/2026 DX9: a whole render target in one colour, ARGB, in a pass or not; what is bound stays as it is.
	Bool	fillTarget(TextureClass *target, UnsignedInt argb);
	Bool	fillTargetTexture(Texture *target, UnsignedInt argb);	// one of createTarget's
	// Ronin @feature 25/12/2026 DX9: what the GPU does with a target of this format: blends into it, samples it smoothly, reads it in
	// a vertex program. Asked of the driver each time: keep the answer.
	enum	{ CAN_BLEND = 1, CAN_FILTER = 2, CAN_VERTEX_READ = 4 };
	UnsignedInt	targetSupport(TargetFormat format);
	UnsignedInt	textureSupport(PixelFormat format);		// likewise a filled texture: CAN_FILTER, CAN_VERTEX_READ
	// Ronin @feature 27/12/2026 DX9: a depth buffer of this size that a program reads through the GPU's own compare: a shadow map.
	Bool	shadowMapSupport(UnsignedInt size);
	void	keepTexture(Texture *texture);		// Ronin @feature 29/12/2026 DX9: one more owner, NULL = nothing; each gives its own up with freeTexture
	void	freeTexture(Texture *&texture);

	Bool	ready(void);					// a device to draw with
	// Ronin @feature 24/12/2026 DX9: the frame as it is bound now, inside a pass or not. isFloat = HDR's 16-bit float.
	// Ronin @feature 25/12/2026 DX9: target = which one it is: only to compare, the same value = the same target.
	// Ronin @feature 25/12/2026 DX9: view* = the part of it the draws cover, in pixels.
	struct FrameInfo { UnsignedInt width, height; Bool multisampled; Bool isFloat; const void *target; UnsignedInt viewX, viewY, viewWidth, viewHeight; };
	Bool	frameInfo(FrameInfo &info);
	Bool	multisampling(void);			// Ronin @feature 30/12/2026 DX9: the frames of this device are: the MSAA setting
	void	refreshStockStates(void);		// Ronin @feature 30/12/2026 DX9: the stock renderer sets all its states again at its next draw
	Bool	secondTargetBound(void);		// TRUE inside another pass that binds two targets (TAA's masks)
	Bool	twoTargets(void);				// Ronin @feature 25/12/2026 DX9: the GPU can draw into two targets at once, blending into both
	Bool	instancing(void);				// Ronin @feature 29/12/2026 DX9: the GPU can draw many copies in one draw (setInstances)
	// Ronin @feature 29/12/2026 DX9: a part of a target, in pixels; the one the stock renderer's draws cover now.
	struct View		{ UnsignedInt X, Y, Width, Height; };
	Bool	frameView(View &view);
	void	setFrameView(const View &view);	// not inside a pass
	void	setMipBias(float bias);			// Ronin @feature 29/12/2026 DX9: every pixel slot's, for all draws, until set again or a device reset

	// Ronin @feature 23/12/2026 DX9: the scene's camera, TAA's jitter in it, transposed for the shader's rows: view x
	// projection, or world x view x projection.
	void	viewProjection(float out[16]);
	void	worldViewProjection(const Matrix3D &world, float out[16]);
	void	worldViewProjection(float out[16]);		// the stock renderer's current world
	void	eyePosition(float out[4]);				// the camera's position in the world, w 0
	void	view(float out[16]);					// Ronin @feature 26/12/2026 DX9: the camera's view alone, transposed likewise
	void	projection(float out[16]);				// Ronin @feature 27/12/2026 DX9: its projection alone, likewise

	// Ronin @feature 27/12/2026 DX9: round the stock renderer's own draws, not inside a pass: the scene once more, for its depth alone. Binds and
	// clears the depth buffer; no colour, no depth bias. Once for each buffer, then endDepthScene() for the frame's own again.
	Bool	beginDepthScene(ZTextureClass *depth);
	void	endDepthScene(void);
	void	releaseNoColour(void);					// Ronin @perf 27/12/2026 DX9: what D3D9 binds beside such a depth buffer: before a device reset

	// Ronin @feature 23/12/2026 DX9: begin() reads what a pass may change from the device; end() puts it back and hands
	// the device to the stock renderer. keepConstants: the pixel constants too, for a pass among draws that set their own once.
	Bool	begin(Bool keepConstants = FALSE);
	void	setProgram(const Program *program);
	// Ronin @feature 23/12/2026 DX9: between begin() and the draw; a pass sets every uniform its programs read - one
	// it leaves unset keeps what the backend held. D3D9 uploads at the draw what the program's constant table names.
	void	setUniform(Uniform *uniform, const float *data, Int count);
	void	setState(const State &state);
	void	setStencil(const Stencil &stencil);									// Ronin @feature 27/12/2026 DX9: after setState, which leaves it off
	void	setSampler(Int slot, const Sampler &sampler);
	void	setSampler(Int slot, TextureFilterClass &filter);					// a stock texture's own filter
	void	setTexture(Int slot, Texture *texture);								// NULL = none
	// Ronin @feature 24/12/2026 DX9: the vertex program's own textures and samplers (vs_3_0 reads them), slots 0-3.
	void	setVertexSampler(Int slot, const Sampler &sampler);
	void	setVertexTexture(Int slot, Texture *texture);
	void	setBuffers(DX8VertexBufferClass *vertices, Int stride, DX8IndexBufferClass *indices);
	// Ronin @feature 24/12/2026 DX9: the stock renderer's per-draw buffers; drawIndexed counts from their start.
	void	setBuffers(const DynamicVBAccessClass &vertices, const DynamicIBAccessClass &indices);
	void	setBuffers(const Buffer *vertices, Int stride, const Buffer *indices);	// Ronin @feature 25/12/2026 DX9: a pass's own two
	// Ronin @feature 26/12/2026 DX9: the two the stock renderer has bound: viewProjection() before begin() brings its pending ones to the device.
	void	setStockBuffers(void);
	void	setLayout(const Layout *layout);									// after setProgram; NULL = the program's own
	void	setStream(Int stream, const Buffer *buffer, Int stride);			// streams 1 and up; 0 is setBuffers'
	// Ronin @feature 26/12/2026 DX9: drawIndexed draws `count` copies, their records on stream 1 from `offset` on; NULL or 0 = one, without records.
	void	setInstances(const Buffer *ring, Int offset, Int stride, Int count);

	// Ronin @feature 24/12/2026 DX9: targets are stock render-target textures (the texture manager rebuilds them over a
	// reset). NULL = the frame's own target; end() puts it and its viewport back. The draws then cover the whole target,
	// no scissor or clip plane; another target has no depth buffer and no second target. FALSE = not bound: do not draw.
	Bool	setTarget(TextureClass *target);
	Bool	setTarget(TextureClass *target, ZTextureClass *depth);	// Ronin @feature 25/12/2026 DX9: with a depth buffer of its own
	Bool	setTargetTexture(Texture *target);				// one of createTarget's
	// Ronin @feature 25/12/2026 DX9: likewise, tested against the frame's own depth buffer: a target of the frame's size, not multisampled.
	Bool	setTargetWithFrameDepth(Texture *target);
	// Ronin @feature 24/12/2026 DX9: the draws cover this part of the bound target (pixels), until setTarget or end(); no
	// scissor or clip plane. clear fills that part with one colour, ARGB.
	void	setView(UnsignedInt x, UnsignedInt y, UnsignedInt width, UnsignedInt height);
	// Ronin @feature 25/12/2026 DX9: after setTarget / setView, which take it off: draws stop at these pixels of the target.
	void	setScissor(UnsignedInt x, UnsignedInt y, UnsignedInt width, UnsignedInt height);
	void	clearScissor(void);
	void	clear(UnsignedInt argb);
	void	clearDepth(void);								// the own depth buffer, to the far plane
	// Ronin @feature 24/12/2026 DX9: what the program writes to COLOR1: a target beside the bound one, its size, written where
	// colorWrite says, until setTarget, end() or NULL. Not for a frame that has a second target or is multisampled.
	// Ronin @feature 25/12/2026 DX9: outside a pass too, round the stock renderer's own draws: NULL after them, no pass between.
	Bool	setSecondTarget(TextureClass *target, UnsignedInt colorWrite);
	Bool	setSecondTargetTexture(Texture *target, UnsignedInt colorWrite);	// one of createTarget's
	void	setSecondTargetWrite(UnsignedInt colorWrite);	// Ronin @feature 26/12/2026 DX9: another write mask for the bound one; none bound = nothing
	Bool	frameSize(UnsignedInt *width, UnsignedInt *height);
	Bool	copyFrame(TextureClass *&copy);					// the frame as it stands; (re)made at its size and format
	// Ronin @feature 25/12/2026 DX9: in a pass or not: the frame into a target of the pass's own, in the frame's exact format (HDR's
	// float too). Its owner frees it before a reset, as createTarget's.
	Bool	copyFrame(Texture *&copy);
	Bool	copyTexture(TextureClass *&copy, Texture *source);	// likewise, another render target
	Bool	textureSize(Texture *texture, UnsignedInt *width, UnsignedInt *height);
	struct TextureInfo	{ UnsignedInt width, height; Int levels; Bool isFloat; };		// Ronin @feature 29/12/2026 DX9: isFloat = 16-bit float
	Bool	textureInfo(Texture *texture, TextureInfo &info);
	void	drawUP(Primitive prim, Int primitives, const void *vertices, Int stride);	// vertices from memory
	void	drawIndexedUP(Primitive prim, Int vertexCount, Int primitives, const UnsignedShort *indices, const void *vertices, Int stride);
	// Ronin @feature 26/12/2026 DX9: the indices name vertexCount vertices from firstVertex on.
	void	drawIndexed(Primitive prim, Int baseVertex, Int vertexCount, Int startIndex, Int primitives, Int firstVertex = 0);
	void	end(void);

	// Ronin @diagnostic 27/12/2026 DX9: the graphics card's own time between marks of a frame, in a pass or out, read some frames later so nothing
	// waits. beginTimer sets mark 0. timerMs: a span's milliseconds, eased; -1 = a mark was not set, or the card cannot tell.
	enum			{ TIMER_MARKS = 5, TIMER_SPANS = 3 };
	struct Timer;
	struct TimerSpan	{ Int from; Int to; };
	Timer	*createTimer(const TimerSpan *spans, Int count);		// once; never freed
	void	beginTimer(Timer *timer);
	void	markTimer(Timer *timer, Int mark);						// nothing outside beginTimer .. endTimer
	void	endTimer(Timer *timer);
	float	timerMs(const Timer *timer, Int span);
	void	releaseTimers(void);									// before a device reset, all of them; each comes back at its next begin
}
