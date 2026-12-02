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

// Ronin @feature 22/11/2026 DX9: GO's Communicator (GenOnlineBuddyOverlay.wnd) as a movable RmlUi window over the hub. GO fills and
// answers its .wnd; this hides it, shows its lists and sends its gadgets' input to their owner. Elsewhere GO's window stays.
#pragma once

#include "W3DDevice/GameClient/RmlUi/RmlGrowOnlyList.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

#include <cstddef>
#include <cstdint>

namespace Rml { class ElementDocument; class Event; }
class GameWindow;

class RmlGOCommunicator
{
public:
	static RmlGOCommunicator &instance();
	static void tick();		// RmlUiManager::update(): follows GO's buddy overlay over the hub
	static int notificationCount();	// Ronin @feature 01/12/2026 DX9: Social's badge on the setup page and score screen
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: the .wnd's Hide button, as its ESC

private:
	RmlGOCommunicator() : m_buddyRows(m_model.buddies), m_chatRows(m_model.chat), m_blockedRows(m_model.blocked),
		m_requestRows(m_model.requests) {}

	void load();
	void read(GameWindow *root);
	void readHeader(GameWindow *root);
	void readBuddies(GameWindow *listbox);
	void readChat(GameWindow *listbox);
	void readBlocked(GameWindow *listbox);
	void readRequests(GameWindow *listbox);
	void press(const char *buttonName);
	void listPress(const char *listboxName, int row, Rml::Event &ev);
	void sendLine(Rml::Event &ev);
	void requestAction(int row, int action);	// 0 accept, 1 ignore, 2 cancel: GO's own social calls, as its cells make them
	void addNote(const wchar_t *text);			// a line in GO's chat list, as its AddCommunicatorNote()

	void onBuddyPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onBlockedPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onTabBuddies(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onTabRequests(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onTabBlocked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatCommitted(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSend(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onRequestAccept(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onRequestIgnore(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onRequestCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onUnblock(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPeerAdd(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPeerInvite(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPeerProfile(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPeerMore(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSearchChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	GameWindow *m_hiddenRoot = nullptr;	// the .wnd this hid, shown again if the hub goes while the overlay stays
	size_t m_buddiesSignature = 0;			// the lists are rebuilt only when what GO shows changed
	size_t m_chatSignature = 0;
	size_t m_blockedSignature = 0;
	size_t m_requestsSignature = 0;
	size_t m_headerSignature = 0;
	Rml::String m_selectedDot;				// the selected friend's dot, for the conversation header
	// Ronin @feature 29/11/2026 DX9: an invite's Join over the hub opens Custom Match, then hands the lobby to GO's lobby menu.
	int64_t m_pendingInvite = 0;
	unsigned int m_pendingInviteSince = 0;

	struct BuddyModel
	{
		Rml::String name;
		Rml::String nameColor;
		Rml::String status;
		Rml::String dot;		// on, off, or empty for a non-friend row
		int unread = 0;			// a heading row: its count
		bool heading = false;	// GO's "Online" / "Offline" group rows
		bool selected = false;
		bool unblock = false;	// a blocked player's row (GO's Unblock cell)
		int index = 0;			// the .wnd listbox row
		bool used = true;
	};

	struct LineModel
	{
		Rml::String text;
		Rml::String color;
		bool join = false;		// an invite line: GO's Join cell
		int index = 0;
		bool used = true;
	};

	struct RequestModel
	{
		Rml::String name;
		int kind = 0;			// 0 a heading, 1 incoming (Accept / Ignore), 2 sent (Waiting / Cancel)
		int index = 0;
		bool used = true;
	};

	struct Model
	{
		Rml::String tab = "buddies";
		Rml::String requestsLabel = "Requests";
		Rml::String chatText;
		Rml::String searchText;
		// GO's conversation header: the peer's name, status and dot, and the buttons it shows for that peer.
		bool peerShown = false;
		Rml::String peerName;
		Rml::String peerColor;
		Rml::String peerStatus;
		Rml::String peerDot;
		bool showAdd = false;
		Rml::String addText;
		bool showInvite = false;
		bool showProfile = false;
		bool showMore = false;
		Rml::Vector<BuddyModel> buddies;
		Rml::Vector<LineModel> chat;
		Rml::Vector<BuddyModel> blocked;
		Rml::Vector<RequestModel> requests;
		int blockedCount = 0;
	} m_model;

	RmlGrowOnlyList<BuddyModel> m_buddyRows;
	RmlGrowOnlyList<LineModel> m_chatRows;
	RmlGrowOnlyList<BuddyModel> m_blockedRows;
	RmlGrowOnlyList<RequestModel> m_requestRows;
};
