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

// Ronin @feature 18/12/2026 DX9: GO's in-game panel (Insert, Tab: Chat / Players / Options) as an RmlUi card. GO's file keeps the
// rows, the keys and the actions (GenOnlineInGamePanelView.h); this draws them where GO's window would sit and clicks through.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class Element; class ElementDocument; class Event; }

class RmlGOInGamePanel
{
public:
	static RmlGOInGamePanel &instance();
	static void tick();		// RmlUiManager::update(): GO's rows while its panel is open, hidden otherwise
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); m_signature.clear(); m_loadFailed = false; }

	void close();
	bool isVisible() const;

private:
	RmlGOInGamePanel() {}

	void load();
	void hide();
	void refresh();
	void place(int left, int top, int width, int bottomLimit, int screenBottom, int minimumPage, int fixedHeight, bool fixedPage);
	void holdTick();
	void dragTick();
	void scrollTick(bool fixedPage);

	void onTab(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onAct(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onStepDown(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onStepOut(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onEntry(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onTitleDown(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onScroll(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	Rml::String m_signature;		// the view last put in the model
	bool m_loadFailed = false;		// one try: a document that failed waits for the next context

	// A held - or +: GO repeats it after 400 ms, every 70 ms (drawPage()); a step that repeated does not step on release.
	int m_holdRow = -1;
	int m_holdAction = 0;
	unsigned m_holdStart = 0;
	unsigned m_holdLast = 0;
	bool m_holdRepeated = false;

	// A drag of the title bar (GO's stripInput()), followed while the button is down.
	bool m_dragging = false;
	int m_dragX = 0;
	int m_dragY = 0;

	Rml::String m_pageKey;			// the open conversation: a new one starts at its newest line
	bool m_pinBottom = true;		// an open conversation holds its newest line in view until scrolled up
	bool m_olderAsked = false;		// its top was reached: GO adds older lines above, the view keeps its place
	float m_scrollHeight = 0.0f;
	int m_focusRow = -1;			// GO's keyboard focus last brought into view
	bool m_focusPending = false;

	struct ActionModel
	{
		int action = 0;
		Rml::String label;
		Rml::String icon;			// the dock art; Enabled and Hilite are chosen in the markup
		bool on = false;
		bool focused = false;
	};

	struct PartModel
	{
		Rml::String text;
		Rml::String color;
	};

	struct RowModel
	{
		int index = 0;
		Rml::String kind;			// section, note, delay, chat, conversation, back, line, player, setting, buttons
		Rml::String text;
		Rml::String textColor;
		Rml::String side;
		Rml::String sideColor;
		Rml::String playerColor;
		Rml::String sideIcon;
		Rml::String sideName;
		Rml::String details;
		Rml::String tooltip;
		int bars = -1;
		Rml::String barsColor;
		int click = 0;				// the action of a click anywhere on the row
		bool hot = false;			// lit under the mouse, as GO's focusable rows
		bool steps = false;
		bool toggle = false;
		bool focused = false;
		Rml::Vector<PartModel> parts;
		Rml::Vector<ActionModel> actions;
	};

	struct TabModel
	{
		int tab = 0;
		Rml::String label;
		Rml::String tip;
		Rml::String icon;
		bool open = false;
		bool focused = false;
		Rml::String badge;
	};

	struct Model
	{
		Rml::Vector<TabModel> tabs;
		Rml::String heading;
		Rml::String closeTip;
		Rml::Vector<RowModel> rows;
		bool keyboard = false;
		bool entryShown = false;
		bool entryFocus = false;
		Rml::String entryText;
		Rml::String entryHint;
		bool fixedPage = false;
	} m_model;
};
