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

// Ronin @feature 30/11/2026 DX9: GO's map select in RmlUi - RmlLanMapSelectScreen's page and list, with GO's rules: a stats game lists
// official maps only (GenOnlineMapSelectMenuInit()), OK is GenOnlineMapSelectMenuApplyMap() (the host check is GO's), and the routed
// layout GO keeps in GenOnlineMapSelectLayout goes as its OK and Back take it.
#include "W3DDevice/GameClient/RmlUi/RmlGOMapSelect.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/GenOnlineGame.h"
#include "GameNetwork/GenOnline/GenOnlineLobbyInterface.h"

#include "Common/LocalApiLobby.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GameText.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/GUI/GUICallbacks/Menus/GameSetupData.h"
#include "GameClient/GUI/GUICallbacks/Menus/MapSelectActions.h"
#include "GameClient/MapUtil.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameClient/WindowLayout.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOCommunicator.h"
#include "W3DDevice/GameClient/RmlUi/RmlMapSearch.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cstdio>

//-------------------------------------------------------------------------------------------------
RmlGOMapSelect &RmlGOMapSelect::instance()
{
	static RmlGOMapSelect s_select;
	return s_select;
}

void RmlGOMapSelect::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("gomapselect");
	if (constructor)
	{
		Rml::StructHandle<MapEntryModel> entryHandle = constructor.RegisterStruct<MapEntryModel>();
		if (entryHandle)
		{
			entryHandle.RegisterMember("map_name", &MapEntryModel::mapName);
			entryHandle.RegisterMember("display_name", &MapEntryModel::displayName);
			entryHandle.RegisterMember("num_players", &MapEntryModel::numPlayers);
			entryHandle.RegisterMember("is_selected", &MapEntryModel::isSelected);
			entryHandle.RegisterMember("used", &MapEntryModel::used);
			entryHandle.RegisterMember("visible", &MapEntryModel::visible);
		}
		Rml::StructHandle<StartMarkerModel> markerHandle = constructor.RegisterStruct<StartMarkerModel>();
		if (markerHandle)
		{
			markerHandle.RegisterMember("position", &StartMarkerModel::position);
			markerHandle.RegisterMember("x_style", &StartMarkerModel::xStyle);
			markerHandle.RegisterMember("y_style", &StartMarkerModel::yStyle);
			markerHandle.RegisterMember("used", &StartMarkerModel::used);
		}
		constructor.RegisterArray<Rml::Vector<MapEntryModel>>();
		constructor.RegisterArray<Rml::Vector<StartMarkerModel>>();

		constructor.Bind("maps", &m_model.maps);
		constructor.Bind("use_system_maps", &m_model.useSystemMaps);
		constructor.Bind("official_only", &m_model.officialOnly);
		constructor.Bind("ok_label", &m_model.okLabel);
		constructor.Bind("selected_map_name", &m_model.selectedMapName);
		constructor.Bind("selected_display_name", &m_model.selectedDisplayName);
		constructor.Bind("has_selection", &m_model.hasSelection);
		constructor.Bind("selected_num_players", &m_model.selectedNumPlayers);
		constructor.Bind("start_markers", &m_model.startMarkers);
		constructor.Bind("player_filter", &m_model.playerFilter);
		constructor.Bind("max_players", &m_model.maxPlayers);
		constructor.Bind("visible_count", &m_model.visibleCount);
		constructor.Bind("search_text", &m_model.searchText);
		constructor.Bind("sort_by_players", &m_model.sortByPlayers);
		constructor.Bind("map_count_text", &m_model.mapCountText);
		constructor.Bind("social_count", &m_model.socialCount);
		m_hq.bind(constructor);

		constructor.BindEventCallback("filter_changed", &RmlGOMapSelect::onFilterChanged, this);
		constructor.BindEventCallback("player_filter_changed", &RmlGOMapSelect::onPlayerFilterChanged, this);
		constructor.BindEventCallback("search_changed", &RmlGOMapSelect::onSearchChanged, this);
		constructor.BindEventCallback("sort_changed", &RmlGOMapSelect::onSortChanged, this);
		constructor.BindEventCallback("map_selected", &RmlGOMapSelect::onMapSelected, this);
		constructor.BindEventCallback("map_activated", &RmlGOMapSelect::onMapActivated, this);
		constructor.BindEventCallback("ok", &RmlGOMapSelect::onOk, this);
		constructor.BindEventCallback("back", &RmlGOMapSelect::onBack, this);
		constructor.BindEventCallback("social", &RmlGOMapSelect::onSocial, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/OnlineMapSelect.rml");
}

// GenOnlineMapSelectMenuInit(): the game's map selected, official maps only for a stats game.
void RmlGOMapSelect::open()
{
	load();
	if (!m_document || TheGenOnlineGame == nullptr)
		return;
	if (m_document->IsVisible())
		return;	// runInit, hide(FALSE) and bringForward each open it

	const AsciiString currentMap = TheGenOnlineGame->getMap();
	m_model.officialOnly = TheGenOnlineGame->getUseStats() != 0;
	m_model.useSystemMaps = m_model.officialOnly || MapSelectActions::initialUsesSystemMaps(currentMap) == TRUE;
	m_model.selectedMapName = currentMap.str();
	m_model.searchText.clear();
	m_finishing = false;
	// Ronin @feature 18/12/2026 DX9: a player opens it to suggest a map; GO's OK reads SUGGEST then.
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	m_model.okLabel = lobby != nullptr && lobby->CanSuggestMap()
		? unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GenOnlineSuggestMapButton", L"SUGGEST")) : Rml::String("Select");
	if (TheMapCache)
		TheMapCache->updateCache();
	refreshMapList();
	refreshStartMarkers();
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("use_system_maps");
		m_modelHandle.DirtyVariable("official_only");
		m_modelHandle.DirtyVariable("ok_label");
		m_modelHandle.DirtyVariable("search_text");
	}
	m_hq.refresh(m_modelHandle, true);
	m_document->Show();
	m_document->PullToFront();
}

void RmlGOMapSelect::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOMapSelect::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// Ronin @feature 02/12/2026 DX9: the strip's clock and count (once a second) and Social's badge while the page is up.
void RmlGOMapSelect::tick()
{
	RmlGOMapSelect &select = instance();
	if (!select.isVisible())
		return;
	select.m_hq.refresh(select.m_modelHandle);
	const int count = RmlGOCommunicator::notificationCount();
	if (count != select.m_model.socialCount)
	{
		select.m_model.socialCount = count;
		if (select.m_modelHandle)
			select.m_modelHandle.DirtyVariable("social_count");
	}
}

// GO's Communicator, as the hub's and the setup page's Social; RmlGOCommunicator shows it over this page.
void RmlGOMapSelect::onSocial(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	GameSpyToggleOverlay(GSOVERLAY_BUDDY);
}

void RmlGOMapSelect::back()
{
	finish(nullptr);
}

//-------------------------------------------------------------------------------------------------
// RmlLanMapSelectScreen::refreshMapList()'s list: official maps, or custom ones (both kinds), the game's map selected.
void RmlGOMapSelect::refreshMapList()
{
	m_mapRows.beginUpdate();
	m_model.hasSelection = false;
	m_model.selectedDisplayName.clear();
	m_model.selectedNumPlayers = 0;
	AsciiString mapToSelect(m_model.selectedMapName.c_str());
	// Ronin @feature 18/12/2026 DX9: GO's list keeps out a map with more starts than the lobby offers (MapSelectList::passesScreen()).
	const Int maxPlayers = TheGenOnlineGame != nullptr ? GenOnlineOfferedSlotCount(TheGenOnlineGame) : MAX_SLOTS;
	// Ronin @feature 20/12/2026 DX9: the filter's 9-12 buttons follow the slots; a count past them goes back to Any
	m_model.maxPlayers = maxPlayers;
	if (m_model.playerFilter > maxPlayers)
		m_model.playerFilter = 0;
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("max_players");
		m_modelHandle.DirtyVariable("player_filter");
	}

	auto appendEntries = [&](const MapEntryList &entries)
	{
		for (const MapListEntry &src : entries)
		{
			if (src.numPlayers > maxPlayers)
				continue;
			MapEntryModel &entry = m_mapRows.next();
			entry.mapName = src.mapName.str();
			entry.displayName = unicodeToUtf8(src.displayName);
			entry.numPlayers = src.numPlayers;
			entry.isSelected = src.isSelected == TRUE;
			if (entry.isSelected)
			{
				m_model.hasSelection = true;
				m_model.selectedDisplayName = entry.displayName;
				m_model.selectedNumPlayers = entry.numPlayers;
			}
		}
	};
	if (m_model.useSystemMaps)
		appendEntries(buildFilteredMapList(TRUE, TRUE, mapToSelect));
	else
	{
		appendEntries(buildFilteredMapList(FALSE, FALSE, mapToSelect));
		appendEntries(buildFilteredMapList(FALSE, TRUE, mapToSelect));
	}
	m_mapRows.endUpdate();
	RmlMapSearchSort(m_model.maps, m_mapRows.liveCount(), m_model.sortByPlayers);
	if (!m_model.hasSelection)
		m_model.selectedMapName.clear();
	refreshVisibleCount();
	if (m_modelHandle)
	{
		for (const char *variable : { "maps", "selected_map_name", "selected_display_name", "has_selection", "selected_num_players" })
			m_modelHandle.DirtyVariable(variable);
	}
}

void RmlGOMapSelect::refreshStartMarkers()
{
	const AsciiString mapName(m_model.hasSelection ? m_model.selectedMapName.c_str() : "");
	m_model.startMarkers.clear();
	for (const GameSetupStartPositionMarker &marker : GameSetupData::computeStartPositionMarkers(mapName))
	{
		StartMarkerModel model;
		model.position = marker.m_position;
		char x[16], y[16];
		_snprintf_s(x, sizeof(x), _TRUNCATE, "%.3f%%", marker.m_xFraction * 100.0f);
		_snprintf_s(y, sizeof(y), _TRUNCATE, "%.3f%%", marker.m_yFraction * 100.0f);
		model.xStyle = x;
		model.yStyle = y;
		model.used = marker.m_used == TRUE;
		m_model.startMarkers.push_back(model);
	}
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("start_markers");
}

void RmlGOMapSelect::refreshVisibleCount()
{
	m_model.visibleCount = 0;
	for (MapEntryModel &entry : m_model.maps)
	{
		entry.visible = (m_model.playerFilter == 0 || entry.numPlayers == m_model.playerFilter) && RmlMapSearchMatches(entry.displayName, m_model.searchText);
		if (entry.used && entry.visible)
			++m_model.visibleCount;
	}
	m_model.mapCountText = RmlMapSearchCountText(m_model.visibleCount, m_mapRows.liveCount());
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("maps");
		m_modelHandle.DirtyVariable("visible_count");
		m_modelHandle.DirtyVariable("map_count_text");
	}
}

// GO's OK path for a map (GenOnlineMapSelectMenuApplyMap(): set it, adjust the slots, tell the service), or its Back; then the
// layout GO created goes, as both buttons take it - its placeholder's destruction closes this page.
void RmlGOMapSelect::finish(const Rml::String *mapName)
{
	if (m_finishing)
		return;
	m_finishing = true;
	if (mapName != nullptr && !mapName->empty())
	{
		// Ronin @feature 18/12/2026 DX9: a player's OK posts the suggestion to the chat ("suggests <map>"), as GO's OK does.
		GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
		const AsciiString path(mapName->c_str());
		if (lobby != nullptr && lobby->CanSuggestMap())
		{
			if (const MapMetaData *md = TheMapCache != nullptr ? TheMapCache->findMap(path) : nullptr)
				lobby->SuggestMap(md->m_displayName);
		}
		else
			GenOnlineMapSelectMenuApplyMap(path);
	}
	if (WindowLayout *layout = GenOnlineMapSelectLayout)
	{
		GenOnlineMapSelectLayout = nullptr;
		layout->destroyWindows();
		deleteInstance(layout);
	}
	close();
	GenOnlinePositionStartSpots();
	m_finishing = false;
}

//-------------------------------------------------------------------------------------------------
void RmlGOMapSelect::onFilterChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty() || m_model.officialOnly)
		return;
	const bool useSystem = args[0].Get<int>() != 0;
	if (useSystem == m_model.useSystemMaps)
		return;
	m_model.useSystemMaps = useSystem;
	if (TheMapCache)
		TheMapCache->updateCache();
	refreshMapList();
	refreshStartMarkers();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("use_system_maps");
}

void RmlGOMapSelect::onPlayerFilterChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	m_model.playerFilter = args[0].Get<int>();
	refreshVisibleCount();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("player_filter");
}

void RmlGOMapSelect::onSearchChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.searchText = ev.GetParameter<Rml::String>("value", m_model.searchText);
	refreshVisibleCount();
}

void RmlGOMapSelect::onSortChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	const bool byPlayers = args[0].Get<int>() != 0;
	if (byPlayers == m_model.sortByPlayers)
		return;
	m_model.sortByPlayers = byPlayers;
	RmlMapSearchSort(m_model.maps, m_mapRows.liveCount(), m_model.sortByPlayers);
	refreshVisibleCount();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("sort_by_players");
}

void RmlGOMapSelect::onMapSelected(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	const Rml::String mapName = args[0].Get<Rml::String>();
	m_model.selectedMapName = mapName;
	m_model.hasSelection = false;
	m_model.selectedDisplayName.clear();
	m_model.selectedNumPlayers = 0;
	for (MapEntryModel &entry : m_model.maps)
	{
		entry.isSelected = entry.used && entry.mapName == mapName;
		if (entry.isSelected)
		{
			m_model.hasSelection = true;
			m_model.selectedDisplayName = entry.displayName;
			m_model.selectedNumPlayers = entry.numPlayers;
		}
	}
	refreshStartMarkers();
	if (m_modelHandle)
	{
		for (const char *variable : { "maps", "selected_map_name", "selected_display_name", "has_selection", "selected_num_players" })
			m_modelHandle.DirtyVariable(variable);
	}
}

// GO's list double click: select, then OK.
void RmlGOMapSelect::onMapActivated(Rml::DataModelHandle handle, Rml::Event &ev, const Rml::VariantList &args)
{
	onMapSelected(handle, ev, args);
	if (m_model.hasSelection)
	{
		const Rml::String mapName = m_model.selectedMapName;
		finish(&mapName);
	}
}

void RmlGOMapSelect::onOk(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (!m_model.hasSelection)
		return;
	const Rml::String mapName = m_model.selectedMapName;
	finish(&mapName);
}

void RmlGOMapSelect::onBack(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	finish(nullptr);
}
