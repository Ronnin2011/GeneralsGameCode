/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

// Ronin @feature 28/10/2026 DX9: RmlUi's renderer. Ported from tintinhamans' GeneralsGameCode fork (arctic/go/feat/rmlui).
// Ronin @feature 25/12/2026 DX9: it draws through the pass layer with one program of its own, no fixed function and no device call.
#pragma once

#include "Lib/BaseType.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include <RmlUi/Core/RenderInterface.h>
#include <map>

struct IDirect3DTexture9;
class TextureClass;

// The size every engine texture reports to RmlUi: a mapped image's sprite rect is its uv x this, whatever its page's size.
static const int RmlEngineTextureSpace = 4096;

// A sprite rect (RmlEngineTextureSpace units) pulled in by half a texel of its page, so linear filtering never takes the
// neighbouring image's edge. The page size is the one its MappedImage INI declares.
inline void RmlInsetTexelRect(int &left, int &top, int &right, int &bottom, int pageWidth, int pageHeight)
{
	if (pageWidth <= 0 || pageHeight <= 0)
		return;
	const int dx = (int)(0.5f * RmlEngineTextureSpace / pageWidth + 0.5f);
	const int dy = (int)(0.5f * RmlEngineTextureSpace / pageHeight + 0.5f);
	if (right - left > 2 * dx)
	{
		left += dx;
		right -= dx;
	}
	if (bottom - top > 2 * dy)
	{
		top += dy;
		bottom -= dy;
	}
}

class RmlUiRenderInterface : public Rml::RenderInterface
{
public:
	RmlUiRenderInterface();
	virtual ~RmlUiRenderInterface() override;

	void releaseAll();	// every buffer and texture and the program, while the device exists

	// Ronin @feature 25/12/2026 DX9: FALSE = its shaders are missing: nothing draws, so the manager leaves the UI to the 2003 screens.
	bool available();

	// Bracket the context's Render(): one pass, premultiplied-alpha 2D drawing over the whole target.
	void beginFrame(int width, int height);
	void endFrame();

	// Ronin @feature 28/10/2026 DX9: hands the device back to the engine for a drawing of its own inside a document (the
	// radar): the engine's state goes back first, RmlUi's comes again after, the scissor and the element's transform kept.
	void drawEngine(void (*draw)(void *), void *context);

	// Ronin @feature 29/10/2026 DX9: a texture the engine keeps writing (a movie's buffer), drawn as it is: video has no alpha,
	// so it samples opaque and needs no premultiply. Takes its own reference.
	Rml::TextureHandle registerVideoTexture(TextureClass *texture);

	virtual Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
	virtual void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture) override;
	virtual void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

	// "mapped:Name" is an INI MappedImage's page; .dds and .tga load through the engine; anything else (.png, .jpg) through stb.
	virtual Rml::TextureHandle LoadTexture(Rml::Vector2i &texture_dimensions, const Rml::String &source) override;
	virtual Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override;
	virtual void ReleaseTexture(Rml::TextureHandle texture) override;

	virtual void EnableScissorRegion(bool enable) override;
	virtual void SetScissorRegion(Rml::Rectanglei region) override;

	// An element's CSS transform rides on the draw's matrix. A transformed element's clipping is not done (no clip mask).
	virtual void SetTransform(const Rml::Matrix4f *transform) override;

private:
	struct CompiledGeometry
	{
		R3DPass::Buffer *vertices;
		R3DPass::Buffer *indices;
		int numVertices;
		int numIndices;
	};

	struct LoadedTexture
	{
		IDirect3DTexture9 *texture;	// our own reference
		bool premultiplied;			// engine pages are straight alpha: the draw premultiplies them
		// Ronin @feature 08/11/2026 DX9Ex: or the engine's texture (held), its D3D texture read at each draw - the one a reset
		// remade, uploaded when the pool emulation's copy changed. Holding the D3D texture itself would block a reset.
		TextureClass *engine;
	};

	Rml::TextureHandle registerTexture(IDirect3DTexture9 *texture, bool premultiplied);
	Rml::TextureHandle registerEngineTexture(TextureClass *texture, bool premultiplied);	// takes over the caller's reference
	Rml::TextureHandle loadEngineTexture(Rml::Vector2i &dimensions, const Rml::String &path);
	Rml::TextureHandle loadImageFile(Rml::Vector2i &dimensions, const Rml::String &path);

	std::map<Rml::CompiledGeometryHandle, CompiledGeometry> m_geometry;
	std::map<Rml::TextureHandle, LoadedTexture> m_textures;
	Rml::CompiledGeometryHandle m_nextGeometry;
	Rml::TextureHandle m_nextTexture;

	bool startPass();						// the pass open, its program, state and view set
	void applyScissor();

	R3DPass::Program *m_program;
	bool m_programTried;
	bool m_inFrame;
	int m_width;
	int m_height;
	bool m_scissorEmpty;		// the scissor region has nothing on screen: draws are skipped
	bool m_scissorOn;
	int m_scissor[4];			// left, top, width, height
	int m_textureKind;			// what the program was last told: 0 none, 1 premultiplied, 2 straight alpha; -1 nothing yet
	bool m_hasTransform;
	float m_transform[4][4];	// the element's transform, rows for D3D's row vectors
};
