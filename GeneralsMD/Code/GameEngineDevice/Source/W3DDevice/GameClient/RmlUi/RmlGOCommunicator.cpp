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
#include "GameNetwork/GenOnline/Realtime/RealtimeConversationList.h"	// Ronin @feature 19/12/2026 DX9: chat kinds and keys
#include "GameNetwork/GenOnline/Realtime/RealtimeDirectMessages.h"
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

	// Ronin @feature 19/12/2026 DX9: GO's menu rules a line above its first staff or clan action (drawPlayerMenu()).
	// Ronin @feature 21/12/2026 DX9: GO's Warn (20/12) is the first staff action now.
	bool staffAction(int action)
	{
		return action == GENONLINE_ACTION_WARN || action == GENONLINE_ACTION_KICK || action == GENONLINE_ACTION_MUTE || action == GENONLINE_ACTION_BAN
			|| action == GENONLINE_ACTION_CLAN_KICK || action == GENONLINE_ACTION_PROMOTE || action == GENONLINE_ACTION_DEMOTE
			|| action == GENONLINE_ACTION_TRANSFER;
	}

	// Ronin @feature 19/12/2026 DX9: GO's drawKindIcon(): a chat's box - GRP, the clan's tag (CLAN without one), STF.
	Rml::String kindClass(int kind)
	{
		using GenOnlineRealtime::ConversationKind;
		return kind == (int)ConversationKind::Group ? "group" : kind == (int)ConversationKind::Clan ? "clan"
			: kind == (int)ConversationKind::Staff ? "staff" : "";
	}

	Rml::String kindLabel(int kind, const std::wstring &tag)
	{
		using GenOnlineRealtime::ConversationKind;
		if (kind == (int)ConversationKind::Clan)
			return unicodeToUtf8(UnicodeString(tag.empty() ? L"CLAN" : tag.substr(0, 4).c_str()));
		return kind == (int)ConversationKind::Staff ? "STF" : kind == (int)ConversationKind::Group ? "GRP" : "";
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
			rowHandle.RegisterMember("button2", &RowModel::button2);	// Ronin @feature 19/12/2026 DX9
			rowHandle.RegisterMember("red0", &RowModel::red0);
			rowHandle.RegisterMember("red1", &RowModel::red1);
			rowHandle.RegisterMember("red2", &RowModel::red2);
			rowHandle.RegisterMember("kind", &RowModel::kind);
			rowHandle.RegisterMember("kind_label", &RowModel::kindLabel);
			rowHandle.RegisterMember("dim", &RowModel::dim);
			rowHandle.RegisterMember("picked", &RowModel::picked);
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
		constructor.Bind("bar_entry", &m_model.barEntry);	// Ronin @feature 19/12/2026 DX9: GO's 12.5 bar and clan header
		constructor.Bind("bar_tag", &m_model.barTag);
		constructor.Bind("tag_text", &m_model.tagText);
		constructor.Bind("tag_hint", &m_model.tagHint);
		constructor.Bind("bar_button0", &m_model.barButton0);
		constructor.Bind("bar_button1", &m_model.barButton1);
		constructor.Bind("bar_messages", &m_model.barMessages);
		constructor.Bind("new_chat_label", &m_model.newChatLabel);
		constructor.Bind("sort_label", &m_model.sortLabel);
		constructor.Bind("filter_text", &m_model.filterText);
		constructor.Bind("filter_hint", &m_model.filterHint);
		constructor.Bind("clan_shown", &m_model.clanShown);
		constructor.Bind("clan_tag", &m_model.clanTag);
		constructor.Bind("clan_title", &m_model.clanTitle);
		constructor.Bind("clan_sub", &m_model.clanSub);
		constructor.Bind("clan_chat", &m_model.clanChat);
		constructor.Bind("clan_manage", &m_model.clanManage);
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
		constructor.Bind("peer_kind", &m_model.peerKind);	// Ronin @feature 19/12/2026 DX9: a chat's header, GO's invite card
		constructor.Bind("peer_kind_label", &m_model.peerKindLabel);
		constructor.Bind("peer_dim", &m_model.peerDim);
		constructor.Bind("peer_button0", &m_model.peerButton0);
		constructor.Bind("peer_button1", &m_model.peerButton1);
		constructor.Bind("peer_red0", &m_model.peerRed0);
		constructor.Bind("peer_red1", &m_model.peerRed1);
		constructor.Bind("card_shown", &m_model.cardShown);
		constructor.Bind("card_pending", &m_model.cardPending);
		constructor.Bind("card_title", &m_model.cardTitle);
		constructor.Bind("card_name", &m_model.cardName);
		constructor.Bind("card_details", &m_model.cardDetails);
		constructor.Bind("card_join", &m_model.cardJoin);
		constructor.Bind("card_dismiss", &m_model.cardDismiss);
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
		constructor.BindEventCallback("profile_back", &RmlGOCommunicator::onProfileBack, this);	// Ronin @feature 04/12/2026 DX9
		constructor.BindEventCallback("tag_changed", &RmlGOCommunicator::onTagChanged, this);	// Ronin @feature 19/12/2026 DX9
		constructor.BindEventCallback("filter_changed", &RmlGOCommunicator::onFilterChanged, this);
		constructor.BindEventCallback("bar_button", &RmlGOCommunicator::onBarButton, this);
		constructor.BindEventCallback("new_chat", &RmlGOCommunicator::onNewChat, this);
		constructor.BindEventCallback("sort", &RmlGOCommunicator::onSort, this);
		constructor.BindEventCallback("peer_button", &RmlGOCommunicator::onPeerButton, this);
		constructor.BindEventCallback("card_join", &RmlGOCommunicator::onCardJoin, this);
		constructor.BindEventCallback("card_dismiss", &RmlGOCommunicator::onCardDismiss, this);
		constructor.BindEventCallback("clan_chat", &RmlGOCommunicator::onClanChat, this);
		constructor.BindEventCallback("clan_manage", &RmlGOCommunicator::onClanManage, this);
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
	m_model.tagText.clear();	// Ronin @feature 19/12/2026 DX9: GO's new entries are empty; its selection (an opened chat) leads
	m_model.filterText.clear();
	m_goSelected = -1;
	// Ronin @bugfix 02/12/2026 DX9: in capitals here - a flex row sizes text before text-transform, and the Requests badge
	// landed on the wider capitals.
	m_model.tabMessages = fetchUpper("GUI:GOMessagesTab", L"Messages");	// Ronin @bugfix 14/12/2026 GO: GO's three tabs
	m_model.tabPlayers = fetchUpper("GUI:GOPlayersTab", L"Players");
	m_model.tabClan = fetchUpper("GUI:GOClanTab", L"Clan");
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
	readBar();
	readClan();
	followSelection();
	readRows();
	readPeer();
	readConversation();
}

// Ronin @feature 19/12/2026 DX9: GO's topRow() over the list (its entries and buttons), the Messages list's New chat, Sort and
// search, and GO's text for an empty list.
void RmlGOCommunicator::readBar()
{
	GenOnlineCommunicatorBarOf(m_bar);
	set(m_modelHandle, "bar_entry", m_model.barEntry, m_bar.entry);
	set(m_modelHandle, "search_hint", m_model.searchHint, utf8(m_bar.hint));
	set(m_modelHandle, "bar_tag", m_model.barTag, m_bar.tag);
	set(m_modelHandle, "tag_hint", m_model.tagHint, utf8(m_bar.tagHint));
	set(m_modelHandle, "bar_button0", m_model.barButton0, m_bar.buttons.size() > 0 ? utf8(m_bar.buttons[0].label) : Rml::String());
	set(m_modelHandle, "bar_button1", m_model.barButton1, m_bar.buttons.size() > 1 ? utf8(m_bar.buttons[1].label) : Rml::String());
	set(m_modelHandle, "bar_messages", m_model.barMessages, m_bar.messages);
	set(m_modelHandle, "new_chat_label", m_model.newChatLabel, utf8(m_bar.newChat.label));
	set(m_modelHandle, "sort_label", m_model.sortLabel, utf8(m_bar.sort.label));
	set(m_modelHandle, "filter_hint", m_model.filterHint, utf8(m_bar.filterHint));
	set(m_modelHandle, "empty_text", m_model.emptyText, utf8(m_bar.emptyText));
	syncEntries();
}

// GO empties its name and tag entries after an action (a chat made, a clan created, a friend added): the page's follow.
void RmlGOCommunicator::syncEntries()
{
	std::wstring name, tag;
	GenOnlineCommunicatorEntries(name, tag);
	set(m_modelHandle, "search_text", m_model.searchText, unicodeToUtf8(UnicodeString(name.c_str())));
	set(m_modelHandle, "tag_text", m_model.tagText, unicodeToUtf8(UnicodeString(tag.c_str())));
}

// GO's drawClanHeader() on the Clan tab: the tag, name and size, Chat and Manage (empty when the rank manages nothing).
void RmlGOCommunicator::readClan()
{
	GenOnlineCommunicatorClanOf(m_clan);
	set(m_modelHandle, "clan_shown", m_model.clanShown, m_clan.present && m_model.tab == GENONLINE_COMMUNICATOR_CLAN);
	set(m_modelHandle, "clan_tag", m_model.clanTag, kindLabel((int)GenOnlineRealtime::ConversationKind::Clan, m_clan.tag));
	set(m_modelHandle, "clan_title", m_model.clanTitle, utf8(m_clan.title));
	set(m_modelHandle, "clan_sub", m_model.clanSub, utf8(m_clan.sub));
	set(m_modelHandle, "clan_chat", m_model.clanChat, utf8(m_clan.chat.label));
	set(m_modelHandle, "clan_manage", m_model.clanManage, m_clan.manageEntries.empty() ? Rml::String() : utf8(m_clan.manage));
}

// GO selects a conversation itself (a new chat, a clan's Chat, a Message press, an opened chat): the pane follows it.
void RmlGOCommunicator::followSelection()
{
	const int64_t selected = GenOnlineCommunicatorSelected();
	if (selected == m_goSelected)
		return;
	m_goSelected = selected;
	if (selected > 0 && selected != m_peer)
		setPeer(selected);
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
		signature += L'\x1F' + row.buttons[2].label + L'\x1F' + std::to_wstring(row.key) + L'\x1F' + std::to_wstring(row.kind)	// Ronin @feature 19/12/2026 DX9
			+ L'\x1F' + std::to_wstring(row.groupID) + (row.dim ? L"d" : L"-") + (row.picked ? L"p" : L"-");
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
		// Ronin @feature 19/12/2026 DX9: a chat, a clan or an invite row has no player: its box (GO's drawKindIcon()) and plain name.
		const bool player = row.user > 0;
		view.kind = row.conversation ? kindClass(row.kind) : Rml::String();
		view.kindLabel = kindLabel(row.kind, row.label);
		view.dim = row.dim;
		view.picked = row.picked;
		view.role = player ? roleText(row.user) : Rml::String();
		view.roleColor = player ? roleTagColor(row.user) : Rml::String();
		view.name = utf8(row.name);
		view.nameColor = row.dim || row.dot == "offline" ? Rml::String(kMuted) : player ? roleColor(row.user) : Rml::String();
		view.tag = player ? unicodeToUtf8(GenOnlineTagText(row.user)) : Rml::String();
		view.activity = utf8(row.activity);
		view.dotColor = view.kind.empty() ? presenceColor(row.dot) : Rml::String();
		view.unread = row.unread;
		view.button0 = utf8(row.buttons[0].label);
		view.button1 = utf8(row.buttons[1].label);
		view.button2 = utf8(row.buttons[2].label);
		view.red0 = row.buttons[0].red;
		view.red1 = row.buttons[1].red;
		view.red2 = row.buttons[2].red;
		view.selected = m_peer > 0 && (row.conversation ? row.key == m_peer : row.user == m_peer);
	}
	m_rowViews.endUpdate();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("rows");
	set(m_modelHandle, "empty", m_model.empty, m_rows.empty());
}

// The conversation's header, as GO's dock tab shows the peer: name, presence and status line.
void RmlGOCommunicator::readPeer()
{
	// Ronin @feature 19/12/2026 DX9: a chat's header is GO's (drawConversation()): its name, members, Add friends and Leave. A
	// chat that is gone (left, disbanded) empties the pane, as GO drops its selection.
	m_conversation = GenOnlineCommunicatorConversation();
	if (m_peer > 0)
		GenOnlineCommunicatorConversationOf(m_peer, m_conversation);
	if (m_peer > 0 && GenOnlineRealtime::IsGroupConversationKey(m_peer) && !m_conversation.valid)
	{
		m_peer = -1;
		m_linesSignature = 0;
	}
	const bool group = m_conversation.valid && m_conversation.group;
	const bool player = m_peer > 0 && !group;

	UnicodeString name, status;
	std::string dot;
	if (player)
		GenOnlineGetConversationPeer(m_peer, name, dot, status);
	if (player && name.isEmpty())
		name = TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOUnknownPlayer", L"Player");
	if (group)
		name = UnicodeString(m_conversation.name.c_str());
	const std::wstring sub = m_conversation.valid ? m_conversation.sub : std::wstring(status.str());

	std::wstring signature = std::to_wstring(m_peer) + L'\x1F' + name.str() + L'\x1F' + sub + L'\x1F';
	signature += std::wstring(dot.begin(), dot.end()) + (m_conversation.dim ? L"d" : L"-") + m_conversation.kindLabel + L'\x1F';
	signature += m_conversation.buttons[0].label + L'\x1F' + m_conversation.buttons[1].label + L'\x1F';
	if (m_conversation.card)
		signature += m_conversation.cardName + L'\x1F' + m_conversation.cardDetails + (m_conversation.cardPending ? L"p" : L"-");
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_peerSignature)
		return;
	m_peerSignature = hash;

	set(m_modelHandle, "peer_shown", m_model.peerShown, m_peer > 0);
	set(m_modelHandle, "peer_role", m_model.peerRole, player ? roleText(m_peer) : Rml::String());
	set(m_modelHandle, "peer_role_color", m_model.peerRoleColor, player ? roleTagColor(m_peer) : Rml::String());
	set(m_modelHandle, "peer_name", m_model.peerName, m_peer > 0 ? RmlGOVisibleUtf8(name) : Rml::String());
	set(m_modelHandle, "peer_color", m_model.peerColor, player ? roleColor(m_peer) : Rml::String());
	set(m_modelHandle, "peer_tag", m_model.peerTag, player ? unicodeToUtf8(GenOnlineTagText(m_peer)) : Rml::String());
	set(m_modelHandle, "peer_status", m_model.peerStatus, utf8(sub));
	set(m_modelHandle, "peer_dot", m_model.peerDot, player ? presenceColor(dot) : Rml::String());
	set(m_modelHandle, "peer_kind", m_model.peerKind, group ? kindClass(m_conversation.kind) : Rml::String());
	set(m_modelHandle, "peer_kind_label", m_model.peerKindLabel, group ? kindLabel(m_conversation.kind, m_conversation.kindLabel) : Rml::String());
	set(m_modelHandle, "peer_dim", m_model.peerDim, m_conversation.dim);
	// a player's header keeps the page's Profile and ... (GO's has Profile alone)
	set(m_modelHandle, "peer_button0", m_model.peerButton0, group ? utf8(m_conversation.buttons[0].label) : Rml::String());
	set(m_modelHandle, "peer_button1", m_model.peerButton1, group ? utf8(m_conversation.buttons[1].label) : Rml::String());
	set(m_modelHandle, "peer_red0", m_model.peerRed0, m_conversation.buttons[0].red);
	set(m_modelHandle, "peer_red1", m_model.peerRed1, m_conversation.buttons[1].red);
	set(m_modelHandle, "card_shown", m_model.cardShown, m_conversation.card);
	set(m_modelHandle, "card_pending", m_model.cardPending, m_conversation.cardPending);
	set(m_modelHandle, "card_title", m_model.cardTitle, utf8(m_conversation.cardTitle));
	set(m_modelHandle, "card_name", m_model.cardName, utf8(m_conversation.cardName));
	set(m_modelHandle, "card_details", m_model.cardDetails, utf8(m_conversation.cardDetails));
	set(m_modelHandle, "card_join", m_model.cardJoin, utf8(m_conversation.cardJoin.label));
	set(m_modelHandle, "card_dismiss", m_model.cardDismiss, utf8(m_conversation.cardDismiss.label));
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
	GenOnlineCommunicatorSelect(user);	// Ronin @feature 19/12/2026 DX9: GO's selection, for its invite card and Dismiss
	m_goSelected = user;
	m_lastRead = 0;
}

// A row button, menu entry or header button. Join takes the hub's way to GO's lobby menu; GO runs the rest as its own window
// does (Message selects the chat, Profile opens its player overlay, the group and clan actions, Kick / Mute / Ban).
void RmlGOCommunicator::run(const GenOnlineCommunicatorButton &button, int64_t user)
{
	if (button.action == GENONLINE_ACTION_JOIN)
		joinLobby(button.lobby);
	else if (button.action != GENONLINE_ACTION_NONE)
	{
		GenOnlineCommunicatorPress(button.action, user, button.group);	// Ronin @feature 19/12/2026 DX9: with its group
		m_rowsSignature = 0;
		m_lastRead = 0;
		syncEntries();
	}
}

// GenOnlineJoinInvitedLobby() as GO has it, but over the hub: GO's own path needs its welcome menu, so the hub opens Custom
// Match and the invite waits for GO's lobby menu (tick()).
bool RmlGOCommunicator::joinLobby(int64_t lobbyID)
{
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	if (lobby == nullptr || lobbyID <= 0)
		return false;
	if (lobby->IsInLobby())
	{
		setNote(L"Leave your current game to join this one.");
		return false;
	}
	if (GenOnlineLobbyMenuIsActive())
	{
		GenOnlineLobbyMenuJoinInvite(lobbyID);
		GameSpyCloseOverlay(GSOVERLAY_BUDDY);
		return true;
	}
	m_pendingInvite = lobbyID;
	m_pendingInviteSince = ::GetTickCount();
	GameSpyCloseOverlay(GSOVERLAY_BUDDY);
	RmlOnlineWelcomeScreen::instance().openCustomMatch();
	return true;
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

// GO's player menu (at the pointer), its presence menu (under the pill) or its clan's Manage menu (under its button). A press
// anywhere else closes it.
void RmlGOCommunicator::openMenu(int kind, int64_t user, int64_t group, Rml::Event &ev)
{
	// Ronin @feature 19/12/2026 DX9: the local player has no actions on their own row (GO's openMenu())
	GenOnlineAuthInterface *auth = GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	if (kind == MENU_PLAYER && auth != nullptr && auth->GetUserID() == user)
	{
		closeMenu();
		return;
	}
	GenOnlineCloseRightClickMenus();
	m_menuEntries.clear();
	m_menuViews.beginUpdate();
	Rml::String title;
	if (kind == MENU_PLAYER || kind == MENU_MANAGE)
	{
		if (kind == MENU_PLAYER)
			GenOnlineCommunicatorMenu(user, group, m_menuEntries);	// Ronin @feature 19/12/2026 DX9: a clan row's clan actions too
		else
			m_menuEntries = m_clan.manageEntries;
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
		if (kind == MENU_PLAYER)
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
	const int rows = kind != MENU_PRESENCE ? (int)m_menuEntries.size() : (int)(sizeof(kPresence) / sizeof(kPresence[0]));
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
	if (kind == MENU_PRESENCE || kind == MENU_MANAGE)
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

// GO's clickAt() for a row: the picker ticks the friend, a Messages row shows its conversation, a player row on the other tabs
// opens GO's menu (a clan member's with the clan actions), a clan row its chat. A right press opens a player's menu anywhere.
void RmlGOCommunicator::onRowPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GenOnlineHidePlayerCard();	// Ronin @feature 04/12/2026 DX9: a menu may open where the card was
	if (args.empty() || onButton(ev))
		return;
	const int index = args[0].Get<int>();
	if (index < 0 || index >= (int)m_rows.size() || m_rows[index].heading)
		return;
	const GenOnlineCommunicatorRow row = m_rows[index];
	const int button = ev.GetParameter<int>("button", 0);
	// Ronin @feature 19/12/2026 DX9: GO's 12.5 rows - picker, conversations, clan rows
	if (m_bar.picking && row.user > 0)
	{
		if (button == 0)
		{
			closeMenu();
			GenOnlineCommunicatorPress(GENONLINE_ACTION_PICK, row.user, 0);
			m_rowsSignature = 0;
			m_lastRead = 0;
		}
		return;
	}
	if (row.conversation)
	{
		if (button == 1 && row.user > 0)
			openMenu(MENU_PLAYER, row.user, 0, ev);
		else if (button == 0)
		{
			closeMenu();
			setPeer(row.key);
		}
		return;
	}
	if (row.user > 0)
	{
		if (button == 1 || (button == 0 && m_model.tab != GENONLINE_COMMUNICATOR_MESSAGES))	// Ronin @bugfix 14/12/2026 GO
			openMenu(MENU_PLAYER, row.user, row.groupID, ev);
		else if (button == 0)
		{
			closeMenu();
			setPeer(row.user);
		}
		return;
	}
	if (row.groupID > 0 && button == 0)
	{
		closeMenu();
		GenOnlineCommunicatorPress(GENONLINE_ACTION_OPEN_CHAT, 0, row.groupID);
		m_lastRead = 0;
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
	if (index < 0 || index >= (int)m_rows.size() || slot < 0 || slot > 2)	// Ronin @feature 19/12/2026 DX9: GO's three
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
	else if ((kind == MENU_PLAYER || kind == MENU_MANAGE) && index >= 0 && index < (int)entries.size())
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
		openMenu(MENU_PRESENCE, -1, 0, ev);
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
		openMenu(MENU_PLAYER, m_peer, 0, ev);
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

// GO's name entry: each change filters the friends; Enter does what the button beside it does (GO's submitEntry(): find the
// player, make the chat, create the clan).
void RmlGOCommunicator::onSearchChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.searchText = ev.GetParameter<Rml::String>("value", m_model.searchText);
	GenOnlineCommunicatorSearch(std::wstring(utf8ToUnicode(m_model.searchText).str()), false);
	if (ev.GetParameter<bool>("linebreak", false))	// Ronin @feature 19/12/2026 DX9: GO's Enter for every tab
	{
		GenOnlineCommunicatorSubmit();
		syncEntries();
	}
	m_lastRead = 0;
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 19/12/2026 DX9: GO's 12.5 Communicator.
// The clan tag beside the name entry; Enter creates the clan as the button does.
void RmlGOCommunicator::onTagChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.tagText = ev.GetParameter<Rml::String>("value", m_model.tagText);
	GenOnlineCommunicatorSetTag(std::wstring(utf8ToUnicode(m_model.tagText).str()));
	if (ev.GetParameter<bool>("linebreak", false))
	{
		GenOnlineCommunicatorSubmit();
		syncEntries();
	}
	m_lastRead = 0;
}

// The Messages list's search: GO filters its conversations by name as it is typed.
void RmlGOCommunicator::onFilterChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.filterText = ev.GetParameter<Rml::String>("value", m_model.filterText);
	GenOnlineCommunicatorFilter(std::wstring(utf8ToUnicode(m_model.filterText).str()));
	m_rowsSignature = 0;
	m_lastRead = 0;
}

// A button right of the entries: GO's top row (Add friend, Start chat, Add, Cancel, Create clan, Invite a friend, Invite).
void RmlGOCommunicator::onBarButton(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index < 0 || index >= (int)m_bar.buttons.size())
		return;
	closeMenu();
	runBar(m_bar.buttons[index].action);
}

void RmlGOCommunicator::onNewChat(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	closeMenu();
	runBar(m_bar.newChat.action);
}

void RmlGOCommunicator::onSort(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	closeMenu();
	runBar(m_bar.sort.action);
}

// GO's top row and invite card buttons (its HIT_ACTION): the lists, the entries and the selection change under them.
void RmlGOCommunicator::runBar(int action)
{
	if (action == GENONLINE_ACTION_NONE)
		return;
	GenOnlineCommunicatorPressBar(action);
	m_rowsSignature = 0;
	m_lastRead = 0;
	syncEntries();
}

// A chat's header button: Add friends opens GO's picker for it, Leave leaves (a clan asks first).
void RmlGOCommunicator::onPeerButton(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index < 0 || index > 1 || !m_conversation.valid)
		return;
	closeMenu();
	run(m_conversation.buttons[index], m_conversation.user);
}

// GO's invite card: Join takes the hub's way to the lobby (joinLobby()) and marks the invite answered, as GO's
// GenOnlineJoinInvite(); Dismiss is GO's own.
void RmlGOCommunicator::onCardJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (!m_conversation.card || !m_conversation.cardPending)
		return;
	const int64_t peer = m_peer;
	const int64_t lobby = m_conversation.cardLobby;
	if (!joinLobby(lobby))
		return;
	if (GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>())
		social->MarkLobbyInviteActed(peer, lobby);
	m_peerSignature = 0;
}

void RmlGOCommunicator::onCardDismiss(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_conversation.card)
	{
		runBar(m_conversation.cardDismiss.action);
		m_peerSignature = 0;
	}
}

// The clan header: Chat opens the clan's chat; Manage lists Leave and Disband as the rank allows.
void RmlGOCommunicator::onClanChat(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	closeMenu();
	run(m_clan.chat, 0);
}

void RmlGOCommunicator::onClanManage(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	if (m_menuKind == MENU_MANAGE)
		closeMenu();
	else if (!m_clan.manageEntries.empty())
		openMenu(MENU_MANAGE, 0, m_clan.group, ev);	// no player: GO's HIT_MANAGE_ITEM runs with user 0
}
