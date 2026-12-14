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

// Ronin @feature 22/11/2026 DX9: the Communicator over the RmlUi online pages.
// Ronin @feature 02/12/2026 DX9: GO's 01/12 window draws itself, so its lists and player menu come from GO's own code
// (GenOnlineCommunicatorModel.h) and the conversation from GO's cache, as GO's dock reads it; the actions run as GO runs them.
#include "W3DDevice/GameClient/RmlUi/RmlGOCommunicator.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/GenOnlineLobbyInterface.h"
#include "GameNetwork/GenOnline/GenOnlineSocialInterface.h"
#include "GameNetwork/GenOnline/GenOnlineRealtimeBridge.h"			// Ronin @feature 04/12/2026 DX9: the profile's GenID rule
#include "GameNetwork/GenOnline/Realtime/RealtimeStaffActions.h"

#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/GenOnlineMiniProfile.h"	// Ronin @feature 04/12/2026 DX9: GO's hover card
#include "GameClient/IMEManager.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "W3DDevice/GameClient/RmlUi/RmlChatInput.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOGameSetup.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOMapSelect.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOPlayerCard.h"
#include "W3DDevice/GameClient/RmlUi/RmlOnlineWelcomeScreen.h"
#include "W3DDevice/GameClient/RmlUi/RmlScoreScreen.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <functional>
#include <string>

namespace
{
	// The registry's key: not a .wnd path, so GameSpyOpenOverlay() still builds GO's .wnd.
	const char *const kCommunicatorKey = "RmlUi/GOCommunicator";
	const char *const kRootName = "WOLBuddyOverlay.wnd:BuddyMenuParent";
	const char *const kProfileRootName = "PopupPlayerInfo.wnd:PopupParent";	// Ronin @feature 04/12/2026 DX9: GO's Profile popup
	const unsigned int kReadMs = 100;
	const size_t kMaxLines = 500;			// GO's dock keeps as many (CHAT_LINES)
	const char *const kMuted = "#8FA9D6";	// the page's muted text: GO's offline names

	// GO's presence statuses (its STATUSES), the order its menu lists them.
	struct PresenceSpec
	{
		const char *value;
		const char *key;
		const wchar_t *text;
	};
	const PresenceSpec kPresence[] =
	{
		{ "online", "GUI:GOPresenceOnline", L"Online" },
		{ "idle", "GUI:GOPresenceAway", L"Away" },
		{ "do_not_disturb", "GUI:GOPresenceDoNotDisturb", L"Do not disturb" },
		{ "invisible", "GUI:GOPresenceInvisible", L"Invisible" },
	};

	GameWindow *child(GameWindow *root, const char *name)
	{
		return TheWindowManager->winGetWindowFromId(root, TheNameKeyGenerator->nameToKey(AsciiString(name)));
	}

	bool inside(GameWindow *window, GameWindow *root)
	{
		for (; window != nullptr; window = window->winGetParent())
			if (window == root)
				return true;
		return false;
	}

	// Ronin @bugfix 01/12/2026 DX9: GO focuses its window and search field; the IME manager follows the focus and takes every
	// WM_CHAR ahead of RmlUi (as RmlGOGameSetup.cpp's).
	void releaseKeyboard(GameWindow *root)
	{
		if (inside(TheWindowManager->winGetFocus(), root))
			TheWindowManager->winSetFocus(nullptr);
		if (TheIMEManager != nullptr && inside(TheIMEManager->getWindow(), root))
			TheIMEManager->attach(nullptr);
	}

	template <typename T>
	void set(Rml::DataModelHandle &handle, const char *name, T &field, const T &value)
	{
		if (field == value)
			return;
		field = value;
		if (handle)
			handle.DirtyVariable(name);
	}

	Rml::String hex(Color color)
	{
		char text[8];
		_snprintf_s(text, sizeof(text), _TRUNCATE, "#%02X%02X%02X", (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
		return Rml::String(text);
	}

	Rml::String utf8(const std::wstring &text)
	{
		return unicodeToUtf8(UnicodeString(RmlGOVisibleText(text).c_str()));
	}

	Rml::String fetch(const char *key, const wchar_t *fallback)
	{
		return unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE(key, fallback));
	}

	Rml::String fetchUpper(const char *key, const wchar_t *fallback)
	{
		std::wstring text = TheGameText->FETCH_OR_SUBSTITUTE(key, fallback).str();
		for (wchar_t &c : text)
			c = (wchar_t)towupper(c);
		return utf8(text);
	}

	// GO's name colour for a player: its role badge's colour, or the page's own (empty).
	Rml::String roleColor(int64_t user)
	{
		Color color = 0;
		return GenOnlineRoleColor(user, &color) ? hex(color) : Rml::String();
	}

	// Ronin @bugfix 02/12/2026 DX9: GO's badge text as its Communicator shows it, stars and all (the Windows fallback faces draw
	// them), out of GenOnlineRolePrefix()'s "[text] " and outlined in the badge colour or GO's notice gold.
	Rml::String roleText(int64_t user)
	{
		std::wstring text = GenOnlineRolePrefix(user).str();
		while (!text.empty() && (text.back() == L' ' || text.back() == L']'))
			text.pop_back();
		if (!text.empty() && text.front() == L'[')
			text.erase(0, 1);
		return utf8(text);
	}

	Rml::String roleTagColor(int64_t user)
	{
		const Rml::String color = roleColor(user);
		return color.empty() ? Rml::String("#FFC20F") : color;
	}

	Rml::String presenceColor(const std::string &status)
	{
		return status.empty() ? Rml::String() : hex(GenOnlinePresenceColor(status.c_str()));
	}

	bool staffAction(int action)
	{
		return action == GENONLINE_ACTION_KICK || action == GENONLINE_ACTION_MUTE || action == GENONLINE_ACTION_BAN;
	}

	// A press on a row's own button is the button's, not the row's.
	bool onButton(Rml::Event &ev)
	{
		for (Rml::Element *element = ev.GetTargetElement(); element != nullptr && element != ev.GetCurrentElement();
			element = element->GetParentNode())
		{
			if (element->GetTagName() == "button")
				return true;
		}
		return false;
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
	const bool modernUI = TheWindowManager != nullptr && RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd"));
	// Ronin @feature 01/12/2026 DX9: over the game setup page and the score screen too (both RmlUi, their .wnd hidden or gone).
	// Ronin @feature 02/12/2026 DX9: and over GO's map select (RmlUi too).
	const bool overHub = RmlUiScreenRegistry::isOpen(AsciiString("Menus/GenOnlineWelcomeMenu.wnd"))
		|| RmlGOGameSetup::instance().isVisible() || RmlScoreScreen::instance().isVisible() || RmlGOMapSelect::instance().isVisible();
	// Ronin @feature 04/12/2026 DX9: a Profile pressed outside this window (Custom Match's player and chat menus) opens it on
	// that player's profile, so GO's popup never shows over the RmlUi pages.
	if (modernUI && overHub && GameSpyIsOverlayOpen(GSOVERLAY_PLAYERINFO) && !GameSpyIsOverlayOpen(GSOVERLAY_BUDDY))
		GameSpyOpenOverlay(GSOVERLAY_BUDDY);
	GameWindow *root = modernUI && GameSpyIsOverlayOpen(GSOVERLAY_BUDDY) ? child(nullptr, kRootName) : nullptr;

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
		root->winHide(TRUE);	// GO's window stays open, unseen: its lists, search field and actions still work
	releaseKeyboard(root);
	communicator.m_hiddenRoot = root;
	communicator.takeProfile();	// Ronin @feature 04/12/2026 DX9
	communicator.read();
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
		Rml::StructHandle<RowModel> rowHandle = constructor.RegisterStruct<RowModel>();
		if (rowHandle)
		{
			rowHandle.RegisterMember("heading", &RowModel::heading);
			rowHandle.RegisterMember("label", &RowModel::label);
			rowHandle.RegisterMember("foldable", &RowModel::foldable);
			rowHandle.RegisterMember("folded", &RowModel::folded);
			rowHandle.RegisterMember("role", &RowModel::role);
			rowHandle.RegisterMember("role_color", &RowModel::roleColor);
			rowHandle.RegisterMember("name", &RowModel::name);
			rowHandle.RegisterMember("name_color", &RowModel::nameColor);
			rowHandle.RegisterMember("tag", &RowModel::tag);
			rowHandle.RegisterMember("activity", &RowModel::activity);
			rowHandle.RegisterMember("dot_color", &RowModel::dotColor);
			rowHandle.RegisterMember("unread", &RowModel::unread);
			rowHandle.RegisterMember("button0", &RowModel::button0);
			rowHandle.RegisterMember("button1", &RowModel::button1);
			rowHandle.RegisterMember("red0", &RowModel::red0);
			rowHandle.RegisterMember("red1", &RowModel::red1);
			rowHandle.RegisterMember("selected", &RowModel::selected);
			rowHandle.RegisterMember("index", &RowModel::index);
			rowHandle.RegisterMember("used", &RowModel::used);
		}
		constructor.RegisterArray<Rml::Vector<RowModel>>();

		Rml::StructHandle<LineModel> lineHandle = constructor.RegisterStruct<LineModel>();
		if (lineHandle)
		{
			lineHandle.RegisterMember("rml", &LineModel::rml);
			lineHandle.RegisterMember("kind", &LineModel::kind);
			lineHandle.RegisterMember("join", &LineModel::join);
			lineHandle.RegisterMember("index", &LineModel::index);
			lineHandle.RegisterMember("used", &LineModel::used);
		}
		constructor.RegisterArray<Rml::Vector<LineModel>>();

		Rml::StructHandle<MenuModel> menuHandle = constructor.RegisterStruct<MenuModel>();
		if (menuHandle)
		{
			menuHandle.RegisterMember("label", &MenuModel::label);
			menuHandle.RegisterMember("dot_color", &MenuModel::dotColor);
			menuHandle.RegisterMember("red", &MenuModel::red);
			menuHandle.RegisterMember("rule", &MenuModel::rule);
			menuHandle.RegisterMember("index", &MenuModel::index);
			menuHandle.RegisterMember("used", &MenuModel::used);
		}
		constructor.RegisterArray<Rml::Vector<MenuModel>>();

		// Ronin @feature 04/12/2026 DX9: the profile (RmlGOPersona), its members as the hub names them.
		Rml::StructHandle<RmlGOPersonaHonor> honorHandle = constructor.RegisterStruct<RmlGOPersonaHonor>();
		if (honorHandle)
		{
			honorHandle.RegisterMember("image", &RmlGOPersonaHonor::image);
			honorHandle.RegisterMember("title", &RmlGOPersonaHonor::title);
			honorHandle.RegisterMember("text", &RmlGOPersonaHonor::text);
			honorHandle.RegisterMember("gained", &RmlGOPersonaHonor::gained);
		}
		constructor.RegisterArray<std::vector<RmlGOPersonaHonor>>();
		Rml::StructHandle<RmlGOPersona> personaHandle = constructor.RegisterStruct<RmlGOPersona>();
		if (personaHandle)
		{
			personaHandle.RegisterMember("rank_at_max", &RmlGOPersona::rankAtMax);
			personaHandle.RegisterMember("rank_progress_width_style", &RmlGOPersona::rankProgressWidthStyle);
			personaHandle.RegisterMember("rank_image_name", &RmlGOPersona::rankImageName);
			personaHandle.RegisterMember("show_faction_image", &RmlGOPersona::showFactionImage);
			personaHandle.RegisterMember("faction_image_name", &RmlGOPersona::factionImageName);
			personaHandle.RegisterMember("rank_text", &RmlGOPersona::rankText);
			personaHandle.RegisterMember("next_rank_text", &RmlGOPersona::nextRankText);
			personaHandle.RegisterMember("games_text", &RmlGOPersona::gamesText);
			personaHandle.RegisterMember("quick_match_text", &RmlGOPersona::quickMatchText);
			personaHandle.RegisterMember("elo_text", &RmlGOPersona::eloText);
			personaHandle.RegisterMember("monthly_elo_text", &RmlGOPersona::monthlyEloText);
			personaHandle.RegisterMember("wins_text", &RmlGOPersona::winsText);
			personaHandle.RegisterMember("losses_text", &RmlGOPersona::lossesText);
			personaHandle.RegisterMember("win_percent_text", &RmlGOPersona::winPercentText);
			personaHandle.RegisterMember("best_streak_text", &RmlGOPersona::bestStreakText);
			personaHandle.RegisterMember("streak_label_text", &RmlGOPersona::streakLabelText);
			personaHandle.RegisterMember("streak_value_text", &RmlGOPersona::streakValueText);
			personaHandle.RegisterMember("honors", &RmlGOPersona::honors);
		}

		constructor.Bind("tab", &m_model.tab);
		constructor.Bind("unread", &m_model.unread);
		constructor.Bind("requests", &m_model.requests);
		constructor.Bind("invites", &m_model.invites);
		constructor.Bind("clan_tab", &m_model.clanTab);
		constructor.Bind("tab_messages", &m_model.tabMessages);
		constructor.Bind("tab_players", &m_model.tabPlayers);
		constructor.Bind("tab_clan", &m_model.tabClan);
		constructor.Bind("self_name", &m_model.selfName);
		constructor.Bind("presence_label", &m_model.presenceLabel);
		constructor.Bind("presence_color", &m_model.presenceColor);
		constructor.Bind("search_text", &m_model.searchText);
		constructor.Bind("search_hint", &m_model.searchHint);
		constructor.Bind("add_label", &m_model.addLabel);
		constructor.Bind("empty_text", &m_model.emptyText);
		constructor.Bind("empty", &m_model.empty);
		constructor.Bind("foot_left", &m_model.footLeft);
		constructor.Bind("foot_right", &m_model.footRight);
		constructor.Bind("rows", &m_model.rows);
		constructor.Bind("peer_shown", &m_model.peerShown);
		constructor.Bind("peer_role", &m_model.peerRole);
		constructor.Bind("peer_role_color", &m_model.peerRoleColor);
		constructor.Bind("peer_name", &m_model.peerName);
		constructor.Bind("peer_color", &m_model.peerColor);
		constructor.Bind("peer_tag", &m_model.peerTag);
		constructor.Bind("peer_status", &m_model.peerStatus);
		constructor.Bind("peer_dot", &m_model.peerDot);
		constructor.Bind("profile_label", &m_model.profileLabel);
		constructor.Bind("lines", &m_model.lines);
		constructor.Bind("chat_text", &m_model.chatText);
		constructor.Bind("profile_shown", &m_model.profileShown);	// Ronin @feature 04/12/2026 DX9
		constructor.Bind("profile_loaded", &m_model.profileLoaded);
		constructor.Bind("profile_waiting", &m_model.profileWaiting);
		constructor.Bind("profile_role", &m_model.profileRole);
		constructor.Bind("profile_role_color", &m_model.profileRoleColor);
		constructor.Bind("profile_name", &m_model.profileName);
		constructor.Bind("profile_color", &m_model.profileColor);
		constructor.Bind("profile_tag", &m_model.profileTag);
		constructor.Bind("profile_dot", &m_model.profileDot);
		constructor.Bind("profile_status", &m_model.profileStatus);
		constructor.Bind("profile_id", &m_model.profileID);
		constructor.Bind("profile_honors_text", &m_model.profileHonorsText);
		constructor.Bind("profile", &m_model.profile);
		constructor.Bind("menu_shown", &m_model.menuShown);
		constructor.Bind("menu_title", &m_model.menuTitle);
		constructor.Bind("menu_left", &m_model.menuLeft);
		constructor.Bind("menu_top", &m_model.menuTop);
		constructor.Bind("shade_left", &m_model.shadeLeft);
		constructor.Bind("shade_top", &m_model.shadeTop);
		constructor.Bind("shade_width", &m_model.shadeWidth);
		constructor.Bind("shade_height", &m_model.shadeHeight);
		constructor.Bind("menu", &m_model.menu);

		constructor.BindEventCallback("tab_press", &RmlGOCommunicator::onTab, this);
		constructor.BindEventCallback("row_press", &RmlGOCommunicator::onRowPress, this);
		constructor.BindEventCallback("row_hover", &RmlGOCommunicator::onRowHover, this);	// Ronin @feature 04/12/2026 DX9
		constructor.BindEventCallback("row_button", &RmlGOCommunicator::onRowButton, this);
		constructor.BindEventCallback("fold", &RmlGOCommunicator::onFold, this);
		constructor.BindEventCallback("line_press", &RmlGOCommunicator::onLinePress, this);
		constructor.BindEventCallback("line_join", &RmlGOCommunicator::onLineJoin, this);
		constructor.BindEventCallback("menu_pick", &RmlGOCommunicator::onMenuPick, this);
		constructor.BindEventCallback("menu_close", &RmlGOCommunicator::onMenuClose, this);
		constructor.BindEventCallback("presence", &RmlGOCommunicator::onPresence, this);
		constructor.BindEventCallback("peer_profile", &RmlGOCommunicator::onPeerProfile, this);
		constructor.BindEventCallback("peer_more", &RmlGOCommunicator::onPeerMore, this);
		constructor.BindEventCallback("close", &RmlGOCommunicator::onClose, this);
		constructor.BindEventCallback("chat_committed", &RmlGOCommunicator::onChatCommitted, this);
		constructor.BindEventCallback("send", &RmlGOCommunicator::onSend, this);
		constructor.BindEventCallback("search_changed", &RmlGOCommunicator::onSearchChanged, this);
		constructor.BindEventCallback("add_typed", &RmlGOCommunicator::onAddTyped, this);
		constructor.BindEventCallback("profile_back", &RmlGOCommunicator::onProfileBack, this);	// Ronin @feature 04/12/2026 DX9
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/Communicator.rml");
}

void RmlGOCommunicator::open()
{
	load();
	if (!m_document)
		return;
	// A fresh overlay: GO built a new, empty search field; read everything again.
	m_rowsSignature = m_peerSignature = m_linesSignature = 0;
	m_lastRead = 0;
	m_note.clear();
	m_menuKind = MENU_NONE;
	m_model.menuShown = false;
	m_model.searchText.clear();
	// Ronin @bugfix 02/12/2026 DX9: in capitals here - a flex row sizes text before text-transform, and the Requests badge
	// landed on the wider capitals.
	m_model.tabMessages = fetchUpper("GUI:GOMessagesTab", L"Messages");	// Ronin @bugfix 14/12/2026 GO: GO's three tabs
	m_model.tabPlayers = fetchUpper("GUI:GOPlayersTab", L"Players");
	m_model.tabClan = fetchUpper("GUI:GOClanTab", L"Clan");
	m_model.searchHint = fetch("GUI:GOFindOrAddPlayer", L"Find or add a player");
	m_model.addLabel = fetch("GUI:GOAddFriend", L"Add friend");
	m_model.profileLabel = fetch("GUI:GOProfile", L"Profile");
	if (m_modelHandle)
		m_modelHandle.DirtyAllVariables();

	// The conversation shown last, else the one GO's dock had last.
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	if (m_peer <= 0 && social != nullptr)
		m_peer = social->GetLastConversationPeer();
	if (m_peer > 0 && social != nullptr)
		social->ViewConversation(m_peer);

	if (!m_document->IsVisible())
		m_document->Show();
	m_document->PullToFront();
}

void RmlGOCommunicator::close()
{
	m_menuKind = MENU_NONE;
	hideProfile();	// Ronin @feature 04/12/2026 DX9: opened again, it shows the conversation
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOCommunicator::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlGOCommunicator::back()
{
	if (m_menuKind != MENU_NONE)
		closeMenu();
	else if (m_model.profileShown)
		hideProfile();	// Ronin @feature 04/12/2026 DX9: a profile, back to the conversation
	else
		GameSpyCloseOverlay(GSOVERLAY_BUDDY);
}

//-------------------------------------------------------------------------------------------------
void RmlGOCommunicator::read()
{
	const unsigned int now = ::GetTickCount();
	if (m_lastRead != 0 && now - m_lastRead < kReadMs)
		return;
	m_lastRead = now;
	readHeader();
	readRows();
	readPeer();
	readConversation();
}

// GO's header and footer: the tab it has open, the requests badge, the player's own name and presence, the tab's hints.
void RmlGOCommunicator::readHeader()
{
	set(m_modelHandle, "tab", m_model.tab, GenOnlineCommunicatorTab());
	GenOnlineCommunicatorStatus counts;
	GenOnlineCommunicatorStatusOf(counts);
	set(m_modelHandle, "unread", m_model.unread, counts.messagesUnread);
	set(m_modelHandle, "requests", m_model.requests, counts.requestsReceived);
	set(m_modelHandle, "invites", m_model.invites, counts.invitesOpen);
	set(m_modelHandle, "clan_tab", m_model.clanTab, counts.clanTab);

	GenOnlineAuthInterface *auth = GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	set(m_modelHandle, "self_name", m_model.selfName, auth != nullptr ? utf8(auth->GetDisplayNameW()) : Rml::String());
	const std::string &status = GenOnlineServicesManager::Settings.Social_PresenceStatus();
	const PresenceSpec *presence = &kPresence[0];
	for (const PresenceSpec &spec : kPresence)
		if (status == spec.value)
			presence = &spec;
	set(m_modelHandle, "presence_label", m_model.presenceLabel, fetch(presence->key, presence->text));
	set(m_modelHandle, "presence_color", m_model.presenceColor, presenceColor(presence->value));

	static const wchar_t *const kEmpty[GENONLINE_COMMUNICATOR_TABS] =	// Ronin @bugfix 14/12/2026 GO: GO's empty lists
	{
		L"No conversations yet. Start a new chat.",
		L"No requests, recent players or blocked players yet.",
		L"You are not in a clan. Create one above or wait for an invite.",
	};
	const int tab = std::clamp(m_model.tab, 0, (int)GENONLINE_COMMUNICATOR_TABS - 1);
	set(m_modelHandle, "empty_text", m_model.emptyText, utf8(kEmpty[tab]));
	set(m_modelHandle, "foot_left", m_model.footLeft, utf8(counts.footLeft));
	set(m_modelHandle, "foot_right", m_model.footRight, utf8(counts.footRight));
}

// GO's rows for the open tab: group headings (the folding sections fold) and players, each with GO's dot, activity, unread count
// and up to two buttons.
void RmlGOCommunicator::readRows()
{
	std::vector<GenOnlineCommunicatorRow> rows;
	GenOnlineCommunicatorRows(m_model.tab, rows);

	std::wstring signature;
	signature += (wchar_t)(m_model.tab + 1);
	signature += std::to_wstring(m_peer);
	for (const GenOnlineCommunicatorRow &row : rows)
	{
		signature += L'\x1E';
		signature += (wchar_t)((row.heading ? 1 : 0) | (row.folded ? 2 : 0));
		signature += row.label + L'\x1F' + std::to_wstring(row.count) + L'\x1F' + std::to_wstring(row.user) + L'\x1F';
		signature += row.name + L'\x1F' + row.activity + L'\x1F' + std::wstring(row.dot.begin(), row.dot.end()) + L'\x1F';
		signature += std::to_wstring(row.unread) + L'\x1F' + row.buttons[0].label + L'\x1F' + row.buttons[1].label;
	}
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_rowsSignature)
		return;
	m_rowsSignature = hash;
	m_rows.swap(rows);

	m_rowViews.beginUpdate();
	for (size_t i = 0; i < m_rows.size(); ++i)
	{
		const GenOnlineCommunicatorRow &row = m_rows[i];
		RowModel &view = m_rowViews.next();
		view.index = (int)i;
		view.heading = row.heading;
		if (row.heading)
		{
			view.label = utf8(row.count >= 0 ? row.label + L" \u00B7 " + std::to_wstring(row.count) : row.label);
			view.foldable = row.foldable;
			view.folded = row.folded;
			continue;
		}
		view.role = roleText(row.user);
		view.roleColor = roleTagColor(row.user);
		view.name = utf8(row.name);
		view.nameColor = row.dot == "offline" ? Rml::String(kMuted) : roleColor(row.user);
		view.tag = unicodeToUtf8(GenOnlineTagText(row.user));
		view.activity = utf8(row.activity);
		view.dotColor = presenceColor(row.dot);
		view.unread = row.unread;
		view.button0 = utf8(row.buttons[0].label);
		view.button1 = utf8(row.buttons[1].label);
		view.red0 = row.buttons[0].red;
		view.red1 = row.buttons[1].red;
		view.selected = row.user == m_peer;
	}
	m_rowViews.endUpdate();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("rows");
	set(m_modelHandle, "empty", m_model.empty, m_rows.empty());
}

// The conversation's header, as GO's dock tab shows the peer: name, presence and status line.
void RmlGOCommunicator::readPeer()
{
	UnicodeString name, status;
	std::string dot;
	if (m_peer > 0)
		GenOnlineGetConversationPeer(m_peer, name, dot, status);
	if (m_peer > 0 && name.isEmpty())
		name = TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOUnknownPlayer", L"Player");

	std::wstring signature = std::to_wstring(m_peer) + L'\x1F' + name.str() + L'\x1F' + status.str() + L'\x1F';
	signature += std::wstring(dot.begin(), dot.end());
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_peerSignature)
		return;
	m_peerSignature = hash;

	set(m_modelHandle, "peer_shown", m_model.peerShown, m_peer > 0);
	set(m_modelHandle, "peer_role", m_model.peerRole, m_peer > 0 ? roleText(m_peer) : Rml::String());
	set(m_modelHandle, "peer_role_color", m_model.peerRoleColor, m_peer > 0 ? roleTagColor(m_peer) : Rml::String());
	set(m_modelHandle, "peer_name", m_model.peerName, m_peer > 0 ? RmlGOVisibleUtf8(name) : Rml::String());
	set(m_modelHandle, "peer_color", m_model.peerColor, m_peer > 0 ? roleColor(m_peer) : Rml::String());
	set(m_modelHandle, "peer_tag", m_model.peerTag, m_peer > 0 ? unicodeToUtf8(GenOnlineTagText(m_peer)) : Rml::String());
	set(m_modelHandle, "peer_status", m_model.peerStatus, unicodeToUtf8(status));
	set(m_modelHandle, "peer_dot", m_model.peerDot, presenceColor(dot));
}

// GO's cache of the conversation (what its dock shows): the lines of the service and GO's notes, an invite's note with Join.
// The conversation shown is read, as GO's dock marks the one it shows.
void RmlGOCommunicator::readConversation()
{
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	std::vector<GenOnlineRealtime::DirectChatLine> lines;
	if (social != nullptr && m_peer > 0)
	{
		if (social->GetNumberUnreadChatMessagesForUser(m_peer) > 0)
			social->ViewConversation(m_peer);
		lines = social->GetChatMessagesForUser(m_peer);
	}
	const size_t first = lines.size() > kMaxLines ? lines.size() - kMaxLines : 0;

	std::wstring signature = std::to_wstring(m_peer) + L'\x1F' + m_note + L'\x1F';
	for (size_t i = first; i < lines.size(); ++i)
	{
		signature += std::to_wstring(lines[i].key) + L'\x1E';
		if (lines[i].IsNote())
			signature += lines[i].note + L'\x1F';
	}
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_linesSignature)
		return;
	m_linesSignature = hash;

	m_lineKeys.clear();
	m_lineLobbies.clear();
	m_lineViews.beginUpdate();
	for (size_t i = first; i < lines.size(); ++i)
	{
		const GenOnlineRealtime::DirectChatLine &line = lines[i];
		LineModel &view = m_lineViews.next();
		view.index = (int)m_lineKeys.size();
		view.join = line.inviteLobbyID != 0;
		view.kind = view.join ? "invite" : line.IsNote() ? "note" : "message";
		view.rml = RmlGOChatRml(view.join ? UnicodeString(line.note.c_str()) : GenOnlineSocialInterface::GetChatLineText(line));
		m_lineKeys.push_back(line.key);
		m_lineLobbies.push_back(line.inviteLobbyID);
	}
	if (!m_note.empty())
	{
		LineModel &view = m_lineViews.next();
		view.index = (int)m_lineKeys.size();
		view.kind = "error";
		view.rml = RmlGOChatRml(UnicodeString(m_note.c_str()));
		m_lineKeys.push_back(0);
		m_lineLobbies.push_back(0);
	}
	m_lineViews.endUpdate();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("lines");
}

//-------------------------------------------------------------------------------------------------
// The conversation on the left: GO's dock and Message do the same for their window.
void RmlGOCommunicator::setPeer(int64_t user)
{
	if (user <= 0)
		return;
	hideProfile();	// Ronin @feature 04/12/2026 DX9: a player's conversation takes the pane back
	if (user != m_peer)
	{
		m_peer = user;
		m_note.clear();
		m_rowsSignature = m_peerSignature = m_linesSignature = 0;
	}
	if (GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>())
		social->ViewConversation(user);
	m_lastRead = 0;
}

// A row button or menu entry. Message shows the conversation here and Join takes the hub's way to GO's lobby menu; GO runs
// the rest (its Profile opens its player overlay, Kick / Mute / Ban its sanction dialog).
void RmlGOCommunicator::run(const GenOnlineCommunicatorButton &button, int64_t user)
{
	if (button.action == GENONLINE_ACTION_MESSAGE)
		setPeer(user);
	else if (button.action == GENONLINE_ACTION_JOIN)
		joinLobby(button.lobby);
	else if (button.action != GENONLINE_ACTION_NONE)
	{
		GenOnlineCommunicatorPress(button.action, user);
		m_rowsSignature = 0;
		m_lastRead = 0;
	}
}

// GenOnlineJoinInvitedLobby() as GO has it, but over the hub: GO's own path needs its welcome menu, so the hub opens Custom
// Match and the invite waits for GO's lobby menu (tick()).
void RmlGOCommunicator::joinLobby(int64_t lobbyID)
{
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	if (lobby == nullptr || lobbyID <= 0)
		return;
	if (lobby->IsInLobby())
	{
		setNote(L"Leave your current game to join this one.");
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

// A line of the page's own under the conversation, as GO's dock adds its failures to the conversation it shows.
void RmlGOCommunicator::setNote(const std::wstring &text)
{
	m_note = text;
	m_linesSignature = 0;
	m_lastRead = 0;
}

// GO's send (its dock's): a line GO refuses stays in the entry, with GO's reason under the conversation.
void RmlGOCommunicator::sendLine(Rml::Event &ev)
{
	if (m_peer <= 0 || m_model.chatText.empty())
		return;
	UnicodeString failure;
	if (!GenOnlineSendConversationLine(m_peer, utf8ToUnicode(m_model.chatText), &failure))
	{
		if (!failure.isEmpty())
			setNote(failure.str());
		return;
	}
	if (!m_note.empty())
		setNote(std::wstring());
	m_model.chatText.clear();
	RmlClearChatInput(ev);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("chat_text");
}

// GO's player menu (at the pointer) or its presence menu (under the pill). A press anywhere else closes it.
void RmlGOCommunicator::openMenu(int kind, int64_t user, Rml::Event &ev)
{
	GenOnlineCloseRightClickMenus();
	m_menuEntries.clear();
	m_menuViews.beginUpdate();
	Rml::String title;
	if (kind == MENU_PLAYER)
	{
		GenOnlineCommunicatorMenu(user, m_menuEntries);
		for (size_t i = 0; i < m_menuEntries.size(); ++i)
		{
			MenuModel &view = m_menuViews.next();
			view.index = (int)i;
			view.label = utf8(m_menuEntries[i].label);
			view.red = m_menuEntries[i].red;
			view.rule = i > 0 && staffAction(m_menuEntries[i].action) && !staffAction(m_menuEntries[i - 1].action);
		}
		UnicodeString name, status;
		std::string dot;
		GenOnlineGetConversationPeer(user, name, dot, status);
		title = RmlGOVisibleUtf8(name);
	}
	else
	{
		for (size_t i = 0; i < sizeof(kPresence) / sizeof(kPresence[0]); ++i)
		{
			MenuModel &view = m_menuViews.next();
			view.index = (int)i;
			view.label = fetch(kPresence[i].key, kPresence[i].text);
			view.dotColor = presenceColor(kPresence[i].value);
		}
	}
	m_menuViews.endUpdate();
	const int rows = kind == MENU_PLAYER ? (int)m_menuEntries.size() : (int)(sizeof(kPresence) / sizeof(kPresence[0]));
	if (rows == 0)
	{
		closeMenu();
		return;
	}
	m_menuKind = kind;
	m_menuUser = user;

	// The player menu opens at the press, the presence menu under its pill; both stay on screen.
	Rml::Context *context = TheRmlUiManager->getContext();
	const float dp = context != nullptr ? context->GetDensityIndependentPixelRatio() : 1.0f;
	const Rml::Vector2i size = context != nullptr ? context->GetDimensions() : Rml::Vector2i(1920, 1080);
	float x = (float)ev.GetParameter<int>("mouse_x", 0);
	float y = (float)ev.GetParameter<int>("mouse_y", 0);
	if (kind == MENU_PRESENCE)
	{
		if (Rml::Element *pill = ev.GetCurrentElement())
		{
			x = pill->GetAbsoluteLeft();
			y = pill->GetAbsoluteTop() + pill->GetOffsetHeight();
		}
	}
	const float width = 260.0f * dp;
	const float height = ((float)rows * 40.0f + (title.empty() ? 20.0f : 64.0f)) * dp;	// rows, padding, title, borders
	x = (std::max)(0.0f, (std::min)(x, (float)size.x - width));
	y = (std::max)(0.0f, (std::min)(y, (float)size.y - height));
	// Fixed boxes take the window's inner corner as their origin here (the harness measured it), not the screen's.
	const Rml::Vector2f corner = m_document != nullptr ? m_document->GetAbsoluteOffset(Rml::BoxArea::Padding) : Rml::Vector2f(0.0f, 0.0f);
	auto px = [](float value) { return std::to_string((int)value) + "px"; };
	m_model.menuTitle = title;
	m_model.menuLeft = px(x - corner.x);
	m_model.menuTop = px(y - corner.y);
	m_model.shadeLeft = px(-corner.x);
	m_model.shadeTop = px(-corner.y);
	m_model.shadeWidth = px((float)size.x);
	m_model.shadeHeight = px((float)size.y);
	m_model.menuShown = true;
	if (m_modelHandle)
	{
		for (const char *variable : { "menu", "menu_title", "menu_left", "menu_top", "shade_left", "shade_top", "shade_width", "shade_height",
			"menu_shown" })
			m_modelHandle.DirtyVariable(variable);
	}
}

void RmlGOCommunicator::closeMenu()
{
	m_menuKind = MENU_NONE;
	m_menuUser = -1;
	set(m_modelHandle, "menu_shown", m_model.menuShown, false);
}

// Ronin @feature 04/12/2026 DX9: every Profile press (a row's menu, the header, a message's menu) opens GO's player popup;
// over this window its player shows in the conversation pane and the popup closes before it is drawn.
void RmlGOCommunicator::takeProfile()
{
	if (!GameSpyIsOverlayOpen(GSOVERLAY_PLAYERINFO))
		return;
	if (GameWindow *popup = child(nullptr, kProfileRootName))
	{
		popup->winHide(TRUE);
		releaseKeyboard(popup);
	}
	UnicodeString name;
	const int64_t user = GenOnlineGetLookAtPlayer(&name);
	GameSpyCloseOverlay(GSOVERLAY_PLAYERINFO);
	showProfile(user, std::wstring(name.str()));
}

// GenOnlinePopulatePlayerInfoWindows() for the pane: the header at once, the persona when GO's stats reply (fetched fresh,
// as GO's popup does).
void RmlGOCommunicator::showProfile(int64_t user, const std::wstring &name)
{
	hideProfile();
	GenOnlineStatsInterface *statsInterface = GenOnlineServicesManager::GetInterface<GenOnlineStatsInterface>();
	if (user <= 0 || statsInterface == nullptr)
		return;
	const unsigned int request = ++m_profileRequest;

	UnicodeString peerName, status;
	std::string dot;
	GenOnlineGetConversationPeer(user, peerName, dot, status);
	m_model.profileShown = true;
	m_model.profileLoaded = false;
	m_model.profileWaiting = fetch("GUI:FetchingPlayerInfo", L"Fetching player info...");
	m_model.profileRole = roleText(user);
	m_model.profileRoleColor = roleTagColor(user);
	m_model.profileName = !name.empty() ? utf8(name) : !peerName.isEmpty() ? RmlGOVisibleUtf8(peerName)
		: fetch("GUI:GOUnknownPlayer", L"Player");
	m_model.profileColor = roleColor(user);
	m_model.profileTag = unicodeToUtf8(GenOnlineTagText(user));
	m_model.profileDot = presenceColor(dot);
	m_model.profileStatus = unicodeToUtf8(status);
	m_model.profileID.clear();
	GenOnlineAuthInterface *auth = GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	if (GenOnlineRealtime::ShowsUserIDOnPersona(user, auth != nullptr ? auth->GetUserID() : -1,
		GenOnlineRealtimeBridge::HasPermission(GenOnlineRealtime::PERMISSION_INSPECT_PLAYERS)))
	{
		UnicodeString id;
		id.format(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOUserIDShort", L"GenID %lld"), static_cast<long long>(user));
		m_model.profileID = unicodeToUtf8(id);
	}
	m_model.profile = RmlGOPersona();
	m_model.profileHonorsText.clear();
	if (m_modelHandle)
		m_modelHandle.DirtyAllVariables();

	statsInterface->findPlayerStatsByID(user, [request](bool success, PSPlayerStats stats)
		{
			RmlGOCommunicator &communicator = instance();
			if (communicator.m_profileRequest != request)
				return;
			RmlGOPersona persona;
			if (!success || !RmlGOPersonaFill(stats, persona))
			{
				set(communicator.m_modelHandle, "profile_waiting", communicator.m_model.profileWaiting, Rml::String("Player info is not available."));
				return;
			}
			communicator.m_model.profile = persona;
			char honors[48];
			_snprintf_s(honors, sizeof(honors), _TRUNCATE, "%d of %d earned", persona.honorsGained, (int)persona.honors.size());
			communicator.m_model.profileHonorsText = honors;
			communicator.m_model.profileLoaded = true;
			if (communicator.m_modelHandle)
			{
				for (const char *variable : { "profile", "profile_honors_text", "profile_loaded" })
					communicator.m_modelHandle.DirtyVariable(variable);
			}
		}, EStatsRequestPolicy::BYPASS_CACHE_FORCE_REQUEST);
}

void RmlGOCommunicator::hideProfile()
{
	++m_profileRequest;
	set(m_modelHandle, "profile_shown", m_model.profileShown, false);
}

void RmlGOCommunicator::onProfileBack(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	hideProfile();
}

//-------------------------------------------------------------------------------------------------
void RmlGOCommunicator::onTab(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	closeMenu();
	GenOnlineCommunicatorSetTab(args[0].Get<int>());
	m_lastRead = 0;
}

// A left press shows the player's conversation (GO's Message); a right press opens GO's menu for the player. A blocked
// player has no conversation, so a left press there opens the menu too.
void RmlGOCommunicator::onRowPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GenOnlineHidePlayerCard();	// Ronin @feature 04/12/2026 DX9: a menu may open where the card was
	if (args.empty() || onButton(ev))
		return;
	const int index = args[0].Get<int>();
	if (index < 0 || index >= (int)m_rows.size() || m_rows[index].heading || m_rows[index].user <= 0)
		return;
	const int64_t user = m_rows[index].user;
	const int button = ev.GetParameter<int>("button", 0);
	if (button == 1 || (button == 0 && m_model.tab == GENONLINE_COMMUNICATOR_FRIENDS))	// Ronin @bugfix 14/12/2026 GO: a Players row opens its actions
		openMenu(MENU_PLAYER, user, ev);
	else if (button == 0)
	{
		closeMenu();
		setPeer(user);
	}
}

// Ronin @feature 04/12/2026 DX9: a player row under the mouse: GO's hover card (its rowTooltip()), unless a menu is open.
void RmlGOCommunicator::onRowHover(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	GenOnlinePlayerCardInfo info;
	if (m_menuKind != MENU_NONE || index < 0 || index >= (int)m_rows.size() || m_rows[index].heading
		|| !GenOnlineCommunicatorPlayerCardInfo(m_rows[index].user, info))
	{
		GenOnlineHidePlayerCard();
		return;
	}
	RmlGOPlayerCard::hoverRow(ev.GetCurrentElement(), info);
}

void RmlGOCommunicator::onRowButton(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.size() < 2)
		return;
	const int index = args[0].Get<int>();
	const int slot = args[1].Get<int>();
	if (index < 0 || index >= (int)m_rows.size() || slot < 0 || slot > 1)
		return;
	closeMenu();
	const GenOnlineCommunicatorRow row = m_rows[index];
	run(row.buttons[slot], row.user);
}

// GO's folding headings (Requests, Offline, Recent, Blocked) fold their group; the other headings are labels.
void RmlGOCommunicator::onFold(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index < 0 || index >= (int)m_rows.size() || !m_rows[index].foldable)
		return;
	GenOnlineCommunicatorToggleGroup(m_rows[index].group);
	m_lastRead = 0;
}

// A right press on a message opens GO's message menu (RmlGOContextMenu shows it), as GO's dock does.
void RmlGOCommunicator::onLinePress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	if (args.empty() || social == nullptr || ev.GetParameter<int>("button", 0) != 1 || onButton(ev))
		return;
	const int index = args[0].Get<int>();
	if (index < 0 || index >= (int)m_lineKeys.size() || m_lineKeys[index] == 0)
		return;
	const GenOnlineRealtime::ChatMessage *message = social->FindConversationMessage(m_peer, m_lineKeys[index]);
	if (message == nullptr)
		return;
	closeMenu();
	GenOnlineCloseRightClickMenus();
	GenOnlineOpenMessageMenu(nullptr, -1, ev.GetParameter<int>("mouse_x", 0), ev.GetParameter<int>("mouse_y", 0),
		message->id.c_str(), message->author.id, message->author.name.c_str());
}

void RmlGOCommunicator::onLineJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	const int index = args[0].Get<int>();
	if (index >= 0 && index < (int)m_lineLobbies.size())
		joinLobby(m_lineLobbies[index]);
}

void RmlGOCommunicator::onMenuPick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	const int index = args[0].Get<int>();
	const int kind = m_menuKind;
	const int64_t user = m_menuUser;
	const std::vector<GenOnlineCommunicatorButton> entries = m_menuEntries;
	closeMenu();
	if (kind == MENU_PRESENCE && index >= 0 && index < (int)(sizeof(kPresence) / sizeof(kPresence[0])))
	{
		if (GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>())
			social->SetLocalPresenceStatus(kPresence[index].value);
		m_lastRead = 0;
	}
	else if (kind == MENU_PLAYER && index >= 0 && index < (int)entries.size())
		run(entries[index], user);
}

void RmlGOCommunicator::onMenuClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	closeMenu();
}

void RmlGOCommunicator::onPresence(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	if (m_menuKind == MENU_PRESENCE)
		closeMenu();
	else
		openMenu(MENU_PRESENCE, -1, ev);
}

void RmlGOCommunicator::onPeerProfile(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	GenOnlineCommunicatorButton profile;
	profile.action = GENONLINE_ACTION_PROFILE;
	closeMenu();
	run(profile, m_peer);
}

void RmlGOCommunicator::onPeerMore(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	if (m_peer > 0)
		openMenu(MENU_PLAYER, m_peer, ev);
}

void RmlGOCommunicator::onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	closeMenu();
	GameSpyCloseOverlay(GSOVERLAY_BUDDY);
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

// GO's find field: each change filters the friends, Enter looks the player up.
void RmlGOCommunicator::onSearchChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.searchText = ev.GetParameter<Rml::String>("value", m_model.searchText);
	const bool enter = ev.GetParameter<bool>("linebreak", false);
	GenOnlineCommunicatorSearch(std::wstring(utf8ToUnicode(m_model.searchText).str()), enter);
	m_lastRead = 0;
}

// GO's Add friend: a player it added empties GO's field, and this one with it.
void RmlGOCommunicator::onAddTyped(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (GenOnlineCommunicatorAddTyped())
		set(m_modelHandle, "search_text", m_model.searchText, Rml::String());
	m_lastRead = 0;
}
