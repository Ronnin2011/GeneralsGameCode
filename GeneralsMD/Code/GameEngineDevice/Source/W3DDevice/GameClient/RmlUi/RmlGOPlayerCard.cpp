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

// Ronin @feature 04/12/2026 DX9: GO's hover card as an RmlUi card (RmlGOPlayerCard.h). GO's file keeps the content, its delay and
// when it ends (GenOnlinePlayerCardRead); this draws it and follows the mouse, as GO's drawCard() places its window.
#include "W3DDevice/GameClient/RmlUi/RmlGOPlayerCard.h"

#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GameText.h"
#include "GameClient/GenOnlineContextMenu.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/GenOnlineMiniProfile.h"
#include "GameClient/Image.h"
#include "GameClient/MapPreviewIcons.h"
#include "GameClient/MapUtil.h"
#include "GameClient/Mouse.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace
{
	Rml::String hex(Int color)
	{
		char text[8];
		_snprintf_s(text, sizeof(text), _TRUNCATE, "#%02X%02X%02X", (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
		return Rml::String(text);
	}

	void addLines(const std::vector<GenOnlineProfileLine> &lines, Rml::String &signature)
	{
		for (const GenOnlineProfileLine &line : lines)
			signature += unicodeToUtf8(line.label) + '\x1F' + unicodeToUtf8(line.value) + '\x1E';
	}

	// Ronin @feature 18/12/2026 DX9: GO's SHOW_DELAY_MS (GenOnlineMiniProfile.cpp), for the map card this file times itself.
	const unsigned kShowDelayMs = 350;

	unsigned nowMs()
	{
		return (unsigned)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}
}

//-------------------------------------------------------------------------------------------------
RmlGOPlayerCard &RmlGOPlayerCard::instance()
{
	static RmlGOPlayerCard s_card;
	return s_card;
}

void RmlGOPlayerCard::tick()
{
	RmlGOPlayerCard &card = instance();
	if (card.m_document && (card.m_active || !card.m_mapFile.empty()))
		card.refresh();
}

void RmlGOPlayerCard::hoverRow(Rml::Element *row, const GenOnlinePlayerCardInfo &info)
{
	if (!row)
		return;
	endMap();
	const Rml::Vector2f at = row->GetAbsoluteOffset(Rml::BoxArea::Border);
	GenOnlineShowPlayerCard(info, (Int)at.x, (Int)at.y, (Int)(at.x + row->GetOffsetWidth()), (Int)(at.y + row->GetOffsetHeight()));
}

void RmlGOPlayerCard::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("playercard");
	if (constructor)
	{
		if (Rml::StructHandle<LineModel> line = constructor.RegisterStruct<LineModel>())
		{
			line.RegisterMember("label", &LineModel::label);
			line.RegisterMember("value", &LineModel::value);
		}
		constructor.RegisterArray<Rml::Vector<LineModel>>();
		if (Rml::StructHandle<MapMarkModel> mark = constructor.RegisterStruct<MapMarkModel>())
		{
			mark.RegisterMember("x", &MapMarkModel::x);
			mark.RegisterMember("y", &MapMarkModel::y);
			mark.RegisterMember("label", &MapMarkModel::label);
		}
		constructor.RegisterArray<Rml::Vector<MapMarkModel>>();
		constructor.Bind("is_map", &m_model.isMap);
		constructor.Bind("map_file", &m_model.mapFile);
		constructor.Bind("map_name", &m_model.mapName);
		constructor.Bind("map_players", &m_model.mapPlayers);
		constructor.Bind("map_starts", &m_model.mapStarts);
		constructor.Bind("map_legend", &m_model.mapLegend);
		constructor.Bind("name", &m_model.name);
		constructor.Bind("name_color", &m_model.nameColor);
		constructor.Bind("tag", &m_model.tag);
		constructor.Bind("dot_color", &m_model.dotColor);
		constructor.Bind("second", &m_model.second);
		constructor.Bind("second_color", &m_model.secondColor);
		constructor.Bind("rank", &m_model.rank);
		constructor.Bind("rank_image", &m_model.rankImage);
		constructor.Bind("general_image", &m_model.generalImage);
		constructor.Bind("stats", &m_model.stats);
		constructor.Bind("lines", &m_model.lines);
		constructor.Bind("extra", &m_model.extra);
		constructor.Bind("user_id_label", &m_model.userIDLabel);
		constructor.Bind("user_id", &m_model.userID);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/PlayerCard.rml");
}

// Opened by GO's GenOnlineShowPlayerCard() on each new player: nothing shows until GO's delay passed (as its drawCard()).
void RmlGOPlayerCard::open()
{
	load();
	if (!m_document)
		return;
	m_active = true;
	m_mapFile.clear();	// Ronin @feature 18/12/2026 DX9: a player hover replaces a map card
	hide();
}

// GO's GenOnlineShowMapCard(): moving from one map to the next keeps a shown card up, only a new hover waits the delay.
void RmlGOPlayerCard::hoverMap(Rml::Element *row, const Rml::String &mapFile)
{
	if (!row || mapFile.empty())
		return;
	RmlGOPlayerCard &card = instance();
	const Rml::Vector2f at = row->GetAbsoluteOffset(Rml::BoxArea::Border);
	card.m_mapHot[0] = at.x;
	card.m_mapHot[1] = at.y;
	card.m_mapHot[2] = at.x + row->GetOffsetWidth();
	card.m_mapHot[3] = at.y + row->GetOffsetHeight();
	if (card.m_mapFile == mapFile)
		return;
	const bool shown = !card.m_mapFile.empty() && card.isVisible();
	card.load();
	if (!card.m_document)
		return;
	card.m_mapFile = mapFile;
	if (!shown)
	{
		card.m_mapSince = nowMs();
		card.hide();
	}
}

void RmlGOPlayerCard::endMap()
{
	RmlGOPlayerCard &card = instance();
	if (card.m_mapFile.empty())
		return;
	card.m_mapFile.clear();
	card.hide();
}

void RmlGOPlayerCard::close()
{
	m_active = false;
	hide();
}

// Show() and Hide() set the document's visibility, so a shown card is a visible one.
void RmlGOPlayerCard::hide()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
	m_signature.clear();
}

bool RmlGOPlayerCard::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// GO's content: a new one is laid out hidden at this frame's update and shown at the next tick, placed by its own size.
void RmlGOPlayerCard::refresh()
{
	if (!m_mapFile.empty())
	{
		refreshMap();
		return;
	}
	GenOnlinePlayerCardContent content;
	if (!GenOnlinePlayerCardRead(content))
	{
		hide();
		return;
	}

	Rml::String signature = unicodeToUtf8(content.name) + '\x1E' + unicodeToUtf8(content.tag) + '\x1E' + unicodeToUtf8(content.second)
		+ '\x1E' + unicodeToUtf8(content.rank) + '\x1E' + content.presence + '\x1E' + content.rankImage + '\x1E' + content.generalImage
		+ '\x1E' + hex(content.nameColor) + hex(content.secondColor) + unicodeToUtf8(content.userID.value) + '\x1E';
	for (int i = 0; i < 3; ++i)
		signature += unicodeToUtf8(content.statValues[i]) + '\x1F' + unicodeToUtf8(content.statLabels[i]) + '\x1E';
	addLines(content.lines, signature);
	signature += '\x1D';
	addLines(content.extra, signature);
	if (signature != m_signature)
	{
		m_signature = signature;
		m_model.isMap = false;
		m_document->SetProperty(Rml::PropertyId::Width, Rml::Property(340.0f, Rml::Unit::DP));
		m_model.name = RmlGOVisibleUtf8(content.name);	// Ronin @bugfix 18/12/2026 DX9: a role holder's name carries GO's span markers
		m_model.nameColor = hex(content.nameColor);
		m_model.tag = unicodeToUtf8(content.tag);
		m_model.dotColor = content.presence.empty() ? Rml::String() : hex(GenOnlinePresenceColor(content.presence.c_str()));
		m_model.second = unicodeToUtf8(content.second);
		m_model.secondColor = hex(content.secondColor);
		m_model.rank = unicodeToUtf8(content.rank);
		m_model.rankImage = content.rankImage;
		m_model.generalImage = content.generalImage;
		m_model.stats.resize(3);
		for (int i = 0; i < 3; ++i)
		{
			m_model.stats[i].value = unicodeToUtf8(content.statValues[i]);
			m_model.stats[i].label = unicodeToUtf8(content.statLabels[i]);
		}
		auto fill = [](const std::vector<GenOnlineProfileLine> &from, Rml::Vector<LineModel> &to)
		{
			to.resize(from.size());
			for (size_t i = 0; i < from.size(); ++i)
			{
				to[i].label = unicodeToUtf8(from[i].label);
				to[i].value = unicodeToUtf8(from[i].value);
			}
		};
		fill(content.lines, m_model.lines);
		fill(content.extra, m_model.extra);
		m_model.userIDLabel = unicodeToUtf8(content.userID.label);
		m_model.userID = unicodeToUtf8(content.userID.value);
		if (m_modelHandle)
			m_modelHandle.DirtyAllVariables();
		if (!m_document->IsVisible())
			return;	// a hidden document still lays out (measured: rmlcard harness)
	}
	place();
	if (!m_document->IsVisible())
	{
		m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
		m_document->PullToFront();
	}
}

// Ronin @feature 18/12/2026 DX9: GO's drawMapCardAt() content; the mouse leaving the row or a player menu opening ends it.
void RmlGOPlayerCard::refreshMap()
{
	const MouseIO *mouse = TheMouse ? TheMouse->getMouseStatus() : nullptr;
	const bool inside = mouse != nullptr && mouse->pos.x >= m_mapHot[0] && mouse->pos.x < m_mapHot[2]
		&& mouse->pos.y >= m_mapHot[1] && mouse->pos.y < m_mapHot[3];
	if (!inside || GenOnlineAnyPlayerMenuOpen())
	{
		endMap();
		return;
	}
	if (nowMs() - m_mapSince < kShowDelayMs)
		return;

	const Rml::String signature = Rml::String("\x1Cmap\x1F") + m_mapFile;
	if (signature != m_signature)
	{
		const AsciiString path(m_mapFile.c_str());
		const MapMetaData *map = TheMapCache != nullptr ? TheMapCache->findMap(path) : nullptr;
		if (map == nullptr)
		{
			endMap();
			return;
		}
		m_signature = signature;
		m_model.isMap = true;
		m_model.mapFile = m_mapFile;
		UnicodeString name = map->m_displayName;
		if (name.isEmpty())
			name.translate(path);
		m_model.mapName = unicodeToUtf8(name);
		UnicodeString players;
		players.format(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOMapCardPlayers", L"%d players").str(), map->m_numPlayers);
		m_model.mapPlayers = unicodeToUtf8(players);

		// The start rings at the Player_N_Start waypoints, numbered, as GO places them on its square.
		m_model.mapStarts.clear();
		const Real extentWidth = map->m_extent.hi.x - map->m_extent.lo.x;
		const Real extentHeight = map->m_extent.hi.y - map->m_extent.lo.y;
		for (Int i = 0; i < map->m_numPlayers && extentWidth > 0.0f && extentHeight > 0.0f; ++i)
		{
			AsciiString waypoint;
			waypoint.format("Player_%d_Start", i + 1);
			WaypointMap::const_iterator found = map->m_waypoints.find(waypoint);
			if (found == map->m_waypoints.end())
				continue;
			MapMarkModel mark;
			char value[32];
			_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", (found->second.x - map->m_extent.lo.x) / extentWidth * 100.0f);
			mark.x = value;
			_snprintf_s(value, sizeof(value), _TRUNCATE, "%.3f%%", (1.0f - (found->second.y - map->m_extent.lo.y) / extentHeight) * 100.0f);
			mark.y = value;
			_snprintf_s(value, sizeof(value), _TRUNCATE, "%d", i + 1);
			mark.label = value;
			m_model.mapStarts.push_back(mark);
		}

		// The icon counts under the map: each category's image and how many the map holds.
		m_model.mapLegend.clear();
		MapPreviewLegend legend;
		getMapPreviewLegend(path, legend);
		for (const MapPreviewLegendEntry &entry : legend)
		{
			if (entry.m_image == nullptr)
				continue;
			LineModel item;
			item.label = entry.m_image->getName().str();
			char count[16];
			_snprintf_s(count, sizeof(count), _TRUNCATE, "%d", entry.m_count);
			item.value = count;
			m_model.mapLegend.push_back(item);
		}

		m_document->SetProperty(Rml::PropertyId::Width, Rml::Property(280.0f, Rml::Unit::DP));
		if (m_modelHandle)
			m_modelHandle.DirtyAllVariables();
		if (!m_document->IsVisible())
			return;	// laid out hidden this frame, shown at the next tick by its own size
	}
	place();
	if (!m_document->IsVisible())
	{
		m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
		m_document->PullToFront();
	}
}

// Below and right of the cursor, clear of its arrow; the other side where the screen ends (GO's drawCard()).
void RmlGOPlayerCard::place()
{
	Rml::Context *context = m_document->GetContext();
	if (!context || !TheMouse)
		return;
	const MouseIO *mouse = TheMouse->getMouseStatus();
	const float dp = context->GetDensityIndependentPixelRatio();
	const float clearance = 18.0f * dp;
	const float gap = 8.0f * dp;
	const float width = m_document->GetOffsetWidth();
	const float height = m_document->GetOffsetHeight();
	const Rml::Vector2i screen = context->GetDimensions();
	float left = (float)mouse->pos.x + clearance;
	if (left + width > (float)screen.x)
		left = (std::max)(0.0f, (float)mouse->pos.x - gap - width);
	float top = (float)mouse->pos.y + clearance;
	if (top + height > (float)screen.y)
		top = (std::max)(0.0f, (float)mouse->pos.y - gap - height);
	m_document->SetProperty(Rml::PropertyId::Left, Rml::Property(left, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Top, Rml::Property(top, Rml::Unit::PX));
}
