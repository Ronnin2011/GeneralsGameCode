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

// Ronin @feature 20/12/2026 DX9: the in-game Diplomacy popup as an RmlUi card. Diplomacy.cpp keeps its window (8 or GO's 12
// rows) off the screen and fills it; this reads its rows - or a campaign's briefing - and presses its buttons.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class ElementDocument; class Event; }

#define DIPLOMACY_RMLUI_KEY "RmlUi/Diplomacy"

class RmlDiplomacy
{
public:
	static RmlDiplomacy &instance();
	static void tick();		// RmlUiManager::update(): the card while Diplomacy.wnd is shown, hidden otherwise
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); m_signature.clear(); m_loadFailed = false; }

	void close();
	bool isVisible() const;

private:
	RmlDiplomacy() {}

	void load();
	void hide();
	void refresh();
	void place();

	void onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMute(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onUnmute(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onBlock(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onReport(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	Rml::String m_signature;		// the rows last put in the model
	bool m_loadFailed = false;		// one try: a document that failed waits for the next context

	struct RowModel
	{
		int row = 0;				// Diplomacy.wnd's row: its controls are named by it
		Rml::String name;
		Rml::String army;
		Rml::String team;
		Rml::String status;
		Rml::String color;			// the player's colour, as GO paints the row's texts
		Rml::String statusColor;	// alive green, defeated red, observer white, gone dark red / grey
		bool mute = false;			// the row's shown buttons: a human still in the game, not the local player
		bool unmute = false;
		bool report = false;		// GO: a player the local player may report or block
		bool block = false;
		Rml::String blockLabel;		// GO's Block / Unblock
		Rml::String reportLabel;
	};

	struct Model
	{
		bool solo = false;			// a campaign or skirmish's briefing instead of the players
		Rml::Vector<RowModel> rows;
		Rml::Vector<Rml::String> briefing;
		Rml::String muteLabel;
		Rml::String unmuteLabel;
	} m_model;
};
