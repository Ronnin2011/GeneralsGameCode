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

// Ronin @feature 22/11/2026 DX9: GO's Communicator as a movable RmlUi window over the hub, the game setup and the score screen.
// Ronin @feature 02/12/2026 DX9: GO's 01/12 Communicator - lists and player menu from GO (GenOnlineCommunicatorModel.h), the
// conversation from GO's cache as its dock reads it. GO's window stays open, hidden.
#pragma once

#include "GameClient/GenOnlineCommunicatorModel.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOPersona.h"
#include "W3DDevice/GameClient/RmlUi/RmlGrowOnlyList.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Rml { class ElementDocument; class Event; }
class GameWindow;

class RmlGOCommunicator
{
public:
	static RmlGOCommunicator &instance();
	static void tick();		// RmlUiManager::update(): follows GO's buddy overlay over the RmlUi online pages
	static int notificationCount();	// Ronin @feature 01/12/2026 DX9: Social's badge on the setup page and score screen
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: an open menu, else the window

private:
	RmlGOCommunicator() : m_rowViews(m_model.rows), m_lineViews(m_model.lines), m_menuViews(m_model.menu) {}

	void load();
	void read();
	void readHeader();
	void readRows();
	void readPeer();
	void readConversation();
	void setPeer(int64_t user);
	void run(const GenOnlineCommunicatorButton &button, int64_t user);
	void joinLobby(int64_t lobbyID);
	void setNote(const std::wstring &text);
	void sendLine(Rml::Event &ev);
	void openMenu(int kind, int64_t user, Rml::Event &ev);
	void closeMenu();
	// Ronin @feature 04/12/2026 DX9: GO's Profile shows the player in place of the conversation; GO's popup closes unseen.
	void takeProfile();
	void showProfile(int64_t user, const std::wstring &name);
	void hideProfile();
	void onProfileBack(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	void onTab(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onRowPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onRowHover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 04/12/2026 DX9: GO's card
	void onRowButton(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onFold(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLinePress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLineJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMenuPick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMenuClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPresence(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPeerProfile(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPeerMore(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatCommitted(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSend(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSearchChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onAddTyped(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	enum MenuKind { MENU_NONE, MENU_PLAYER, MENU_PRESENCE };

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	GameWindow *m_hiddenRoot = nullptr;		// GO's window this hid, shown again if the page under it goes while the overlay stays
	unsigned int m_lastRead = 0;			// GO rebuilds its lists twice a second; this reads them ten times a second
	size_t m_rowsSignature = 0;				// each part is rebuilt only when what GO holds changed
	size_t m_peerSignature = 0;
	size_t m_linesSignature = 0;
	std::vector<GenOnlineCommunicatorRow> m_rows;	// the shown tab's rows as GO gave them: the players the presses mean
	std::vector<uint32_t> m_lineKeys;		// the shown lines' message keys (0 a note) and invite lobbies
	std::vector<int64_t> m_lineLobbies;
	std::vector<GenOnlineCommunicatorButton> m_menuEntries;
	int m_menuKind = MENU_NONE;
	int64_t m_menuUser = -1;
	int64_t m_peer = -1;					// the conversation shown on the left
	std::wstring m_note;					// a send or join that failed, under the peer's lines until the next send
	// Ronin @feature 29/11/2026 DX9: an invite's Join over the hub opens Custom Match, then hands the lobby to GO's lobby menu.
	int64_t m_pendingInvite = 0;
	unsigned int m_pendingInviteSince = 0;
	unsigned int m_profileRequest = 0;		// a stats reply for an older profile (or none) is dropped

	struct RowModel
	{
		bool heading = false;
		Rml::String label;			// a heading's text and count
		bool foldable = false;
		bool folded = false;
		Rml::String role;			// GO's role tag as its chat draws it ("GO STAFF"), empty for none
		Rml::String roleColor;
		Rml::String name;
		Rml::String nameColor;		// the role colour, muted offline, empty for the page's own
		Rml::String tag;			// "#0042", dimmed after the name
		Rml::String activity;
		Rml::String dotColor;		// GO's presence colour, empty without a dot
		int unread = 0;
		Rml::String button0;		// GO's row buttons, empty for none
		Rml::String button1;
		bool red0 = false;
		bool red1 = false;
		bool selected = false;		// the conversation shown
		int index = 0;
		bool used = true;
	};

	struct LineModel
	{
		Rml::String rml;			// GO's line, its colour and style spans as RmlUi spans
		Rml::String kind;			// message, note or invite: the line's own colour
		bool join = false;
		int index = 0;
		bool used = true;
	};

	struct MenuModel
	{
		Rml::String label;
		Rml::String dotColor;		// the presence menu's dots
		bool red = false;
		bool rule = false;			// a line above the first staff action
		int index = 0;
		bool used = true;
	};

	struct Model
	{
		int tab = 0;
		int unread = 0;				// the Messages tab's badge
		int requests = 0;			// the Players tab's badge
		int invites = 0;			// the Clan tab's badge
		bool clanTab = false;		// GO shows the Clan tab
		Rml::String tabMessages;
		Rml::String tabPlayers;
		Rml::String tabClan;
		Rml::String selfName;
		Rml::String presenceLabel;
		Rml::String presenceColor;
		Rml::String searchText;
		Rml::String searchHint;
		Rml::String addLabel;
		Rml::String emptyText;		// the tab's text while its list is empty
		bool empty = false;
		Rml::String footLeft;
		Rml::String footRight;
		Rml::Vector<RowModel> rows;

		bool peerShown = false;
		Rml::String peerRole;
		Rml::String peerRoleColor;
		Rml::String peerName;
		Rml::String peerColor;
		Rml::String peerTag;
		Rml::String peerStatus;
		Rml::String peerDot;
		Rml::String profileLabel;
		Rml::Vector<LineModel> lines;
		Rml::String chatText;

		bool profileShown = false;
		bool profileLoaded = false;		// the stats came: the persona shows, else profileWaiting
		Rml::String profileWaiting;
		Rml::String profileRole;
		Rml::String profileRoleColor;
		Rml::String profileName;
		Rml::String profileColor;
		Rml::String profileTag;
		Rml::String profileDot;
		Rml::String profileStatus;
		Rml::String profileID;			// "GenID 123" to the player and to staff, else empty (GO's popup)
		Rml::String profileHonorsText;
		RmlGOPersona profile;

		bool menuShown = false;
		Rml::String menuTitle;
		Rml::String menuLeft = "0px";	// fixed places from the window's corner: these are the screen's places less that corner
		Rml::String menuTop = "0px";
		Rml::String shadeLeft = "0px";
		Rml::String shadeTop = "0px";
		Rml::String shadeWidth = "0px";
		Rml::String shadeHeight = "0px";
		Rml::Vector<MenuModel> menu;
	} m_model;

	RmlGrowOnlyList<RowModel> m_rowViews;
	RmlGrowOnlyList<LineModel> m_lineViews;
	RmlGrowOnlyList<MenuModel> m_menuViews;
};
