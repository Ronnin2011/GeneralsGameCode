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

// Ronin @feature 04/12/2026 DX9: GO's hover card (GenOnlineMiniProfile) as an RmlUi card: GO's GenOnlineShowPlayerCard() opens it
// through the screen registry, and it draws GenOnlinePlayerCardRead()'s content beside the mouse, as GO's window does.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class Element; class ElementDocument; }
struct GenOnlinePlayerCardInfo;

class RmlGOPlayerCard
{
public:
	static RmlGOPlayerCard &instance();
	static void tick();		// RmlUiManager::update(): the content and the place while GO has a player for it
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); m_signature.clear(); m_active = false; m_mapFile.clear(); }

	void open();
	void close();
	bool isVisible() const;

	// A page's player row under the mouse: GO's card for that player, with the row's box as the area that keeps it.
	static void hoverRow(Rml::Element *row, const GenOnlinePlayerCardInfo &info);
	// Ronin @feature 18/12/2026 DX9: GO's map card (GenOnlineShowMapCard()) for a page's map row under the mouse; drawn here, as
	// GO's is a .wnd window. The row's box keeps it; endMap() drops it when the page goes.
	static void hoverMap(Rml::Element *row, const Rml::String &mapFile);
	static void endMap();

private:
	RmlGOPlayerCard() {}

	void load();
	void refresh();
	void refreshMap();
	void place();
	void hide();

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	Rml::String m_signature;		// the content last put in the model
	bool m_active = false;			// opened by GO and not closed: its content is read each tick
	Rml::String m_mapFile;			// the map card's map; empty while the card is GO's player card
	float m_mapHot[4] = {};			// the map row's box: left, top, right, bottom
	unsigned m_mapSince = 0;		// when the hover began, for GO's show delay

	struct LineModel
	{
		Rml::String label;
		Rml::String value;
	};

	struct MapMarkModel
	{
		Rml::String x;				// a start position: left and top in percent of the map, its number
		Rml::String y;
		Rml::String label;
	};

	struct Model
	{
		bool isMap = false;
		Rml::String mapFile;
		Rml::String mapName;
		Rml::String mapPlayers;
		Rml::Vector<MapMarkModel> mapStarts;
		Rml::Vector<LineModel> mapLegend;	// label = a mapped image, value = its count
		Rml::String name;			// with GO's role prefix
		Rml::String nameColor;
		Rml::String tag;
		Rml::String dotColor;		// GO's presence colour, empty without a dot
		Rml::String second;			// the activity, or what the local player is to the player
		Rml::String secondColor;
		Rml::String rank;
		Rml::String rankImage;		// mapped images
		Rml::String generalImage;
		Rml::Vector<LineModel> stats;	// rating, monthly rating, win rate
		Rml::Vector<LineModel> lines;	// the stats' facts, or Loading...
		Rml::Vector<LineModel> extra;	// the menu's own: connection, recent matches
		Rml::String userIDLabel;
		Rml::String userID;
	} m_model;
};
