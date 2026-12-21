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
	GENONLINE_ACTION_WARN,	// Ronin @feature 21/12/2026 DX9: GO's staff Warn (20/12)
	GENONLINE_ACTION_KICK,
	GENONLINE_ACTION_MUTE,
	GENONLINE_ACTION_BAN,
	// Ronin @feature 19/12/2026 DX9: GO's group actions (on a row or a header), then the ones above its lists.
	GENONLINE_ACTION_OPEN_CHAT,
	GENONLINE_ACTION_LEAVE,
	GENONLINE_ACTION_ADD_MEMBERS,
	GENONLINE_ACTION_CLAN_KICK,
	GENONLINE_ACTION_PROMOTE,
	GENONLINE_ACTION_DEMOTE,
	GENONLINE_ACTION_TRANSFER,
	GENONLINE_ACTION_DISBAND,
	GENONLINE_ACTION_CLAN_INVITE,
	GENONLINE_ACTION_REVOKE,
	GENONLINE_ACTION_ACCEPT_INVITE,
	GENONLINE_ACTION_DECLINE_INVITE,
	GENONLINE_ACTION_PICK,
	GENONLINE_ACTION_NEW_GROUP,
	GENONLINE_ACTION_SORT,
	GENONLINE_ACTION_CREATE_GROUP,
	GENONLINE_ACTION_ADD_PICKED,
	GENONLINE_ACTION_CANCEL_PICK,
	GENONLINE_ACTION_CREATE_CLAN,
	GENONLINE_ACTION_INVITE_PICK,
	GENONLINE_ACTION_MANAGE,
	GENONLINE_ACTION_INVITE_JOIN,
	GENONLINE_ACTION_INVITE_DISMISS,
};

// A row button or a menu entry: GO's action and label, red for one that takes something away, a Join's lobby.
struct GenOnlineCommunicatorButton
{
	int action = GENONLINE_ACTION_NONE;
	std::wstring label;
	bool red = false;
	int64_t lobby = -1;
	int64_t group = 0;		// Ronin @feature 19/12/2026 DX9: the chat or clan a group action works on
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
	GenOnlineCommunicatorButton buttons[3];
	// Ronin @feature 19/12/2026 DX9: a Messages row (key = the DM peer or the group key, kind = ConversationKind; label = a
	// clan chat's tag), a chat or clan row's group, a friend ticked in GO's picker.
	bool conversation = false;
	int64_t key = -1;
	int kind = 0;
	bool dim = false;		// the running match refuses this conversation
	int64_t groupID = 0;
	bool picked = false;
};

// The rows of a GenOnlineCommunicatorTab, rebuilt at GO's pace (twice a second, or after a change). The open tab gives
// what GO shows in it: the friend picker while one is open.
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
// GO's player menu: the row's buttons, then Message, Profile, friend, block and the staff actions; on a clan roster row
// (group = the clan) the clan actions the rank allows.
void GenOnlineCommunicatorMenu(int64_t user, int64_t group, std::vector<GenOnlineCommunicatorButton> &entries);
// A row button or menu entry, run by GO's own code: a group action on its group.
void GenOnlineCommunicatorPress(int action, int64_t user, int64_t group);
// Ronin @feature 19/12/2026 DX9: a button above the lists or on the invite card, as GO's top row runs it.
void GenOnlineCommunicatorPressBar(int action);
int GenOnlineCommunicatorTab();
void GenOnlineCommunicatorSetTab(int tab);
void GenOnlineCommunicatorToggleGroup(int group);
// GO's find field: the text filters the friends, find (Enter) looks the name up.
void GenOnlineCommunicatorSearch(const std::wstring &text, bool find);

// Ronin @feature 19/12/2026 DX9: GO's 12.5 Communicator - the bar above each list, the friend picker, group and clan chats,
// the clan header, the Messages search and sort.
// The entries and buttons above the open list, the Messages list's New chat / Sort / search, and GO's text for an empty list.
struct GenOnlineCommunicatorBar
{
	bool entry = false;		// GO's name entry: a friend to add, a chat's name, a clan's name
	std::wstring hint;
	bool tag = false;		// and the clan tag beside it
	std::wstring tagHint;
	std::vector<GenOnlineCommunicatorButton> buttons;
	bool picking = false;	// the friend picker is open: a row press ticks the friend
	bool messages = false;	// the Messages list
	GenOnlineCommunicatorButton newChat;
	GenOnlineCommunicatorButton sort;
	std::wstring filterHint;
	std::wstring emptyText;
};
void GenOnlineCommunicatorBarOf(GenOnlineCommunicatorBar &bar);
// GO's entries as typed here (the name entry is GenOnlineCommunicatorSearch's), and what they hold (GO empties them).
void GenOnlineCommunicatorSetTag(const std::wstring &text);
void GenOnlineCommunicatorEntries(std::wstring &name, std::wstring &tag);
void GenOnlineCommunicatorFilter(const std::wstring &text);
// Enter in the name entry: GO finds the player, makes the chat or creates the clan, as its tab says.
void GenOnlineCommunicatorSubmit();

// The conversation shown: header, buttons, the clan chat's tag, GO's lobby invite card (the selected conversation only).
struct GenOnlineCommunicatorConversation
{
	bool valid = false;
	bool group = false;
	bool dim = false;		// the running match refuses it: sub says why
	int kind = 0;
	std::wstring kindLabel;
	std::wstring name;
	std::wstring sub;
	std::string dot;
	int64_t user = 0;
	int64_t groupID = 0;
	GenOnlineCommunicatorButton buttons[2];
	bool card = false;
	bool cardPending = false;
	int64_t cardLobby = 0;
	std::wstring cardTitle;
	std::wstring cardName;
	std::wstring cardDetails;
	GenOnlineCommunicatorButton cardJoin;
	GenOnlineCommunicatorButton cardDismiss;
};
void GenOnlineCommunicatorConversationOf(int64_t key, GenOnlineCommunicatorConversation &conversation);
// GO's selected conversation, which its own actions change (a new chat, a clan's Chat); this page tells GO its own.
int64_t GenOnlineCommunicatorSelected();
void GenOnlineCommunicatorSelect(int64_t key);

// The clan above its roster: tag, name, size, Chat and the Manage entries the rank allows.
struct GenOnlineCommunicatorClan
{
	bool present = false;
	int64_t group = 0;
	std::wstring tag;
	std::wstring title;
	std::wstring sub;
	GenOnlineCommunicatorButton chat;
	std::wstring manage;
	std::vector<GenOnlineCommunicatorButton> manageEntries;
};
void GenOnlineCommunicatorClanOf(GenOnlineCommunicatorClan &clan);
