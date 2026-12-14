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

// Ronin @feature 02/12/2026 DX9: GO's Communicator lists and player menu for the RmlUi Communicator (RmlGOCommunicator).
// GenOnlineCommunicator.cpp builds them as for its own window and runs each action with its own code.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// GenOnlineCommunicator.cpp's ButtonAction, in its order (a static_assert there keeps the two in step).
enum GenOnlineCommunicatorAction
{
	GENONLINE_ACTION_NONE,
	GENONLINE_ACTION_JOIN,
	GENONLINE_ACTION_INVITE,
	GENONLINE_ACTION_MESSAGE,
	GENONLINE_ACTION_ADD,
	GENONLINE_ACTION_ACCEPT,
	GENONLINE_ACTION_DENY,
	GENONLINE_ACTION_CANCEL,
	GENONLINE_ACTION_UNBLOCK,
	GENONLINE_ACTION_PROFILE,
	GENONLINE_ACTION_REMOVE,
	GENONLINE_ACTION_BLOCK,
	GENONLINE_ACTION_KICK,
	GENONLINE_ACTION_MUTE,
	GENONLINE_ACTION_BAN,
};

// A row button or a menu entry: GO's action and label, red for one that takes something away, a Join's lobby.
struct GenOnlineCommunicatorButton
{
	int action = GENONLINE_ACTION_NONE;
	std::wstring label;
	bool red = false;
	int64_t lobby = -1;
};

// One line of a tab as GO lists it: a group heading or a player.
struct GenOnlineCommunicatorRow
{
	bool heading = false;
	std::wstring label;		// a heading's text
	int count = 0;			// a heading's count, -1 for a Recent match title
	bool foldable = false;	// a folding heading: Requests, Offline, Recent or Blocked
	bool folded = false;
	int group = 0;			// the group a folding heading folds, for GenOnlineCommunicatorToggleGroup
	int64_t user = -1;
	std::wstring name;
	std::wstring activity;
	std::string dot;		// online, idle, do_not_disturb, invisible or offline; empty for none
	int unread = 0;
	GenOnlineCommunicatorButton buttons[2];
};

// The rows of a GenOnlineCommunicatorTab, rebuilt at GO's pace (twice a second, or after a change).
void GenOnlineCommunicatorRows(int tab, std::vector<GenOnlineCommunicatorRow> &rows);
// GO's tab badges, whether it shows the Clan tab, and the open tab's footer.
struct GenOnlineCommunicatorStatus
{
	int messagesUnread = 0;		// the Messages tab's badge
	int requestsReceived = 0;	// the Players tab's badge
	int invitesOpen = 0;		// the Clan tab's badge
	bool clanTab = false;
	std::wstring footLeft;
	std::wstring footRight;
};
void GenOnlineCommunicatorStatusOf(GenOnlineCommunicatorStatus &status);
// GO's player menu: the row's buttons, then Message, Profile, friend, block and the staff actions.
void GenOnlineCommunicatorMenu(int64_t user, std::vector<GenOnlineCommunicatorButton> &entries);
// A row button or menu entry, run by GO's own code.
void GenOnlineCommunicatorPress(int action, int64_t user);
int GenOnlineCommunicatorTab();
void GenOnlineCommunicatorSetTab(int tab);
void GenOnlineCommunicatorToggleGroup(int group);
// GO's find field: the text filters the friends, find (Enter) looks the name up.
void GenOnlineCommunicatorSearch(const std::wstring &text, bool find);
// GO's Add friend beside the field: adds the found player of the typed name, else looks it up. True when GO emptied the field.
bool GenOnlineCommunicatorAddTyped();
