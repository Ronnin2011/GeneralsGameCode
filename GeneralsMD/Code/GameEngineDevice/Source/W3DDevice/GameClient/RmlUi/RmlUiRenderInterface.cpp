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

// Ronin @feature 28/10/2026 DX9: RmlUi's renderer. Ported from tintinhamans' GeneralsGameCode fork (arctic/go/feat/rmlui): DX8's
// viewport scissor became a scissor rect, and the projection takes D3D9's half pixel. 25/12: through the pass layer.
#include "W3DDevice/GameClient/RmlUi/RmlUiRenderInterface.h"

#include "Common/FileSystem.h"
#include "Common/file.h"
#include "GameClient/Display.h"
#include "GameClient/Image.h"
#include "WW3D2/dx8todx9.h"		// its D3D9 texture names, for texture.h
#include "WW3D2/texture.h"
#include "W3DDevice/GameClient/R3DPass.h"
#include "WW3D2/assetmgr.h"

#include <ctype.h>
#include <string.h>
#include <vector>

// stb_image's one implementation in the game, for PNG and JPG pictures in Data/UI.
#pragma warning(push)
#pragma warning(disable : 4189 4101 4706 4244 4456 4457)
// Ronin @bugfix 02/12/2026 DX9: GO builds compile stb_image too (GenOnlineMotdImages.cpp); this copy stays private to the file.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb_image.h>
#pragma warning(pop)

namespace
{
	struct RmlVertex
	{
		float x, y, z;
		UnsignedInt color;		// ARGB
		float u, v;
	};
	const UnsignedInt kRmlFvf = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;	// the program's vertex layout

	// Premultiplied: src + dst x (1 - src alpha). Neither depth nor culling.
	const R3DPass::State kUiState = { TRUE, R3DPass::BLEND_ONE, R3DPass::BLEND_INV_SRC_ALPHA, FALSE, FALSE, R3DPass::CMP_ALWAYS, 0.0f, 0.0f,
		R3DPass::CULL_NONE, R3DPass::WRITE_RGBA };
	const R3DPass::Sampler kUiSampler = { R3DPass::FILTER_LINEAR, R3DPass::FILTER_LINEAR, R3DPass::MIP_NONE, R3DPass::ADDRESS_CLAMP };

	R3DPass::Uniform *s_uTransform = nullptr;
	R3DPass::Uniform *s_uTexture = nullptr;
}

RmlUiRenderInterface::RmlUiRenderInterface()
	: m_nextGeometry(1), m_nextTexture(1), m_program(nullptr), m_programTried(false), m_inFrame(false), m_width(0), m_height(0),
	m_scissorEmpty(false), m_scissorOn(false), m_textureKind(-1), m_hasTransform(false)
{
	ZeroMemory(m_scissor, sizeof(m_scissor));
	ZeroMemory(m_transform, sizeof(m_transform));
}

RmlUiRenderInterface::~RmlUiRenderInterface()
{
	releaseAll();
}

void RmlUiRenderInterface::releaseAll()
{
	for (std::map<Rml::CompiledGeometryHandle, CompiledGeometry>::iterator it = m_geometry.begin(); it != m_geometry.end(); ++it)
	{
		R3DPass::freeBuffer(it->second.vertices);
		R3DPass::freeBuffer(it->second.indices);
	}
	m_geometry.clear();
	for (std::map<Rml::TextureHandle, LoadedTexture>::iterator it = m_textures.begin(); it != m_textures.end(); ++it)
	{
		R3DPass::freeTexture(it->second.texture);
		REF_PTR_RELEASE(it->second.engine);	// Ronin @feature 08/11/2026 DX9Ex
	}
	m_textures.clear();
	R3DPass::freeProgram(m_program);
	m_programTried = false;
}

bool RmlUiRenderInterface::available()
{
	if (!m_programTried && R3DPass::ready())
	{
		m_programTried = true;
		m_program = R3DPass::loadProgram("shaders\\RmlUi.vso", "shaders\\RmlUi.pso", kRmlFvf);
		s_uTransform = R3DPass::createUniform("g_UiTransform", R3DPass::UNIFORM_MAT4, 1);
		s_uTexture = R3DPass::createUniform("g_UiTexture", R3DPass::UNIFORM_VEC4, 1);
	}
	return m_program != nullptr;
}

//-------------------------------------------------------------------------------------------------
Rml::CompiledGeometryHandle RmlUiRenderInterface::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
	if (vertices.empty() || indices.empty())
		return 0;
	std::vector<RmlVertex> converted(vertices.size());
	for (size_t i = 0; i < vertices.size(); ++i)
	{
		const Rml::Vertex &v = vertices[i];
		RmlVertex &dst = converted[i];
		dst.x = v.position.x;
		dst.y = v.position.y;
		dst.z = 0.0f;
		dst.color = ((UnsignedInt)v.colour.alpha << 24) | ((UnsignedInt)v.colour.red << 16) | ((UnsignedInt)v.colour.green << 8) | v.colour.blue;	// premultiplied
		dst.u = v.tex_coord.x;
		dst.v = v.tex_coord.y;
	}

	CompiledGeometry geom = { nullptr, nullptr, (int)vertices.size(), (int)indices.size() };
	geom.vertices = R3DPass::createVertexBuffer(&converted[0], (Int)(converted.size() * sizeof(RmlVertex)));
	geom.indices = R3DPass::createIndexBuffer(indices.data(), geom.numIndices);
	if (!geom.vertices || !geom.indices)
	{
		R3DPass::freeBuffer(geom.vertices);
		R3DPass::freeBuffer(geom.indices);
		return 0;
	}

	const Rml::CompiledGeometryHandle handle = m_nextGeometry++;
	m_geometry[handle] = geom;
	return handle;
}

void RmlUiRenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle geometry)
{
	std::map<Rml::CompiledGeometryHandle, CompiledGeometry>::iterator it = m_geometry.find(geometry);
	if (it == m_geometry.end())
		return;
	R3DPass::freeBuffer(it->second.vertices);
	R3DPass::freeBuffer(it->second.indices);
	m_geometry.erase(it);
}

//-------------------------------------------------------------------------------------------------
void RmlUiRenderInterface::beginFrame(int width, int height)
{
	m_width = width;
	m_height = height;
	m_scissorEmpty = false;
	m_scissorOn = false;
	m_hasTransform = false;
	m_inFrame = width > 0 && height > 0 && startPass();
}

// The whole target as the view, then the scissor again: setView takes it off.
bool RmlUiRenderInterface::startPass()
{
	if (!available() || !R3DPass::begin())
		return false;
	R3DPass::setProgram(m_program);
	R3DPass::setState(kUiState);
	R3DPass::setSampler(0, kUiSampler);
	R3DPass::setTexture(0, nullptr);
	R3DPass::setView(0, 0, (UnsignedInt)m_width, (UnsignedInt)m_height);
	m_textureKind = -1;
	return true;
}

void RmlUiRenderInterface::endFrame()
{
	if (!m_inFrame)
		return;
	m_inFrame = false;
	R3DPass::end();
}

// The scissor and the element's transform are members: they outlive the pass the engine's drawing interrupts.
void RmlUiRenderInterface::drawEngine(void (*draw)(void *), void *context)
{
	if (!m_inFrame || !draw)
		return;
	endFrame();
	draw(context);
	// Ronin @bugfix 22/11/2026 DX9: RmlUi renders inside the display's 2D batch; the draw's last lines (the radar's camera box)
	// stayed queued and painted over every later document. Flush them here, in the document's order.
	if (TheDisplay)
		TheDisplay->flush();
	m_inFrame = startPass();
	if (m_inFrame)
		applyScissor();
}

void RmlUiRenderInterface::RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture)
{
	std::map<Rml::CompiledGeometryHandle, CompiledGeometry>::iterator git = m_geometry.find(geometry);
	if (!m_inFrame || git == m_geometry.end() || m_scissorEmpty)
		return;

	// The translation, then the element's transform (row vectors: v x translate(t) x M).
	float world[4][4] = { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { translation.x, translation.y, 0.0f, 1.0f } };
	if (m_hasTransform)
	{
		memcpy(world, m_transform, sizeof(world));
		for (int c = 0; c < 4; ++c)
			world[3][c] = translation.x * m_transform[0][c] + translation.y * m_transform[1][c] + m_transform[3][c];
	}
	// Pixels to clip space, half a pixel up and left: D3D9 samples at pixel centres, so texels land on pixels and text stays sharp.
	// z = 0 lands mid range; a 3D transform keeps within +-10000. Transposed for the shader's rows.
	const float sx = 2.0f / m_width, sy = -2.0f / m_height, sz = 1.0f / 20000.0f;
	const float ox = -1.0f - 1.0f / m_width, oy = 1.0f + 1.0f / m_height, oz = 0.5f;
	float clip[4][4];
	for (int r = 0; r < 4; ++r)
	{
		clip[0][r] = world[r][0] * sx + world[r][3] * ox;
		clip[1][r] = world[r][1] * sy + world[r][3] * oy;
		clip[2][r] = world[r][2] * sz + world[r][3] * oz;
		clip[3][r] = world[r][3];
	}
	R3DPass::setUniform(s_uTransform, &clip[0][0], 1);

	int kind = 0;
	std::map<Rml::TextureHandle, LoadedTexture>::iterator tit = m_textures.find(texture);
	if (texture != 0 && tit != m_textures.end())
	{
		R3DPass::Texture *tex = tit->second.texture;
		if (tit->second.engine != nullptr)	// Ronin @feature 08/11/2026 DX9Ex: a reset invalidates engine textures; Init reloads
		{
			if (!tit->second.engine->Is_Initialized())
				tit->second.engine->Init();
			tex = R3DPass::peekTexture(tit->second.engine);
		}
		R3DPass::setTexture(0, tex);
		kind = tit->second.premultiplied ? 1 : 2;	// a straight-alpha page: the program premultiplies it
	}
	if (kind != m_textureKind)
	{
		const float how[4] = { kind != 0 ? 1.0f : 0.0f, kind == 2 ? 1.0f : 0.0f, 0.0f, 0.0f };
		R3DPass::setUniform(s_uTexture, how, 1);
		m_textureKind = kind;
	}

	const CompiledGeometry &geom = git->second;
	R3DPass::setBuffers(geom.vertices, sizeof(RmlVertex), geom.indices);
	R3DPass::drawIndexed(R3DPass::PRIM_TRIANGLE_LIST, 0, geom.numVertices, 0, geom.numIndices / 3);
}

//-------------------------------------------------------------------------------------------------
Rml::TextureHandle RmlUiRenderInterface::registerTexture(R3DPass::Texture *texture, bool premultiplied)
{
	if (!texture)
		return 0;
	const Rml::TextureHandle handle = m_nextTexture++;
	LoadedTexture loaded = { texture, premultiplied, nullptr };
	m_textures[handle] = loaded;
	return handle;
}

// Ronin @feature 08/11/2026 DX9Ex: see LoadedTexture::engine.
Rml::TextureHandle RmlUiRenderInterface::registerEngineTexture(TextureClass *texture, bool premultiplied)
{
	if (!texture)
		return 0;
	const Rml::TextureHandle handle = m_nextTexture++;
	LoadedTexture loaded = { nullptr, premultiplied, texture };
	m_textures[handle] = loaded;
	return handle;
}

Rml::TextureHandle RmlUiRenderInterface::registerVideoTexture(TextureClass *texture)
{
	if (!texture)
		return 0;
	texture->Add_Ref();
	return registerEngineTexture(texture, true);
}

void RmlUiRenderInterface::ReleaseTexture(Rml::TextureHandle texture)
{
	std::map<Rml::TextureHandle, LoadedTexture>::iterator it = m_textures.find(texture);
	if (it == m_textures.end())
		return;
	R3DPass::freeTexture(it->second.texture);
	REF_PTR_RELEASE(it->second.engine);	// Ronin @feature 08/11/2026 DX9Ex
	m_textures.erase(it);
}

Rml::TextureHandle RmlUiRenderInterface::LoadTexture(Rml::Vector2i &texture_dimensions, const Rml::String &source)
{
	if (source.rfind("mapped:", 0) == 0)
	{
		const Image *image = TheMappedImageCollection ? TheMappedImageCollection->findImageByName(source.substr(7).c_str()) : nullptr;
		return image ? loadEngineTexture(texture_dimensions, Rml::String(image->getFilename().str())) : 0;
	}

	Rml::String ext;
	const size_t dot = source.find_last_of('.');
	if (dot != Rml::String::npos)
		ext = source.substr(dot + 1);
	for (size_t i = 0; i < ext.size(); ++i)
		ext[i] = (char)tolower((unsigned char)ext[i]);
	if (ext == "dds" || ext == "tga")
		return loadEngineTexture(texture_dimensions, source);
	return loadImageFile(texture_dimensions, source);
}

// Through WW3D's own loader, so Art/Textures in the archives and loose overrides resolve as for any model. We keep a
// reference to the engine's TextureClass (Ronin @feature 08/11/2026 DX9Ex: not to its D3D texture - see LoadedTexture).
Rml::TextureHandle RmlUiRenderInterface::loadEngineTexture(Rml::Vector2i &dimensions, const Rml::String &path)
{
	WW3DAssetManager *assets = WW3DAssetManager::Get_Instance();
	TextureClass *tex = assets ? assets->Get_Texture(path.c_str(), MIP_LEVELS_1) : nullptr;
	if (!tex)
		return 0;
	tex->Init();	// textures load lazily on first use
	if (R3DPass::peekTexture(tex) == nullptr)
	{
		tex->Release_Ref();
		return 0;
	}
	dimensions.x = RmlEngineTextureSpace;
	dimensions.y = RmlEngineTextureSpace;
	return registerEngineTexture(tex, false);
}

Rml::TextureHandle RmlUiRenderInterface::loadImageFile(Rml::Vector2i &dimensions, const Rml::String &path)
{
	File *file = TheFileSystem ? TheFileSystem->openFile(path.c_str(), File::READ | File::BINARY) : nullptr;
	if (!file)
		return 0;
	std::vector<unsigned char> bytes((size_t)file->size());
	if (!bytes.empty())
		file->read(&bytes[0], (Int)bytes.size());
	file->close();
	if (bytes.empty())
		return 0;

	int w = 0, h = 0, channels = 0;
	unsigned char *pixels = stbi_load_from_memory(&bytes[0], (int)bytes.size(), &w, &h, &channels, 4);
	if (!pixels)
		return 0;
	for (int i = 0; i < w * h; ++i)	// stb gives straight alpha; RmlUi works premultiplied
	{
		const unsigned int a = pixels[i * 4 + 3];
		pixels[i * 4 + 0] = (unsigned char)((pixels[i * 4 + 0] * a + 127) / 255);
		pixels[i * 4 + 1] = (unsigned char)((pixels[i * 4 + 1] * a + 127) / 255);
		pixels[i * 4 + 2] = (unsigned char)((pixels[i * 4 + 2] * a + 127) / 255);
	}
	const Rml::Vector2i size(w, h);
	const Rml::TextureHandle handle = GenerateTexture(Rml::Span<const Rml::byte>((const Rml::byte *)pixels, (size_t)w * h * 4), size);
	stbi_image_free(pixels);
	if (handle != 0)
		dimensions = size;
	return handle;
}

// RmlUi's own textures (font glyphs, PNGs): premultiplied RGBA into a texture of the layer's, which outlives a device reset.
Rml::TextureHandle RmlUiRenderInterface::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions)
{
	if (source.empty() || source_dimensions.x <= 0 || source_dimensions.y <= 0)
		return 0;
	std::vector<UnsignedInt> argb((size_t)source_dimensions.x * source_dimensions.y);
	const unsigned char *src = (const unsigned char *)source.data();
	for (size_t i = 0; i < argb.size(); ++i)
		argb[i] = ((UnsignedInt)src[i * 4 + 3] << 24) | ((UnsignedInt)src[i * 4] << 16) | ((UnsignedInt)src[i * 4 + 1] << 8) | src[i * 4 + 2];
	R3DPass::Texture *tex = nullptr;
	if (!R3DPass::fillTexture(tex, source_dimensions.x, source_dimensions.y, &argb[0]))
	{
		R3DPass::freeTexture(tex);
		return 0;
	}
	return registerTexture(tex, true);
}

//-------------------------------------------------------------------------------------------------
void RmlUiRenderInterface::EnableScissorRegion(bool enable)
{
	m_scissorEmpty = false;
	m_scissorOn = enable;
	if (m_inFrame)
		applyScissor();
}

// Clamped to the target: a region with nothing on screen skips its draws instead of handing the device an empty rect.
void RmlUiRenderInterface::SetScissorRegion(Rml::Rectanglei region)
{
	if (!m_inFrame)
		return;
	const int left = region.Left() < 0 ? 0 : region.Left();
	const int top = region.Top() < 0 ? 0 : region.Top();
	const int right = region.Right() > m_width ? m_width : region.Right();
	const int bottom = region.Bottom() > m_height ? m_height : region.Bottom();
	m_scissorEmpty = right <= left || bottom <= top;
	if (m_scissorEmpty)
		return;
	m_scissor[0] = left;
	m_scissor[1] = top;
	m_scissor[2] = right - left;
	m_scissor[3] = bottom - top;
	applyScissor();
}

void RmlUiRenderInterface::applyScissor()
{
	if (m_scissorOn && m_scissor[2] > 0 && m_scissor[3] > 0)
		R3DPass::setScissor((UnsignedInt)m_scissor[0], (UnsignedInt)m_scissor[1], (UnsignedInt)m_scissor[2], (UnsignedInt)m_scissor[3]);
	else
		R3DPass::clearScissor();
}

// RmlUi's matrices act on column vectors and D3D's on row vectors: D3D's row i is RmlUi's column i.
void RmlUiRenderInterface::SetTransform(const Rml::Matrix4f *transform)
{
	m_hasTransform = transform != nullptr;
	if (!transform)
		return;
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j)
			m_transform[i][j] = transform->GetColumn(i)[j];
}
