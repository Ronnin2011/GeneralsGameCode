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

// Ronin @feature 22/11/2026 DX9: the Communicator over the hub. Each frame it reads GO's three .wnd lists (buddies, the selected
// buddy's chat, the blocked players); its presses go to the gadgets' owner as GBM_SELECTED / GLM_RIGHT_CLICKED / GEM_EDIT_DONE.
#include "W3DDevice/GameClient/RmlUi/RmlGOCommunicator.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/GenOnlineLobbyInterface.h"
#include "GameNetwork/GenOnline/GenOnlineSocialInterface.h"

#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/IMEManager.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "W3DDevice/GameClient/RmlUi/RmlChatInput.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOGameSetup.h"
#include "W3DDevice/GameClient/RmlUi/RmlOnlineWelcomeScreen.h"
#include "W3DDevice/GameClient/RmlUi/RmlScoreScreen.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cwchar>
#include <functional>
#include <string>

extern void GenOnlineCloseRightClickMenus();	// GenOnlineBuddyOverlay.cpp: a click elsewhere closes GO's right-click menu
extern void GenOnlineGetConversationPeer(int64_t userID, UnicodeString &name, std::string &dot, UnicodeString &status);	// GenOnlineBuddyOverlay.cpp

namespace
{
	// The registry's key: not a .wnd path, so GameSpyOpenOverlay() still builds GO's .wnd.
	const char *const kCommunicatorKey = "RmlUi/GOCommunicator";
	const char *const kRootName = "WOLBuddyOverlay.wnd:BuddyMenuParent";

	GameWindow *child(GameWindow *root, const char *name)
	{
		return TheWindowManager->winGetWindowFromId(root, TheNameKeyGenerator->nameToKey(AsciiString(name)));
	}

	void addSignature(std::wstring &signature, const UnicodeString &text, Color color)
	{
		signature += text.str();
		signature += L'\x1F';
		signature += (wchar_t)(color & 0xFFFF);
		signature += (wchar_t)((color >> 16) & 0xFFFF);
	}

	bool inside(GameWindow *window, GameWindow *root)
	{
		for (; window != nullptr; window = window->winGetParent())
			if (window == root)
				return true;
		return false;
	}

	// Ronin @bugfix 01/12/2026 DX9: GO focuses its chat entry when a conversation opens; the IME manager follows it and takes
	// every WM_CHAR ahead of RmlUi (as RmlGOGameSetup.cpp's).
	void releaseKeyboard(GameWindow *root)
	{
		if (inside(TheWindowManager->winGetFocus(), root))
			TheWindowManager->winSetFocus(nullptr);
		if (TheIMEManager != nullptr && inside(TheIMEManager->getWindow(), root))
			TheIMEManager->attach(nullptr);
	}
}

//-------------------------------------------------------------------------------------------------
RmlGOCommunicator &RmlGOCommunicator::instance()
{
	static RmlGOCommunicator s_communicator;
	return s_communicator;
}

// GO's overlay is open over an RmlUi online page: the RmlUi window. Anywhere else GO's own window, shown again if this hid it.
void RmlGOCommunicator::tick()
{
	RmlGOCommunicator &communicator = instance();
	if (communicator.m_pendingInvite > 0)
	{
		// GO's lobby menu takes the invite once it is up; a Custom Match that never opened (a search kept) lets it lapse.
		if (GenOnlineLobbyMenuIsActive())
		{
			GenOnlineLobbyMenuJoinInvite(communicator.m_pendingInvite);
			communicator.m_pendingInvite = 0;
		}
		else if (::GetTickCount() - communicator.m_pendingInviteSince > 20000)
			communicator.m_pendingInvite = 0;
	}
	GameWindow *root = nullptr;
	if (TheWindowManager != nullptr && RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd"))
		&& GameSpyIsOverlayOpen(GSOVERLAY_BUDDY))
		root = child(nullptr, kRootName);
	// Ronin @feature 01/12/2026 DX9: over the game setup page and the score screen too (both RmlUi, their .wnd hidden or gone).
	const bool overHub = RmlUiScreenRegistry::isOpen(AsciiString("Menus/GenOnlineWelcomeMenu.wnd"))
		|| RmlGOGameSetup::instance().isVisible() || RmlScoreScreen::instance().isVisible();

	if (root == nullptr || !overHub)
	{
		if (communicator.isVisible())
			RmlUiScreenRegistry::close(AsciiString(kCommunicatorKey));
		if (root != nullptr && root == communicator.m_hiddenRoot && root->winIsHidden())
			root->winHide(FALSE);
		communicator.m_hiddenRoot = nullptr;
		return;
	}

	if (!communicator.isVisible())
		RmlUiScreenRegistry::open(AsciiString(kCommunicatorKey));
	if (!communicator.isVisible())
		return;	// no window (its document did not load): GO's own stays up
	if (!root->winIsHidden())
		root->winHide(TRUE);	// its gadgets stay, unseen: GO's code still fills and reads them
	releaseKeyboard(root);
	communicator.m_hiddenRoot = root;
	communicator.read(root);
}

// GO's own buttons showed it as "Buddies [3]": unread messages and waiting requests.
int RmlGOCommunicator::notificationCount()
{
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	const int count = social != nullptr ? social->GetNumTotalNotifications() : 0;
	return count > 0 ? count : 0;
}

void RmlGOCommunicator::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("communicator");
	if (constructor)
	{
		Rml::StructHandle<BuddyModel> buddyHandle = constructor.RegisterStruct<BuddyModel>();
		if (buddyHandle)
		{
			buddyHandle.RegisterMember("name", &BuddyModel::name);
			buddyHandle.RegisterMember("name_color", &BuddyModel::nameColor);
			buddyHandle.RegisterMember("status", &BuddyModel::status);
			buddyHandle.RegisterMember("dot", &BuddyModel::dot);
			buddyHandle.RegisterMember("unread", &BuddyModel::unread);
			buddyHandle.RegisterMember("heading", &BuddyModel::heading);
			buddyHandle.RegisterMember("selected", &BuddyModel::selected);
			buddyHandle.RegisterMember("unblock", &BuddyModel::unblock);
			buddyHandle.RegisterMember("index", &BuddyModel::index);
			buddyHandle.RegisterMember("used", &BuddyModel::used);
		}
		constructor.RegisterArray<Rml::Vector<BuddyModel>>();

		Rml::StructHandle<LineModel> lineHandle = constructor.RegisterStruct<LineModel>();
		if (lineHandle)
		{
			lineHandle.RegisterMember("text", &LineModel::text);
			lineHandle.RegisterMember("color", &LineModel::color);
			lineHandle.RegisterMember("join", &LineModel::join);
			lineHandle.RegisterMember("index", &LineModel::index);
			lineHandle.RegisterMember("used", &LineModel::used);
		}
		constructor.RegisterArray<Rml::Vector<LineModel>>();

		Rml::StructHandle<RequestModel> requestHandle = constructor.RegisterStruct<RequestModel>();
		if (requestHandle)
		{
			requestHandle.RegisterMember("name", &RequestModel::name);
			requestHandle.RegisterMember("kind", &RequestModel::kind);
			requestHandle.RegisterMember("index", &RequestModel::index);
			requestHandle.RegisterMember("used", &RequestModel::used);
		}
		constructor.RegisterArray<Rml::Vector<RequestModel>>();

		constructor.Bind("tab", &m_model.tab);
		constructor.Bind("requests_label", &m_model.requestsLabel);
		constructor.Bind("chat_text", &m_model.chatText);
		constructor.Bind("search_text", &m_model.searchText);
		constructor.Bind("peer_shown", &m_model.peerShown);
		constructor.Bind("peer_name", &m_model.peerName);
		constructor.Bind("peer_color", &m_model.peerColor);
		constructor.Bind("peer_status", &m_model.peerStatus);
		constructor.Bind("peer_dot", &m_model.peerDot);
		constructor.Bind("show_add", &m_model.showAdd);
		constructor.Bind("add_text", &m_model.addText);
		constructor.Bind("show_invite", &m_model.showInvite);
		constructor.Bind("show_profile", &m_model.showProfile);
		constructor.Bind("show_more", &m_model.showMore);
		constructor.Bind("buddies", &m_model.buddies);
		constructor.Bind("chat", &m_model.chat);
		constructor.Bind("blocked", &m_model.blocked);
		constructor.Bind("requests", &m_model.requests);
		constructor.Bind("blocked_count", &m_model.blockedCount);

		constructor.BindEventCallback("buddy_press", &RmlGOCommunicator::onBuddyPress, this);
		constructor.BindEventCallback("chat_press", &RmlGOCommunicator::onChatPress, this);
		constructor.BindEventCallback("blocked_press", &RmlGOCommunicator::onBlockedPress, this);
		constructor.BindEventCallback("tab_buddies", &RmlGOCommunicator::onTabBuddies, this);
		constructor.BindEventCallback("tab_requests", &RmlGOCommunicator::onTabRequests, this);
		constructor.BindEventCallback("tab_blocked", &RmlGOCommunicator::onTabBlocked, this);
		constructor.BindEventCallback("close", &RmlGOCommunicator::onClose, this);
		constructor.BindEventCallback("chat_committed", &RmlGOCommunicator::onChatCommitted, this);
		constructor.BindEventCallback("send", &RmlGOCommunicator::onSend, this);
		constructor.BindEventCallback("request_accept", &RmlGOCommunicator::onRequestAccept, this);
		constructor.BindEventCallback("request_ignore", &RmlGOCommunicator::onRequestIgnore, this);
		constructor.BindEventCallback("request_cancel", &RmlGOCommunicator::onRequestCancel, this);
		constructor.BindEventCallback("unblock", &RmlGOCommunicator::onUnblock, this);
		constructor.BindEventCallback("peer_add", &RmlGOCommunicator::onPeerAdd, this);
		constructor.BindEventCallback("peer_invite", &RmlGOCommunicator::onPeerInvite, this);
		constructor.BindEventCallback("peer_profile", &RmlGOCommunicator::onPeerProfile, this);
		constructor.BindEventCallback("peer_more", &RmlGOCommunicator::onPeerMore, this);
		constructor.BindEventCallback("search_changed", &RmlGOCommunicator::onSearchChanged, this);
		constructor.BindEventCallback("chat_join", &RmlGOCommunicator::onChatJoin, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/Communicator.rml");
}

void RmlGOCommunicator::open()
{
	load();
	if (!m_document)
		return;
	// A fresh overlay: read everything again.
	m_buddiesSignature = m_chatSignature = m_blockedSignature = m_requestsSignature = m_headerSignature = 0;
	if (!m_document->IsVisible())
		m_document->Show();
	m_document->PullToFront();
}

void RmlGOCommunicator::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOCommunicator::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlGOCommunicator::back()
{
	press("WOLBuddyOverlay.wnd:ButtonHide");
}

//-------------------------------------------------------------------------------------------------
void RmlGOCommunicator::read(GameWindow *root)
{
	// Ronin @feature 29/11/2026 DX9: GO's three tabs (24/11) - the shown panel is the current one.
	GameWindow *ignoreParent = child(root, "WOLBuddyOverlay.wnd:IgnoreParent");
	GameWindow *requestsParent = child(root, "WOLBuddyOverlay.wnd:RequestsParent");
	const Rml::String tab = ignoreParent != nullptr && !ignoreParent->winIsHidden() ? "blocked"
		: requestsParent != nullptr && !requestsParent->winIsHidden() ? "requests" : "buddies";
	if (tab != m_model.tab)
	{
		m_model.tab = tab;
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("tab");
	}

	if (GameWindow *buddies = child(root, "WOLBuddyOverlay.wnd:ListboxBuddies"))
		readBuddies(buddies);
	if (GameWindow *chat = child(root, "WOLBuddyOverlay.wnd:ListboxBuddyChat"))
		readChat(chat);
	if (GameWindow *blocked = child(root, "WOLBuddyOverlay.wnd:ListboxIgnore"))
		readBlocked(blocked);
	if (GameWindow *requests = child(root, "WOLBuddyOverlay.wnd:ListboxRequests"))
		readRequests(requests);
	readHeader(root);
}

// UpdatePeerHeader()'s windows: the peer's name (gold for a conversation), status and dot, and the buttons it shows for that peer.
void RmlGOCommunicator::readHeader(GameWindow *root)
{
	GameWindow *name = child(root, "WOLBuddyOverlay.wnd:StaticTextPeerName");
	GameWindow *status = child(root, "WOLBuddyOverlay.wnd:StaticTextPeerStatus");
	GameWindow *dot = child(root, "WOLBuddyOverlay.wnd:WindowPeerDot");
	GameWindow *add = child(root, "WOLBuddyOverlay.wnd:ButtonAdd");
	GameWindow *invite = child(root, "WOLBuddyOverlay.wnd:ButtonInvite");
	GameWindow *profile = child(root, "WOLBuddyOverlay.wnd:ButtonProfile");
	GameWindow *more = child(root, "WOLBuddyOverlay.wnd:ButtonMore");
	auto shown = [](GameWindow *window) { return window != nullptr && !window->winIsHidden(); };

	const UnicodeString nameText = name ? GadgetStaticTextGetText(name) : UnicodeString::TheEmptyString;
	const UnicodeString statusText = status ? GadgetStaticTextGetText(status) : UnicodeString::TheEmptyString;
	const UnicodeString addText = add ? add->winGetInstanceData()->getText() : UnicodeString::TheEmptyString;
	const Color nameColor = name ? name->winGetEnabledTextColor() : 0;
	std::wstring signature;
	addSignature(signature, nameText, nameColor);
	addSignature(signature, statusText, 0);
	addSignature(signature, addText, 0);
	signature += (wchar_t)((shown(dot) ? 1 : 0) | (shown(add) ? 2 : 0) | (shown(invite) ? 4 : 0) | (shown(profile) ? 8 : 0) | (shown(more) ? 16 : 0));
	signature += std::wstring(m_selectedDot.begin(), m_selectedDot.end());
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_headerSignature)
		return;
	m_headerSignature = hash;

	m_model.peerShown = shown(dot);
	m_model.peerName = unicodeToUtf8(nameText);
	m_model.peerColor = RmlChatColorHex(nameColor);
	m_model.peerStatus = unicodeToUtf8(statusText);
	m_model.peerDot = m_model.peerShown ? (m_selectedDot.empty() ? Rml::String("off") : m_selectedDot) : Rml::String();
	m_model.showAdd = shown(add);
	m_model.addText = unicodeToUtf8(addText);
	m_model.showInvite = shown(invite);
	m_model.showProfile = shown(profile);
	m_model.showMore = shown(more);
	if (m_modelHandle)
	{
		for (const char *variable : { "peer_shown", "peer_name", "peer_color", "peer_status", "peer_dot", "show_add", "add_text",
			"show_invite", "show_profile", "show_more" })
			m_modelHandle.DirtyVariable(variable);
	}
}

// Ronin @bugfix 29/11/2026 DX9: GO's 24/11 rows - the dot (drawn by GO, the player's id in its data), name, info, unread count;
// a heading row ("Online", "Offline") holds -1 and its count. The dot comes from GO's own lookup, the .wnd draws it.
void RmlGOCommunicator::readBuddies(GameWindow *listbox)
{
	enum { COLUMN_DOT, COLUMN_NAME, COLUMN_INFO, COLUMN_UNREAD };
	const Int count = GadgetListBoxGetNumEntries(listbox);
	if (GadgetListBoxGetNumColumns(listbox) <= COLUMN_UNREAD)
		return;
	Int selected = -1;
	GadgetListBoxGetSelected(listbox, &selected);

	std::wstring signature;
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, COLUMN_NAME), color);
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, COLUMN_INFO), color);
		addSignature(signature, GadgetListBoxGetText(listbox, row, COLUMN_UNREAD), 0);
		signature += (wchar_t)((intptr_t)GadgetListBoxGetItemData(listbox, row, COLUMN_DOT) & 0xFFFF);
	}
	signature += (wchar_t)(selected + 1);
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_buddiesSignature)
		return;
	m_buddiesSignature = hash;

	m_selectedDot.clear();
	m_buddyRows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		const int64_t userID = (int64_t)(intptr_t)GadgetListBoxGetItemData(listbox, row, COLUMN_DOT);
		Color nameColor = 0;
		const UnicodeString name = GadgetListBoxGetTextAndColor(listbox, &nameColor, row, COLUMN_NAME);
		BuddyModel &buddy = m_buddyRows.next();
		buddy.heading = userID < 0;
		buddy.unblock = false;
		buddy.name = unicodeToUtf8(name);
		buddy.nameColor = RmlChatColorHex(nameColor);
		buddy.unread = _wtoi(GadgetListBoxGetText(listbox, row, COLUMN_UNREAD).str());
		buddy.index = row;
		if (buddy.heading)
		{
			buddy.dot.clear();
			buddy.status.clear();
			buddy.selected = false;
			continue;
		}
		UnicodeString peerName, peerStatus;
		std::string dot;
		GenOnlineGetConversationPeer(userID, peerName, dot, peerStatus);
		buddy.dot = dot == "offline" ? "off" : "on";
		buddy.status = unicodeToUtf8(GadgetListBoxGetText(listbox, row, COLUMN_INFO));
		buddy.selected = row == selected;
		if (buddy.selected)
			m_selectedDot = buddy.dot;
	}
	m_buddyRows.endUpdate();

	if (m_modelHandle)
		m_modelHandle.DirtyVariable("buddies");
}

// AddBuddyChatLine()'s rows: the conversation shown is the selected buddy's. Lines come at the end, or the box starts over.
// Ronin @feature 29/11/2026 DX9: an invite line has GO's Join cell (column 1, the lobby id in its data).
void RmlGOCommunicator::readChat(GameWindow *listbox)
{
	const Int count = GadgetListBoxGetNumEntries(listbox);
	const bool joinColumn = GadgetListBoxGetNumColumns(listbox) > 1;
	std::wstring signature;
	signature += (wchar_t)(count & 0xFFFF);
	if (count > 0)
	{
		Color color = 0;
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, 0, 0), color);
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, count - 1, 0), color);
	}
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_chatSignature)
		return;
	m_chatSignature = hash;

	m_chatRows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		const UnicodeString text = GadgetListBoxGetTextAndColor(listbox, &color, row, 0);
		LineModel &line = m_chatRows.next();
		line.text = unicodeToUtf8(text);
		line.color = RmlChatColorHex(color);
		line.join = joinColumn && (intptr_t)GadgetListBoxGetItemData(listbox, row, 1) > 0;
		line.index = row;
	}
	m_chatRows.endUpdate();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("chat");
}

// GenOnlineRefreshIgnoreList()'s rows: the name, and GO's Unblock cell for a blocked player (the id in column 0's data).
void RmlGOCommunicator::readBlocked(GameWindow *listbox)
{
	const Int count = GadgetListBoxGetNumEntries(listbox);
	Int selected = -1;
	GadgetListBoxGetSelected(listbox, &selected);
	std::wstring signature;
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, 0), color);
		signature += (wchar_t)((intptr_t)GadgetListBoxGetItemData(listbox, row, 0) > 0 ? 1 : 0);
	}
	signature += (wchar_t)(selected + 1);
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_blockedSignature)
		return;
	m_blockedSignature = hash;

	m_blockedRows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		BuddyModel &player = m_blockedRows.next();
		player.name = unicodeToUtf8(GadgetListBoxGetText(listbox, row, 0));
		player.heading = false;
		player.unblock = (intptr_t)GadgetListBoxGetItemData(listbox, row, 0) > 0;
		player.selected = row == selected;
		player.index = row;
	}
	m_blockedRows.endUpdate();
	m_model.blockedCount = count;
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("blocked");
		m_modelHandle.DirtyVariable("blocked_count");
	}
}

// Ronin @feature 29/11/2026 DX9: RefreshRequestsList()'s rows - a heading ("INCOMING  2") holds -1 in the name column's data, a request
// its player's id there and its kind (incoming 1, sent 2) in the next column's. The tab says "Requests (n)" for n incoming.
void RmlGOCommunicator::readRequests(GameWindow *listbox)
{
	enum { COLUMN_NAME, COLUMN_FIRST };
	const Int count = GadgetListBoxGetNumEntries(listbox);
	std::wstring signature;
	for (Int row = 0; row < count; ++row)
	{
		addSignature(signature, GadgetListBoxGetText(listbox, row, COLUMN_NAME), 0);
		signature += (wchar_t)((intptr_t)GadgetListBoxGetItemData(listbox, row, COLUMN_FIRST) & 0xFF);
	}
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_requestsSignature)
		return;
	m_requestsSignature = hash;

	int incoming = 0;
	m_requestRows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		RequestModel &request = m_requestRows.next();
		const bool heading = (intptr_t)GadgetListBoxGetItemData(listbox, row, COLUMN_NAME) < 0;
		request.name = unicodeToUtf8(GadgetListBoxGetText(listbox, row, COLUMN_NAME));
		request.kind = heading ? 0 : (int)(intptr_t)GadgetListBoxGetItemData(listbox, row, COLUMN_FIRST);
		request.index = row;
		if (request.kind == 1)
			++incoming;
	}
	m_requestRows.endUpdate();
	m_model.requestsLabel = incoming > 0 ? "Requests (" + std::to_string(incoming) + ")" : Rml::String("Requests");
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("requests");
		m_modelHandle.DirtyVariable("requests_label");
	}
}

// GO's cells call its social interface; so do these, with the row's player id and kind from GO's list.
void RmlGOCommunicator::requestAction(int row, int action)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *listbox = root ? child(root, "WOLBuddyOverlay.wnd:ListboxRequests") : nullptr;
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	if (listbox == nullptr || social == nullptr || row < 0 || row >= GadgetListBoxGetNumEntries(listbox))
		return;
	const int64_t userID = (int64_t)(intptr_t)GadgetListBoxGetItemData(listbox, row, 0);
	const int kind = (int)(intptr_t)GadgetListBoxGetItemData(listbox, row, 1);
	if (userID < 0)
		return;
	if (kind == 1 && action == 0)
		social->AcceptPendingRequest(userID);
	else if (kind == 1 && action == 1)
		social->RejectPendingRequest(userID);
	else if (kind == 2 && action == 2)
		social->CancelSentRequest(userID);
}

// AddCommunicatorNote()'s line in GO's chat list: the text, and an empty Join cell.
void RmlGOCommunicator::addNote(const wchar_t *text)
{
	GameWindow *chat = TheWindowManager ? child(nullptr, "WOLBuddyOverlay.wnd:ListboxBuddyChat") : nullptr;
	if (chat == nullptr)
		return;
	const Int index = GadgetListBoxAddEntryText(chat, UnicodeString(text), GameMakeColor(215, 220, 240, 255), -1, 0);
	if (index >= 0 && GadgetListBoxGetNumColumns(chat) > 1)
		GadgetListBoxAddEntryText(chat, UnicodeString::TheEmptyString, GameMakeColor(215, 220, 240, 255), index, 1);
}

//-------------------------------------------------------------------------------------------------
// A button's GBM_SELECTED to its owner, as GadgetPushButton / GadgetRadioButton send it.
void RmlGOCommunicator::press(const char *buttonName)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *button = root ? child(root, buttonName) : nullptr;
	if (button == nullptr)
		return;
	TheWindowManager->winSendSystemMsg(button->winGetOwner(), GBM_SELECTED, (WindowMsgData)button, button->winGetWindowId());
}

// A row's left press selects it (GadgetListBoxSetSelected sends GLM_SELECTED: GO shows that conversation); a right press is the
// listbox's GLM_RIGHT_CLICKED with the row and the pointer, and GO opens its menu there.
void RmlGOCommunicator::listPress(const char *listboxName, int row, Rml::Event &ev)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *listbox = root ? child(root, listboxName) : nullptr;
	if (listbox == nullptr || row < 0 || row >= GadgetListBoxGetNumEntries(listbox))
		return;

	GenOnlineCloseRightClickMenus();
	const int button = ev.GetParameter<int>("button", 0);
	if (button == 1)
	{
		RightClickStruct rc;
		rc.mouseX = ev.GetParameter<int>("mouse_x", 0);
		rc.mouseY = ev.GetParameter<int>("mouse_y", 0);
		rc.pos = row;
		TheWindowManager->winSendSystemMsg(listbox->winGetOwner(), GLM_RIGHT_CLICKED, (WindowMsgData)listbox, (WindowMsgData)&rc);
	}
	else if (button == 0 && strcmp(listboxName, "WOLBuddyOverlay.wnd:ListboxBuddyChat") != 0)
	{
		GadgetListBoxSetSelected(listbox, row);
	}
}

// The chat line to the .wnd's entry, then its GEM_EDIT_DONE: GO sends it to the selected buddy (or asks to pick one).
void RmlGOCommunicator::sendLine(Rml::Event &ev)
{
	GameWindow *entry = TheWindowManager ? child(nullptr, "WOLBuddyOverlay.wnd:TextEntryChat") : nullptr;
	if (entry != nullptr && !m_model.chatText.empty())
	{
		GadgetTextEntrySetText(entry, utf8ToUnicode(m_model.chatText));
		TheWindowManager->winSendSystemMsg(entry->winGetOwner(), GEM_EDIT_DONE, (WindowMsgData)entry, 0);
	}
	m_model.chatText.clear();
	RmlClearChatInput(ev);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("chat_text");
}

void RmlGOCommunicator::onBuddyPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (!args.empty())
		listPress("WOLBuddyOverlay.wnd:ListboxBuddies", args[0].Get<int>(), ev);
}

void RmlGOCommunicator::onChatPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (!args.empty())
		listPress("WOLBuddyOverlay.wnd:ListboxBuddyChat", args[0].Get<int>(), ev);
}

void RmlGOCommunicator::onBlockedPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (!args.empty())
		listPress("WOLBuddyOverlay.wnd:ListboxIgnore", args[0].Get<int>(), ev);
}

void RmlGOCommunicator::onTabBuddies(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("WOLBuddyOverlay.wnd:RadioButtonBuddies");
}

void RmlGOCommunicator::onTabBlocked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("WOLBuddyOverlay.wnd:RadioButtonIgnore");
}

void RmlGOCommunicator::onTabRequests(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("WOLBuddyOverlay.wnd:RadioButtonRequests");
}

void RmlGOCommunicator::onRequestAccept(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (!args.empty())
		requestAction(args[0].Get<int>(), 0);
}

void RmlGOCommunicator::onRequestIgnore(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (!args.empty())
		requestAction(args[0].Get<int>(), 1);
}

void RmlGOCommunicator::onRequestCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (!args.empty())
		requestAction(args[0].Get<int>(), 2);
}

// GO's Unblock cell: UnignoreUser() with the row's player id.
void RmlGOCommunicator::onUnblock(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	GameWindow *listbox = TheWindowManager ? child(nullptr, "WOLBuddyOverlay.wnd:ListboxIgnore") : nullptr;
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	if (args.empty() || listbox == nullptr || social == nullptr)
		return;
	const int row = args[0].Get<int>();
	if (row < 0 || row >= GadgetListBoxGetNumEntries(listbox))
		return;
	const int64_t userID = (int64_t)(intptr_t)GadgetListBoxGetItemData(listbox, row, 0);
	if (userID > 0)
		social->UnignoreUser(userID);
}

// The header's buttons are plain presses; More's menu opens where GO's hidden button sits, so it is moved under the pointer.
void RmlGOCommunicator::onPeerAdd(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("WOLBuddyOverlay.wnd:ButtonAdd");
}

void RmlGOCommunicator::onPeerInvite(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("WOLBuddyOverlay.wnd:ButtonInvite");
}

void RmlGOCommunicator::onPeerProfile(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("WOLBuddyOverlay.wnd:ButtonProfile");
}

void RmlGOCommunicator::onPeerMore(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GenOnlineCloseRightClickMenus();
	press("WOLBuddyOverlay.wnd:ButtonMore");
	if (GameWindow *menu = TheWindowManager->winGetLoneWindow())
		menu->winSetPosition(ev.GetParameter<int>("mouse_x", 0), ev.GetParameter<int>("mouse_y", 0));
}

// GO's find field: each change filters the friends list (GEM_UPDATE_TEXT), Enter looks the player up (GEM_EDIT_DONE).
void RmlGOCommunicator::onSearchChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *find = TheWindowManager ? child(nullptr, "WOLBuddyOverlay.wnd:TextEntryFind") : nullptr;
	if (find == nullptr)
		return;
	m_model.searchText = ev.GetParameter<Rml::String>("value", m_model.searchText);
	GadgetTextEntrySetText(find, utf8ToUnicode(m_model.searchText));
	const bool enter = ev.GetParameter<bool>("linebreak", false);
	TheWindowManager->winSendSystemMsg(find->winGetOwner(), enter ? GEM_EDIT_DONE : GEM_UPDATE_TEXT, (WindowMsgData)find, 0);
}

// JoinInvite() as GO has it, but over the hub: GO's own path needs its welcome menu, so the hub opens Custom Match and the
// invite waits for GO's lobby menu (tick()).
void RmlGOCommunicator::onChatJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	GameWindow *chat = TheWindowManager ? child(nullptr, "WOLBuddyOverlay.wnd:ListboxBuddyChat") : nullptr;
	if (args.empty() || chat == nullptr || GadgetListBoxGetNumColumns(chat) < 2)
		return;
	const int row = args[0].Get<int>();
	if (row < 0 || row >= GadgetListBoxGetNumEntries(chat))
		return;
	const int64_t lobbyID = (int64_t)(intptr_t)GadgetListBoxGetItemData(chat, row, 1);
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	if (lobby == nullptr || lobbyID <= 0)
		return;
	if (lobby->IsInLobby())
	{
		addNote(L"Leave your current game to join this one.");
		return;
	}
	if (GenOnlineLobbyMenuIsActive())
	{
		GenOnlineLobbyMenuJoinInvite(lobbyID);
		GameSpyCloseOverlay(GSOVERLAY_BUDDY);
		return;
	}
	m_pendingInvite = lobbyID;
	m_pendingInviteSince = ::GetTickCount();
	GameSpyCloseOverlay(GSOVERLAY_BUDDY);
	RmlOnlineWelcomeScreen::instance().openCustomMatch();
}

void RmlGOCommunicator::onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("WOLBuddyOverlay.wnd:ButtonHide");
}

// Enter in the entry (the change event's linebreak), as the LAN lobby's chat.
void RmlGOCommunicator::onChatCommitted(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	if (!ev.GetParameter<bool>("linebreak", false))
		return;
	m_model.chatText = ev.GetParameter<Rml::String>("value", m_model.chatText);
	sendLine(ev);
}

void RmlGOCommunicator::onSend(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	sendLine(ev);
}
