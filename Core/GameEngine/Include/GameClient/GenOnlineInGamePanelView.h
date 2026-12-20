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

// Ronin @feature 18/12/2026 DX9: GO's in-game panel (GenOnlineInGamePanel.cpp) as the RmlUi panel (RmlGOInGamePanel) draws it under
// ModernUI. GO's file keeps the rows, the keys and the actions; its window stays off the screen and this reads what it would draw.
#pragma once

#include "Common/UnicodeString.h"
#include "GameClient/GenOnlineInGamePanel.h"

#include <string>
#include <vector>

// The registry key of the RmlUi panel: while it is registered, GO's window stays off the screen.
#define GENONLINE_PANEL_RMLUI_KEY "RmlUi/GOInGamePanel"

// GO's RowKind and Action values, in its order.
enum GenOnlineInGamePanelViewKind
{
	GENONLINE_PANEL_ROW_SECTION,
	GENONLINE_PANEL_ROW_NOTE,
	GENONLINE_PANEL_ROW_DELAY,
	GENONLINE_PANEL_ROW_MATCH_CHAT,
	GENONLINE_PANEL_ROW_CONVERSATION,
	GENONLINE_PANEL_ROW_BACK,
	GENONLINE_PANEL_ROW_LINE,
	GENONLINE_PANEL_ROW_PLAYER,
	GENONLINE_PANEL_ROW_SETTING,
	GENONLINE_PANEL_ROW_BUTTONS,
};

enum GenOnlineInGamePanelViewAction
{
	GENONLINE_PANEL_ACTION_NONE,
	GENONLINE_PANEL_ACTION_MATCH_CHAT,
	GENONLINE_PANEL_ACTION_OPEN,
	GENONLINE_PANEL_ACTION_BACK,
	GENONLINE_PANEL_ACTION_MUTE,
	GENONLINE_PANEL_ACTION_BLOCK,
	GENONLINE_PANEL_ACTION_REPORT,
	GENONLINE_PANEL_ACTION_DOWN,
	GENONLINE_PANEL_ACTION_UP,
	GENONLINE_PANEL_ACTION_TOGGLE,
	GENONLINE_PANEL_ACTION_SAVE_DEFAULT,
	GENONLINE_PANEL_ACTION_RESET,
	GENONLINE_PANEL_ACTION_DETAILS,
	GENONLINE_PANEL_ACTION_SIDE,
};

// One part of a player's second line: the side, the state, a connection problem.
struct GenOnlineInGamePanelViewPart
{
	UnicodeString text;
	Int color = 0;
};

// A row as GO's window draws it. Colours are GO's ARGB.
struct GenOnlineInGamePanelViewRow
{
	Int kind = GENONLINE_PANEL_ROW_NOTE;
	UnicodeString text;					// the section, note or line; a setting's label; a player's, chat's or conversation's name
	Int textColor = 0;
	UnicodeString side;					// the right-hand text: a conversation's state, the delay's trend, a setting's value, a ping
	Int sideColor = 0;
	Int bars = -1;						// a player's connection bars, -1 without a connection
	Int playerColor = 0;
	std::string sideIcon;				// a player's army icon (a mapped image), empty for none
	UnicodeString sideName;				// its tooltip
	UnicodeString details;				// the connection's tooltip
	std::vector<GenOnlineInGamePanelViewPart> parts;	// a player's second line
	Bool steps = FALSE;					// a setting with - and +
	Bool toggle = FALSE;				// the retaliation switch
	Int actionCount = 0;				// the row's actions in their keyboard order
	Int actions[3] = {};
	Bool actionOn[3] = {};				// mute and block that are on
	UnicodeString actionLabels[3];		// a button's text, an icon's tooltip
	std::string actionIcons[3];			// a player's action icons (the dock art, without Enabled / Hilite)
	UnicodeString tooltip;				// the row's own tooltip (Back)
};

struct GenOnlineInGamePanelView
{
	Int tab = GENONLINE_PANEL_QUICK_OPTIONS;
	Int tabCount = 0;
	Int tabs[3] = {};
	UnicodeString tabLabels[3];
	UnicodeString tabTips[3];
	std::string tabIcons[3];			// the dock art, without Enabled / Hilite
	Int unread = 0;						// the Chat tab's badge
	UnicodeString heading;
	UnicodeString closeTip;
	std::vector<GenOnlineInGamePanelViewRow> rows;
	Int focusRow = -1;					// GO's keyboard focus: a row, or -1 for the tab strip
	Int focusColumn = 0;
	Bool keyboard = FALSE;				// the keys reach the panel
	Bool entryShown = FALSE;			// an open conversation's field
	Bool entryKeyboard = FALSE;
	UnicodeString entryText;
	UnicodeString entryHint;
	Bool fixedPage = FALSE;				// an open conversation keeps one height
	Int fixedHeight = 0;
	Int left = 0;						// where GO's window would sit and how wide, in screen pixels
	Int top = 0;
	Int width = 0;
	Int bottomLimit = 0;				// the panel ends above the control bar
	Int screenBottom = 0;				// or at the screen's foot where that leaves no page (GenOnlineInGamePanelPlace())
	Int minimumPage = 0;
};

// FALSE while the panel is closed, outside a match or behind a hidden interface.
Bool GenOnlineInGamePanelRead(GenOnlineInGamePanelView &view);
// A click on a row's action, as the window's; repeat is a held step's repeat, which neither clicks nor moves the focus.
// x, y place the report menu.
void GenOnlineInGamePanelPerform(Int row, Int action, Int x, Int y, Bool repeat);
void GenOnlineInGamePanelSelect(GenOnlineInGamePanelTab tab);
void GenOnlineInGamePanelClose();
// The open conversation's field takes the keyboard; GO's own field receives the typing.
void GenOnlineInGamePanelFocusEntry();
// A drag of the title bar.
void GenOnlineInGamePanelMoveTo(Int left, Int top);
// The open conversation scrolled to its top: it shows older lines.
void GenOnlineInGamePanelShowOlder();
