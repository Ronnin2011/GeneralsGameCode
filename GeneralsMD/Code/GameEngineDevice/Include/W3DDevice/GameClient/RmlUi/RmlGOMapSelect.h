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

// Ronin @feature 30/11/2026 DX9: GO's map select (Menus/GenOnlineMapSelectMenu.wnd) in RmlUi, RmlLanMapSelectScreen's page. GO's
// Select Map creates that layout, routed here; OK is GO's own GenOnlineMapSelectMenuApplyMap(), and the layout goes as GO's does.
#pragma once

#include "W3DDevice/GameClient/RmlUi/RmlGrowOnlyList.h"
#include "W3DDevice/GameClient/RmlUi/RmlHqStatus.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class ElementDocument; class Event; }

class RmlGOMapSelect
{
public:
	static RmlGOMapSelect &instance();
	static void tick();		// Ronin @feature 02/12/2026 DX9: RmlUiManager::update(): the status strip and Social's badge
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: GO's Back, the map unchanged

private:
	RmlGOMapSelect() : m_mapRows(m_model.maps) {}

	void load();
	void refreshMapList();
	void refreshStartMarkers();
	void refreshVisibleCount();
	void finish(const Rml::String *mapName);	// GO's OK (a map) or Back (none): apply, then GO's layout goes

	void onFilterChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPlayerFilterChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSearchChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSortChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMapSelected(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMapActivated(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onOk(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onBack(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSocial(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	RmlHqStatus m_hq;
	bool m_finishing = false;		// the layout is going: its close is ours

	struct MapEntryModel
	{
		Rml::String mapName;		// map cache key, what GO's OK applies
		Rml::String displayName;
		int numPlayers = 0;
		bool isSelected = false;
		bool used = true;
		bool visible = true;		// passes the player filter and the search
	};

	struct StartMarkerModel
	{
		int position = 0;
		Rml::String xStyle;
		Rml::String yStyle;
		bool used = false;
	};

	struct Model
	{
		Rml::Vector<MapEntryModel> maps;
		bool useSystemMaps = true;
		bool officialOnly = false;		// a stats game: GO's selector lists official maps only
		Rml::String okLabel;			// Ronin @feature 18/12/2026 DX9: GO's "SUGGEST" for a player, "Select" for the host
		Rml::String selectedMapName;
		Rml::String selectedDisplayName;
		bool hasSelection = false;
		int selectedNumPlayers = 0;
		Rml::Vector<StartMarkerModel> startMarkers;
		int playerFilter = 0;
		int maxPlayers = 8;				// Ronin @feature 20/12/2026 DX9: the game's slots; the filter's 9-12 show up to it
		int visibleCount = 0;
		Rml::String searchText;
		bool sortByPlayers = false;
		Rml::String mapCountText;
		int socialCount = 0;			// Ronin @feature 02/12/2026 DX9: Social's badge, as on the setup page
	} m_model;

	RmlGrowOnlyList<MapEntryModel> m_mapRows;
};
