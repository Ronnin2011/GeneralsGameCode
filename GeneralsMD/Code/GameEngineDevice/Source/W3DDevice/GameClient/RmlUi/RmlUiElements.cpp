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

// Ronin @feature 28/10/2026 DX9: the game's own elements for RmlUi documents. Ported from tintinhamans' GeneralsGameCode fork
// (arctic/go/feat/rmlui).
#include "W3DDevice/GameClient/RmlUi/RmlUiElements.h"

#include "Common/AsciiString.h"
#include "GameClient/GameText.h"
#include "GameClient/Image.h"
#include "GameClient/MapUtil.h"
#if defined(GENONLINE)
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "GameClient/MapPreviewIcons.h"
#endif
#include "W3DDevice/GameClient/RmlUi/RmlUiRenderInterface.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiText.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/texture.h"
#include "W3DDevice/GameClient/W3DVideoBuffer.h"	// after the WW3D2 headers: it needs WW3DFormat

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Mesh.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/PropertyIdSet.h>
#include <RmlUi/Core/RenderManager.h>
#include <RmlUi/Core/StringUtilities.h>

#include <algorithm>
#include <map>

void RmlGameTextElement::OnAttributeChange(const Rml::ElementAttributes &changed_attributes)
{
	Rml::Element::OnAttributeChange(changed_attributes);
	if (changed_attributes.find("key") != changed_attributes.end())
		m_dirty = true;
}

void RmlGameTextElement::OnUpdate()
{
	Rml::Element::OnUpdate();
	if (!m_dirty)
		return;
	m_dirty = false;
	const Rml::String key = GetAttribute<Rml::String>("key", "");
	if (key.empty() || !TheGameText)
		return;
	SetInnerRML(Rml::StringUtilities::EncodeRml(unicodeToUtf8(TheGameText->fetch(AsciiString(key.c_str())))));
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 29/10/2026 DX9: <mappedimage>, his. The <img> rect is in the fixed space LoadTexture reports for engine
// textures; a leading '/' keeps RmlUi from resolving the texture name against the document's folder.
void RmlMappedImageElement::OnAttributeChange(const Rml::ElementAttributes &changed_attributes)
{
	Rml::Element::OnAttributeChange(changed_attributes);
	if (changed_attributes.find("name") != changed_attributes.end())
		m_dirty = true;
}

void RmlMappedImageElement::OnUpdate()
{
	Rml::Element::OnUpdate();
	if (m_dirty)
	{
		m_dirty = false;
		refresh();
	}
}

void RmlMappedImageElement::refresh()
{
	const Rml::String name = GetAttribute<Rml::String>("name", "");
	if (name.empty() || name == m_shownName || !TheMappedImageCollection)
		return;
	const Image *image = TheMappedImageCollection->findImageByName(AsciiString(name.c_str()));
	if (!image)
		return;

	const Region2D *uv = image->getUV();
	const float space = (float)RmlEngineTextureSpace;
	int left = (int)(uv->lo.x * space + 0.5f);
	int top = (int)(uv->lo.y * space + 0.5f);
	int right = (int)(uv->hi.x * space + 0.5f);
	int bottom = (int)(uv->hi.y * space + 0.5f);
	RmlInsetTexelRect(left, top, right, bottom, image->getTextureSize()->x, image->getTextureSize()->y);
	char rect[64];
	_snprintf_s(rect, sizeof(rect), _TRUNCATE, "%d %d %d %d", left, top, right - left, bottom - top);
	SetInnerRML("<img style=\"width:100%;height:100%;\" src=\"/" + Rml::String(image->getFilename().str()) + "\" rect=\"" + rect + "\"/>");
	m_shownName = name;
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 29/10/2026 DX9: <video>, ported from the same fork; the texture is the buffer's own D3D9 one.
static std::map<Rml::String, VideoBuffer *> &videoSources()
{
	static std::map<Rml::String, VideoBuffer *> s_sources;
	return s_sources;
}

void RmlVideoElement::setSource(const Rml::String &name, VideoBuffer *buffer)
{
	if (buffer)
		videoSources()[name] = buffer;
	else
		videoSources().erase(name);
}

RmlVideoElement::~RmlVideoElement()
{
	bind(nullptr);
}

void RmlVideoElement::OnAttributeChange(const Rml::ElementAttributes &changed_attributes)
{
	Rml::Element::OnAttributeChange(changed_attributes);
	if (changed_attributes.find("fit") != changed_attributes.end())
		m_geometryDirty = true;
}

void RmlVideoElement::OnPropertyChange(const Rml::PropertyIdSet &changed_properties)
{
	Rml::Element::OnPropertyChange(changed_properties);
	if (changed_properties.Contains(Rml::PropertyId::Opacity))
		m_geometryDirty = true;
}

void RmlVideoElement::OnResize()
{
	Rml::Element::OnResize();
	m_geometryDirty = true;
}

void RmlVideoElement::bind(VideoBuffer *buffer)
{
	m_texture = Rml::CallbackTexture();
	REF_PTR_RELEASE(m_videoTexture);	// Ronin @feature 08/11/2026 DX9Ex: the engine texture, not its D3D texture
	m_buffer = buffer;
	m_geometryDirty = true;
	if (!buffer)
		return;

	TextureClass *texture = static_cast<W3DVideoBuffer *>(buffer)->texture();
	Rml::RenderManager *renderManager = GetRenderManager();
	if (!texture || !texture->Peek_D3D_Texture() || !renderManager || buffer->textureWidth() == 0 || buffer->textureHeight() == 0)
		return;

	REF_PTR_SET(m_videoTexture, texture);
	m_textureSize = Rml::Vector2i((int)buffer->textureWidth(), (int)buffer->textureHeight());
	m_videoSize = Rml::Vector2f((float)buffer->width(), (float)buffer->height());

	const Rml::Vector2i textureSize = m_textureSize;
	m_texture = renderManager->MakeCallbackTexture([texture, textureSize](const Rml::CallbackTextureInterface &textureInterface) -> bool {
		RmlUiRenderInterface *renderInterface = static_cast<RmlUiRenderInterface *>(Rml::GetRenderInterface());
		Rml::TextureHandle handle = renderInterface ? renderInterface->registerVideoTexture(texture) : 0;
		if (!handle)
			return false;
		textureInterface.SetTextureHandle(handle, textureSize);
		return true;
	});
}

// The movie fills only the top left of its power-of-two texture: the uv stops half a texel short of the unused part.
// fit: "fill" stretches (the .wnd way), "contain" letterboxes, "cover" crops, both keeping the movie's aspect.
void RmlVideoElement::buildGeometry()
{
	m_geometryDirty = false;
	const Rml::Vector2f box = GetBox().GetSize(Rml::BoxArea::Content);
	if (box.x <= 0.0f || box.y <= 0.0f || m_videoSize.x <= 0.0f || m_videoSize.y <= 0.0f)
	{
		m_geometry = Rml::Geometry();
		return;
	}

	Rml::Vector2f uvMax(1.0f, 1.0f);
	if (m_videoSize.x < m_textureSize.x)
		uvMax.x = (m_videoSize.x - 0.5f) / m_textureSize.x;
	if (m_videoSize.y < m_textureSize.y)
		uvMax.y = (m_videoSize.y - 0.5f) / m_textureSize.y;
	Rml::Vector2f uvMin(0.0f, 0.0f);

	Rml::Vector2f origin(0.0f, 0.0f);
	Rml::Vector2f size = box;
	const float videoAspect = m_videoSize.x / m_videoSize.y;
	const float boxAspect = box.x / box.y;
	const Rml::String fit = GetAttribute<Rml::String>("fit", "fill");
	if (fit == "contain")
	{
		if (boxAspect > videoAspect)
			size.x = box.y * videoAspect;
		else
			size.y = box.x / videoAspect;
		origin = (box - size) * 0.5f;
	}
	else if (fit == "cover")
	{
		if (boxAspect > videoAspect)
		{
			const float shown = videoAspect / boxAspect;
			uvMin.y = uvMax.y * (1.0f - shown) * 0.5f;
			uvMax.y = uvMax.y * (1.0f + shown) * 0.5f;
		}
		else
		{
			const float shown = boxAspect / videoAspect;
			uvMin.x = uvMax.x * (1.0f - shown) * 0.5f;
			uvMax.x = uvMax.x * (1.0f + shown) * 0.5f;
		}
	}

	const Rml::ColourbPremultiplied colour = Rml::Colourb(255, 255, 255, 255).ToPremultiplied(GetComputedValues().opacity());
	Rml::Mesh mesh;
	Rml::MeshUtilities::GenerateQuad(mesh, origin, size, colour, uvMin, uvMax);
	m_geometry = GetRenderManager()->MakeGeometry(std::move(mesh));
}

void RmlVideoElement::OnRender()
{
	Rml::Element::OnRender();
	std::map<Rml::String, VideoBuffer *>::const_iterator it = videoSources().find(GetAttribute<Rml::String>("source", ""));
	VideoBuffer *buffer = it != videoSources().end() ? it->second : nullptr;
	if (buffer != m_buffer)
		bind(buffer);
	if (!m_videoTexture)
		return;
	if (m_geometryDirty)
		buildGeometry();
	if (m_geometry)
		m_geometry.Render(GetAbsoluteOffset(Rml::BoxArea::Content), m_texture);
}

// Ronin @feature 30/10/2026 DX9: tintinhamans' <mappreview> (arctic/go/feat/rmlui), as he wrote it: the map's preview
// art, its supply and tech sites, fitted to the map's own shape.
//-------------------------------------------------------------------------------------------------
// An <img> src/rect pair showing just this MappedImage's region of its atlas page.
static void mappedImageSource(const Image *image, Rml::String &src, Rml::String &rect)
{
	// UV coords are normalized [0,1] over the atlas page; <img rect="..."> wants pixel
	// coordinates (x y width height) in the fixed space LoadTexture reports for engine textures.
	const Region2D *uv = image->getUV();
	const float space = (float)RmlEngineTextureSpace;
	int left = (int)(uv->lo.x * space + 0.5f);
	int top = (int)(uv->lo.y * space + 0.5f);
	int right = (int)(uv->hi.x * space + 0.5f);
	int bottom = (int)(uv->hi.y * space + 0.5f);
	RmlInsetTexelRect(left, top, right, bottom, image->getTextureSize()->x, image->getTextureSize()->y);

	char buffer[64];
	_snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "%d %d %d %d", left, top, right - left, bottom - top);
	// Leading '/' stops RmlUi from resolving the texture name against the document folder.
	src = Rml::String("/") + image->getFilename().str();
	rect = buffer;
}

//-------------------------------------------------------------------------------------------------
RmlMapPreviewElement::RmlMapPreviewElement(const Rml::String &tag) : Rml::Element(tag)
{
}

RmlMapPreviewElement::~RmlMapPreviewElement()
{
}

void RmlMapPreviewElement::OnAttributeChange(const Rml::ElementAttributes &changed_attributes)
{
	Rml::Element::OnAttributeChange(changed_attributes);
	if (changed_attributes.find("map") != changed_attributes.end() || changed_attributes.find("sites") != changed_attributes.end())
		m_dirty = true;
}

void RmlMapPreviewElement::OnUpdate()
{
	Rml::Element::OnUpdate();
	if (m_dirty)
	{
		m_dirty = false;
		refresh();
	}
}

void RmlMapPreviewElement::refresh()
{
	// The art is this element's first child, so children in the markup (start markers) stay on top
	// of it and are placed on the image itself.
	Rml::Element *art = GetFirstChild();
	if (art && !art->IsClassSet("mp-art"))
		art = nullptr;

	Rml::String mapName = GetAttribute<Rml::String>("map", "");
	// getMapPreviewImage() both generates (first use) and registers the map's preview .tga into
	// TheMappedImageCollection, then returns it -- same call SkirmishGameOptionsMenu.cpp's
	// positionStartSpots() makes for the .wnd map preview window.
	Image *image = mapName.empty() ? nullptr : getMapPreviewImage(AsciiString(mapName.c_str()));
	if (!image)
	{
		if (art)
			RemoveChild(art);
		refreshSites(nullptr);
		fitToAspect(0.0f);
		return;
	}

	const Region2D *uv = image->getUV();
	const float space = (float)RmlEngineTextureSpace;
	int left = (int)(uv->lo.x * space + 0.5f);
	int top = (int)(uv->lo.y * space + 0.5f);
	int right = (int)(uv->hi.x * space + 0.5f);
	int bottom = (int)(uv->hi.y * space + 0.5f);
	RmlInsetTexelRect(left, top, right, bottom, image->getTextureSize()->x, image->getTextureSize()->y);

	if (!art)
	{
		Rml::ElementPtr created = GetOwnerDocument()->CreateElement("img");
		created->SetClass("mp-art", true);
		art = GetFirstChild() ? InsertBefore(std::move(created), GetFirstChild()) : AppendChild(std::move(created));
	}

	char rect[64];
	_snprintf_s(rect, sizeof(rect), _TRUNCATE, "%d %d %d %d", left, top, right - left, bottom - top);
	art->SetAttribute("src", Rml::String("/") + image->getFilename().str());
	art->SetAttribute("rect", Rml::String(rect));

	const MapMetaData *md = TheMapCache ? TheMapCache->findMap(AsciiString(mapName.c_str())) : nullptr;
	refreshSites(md);

	// W3DDrawMapPreview() stretches the art over the map's own proportions (findDrawPositions() on
	// its extent), whatever shape the preview file has; the file's shape only without map data.
	float width = (uv->hi.x - uv->lo.x) * (float)image->getTextureSize()->x;
	float height = (uv->hi.y - uv->lo.y) * (float)image->getTextureSize()->y;
	if (md && md->m_extent.width() > 0.0f && md->m_extent.height() > 0.0f)
	{
		width = md->m_extent.width();
		height = md->m_extent.height();
	}
	fitToAspect(height > 0.0f ? width / height : 0.0f);
}

// The supply docks and tech buildings W3DDrawMapPreview() draws over the map, placed as
// positionAdditionalImages() places them: the start markers' world-to-preview fractions, the icon
// shifted by the same fraction of its size, so it is centred mid-map and stays on the art at its edges
// instead of hanging off. Tech buildings first and supplies over them, all before the markup's own
// children so the start markers stay on top. Only with sites="<icon size in dp>".
void RmlMapPreviewElement::refreshSites(const MapMetaData *md)
{
	for (Rml::Element *child = GetFirstChild(); child;)
	{
		Rml::Element *next = child->GetNextSibling();
		if (child->IsClassSet("mp-site"))
			RemoveChild(child);
		child = next;
	}

	const float size = GetAttribute<float>("sites", 0.0f);
	if (!md || size <= 0.0f || !TheMappedImageCollection)
		return;

	const float extentW = md->m_extent.hi.x - md->m_extent.lo.x;
	const float extentH = md->m_extent.hi.y - md->m_extent.lo.y;
	if (extentW <= 0.0f || extentH <= 0.0f)
		return;

	Rml::Element *before = GetFirstChild();
	if (before && before->IsClassSet("mp-art"))
		before = before->GetNextSibling();

	char sizeValue[32];
	_snprintf_s(sizeValue, sizeof(sizeValue), _TRUNCATE, "%.1fdp", size);

	// One icon at x, y (fractions of the art), moved by shiftX, shiftY of its own size; the tooltip a game text key or a text.
	auto addSite = [&](const Image *image, bool isTech, float x, float y, float shiftX, float shiftY, const char *key, const Rml::String &text)
	{
		Rml::String src, rect;
		mappedImageSource(image, src, rect);
		char left[32], top[32], marginLeft[32], marginTop[32];
		_snprintf_s(left, sizeof(left), _TRUNCATE, "%.3f%%", x * 100.0f);
		_snprintf_s(top, sizeof(top), _TRUNCATE, "%.3f%%", y * 100.0f);
		_snprintf_s(marginLeft, sizeof(marginLeft), _TRUNCATE, "%.1fdp", -shiftX * size);
		_snprintf_s(marginTop, sizeof(marginTop), _TRUNCATE, "%.1fdp", -shiftY * size);

		Rml::ElementPtr site = GetOwnerDocument()->CreateElement("img");
		site->SetClass("mp-site", true);
		site->SetClass(isTech ? "mp-tech" : "mp-supply", true);
		site->SetAttribute("src", src);
		site->SetAttribute("rect", rect);
		if (key != nullptr)
			site->SetAttribute("data-tooltip", Rml::String(key));
		else
			site->SetAttribute("data-tooltip-text", text);
		site->SetProperty("position", "absolute");
		site->SetProperty("left", left);
		site->SetProperty("top", top);
		site->SetProperty("width", sizeValue);
		site->SetProperty("height", sizeValue);
		site->SetProperty("margin-left", marginLeft);
		site->SetProperty("margin-top", marginTop);
		if (before)
			InsertBefore(std::move(site), before);
		else
			AppendChild(std::move(site));
	};

#if defined(GENONLINE)
	// Ronin @feature 18/12/2026 DX9: GO's typed icons (MapPreviewIcons.ini), centred on their spot as collectMapPreviewMarkers()
	// places them; it falls back to the retail lists itself. Tooltip: the category's label, or the object's name without one.
	const Int span = 100000;
	ICoord2D origin;
	origin.x = 0;
	origin.y = 0;
	MapPreviewMarkerList markers;
	collectMapPreviewMarkers(md, origin, span, span, 0, markers);
	for (const MapPreviewMarker &marker : markers)
	{
		const Image *image = getMapPreviewCategoryImage(marker.m_category, marker.m_isTech);
		if (!image)
			continue;
		UnicodeString tip = getMapPreviewCategoryLabel(marker.m_category, marker.m_isTech);
		const ThingTemplate *thing = marker.m_category.isEmpty() && TheThingFactory ? TheThingFactory->findTemplate(marker.m_templateName, FALSE) : nullptr;
		if (thing && !thing->getDisplayName().isEmpty() && !thing->getDisplayName().startsWith(L"MISSING"))
			tip = thing->getDisplayName();
		const float x = std::clamp((float)marker.m_pos.x / (float)span, 0.0f, 1.0f);
		const float y = std::clamp((float)marker.m_pos.y / (float)span, 0.0f, 1.0f);
		addSite(image, marker.m_isTech == TRUE, x, y, 0.5f, 0.5f, nullptr, unicodeToUtf8(tip));
	}
#else
	struct SiteKind
	{
		const Coord3DList *positions;
		const char *image;
		bool isTech;
		const char *tooltip; // MapSelectorTooltip()'s
	};
	const SiteKind kinds[] =
	{
		{ &md->m_techPositions, "TecBuilding", true, "TOOLTIP:TechBuilding" },
		{ &md->m_supplyPositions, "Cash", false, "TOOLTIP:SupplyDock" },
	};

	for (const SiteKind &kind : kinds)
	{
		const Image *image = TheMappedImageCollection->findImageByName(kind.image);
		if (!image)
			continue;

		for (Coord3DList::const_iterator it = kind.positions->begin(); it != kind.positions->end(); ++it)
		{
			const float x = std::clamp((it->x - md->m_extent.lo.x) / extentW, 0.0f, 1.0f);
			const float y = std::clamp(1.0f - (it->y - md->m_extent.lo.y) / extentH, 0.0f, 1.0f);
			addSite(image, kind.isTech, x, y, x, y, kind.tooltip, Rml::String());
		}
	}
#endif
}

// A map's own preview can have any shape and is never stretched. By default it is letterboxed,
// centred in its square frame (percentage margins resolve against the frame's width, which equals its
// height). fit="width" spans the frame's width and takes the art's height (at most square), for a
// frame whose height follows it. fit="fill" keeps the element's own size (full-bleed load screen art).
void RmlMapPreviewElement::fitToAspect(float aspect)
{
	const Rml::String fit = GetAttribute<Rml::String>("fit", "");
	if (fit == "fill" || (aspect <= 0.0f && fit != "width"))
	{
		RemoveProperty("width");
		RemoveProperty("height");
		RemoveProperty("padding-bottom");
		RemoveProperty("margin-left");
		RemoveProperty("margin-top");
		return;
	}

	char value[32];
	if (fit == "width")
	{
		if (aspect <= 0.0f)
			aspect = 1.0f;
		const float widthPct = aspect >= 1.0f ? 100.0f : 100.0f * aspect;
		_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", widthPct);
		SetProperty("width", value);
		SetProperty("height", "0px");
		_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", widthPct / aspect); // padding % resolves against the width
		SetProperty("padding-bottom", value);
		_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", (100.0f - widthPct) * 0.5f);
		SetProperty("margin-left", value);
		RemoveProperty("margin-top");
		return;
	}

	const float widthPct = aspect >= 1.0f ? 100.0f : 100.0f * aspect;
	const float heightPct = aspect >= 1.0f ? 100.0f / aspect : 100.0f;
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", widthPct);
	SetProperty("width", value);
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", heightPct);
	SetProperty("height", value);
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", (100.0f - widthPct) * 0.5f);
	SetProperty("margin-left", value);
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", (100.0f - heightPct) * 0.5f);
	SetProperty("margin-top", value);
}
