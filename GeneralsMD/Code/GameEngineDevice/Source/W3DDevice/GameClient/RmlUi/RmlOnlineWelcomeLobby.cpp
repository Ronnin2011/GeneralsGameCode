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

// Ronin @feature 29/11/2026 DX9: the hub's Custom Match tab over GO's lobby menu (GenOnlineCustomLobby.wnd). GO's menu runs as it
// does, its root hidden; each frame this reads its games list, combos, chat and players, and its presses go to GO's own gadgets.
#include "W3DDevice/GameClient/RmlUi/RmlOnlineWelcomeScreen.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/GenOnlineAnticheatKind.h"
#include "GameNetwork/GenOnline/GenOnlineDefines.h"	// Ronin @feature 19/12/2026 DX9: GO's default camera height
#include "GameNetwork/GenOnline/GenOnlineLobbyInterface.h"
#include "GameNetwork/GenOnline/GenOnlineModeration.h"
#include "GameNetwork/GenOnline/GenOnlineSocialInterface.h"

#include "Common/GlobalData.h"
#include "Common/GOUIColors.h"
#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/GenOnlineMiniProfile.h"	// Ronin @feature 04/12/2026 DX9: GO's hover card
#include "GameClient/Image.h"
#include "GameClient/MapUtil.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameClient/Shell.h"
#include "GameClient/WindowLayout.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/GameSpy/LobbyUtils.h"
#include "GameNetwork/GameSpy/PeerDefs.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "W3DDevice/GameClient/RmlUi/RmlChatInput.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatCompletion.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOPlayerCard.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <functional>
#include <string>

extern void GenOnlineCloseRightClickMenus();	// GenOnlineBuddyOverlay.cpp: a click elsewhere closes GO's right-click menu

namespace
{
	const char *const kLobbyLayout = "Menus/GenOnlineCustomLobby.wnd";
	const char *const kLobbyRoot = "WOLCustomLobby.wnd:WOLLobbyMenuParent";
	const char *const kListboxChat = "WOLCustomLobby.wnd:ListboxChat";
	const char *const kListboxPlayers = "WOLCustomLobby.wnd:ListboxPlayers";
	const char *const kChatEntry = "WOLCustomLobby.wnd:TextEntryChat";

	// LobbyUtils.cpp's game list columns.
	// Ronin @bugfix 02/12/2026 DX9: GO's 01/12 list adds the host's game logo as column 0; the lobby id stays in column 0's data.
	enum { COLUMN_NAME = 1, COLUMN_MAP = 2, COLUMN_NUMPLAYERS = 4 };

	GameWindow *lobbyChild(GameWindow *root, const char *name)
	{
		return TheWindowManager->winGetWindowFromId(root, TheNameKeyGenerator->nameToKey(AsciiString(name)));
	}

	GameWindow *lobbyRoot()
	{
		return TheWindowManager != nullptr ? lobbyChild(nullptr, kLobbyRoot) : nullptr;
	}

	void addSignature(std::wstring &signature, const UnicodeString &text, Color color)
	{
		signature += text.str();
		signature += L'\x1F';
		signature += (wchar_t)(color & 0xFFFF);
		signature += (wchar_t)((color >> 16) & 0xFFFF);
	}

	// insertGame()'s plain colours, its default and its alternate row: the page keeps its own for those.
	Rml::String gameRowColor(Color color)
	{
		if (color == GameSpyColor[GSCOLOR_GAME] || color == GOUIColor(GOUICOLOR_LOBBY_ALT_ROW, GameMakeColor(191, 198, 201, 255)))
			return Rml::String();
		return RmlChatColorHex(color);
	}

	// The image a list cell holds (GO's rank icons in the room's players), by name for <mappedimage>.
	Rml::String cellImageName(GameWindow *listbox, Int row, Int column)
	{
		ListboxData *data = listbox != nullptr ? (ListboxData *)listbox->winGetUserData() : nullptr;
		if (data == nullptr || data->listData == nullptr || row < 0 || row >= data->endPos || column < 0 || column >= data->columns)
			return Rml::String();
		const ListEntryCell *cells = data->listData[row].cell;
		if (cells == nullptr || cells[column].cellType != LISTBOX_IMAGE || cells[column].data == nullptr)
			return Rml::String();
		return Rml::String(((const Image *)cells[column].data)->getName().str());
	}

	// LobbyUtils.cpp's findLobbySymbol(): GO's icon, or the retail one without GO's art.
	Rml::String lobbySymbol(const char *genOnlineName, const char *retailName)
	{
		if (TheMappedImageCollection != nullptr && TheMappedImageCollection->findImageByName(genOnlineName) != nullptr)
			return Rml::String(genOnlineName);
		return Rml::String(retailName);
	}

	// The lobby the search found, by reference: GetLobbyFromID() copies it.
	const LobbyEntry *findLobby(GenOnlineLobbyInterface *lobbies, int64_t lobbyID)
	{
		if (lobbies == nullptr || lobbyID < 0)
			return nullptr;
		for (const LobbyEntry &entry : lobbies->m_vecLobbies)
			if (entry.lobbyID == lobbyID)
				return &entry;
		return nullptr;
	}

	std::string ownerName(const LobbyEntry &lobby)
	{
		for (const LobbyMemberEntry &member : lobby.members)
			if (member.user_id == lobby.owner)
				return member.display_name;
		return std::string();
	}

	// drawGameListPing()'s five bars and their colours.
	int pingBars(int ms)
	{
		return ms < 50 ? 5 : ms < 90 ? 4 : ms < 130 ? 3 : ms < 200 ? 2 : 1;
	}

	const char *pingClass(int bars)
	{
		return bars >= 4 ? "good" : bars == 3 ? "ok" : "bad";
	}

	// GenOnlineLobbyGameDetails.cpp's mapCachePath() and findMapForLobby(): the host's map in this install's cache.
	const MapMetaData *lobbyMap(const LobbyEntry &lobby)
	{
		if (TheMapCache == nullptr)
			return nullptr;
		if (!lobby.map_path.empty())
		{
			std::string path = lobby.map_path;
			if (path.find_first_of("\\/") == std::string::npos)
			{
				const size_t dot = path.find_last_of('.');
				path = path.substr(0, dot) + "\\" + path;
			}
			if (lobby.map_official)
				path = "maps\\" + path;
			else
			{
				AsciiString userDir = TheMapCache->getUserMapDir(true);
				userDir.toLower();
				path = std::string(userDir.str()) + "\\" + path;
			}
			if (const MapMetaData *md = TheMapCache->findMap(AsciiString(path.c_str())))
				return md;
		}
		const std::wstring wanted = from_utf8(lobby.map_name);
		for (Int pass = 0; pass < 2; ++pass)
		{
			for (const auto &entry : *TheMapCache)
			{
				if ((entry.second.m_isOfficial != FALSE) == (pass == 0) && _wcsicmp(entry.second.m_displayName.str(), wanted.c_str()) == 0)
					return &entry.second;
			}
		}
		return nullptr;
	}

	Rml::String formatText(const char *format, ...)
	{
		char text[128];
		va_list args;
		va_start(args, format);
		_vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args);
		va_end(args);
		return Rml::String(text);
	}

	// FormatRoomLabel()'s tree, "|  |- Name": its prefix becomes the depth, shown as an indent (the font has no box drawing).
	Rml::String roomLabel(const UnicodeString &label)
	{
		const WideChar *text = label.str();
		int depth = 0;
		while (wcsncmp(text, L"\u2502  ", 3) == 0 || wcsncmp(text, L"   ", 3) == 0 || wcsncmp(text, L"\u251C\u2500 ", 3) == 0
			|| wcsncmp(text, L"\u2514\u2500 ", 3) == 0)
		{
			text += 3;
			++depth;
		}
		Rml::String indent;
		for (int i = 0; i < depth; ++i)
			indent += "\xC2\xA0\xC2\xA0\xC2\xA0\xC2\xA0";	// no-break spaces: an option's text keeps them
		return indent + unicodeToUtf8(UnicodeString(text));
	}

	// Ronin @feature 19/12/2026 DX9: the Filters menu's toggles, in GenOnlineLobbyFilterMenu.cpp's order
	const char *const kFilterToggleNames[5] = { "lobby_filter_open_slots", "lobby_filter_no_password", "lobby_filter_anticheat",
		"lobby_filter_ranked", "lobby_filter_same_game" };
}

extern void GenOnlineRefreshGameList(Bool forceRefresh);	// GenOnlineLobbyMenu.cpp: fills GO's game list again

//-------------------------------------------------------------------------------------------------
void RmlOnlineWelcomeScreen::lobbyBind(Rml::DataModelConstructor &constructor)
{
	Rml::StructHandle<LobbyGameModel> gameHandle = constructor.RegisterStruct<LobbyGameModel>();
	if (gameHandle)
	{
		gameHandle.RegisterMember("name", &LobbyGameModel::name);
		gameHandle.RegisterMember("host", &LobbyGameModel::host);
		gameHandle.RegisterMember("map", &LobbyGameModel::map);
		gameHandle.RegisterMember("players", &LobbyGameModel::players);
		gameHandle.RegisterMember("name_color", &LobbyGameModel::nameColor);
		gameHandle.RegisterMember("players_color", &LobbyGameModel::playersColor);
		gameHandle.RegisterMember("eac_image", &LobbyGameModel::eacImage);
		gameHandle.RegisterMember("locked", &LobbyGameModel::locked);
		gameHandle.RegisterMember("observers", &LobbyGameModel::observers);
		gameHandle.RegisterMember("stats", &LobbyGameModel::stats);
		gameHandle.RegisterMember("ping_bars", &LobbyGameModel::pingBars);
		gameHandle.RegisterMember("ping_class", &LobbyGameModel::pingClass);
		gameHandle.RegisterMember("selected", &LobbyGameModel::selected);
		gameHandle.RegisterMember("index", &LobbyGameModel::index);
		gameHandle.RegisterMember("used", &LobbyGameModel::used);
	}
	constructor.RegisterArray<Rml::Vector<LobbyGameModel>>();

	Rml::StructHandle<LobbyMemberModel> memberHandle = constructor.RegisterStruct<LobbyMemberModel>();
	if (memberHandle)
	{
		memberHandle.RegisterMember("name", &LobbyMemberModel::name);
		memberHandle.RegisterMember("host", &LobbyMemberModel::host);
		memberHandle.RegisterMember("human", &LobbyMemberModel::human);
		memberHandle.RegisterMember("used", &LobbyMemberModel::used);
	}
	constructor.RegisterArray<Rml::Vector<LobbyMemberModel>>();

	Rml::StructHandle<LobbyLineModel> lineHandle = constructor.RegisterStruct<LobbyLineModel>();
	if (lineHandle)
	{
		lineHandle.RegisterMember("text", &LobbyLineModel::text);
		lineHandle.RegisterMember("rml", &LobbyLineModel::rml);
		lineHandle.RegisterMember("color", &LobbyLineModel::color);
		lineHandle.RegisterMember("index", &LobbyLineModel::index);
		lineHandle.RegisterMember("used", &LobbyLineModel::used);
	}
	constructor.RegisterArray<Rml::Vector<LobbyLineModel>>();

	Rml::StructHandle<LobbyPlayerModel> playerHandle = constructor.RegisterStruct<LobbyPlayerModel>();
	if (playerHandle)
	{
		playerHandle.RegisterMember("name", &LobbyPlayerModel::name);
		playerHandle.RegisterMember("rml", &LobbyPlayerModel::rml);
		playerHandle.RegisterMember("heading", &LobbyPlayerModel::heading);
		playerHandle.RegisterMember("color", &LobbyPlayerModel::color);
		playerHandle.RegisterMember("dot", &LobbyPlayerModel::dot);
		playerHandle.RegisterMember("rank", &LobbyPlayerModel::rank);
		playerHandle.RegisterMember("selected", &LobbyPlayerModel::selected);
		playerHandle.RegisterMember("index", &LobbyPlayerModel::index);
		playerHandle.RegisterMember("used", &LobbyPlayerModel::used);
	}
	constructor.RegisterArray<Rml::Vector<LobbyPlayerModel>>();

	constructor.Bind("lobby_games", &m_model.lobbyGames);
	constructor.Bind("lobby_game_count", &m_model.lobbyGameCount);
	constructor.Bind("lobby_notice", &m_model.lobbyNotice);
	constructor.Bind("lobby_search", &m_model.lobbySearch);
	constructor.Bind("lobby_filters", &m_model.lobbyFilters);
	constructor.Bind("lobby_filter", &m_model.lobbyFilter);
	constructor.Bind("lobby_filter_shown", &m_model.lobbyFilterShown);
	constructor.Bind("lobby_filter_open", &m_model.lobbyFilterOpen);	// Ronin @feature 19/12/2026 DX9: GO's Filters menu
	constructor.Bind("lobby_filter_mode", &m_model.lobbyFilterMode);
	for (int i = 0; i < 5; ++i)
		constructor.Bind(kFilterToggleNames[i], &m_model.lobbyFilterToggles[i]);
	constructor.Bind("lobby_filter_count", &m_model.lobbyFilterCount);
	constructor.Bind("lobby_filter_label", &m_model.lobbyFilterLabel);
	constructor.Bind("lobby_rooms", &m_model.lobbyRooms);
	constructor.Bind("lobby_room", &m_model.lobbyRoom);
	constructor.Bind("lobby_sort", &m_model.lobbySort);
	constructor.Bind("lobby_sort_desc", &m_model.lobbySortDesc);
	constructor.Bind("lobby_busy", &m_model.lobbyBusy);
	constructor.Bind("lobby_join_enabled", &m_model.lobbyJoinEnabled);
	constructor.Bind("lobby_icon_lock", &m_model.lobbyIconLock);
	constructor.Bind("lobby_icon_observer", &m_model.lobbyIconObserver);
	constructor.Bind("lobby_icon_stats", &m_model.lobbyIconStats);
	constructor.Bind("lobby_details", &m_model.lobbyDetails);
	constructor.Bind("lobby_detail_name", &m_model.lobbyDetailName);
	constructor.Bind("lobby_detail_host", &m_model.lobbyDetailHost);
	constructor.Bind("lobby_detail_ping", &m_model.lobbyDetailPing);
	constructor.Bind("lobby_detail_ping_class", &m_model.lobbyDetailPingClass);
	constructor.Bind("lobby_detail_map", &m_model.lobbyDetailMap);
	constructor.Bind("lobby_detail_map_file", &m_model.lobbyDetailMapFile);
	constructor.Bind("lobby_detail_players", &m_model.lobbyDetailPlayers);
	constructor.Bind("lobby_detail_cash", &m_model.lobbyDetailCash);
	constructor.Bind("lobby_detail_superweapons", &m_model.lobbyDetailSuperweapons);
	constructor.Bind("lobby_detail_observers", &m_model.lobbyDetailObservers);
	constructor.Bind("lobby_detail_stats", &m_model.lobbyDetailStats);
	constructor.Bind("lobby_detail_anticheat", &m_model.lobbyDetailAnticheat);
	constructor.Bind("lobby_detail_camera", &m_model.lobbyDetailCamera);	// Ronin @feature 19/12/2026 DX9
	constructor.Bind("lobby_detail_armies", &m_model.lobbyDetailArmies);
	constructor.Bind("lobby_members", &m_model.lobbyMembers);
	constructor.Bind("lobby_chat", &m_model.lobbyChat);
	constructor.Bind("lobby_chat_text", &m_model.lobbyChatText);
	constructor.Bind("lobby_chat_hint", &m_model.lobbyChatHint);	// Ronin @feature 01/01/2027 DX9
	constructor.Bind("lobby_players", &m_model.lobbyPlayers);
	constructor.Bind("lobby_player_count", &m_model.lobbyPlayerCount);

	constructor.BindEventCallback("lobby_refresh", &RmlOnlineWelcomeScreen::onLobbyRefresh, this);
	constructor.BindEventCallback("lobby_create", &RmlOnlineWelcomeScreen::onLobbyCreate, this);
	constructor.BindEventCallback("lobby_join", &RmlOnlineWelcomeScreen::onLobbyJoin, this);
	constructor.BindEventCallback("lobby_game_press", &RmlOnlineWelcomeScreen::onLobbyGamePress, this);
	constructor.BindEventCallback("lobby_game_activate", &RmlOnlineWelcomeScreen::onLobbyGameActivate, this);
	constructor.BindEventCallback("lobby_sort_by", &RmlOnlineWelcomeScreen::onLobbySort, this);
	constructor.BindEventCallback("lobby_search_changed", &RmlOnlineWelcomeScreen::onLobbySearchChanged, this);
	constructor.BindEventCallback("lobby_filter_changed", &RmlOnlineWelcomeScreen::onLobbyFilterChanged, this);
	constructor.BindEventCallback("lobby_filter_menu", &RmlOnlineWelcomeScreen::onLobbyFilterMenu, this);	// Ronin @feature 19/12/2026 DX9
	constructor.BindEventCallback("lobby_filter_mode_pick", &RmlOnlineWelcomeScreen::onLobbyFilterMode, this);
	constructor.BindEventCallback("lobby_filter_toggle", &RmlOnlineWelcomeScreen::onLobbyFilterToggle, this);
	constructor.BindEventCallback("lobby_filter_clear", &RmlOnlineWelcomeScreen::onLobbyFilterClear, this);
	constructor.BindEventCallback("lobby_room_changed", &RmlOnlineWelcomeScreen::onLobbyRoomChanged, this);
	constructor.BindEventCallback("lobby_chat_committed", &RmlOnlineWelcomeScreen::onLobbyChatCommitted, this);
	constructor.BindEventCallback("lobby_chat_key", &RmlOnlineWelcomeScreen::onLobbyChatKey, this);	// Ronin @feature 01/01/2027 DX9
	constructor.BindEventCallback("lobby_send", &RmlOnlineWelcomeScreen::onLobbySend, this);
	constructor.BindEventCallback("lobby_chat_press", &RmlOnlineWelcomeScreen::onLobbyChatPress, this);
	constructor.BindEventCallback("lobby_chat_hover", &RmlOnlineWelcomeScreen::onLobbyChatHover, this);	// Ronin @feature 18/12/2026 DX9
	constructor.BindEventCallback("lobby_player_press", &RmlOnlineWelcomeScreen::onLobbyPlayerPress, this);
	constructor.BindEventCallback("lobby_player_hover", &RmlOnlineWelcomeScreen::onLobbyPlayerHover, this);	// Ronin @feature 04/12/2026 DX9
}

//-------------------------------------------------------------------------------------------------
// GO's lobby menu is the shell's top: this page stands for it and its root stays hidden. Gone (back to the welcome menu, on to
// the game setup, out to the main menu), the page goes, unless the welcome menu took it over already (show()).
void RmlOnlineWelcomeScreen::lobbyTick()
{
	RmlOnlineWelcomeScreen &screen = instance();
	GameWindow *root = nullptr;
	WindowLayout *top = TheShell != nullptr ? TheShell->top() : nullptr;
	if (screen.m_document != nullptr && top != nullptr && top->getFilename().compareNoCase(kLobbyLayout) == 0
		&& RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd")))
		root = lobbyRoot();
	if (root == nullptr)
	{
		if (screen.m_lobbyMode)
			screen.leaveLobby();
		return;
	}

	if (!screen.m_lobbyMode)
		screen.enterLobby();
	if (!root->winIsHidden())
		root->winHide(TRUE);	// its gadgets stay, unseen: GO's code still fills and reads them
	screen.m_hq.refresh(screen.m_modelHandle);

	// GO's menu is closing (its fade, then the next screen): the page holds as it is.
	const bool busy = !GenOnlineLobbyMenuIsActive();
	if (busy != screen.m_model.lobbyBusy)
	{
		screen.m_model.lobbyBusy = busy;
		if (screen.m_modelHandle)
			screen.m_modelHandle.DirtyVariable("lobby_busy");
	}
	if (busy)
		return;

	// GO gives its chat entry the keyboard two frames in; hidden, it would take the keys typed over this page.
	for (GameWindow *window = TheWindowManager->winGetFocus(); window != nullptr; window = window->winGetParent())
	{
		if (window == root)
		{
			TheWindowManager->winSetFocus(nullptr);
			break;
		}
	}

	// The social badge: GO's lobby menu took over the notification callback for its own button.
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	const int notifications = social != nullptr ? social->GetNumTotalNotifications() : 0;
	if (notifications != screen.m_model.buddiesCount)
		screen.setBuddiesCount(notifications);

	screen.lobbyRead(root);
}

// The hub as GO's lobby menu: the Custom Match tab, the player card asked for again (a reply on its way was dropped by hide()).
void RmlOnlineWelcomeScreen::enterLobby()
{
	m_lobbyMode = true;
	m_lobbyExitTab.clear();
	m_lobbyGamesSignature = m_lobbyFiltersSignature = m_lobbyRoomsSignature = m_lobbyChatSignature = m_lobbyPlayersSignature = 0;
	m_model.tab = "custom";
	m_model.lobbySearch.clear();	// GO's Init empties its search
	m_model.lobbyChatText.clear();
	m_model.lobbyBusy = false;
	m_model.lobbyDetails = false;
	m_model.lobbyFilterOpen = false;
	lobbyShowFilter();	// Ronin @feature 19/12/2026 DX9
	m_model.lobbyIconLock = lobbySymbol("GOLobbyIconPassword", "Password");
	m_model.lobbyIconObserver = lobbySymbol("GOLobbyIconObserver", "Observer");
	m_model.lobbyIconStats = lobbySymbol("GOLobbyIconStats", "GoodStatsIcon");
	if (!m_document->IsVisible())
		m_document->Show();
	++m_opening;
	requestPlayerCard();
	if (m_modelHandle)
		m_modelHandle.DirtyAllVariables();
	m_hq.refresh(m_modelHandle, true);
}

void RmlOnlineWelcomeScreen::leaveLobby()
{
	m_lobbyMode = false;
	++m_opening;
	m_model.lobbyDetails = false;
	m_model.lobbyFilterOpen = false;	// Ronin @feature 19/12/2026 DX9
	if (m_document != nullptr && m_document->IsVisible())
		m_document->Hide();
}

//-------------------------------------------------------------------------------------------------
void RmlOnlineWelcomeScreen::lobbyRead(GameWindow *root)
{
	lobbyReadGames(GetGameListBox());
	lobbyReadCombo(lobbyChild(root, "WOLCustomLobby.wnd:ComboBoxLobbyFilter"), false);
	lobbyReadCombo(lobbyChild(root, "WOLCustomLobby.wnd:ComboBoxGroupRooms"), true);
	lobbyReadChat(lobbyChild(root, kListboxChat));
	lobbyReadPlayers(lobbyChild(root, kListboxPlayers));

	// Ronin @feature 01/01/2027 DX9: the rest of the name or command being typed
	const Rml::String hint = RmlGOChatHint(lobbyChild(root, kChatEntry), m_document);
	if (hint != m_model.lobbyChatHint)
	{
		m_model.lobbyChatHint = hint;
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("lobby_chat_hint");
	}

	// GO enables Join for a listed game (its GLM_SELECTED).
	GameWindow *join = lobbyChild(root, "WOLCustomLobby.wnd:ButtonJoin");
	const bool joinEnabled = join != nullptr && BitIsSet(join->winGetStatus(), WIN_STATUS_ENABLED);
	if (joinEnabled != m_model.lobbyJoinEnabled)
	{
		m_model.lobbyJoinEnabled = joinEnabled;
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("lobby_join_enabled");
	}
}

// insertGame()'s rows: the name, map and player count as GO wrote them (its colours where they mean something), the rest from
// the lobby the row stands for. A row without a player count is GO's notice ("Searching for public lobbies...").
void RmlOnlineWelcomeScreen::lobbyReadGames(GameWindow *listbox)
{
	GenOnlineLobbyInterface *lobbies = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	if (listbox == nullptr || lobbies == nullptr)
		return;
	const Int count = GadgetListBoxGetNumEntries(listbox);
	Int selected = -1;
	GadgetListBoxGetSelected(listbox, &selected);

	std::wstring signature;
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, COLUMN_NAME), color);
		addSignature(signature, GadgetListBoxGetText(listbox, row, COLUMN_MAP), 0);
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, COLUMN_NUMPLAYERS), color);
		signature += (wchar_t)((intptr_t)GadgetListBoxGetItemData(listbox, row, 0) & 0xFFFF);
	}
	signature += (wchar_t)(selected + 1);
	for (const LobbyEntry &entry : lobbies->m_vecLobbies)
	{
		signature += (wchar_t)(entry.lobbyID & 0xFFFF);
		signature += (wchar_t)(entry.latency & 0xFFFF);
	}
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_lobbyGamesSignature)
		return;
	m_lobbyGamesSignature = hash;

	const EAnticheatKind localAnticheat = LocalAnticheatKind();
	const LobbyEntry *selectedLobby = nullptr;
	Rml::String selectedMap;
	Rml::String notice;
	m_lobbyGameRows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		Color nameColor = 0;
		Color playersColor = 0;
		const UnicodeString nameText = GadgetListBoxGetTextAndColor(listbox, &nameColor, row, COLUMN_NAME);
		UnicodeString trimmed = GadgetListBoxGetTextAndColor(listbox, &playersColor, row, COLUMN_NUMPLAYERS);
		trimmed.trim();
		const LobbyEntry *entry = trimmed.isEmpty() ? nullptr
			: findLobby(lobbies, ResolveGameListLobbyID((Int)(intptr_t)GadgetListBoxGetItemData(listbox, row, 0)));
		if (entry == nullptr)
		{
			notice = unicodeToUtf8(nameText);
			continue;
		}

		LobbyGameModel &game = m_lobbyGameRows.next();
		game.name = entry->name;	// UTF-8 already
		game.host = ownerName(*entry);
		game.map = unicodeToUtf8(GadgetListBoxGetText(listbox, row, COLUMN_MAP));
		game.players = unicodeToUtf8(trimmed);
		game.nameColor = gameRowColor(nameColor);
		game.playersColor = gameRowColor(playersColor);
		const EAnticheatKind kind = ParseAnticheatKind(entry->anticheat);
		if (kind == EAnticheatKind::Eac)
		{
			const char *shield = AnticheatKindImageName(kind, localAnticheat != EAnticheatKind::Eac);
			game.eacImage = shield != nullptr ? shield : "";
		}
		game.locked = entry->passworded;
		game.observers = entry->allow_observers;
		game.stats = entry->track_stats;
		game.pingBars = pingBars(entry->latency);
		game.pingClass = pingClass(game.pingBars);
		game.selected = row == selected;
		game.index = row;
		if (game.selected)
		{
			selectedLobby = entry;
			selectedMap = game.map;
		}
	}
	m_lobbyGameRows.endUpdate();
	m_model.lobbyGameCount = m_lobbyGameRows.liveCount();
	m_model.lobbyNotice = notice;
	if (m_modelHandle)
	{
		for (const char *variable : { "lobby_games", "lobby_game_count", "lobby_notice" })
			m_modelHandle.DirtyVariable(variable);
	}
	lobbyFillDetails(selectedLobby != nullptr ? selectedLobby->lobbyID : -1, selectedMap);
}

// GenOnlineLobbyGameDetails.cpp's panel for the selected game, with its members as the list's tooltip names them.
void RmlOnlineWelcomeScreen::lobbyFillDetails(int64_t lobbyID, const Rml::String &mapName)
{
	const LobbyEntry *lobby = findLobby(GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>(), lobbyID);
	m_model.lobbyDetails = lobby != nullptr;
	m_lobbyMemberRows.beginUpdate();
	if (lobby != nullptr)
	{
		m_model.lobbyDetailName = lobby->name;
		m_model.lobbyDetailHost = ownerName(*lobby);
		m_model.lobbyDetailPing = formatText("%d ms", lobby->latency);
		m_model.lobbyDetailPingClass = pingClass(pingBars(lobby->latency));
		m_model.lobbyDetailMap = mapName;
		const MapMetaData *md = lobbyMap(*lobby);
		m_model.lobbyDetailMapFile = md != nullptr ? Rml::String(md->m_fileName.str()) : Rml::String();
		m_model.lobbyDetailPlayers = formatText("%d / %d", lobby->current_players, lobby->max_players);
		m_model.lobbyDetailCash = formatText("$%u", (unsigned)lobby->starting_cash);
		m_model.lobbyDetailSuperweapons = lobby->limit_superweapons ? "Limited" : "Unlimited";
		m_model.lobbyDetailObservers = lobby->allow_observers ? "Allowed" : "Not allowed";
		m_model.lobbyDetailStats = lobby->track_stats ? "Recorded" : "Not recorded";
		const EAnticheatKind kind = ParseAnticheatKind(lobby->anticheat);
		m_model.lobbyDetailAnticheat = kind == EAnticheatKind::Eac ? unicodeToUtf8(AnticheatKindText(kind)) + " required" : Rml::String("Not required");
		// Ronin @feature 19/12/2026 DX9: GO's game card (LobbyUtils.cpp): camera height, 0 = GO's default; armies
		m_model.lobbyDetailCamera = formatText("%d", lobby->max_cam_height == 0 ? GENONLINE_DEFAULT_LOBBY_CAMERA_ZOOM : (int)lobby->max_cam_height);
		m_model.lobbyDetailArmies = lobby->vanilla_teams ? "Limited" : "Unlimited";

		for (const LobbyMemberEntry &member : lobby->members)
		{
			const char *aiKey = member.m_SlotState == SLOT_EASY_AI ? "GUI:EasyAI" : member.m_SlotState == SLOT_MED_AI ? "GUI:MediumAI"
				: member.m_SlotState == SLOT_BRUTAL_AI ? "GUI:HardAI" : nullptr;
			if (!member.IsHuman() && aiKey == nullptr)
				continue;
			LobbyMemberModel &row = m_lobbyMemberRows.next();
			row.human = member.IsHuman();
			row.name = row.human ? member.display_name : unicodeToUtf8(TheGameText->fetch(aiKey));
			row.host = row.human && member.user_id == lobby->owner;
		}
	}
	m_lobbyMemberRows.endUpdate();
	if (m_modelHandle)
	{
		for (const char *variable : { "lobby_details", "lobby_detail_name", "lobby_detail_host", "lobby_detail_ping",
			"lobby_detail_ping_class", "lobby_detail_map", "lobby_detail_map_file", "lobby_detail_players", "lobby_detail_cash",
			"lobby_detail_superweapons", "lobby_detail_observers", "lobby_detail_stats", "lobby_detail_anticheat", "lobby_detail_camera",
			"lobby_detail_armies", "lobby_members" })
			m_modelHandle.DirtyVariable(variable);
	}
}

// PopulateGameFilterComboBox()'s filters and PopulateLobbyFilterComboBox()'s rooms, by their place in GO's combo.
void RmlOnlineWelcomeScreen::lobbyReadCombo(GameWindow *combo, bool rooms)
{
	// Ronin @bugfix 02/12/2026 DX9: GO's 01/12 list hides and no longer fills its game-mode filter; the page follows it.
	if (!rooms)
	{
		const bool shown = combo != nullptr && !combo->winIsHidden();
		if (shown != m_model.lobbyFilterShown)
		{
			m_model.lobbyFilterShown = shown;
			if (m_modelHandle)
				m_modelHandle.DirtyVariable("lobby_filter_shown");
		}
	}
	GameWindow *listbox = combo != nullptr ? GadgetComboBoxGetListBox(combo) : nullptr;
	if (listbox == nullptr)
		return;
	const Int count = GadgetListBoxGetNumEntries(listbox);
	Int selected = -1;
	GadgetComboBoxGetSelectedPos(combo, &selected);
	std::wstring signature;
	for (Int row = 0; row < count; ++row)
		addSignature(signature, GadgetListBoxGetText(listbox, row, 0), 0);
	signature += (wchar_t)(selected + 1);
	const size_t hash = std::hash<std::wstring>()(signature);
	size_t &lastHash = rooms ? m_lobbyRoomsSignature : m_lobbyFiltersSignature;
	if (hash == lastHash)
		return;
	lastHash = hash;

	RmlGrowOnlyList<QmOptionModel> &rows = rooms ? m_lobbyRoomRows : m_lobbyFilterRows;
	Rml::Vector<QmOptionModel> &list = rooms ? m_model.lobbyRooms : m_model.lobbyFilters;
	rows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		QmOptionModel &option = rows.next();
		const UnicodeString text = GadgetListBoxGetText(listbox, row, 0);
		option.label = rooms ? roomLabel(text) : unicodeToUtf8(text);
		option.value = row;
	}
	rows.endUpdate();
	// An <option> takes no data-if beside its data-for: a row gone keeps its place, unnamed (as the Quick Match playlists).
	for (size_t i = (size_t)rows.liveCount(); i < list.size(); ++i)
		list[i].label.clear();
	(rooms ? m_model.lobbyRoom : m_model.lobbyFilter) = selected >= 0 ? selected : 0;
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable(rooms ? "lobby_rooms" : "lobby_filters");
		m_modelHandle.DirtyVariable(rooms ? "lobby_room" : "lobby_filter");
	}
}

// The room's chat as GO's list holds it; lines come at the end, or the list starts over (a room change).
void RmlOnlineWelcomeScreen::lobbyReadChat(GameWindow *listbox)
{
	if (listbox == nullptr)
		return;
	const Int count = GadgetListBoxGetNumEntries(listbox);
	std::wstring signature;
	signature += (wchar_t)(count & 0xFFFF);
	// Ronin @bugfix 18/12/2026 DX9: every line - GO replaces one in place (a translation, a deleted message).
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, 0), color);
	}
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_lobbyChatSignature)
		return;
	m_lobbyChatSignature = hash;

	m_lobbyChatRows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		const UnicodeString text = GadgetListBoxGetTextAndColor(listbox, &color, row, 0);
		LobbyLineModel &line = m_lobbyChatRows.next();
		line.text = unicodeToUtf8(text);
		line.rml = RmlGOChatLineRml(text);
		line.color = RmlChatColorHex(color);
		line.index = row;
	}
	m_lobbyChatRows.endUpdate();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("lobby_chat");
}

// RebuildLobbyPlayerList()'s rows: the rank icon, the name in GO's colour (admin, friend, blocked, self).
// Ronin @bugfix 02/12/2026 DX9: GO's 01/12 list puts a presence dot (a glyph in its colour) in column 1, the name in 2.
void RmlOnlineWelcomeScreen::lobbyReadPlayers(GameWindow *listbox)
{
	if (listbox == nullptr)
		return;
	const Int count = GadgetListBoxGetNumEntries(listbox);
	const bool dotColumn = GadgetListBoxGetNumColumns(listbox) > 2;
	const Int nameColumn = dotColumn ? 2 : 1;
	Int selected = -1;
	GadgetListBoxGetSelected(listbox, &selected);
	std::wstring signature;
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, nameColumn), color);
		if (dotColumn)
			addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, 1), color);
		const Rml::String rank = cellImageName(listbox, row, 0);
		signature += std::wstring(rank.begin(), rank.end());
		signature += GenOnlineLobbyRosterHeading(row).str();
	}
	signature += (wchar_t)(selected + 1);
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_lobbyPlayersSignature)
		return;
	m_lobbyPlayersSignature = hash;

	m_lobbyPlayerRows.beginUpdate();
	Int players = 0;
	for (Int row = 0; row < count; ++row)
	{
		Color color = 0;
		const UnicodeString name = GadgetListBoxGetTextAndColor(listbox, &color, row, nameColumn);
		LobbyPlayerModel &player = m_lobbyPlayerRows.next();
		// Ronin @feature 18/12/2026 DX9: GO's 06/12 roster groups: a heading row is blank in the list, its text drawn over it
		player.heading = unicodeToUtf8(GenOnlineLobbyRosterHeading(row));
		players += player.heading.empty() ? 1 : 0;
		player.name = RmlGOVisibleUtf8(name);	// Ronin @bugfix 02/12/2026 DX9: a badge's emoji selectors dropped
		player.rml = RmlGOChatRml(name);		// Ronin @bugfix 18/12/2026 DX9: GO's 06/12 rows are GenOnlineChatName() spans
		player.color = RmlChatColorHex(color);
		if (dotColumn)
		{
			Color dotColor = 0;
			if (!GadgetListBoxGetTextAndColor(listbox, &dotColor, row, 1).isEmpty())
			{
				char hex[8];
				_snprintf_s(hex, sizeof(hex), _TRUNCATE, "#%02X%02X%02X", (dotColor >> 16) & 0xFF, (dotColor >> 8) & 0xFF, dotColor & 0xFF);
				player.dot = hex;
			}
		}
		player.rank = cellImageName(listbox, row, 0);
		player.selected = row == selected;
		player.index = row;
	}
	m_lobbyPlayerRows.endUpdate();
	m_model.lobbyPlayerCount = players;	// the players, not the heading rows
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("lobby_players");
		m_modelHandle.DirtyVariable("lobby_player_count");
	}
}

//-------------------------------------------------------------------------------------------------
// A button's GBM_SELECTED to its owner, as GadgetPushButton sends it.
void RmlOnlineWelcomeScreen::lobbyPress(const char *buttonName)
{
	GameWindow *root = lobbyRoot();
	GameWindow *button = root != nullptr ? lobbyChild(root, buttonName) : nullptr;
	if (button == nullptr || m_model.lobbyBusy)
		return;
	TheWindowManager->winSendSystemMsg(button->winGetOwner(), GBM_SELECTED, (WindowMsgData)button, button->winGetWindowId());
}

// A left press selects GO's row; a right press is its GLM_RIGHT_CLICKED with the row and the pointer, and GO opens its menu there.
void RmlOnlineWelcomeScreen::lobbyListPress(const char *listboxName, int row, Rml::Event &ev)
{
	GameWindow *root = lobbyRoot();
	GameWindow *listbox = root != nullptr ? lobbyChild(root, listboxName) : nullptr;
	if (listbox == nullptr || m_model.lobbyBusy || row < 0 || row >= GadgetListBoxGetNumEntries(listbox))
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
	else if (button == 0 && strcmp(listboxName, kListboxChat) != 0)
	{
		GadgetListBoxSetSelected(listbox, row);
	}
}

// GO's Back takes the player to its welcome menu, which this page becomes again; show() then opens the tab asked for.
void RmlOnlineWelcomeScreen::lobbyExit(const char *tab)
{
	if (m_model.lobbyBusy)
		return;
	m_lobbyExitTab = tab;
	lobbyPress("WOLCustomLobby.wnd:ButtonBack");
}

// The line to GO's chat entry, then its GEM_EDIT_DONE: GO sends it (or runs its slash command) and empties the entry, unless its
// rate limit keeps the line, which comes back here.
void RmlOnlineWelcomeScreen::lobbySendLine(Rml::Event &ev)
{
	GameWindow *root = lobbyRoot();
	GameWindow *entry = root != nullptr ? lobbyChild(root, kChatEntry) : nullptr;
	Rml::String kept;
	if (entry != nullptr && !m_model.lobbyBusy && !m_model.lobbyChatText.empty())
	{
		GadgetTextEntrySetText(entry, utf8ToUnicode(m_model.lobbyChatText));
		TheWindowManager->winSendSystemMsg(entry->winGetOwner(), GEM_EDIT_DONE, (WindowMsgData)entry, 0);
		kept = unicodeToUtf8(GadgetTextEntryGetText(entry));
	}
	// Ronin @bugfix 01/01/2027 DX9: only a sent line: the clear repeats a frame later and took the kept one with it
	if (kept.empty())
		RmlClearChatInput(ev);
	m_model.lobbyChatText = kept;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("lobby_chat_text");
}

//-------------------------------------------------------------------------------------------------
void RmlOnlineWelcomeScreen::onLobbyRefresh(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	lobbyPress("WOLCustomLobby.wnd:ButtonRefresh");
}

// GO's host popup (GSOVERLAY_GAMEOPTIONS) is a 2003 window: it draws over this page and keeps the mouse and keys while up.
void RmlOnlineWelcomeScreen::onLobbyCreate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	lobbyPress("WOLCustomLobby.wnd:ButtonHost");
}

void RmlOnlineWelcomeScreen::onLobbyJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	lobbyPress("WOLCustomLobby.wnd:ButtonJoin");
}

// GadgetListBoxSetSelected() sends GO its GLM_SELECTED: Join and GO's details follow.
void RmlOnlineWelcomeScreen::onLobbyGamePress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	GameWindow *listbox = GetGameListBox();
	if (args.empty() || listbox == nullptr || m_model.lobbyBusy)
		return;
	const int row = args[0].Get<int>();
	if (row >= 0 && row < GadgetListBoxGetNumEntries(listbox))
		GadgetListBoxSetSelected(listbox, row);
}

// GO's GLM_DOUBLE_CLICKED: it selects the row and presses Join.
void RmlOnlineWelcomeScreen::onLobbyGameActivate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	GameWindow *listbox = GetGameListBox();
	if (args.empty() || listbox == nullptr || m_model.lobbyBusy)
		return;
	const int row = args[0].Get<int>();
	if (row >= 0 && row < GadgetListBoxGetNumEntries(listbox))
		TheWindowManager->winSendSystemMsg(listbox->winGetOwner(), GLM_DOUBLE_CLICKED, (WindowMsgData)listbox, row);
}

// GO's header cells: each press cycles ascending, descending, newest first (HandleSortButton()); this follows the same cycle.
void RmlOnlineWelcomeScreen::onLobbySort(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty() || m_model.lobbyBusy)
		return;
	const Rml::String column = args[0].Get<Rml::String>();
	const char *button = column == "map" ? "WOLCustomLobby.wnd:ButtonHeaderMap" : column == "players" ? "WOLCustomLobby.wnd:ButtonHeaderPlayers"
		: column == "ping" ? "WOLCustomLobby.wnd:ButtonHeaderPing" : nullptr;
	if (button == nullptr)
		return;
	lobbyPress(button);
	if (m_model.lobbySort != column)
	{
		m_model.lobbySort = column;
		m_model.lobbySortDesc = false;
	}
	else if (!m_model.lobbySortDesc)
		m_model.lobbySortDesc = true;
	else
	{
		m_model.lobbySort.clear();
		m_model.lobbySortDesc = false;
	}
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("lobby_sort");
		m_modelHandle.DirtyVariable("lobby_sort_desc");
	}
}

// GO's search field: each change filters the list again (its GEM_UPDATE_TEXT).
void RmlOnlineWelcomeScreen::onLobbySearchChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *root = lobbyRoot();
	GameWindow *search = root != nullptr ? lobbyChild(root, "WOLCustomLobby.wnd:TextEntrySearch") : nullptr;
	if (search == nullptr || m_model.lobbyBusy)
		return;
	const Rml::String text = ev.GetParameter<Rml::String>("value", m_model.lobbySearch);
	const UnicodeString wide = utf8ToUnicode(text);
	m_model.lobbySearch = text;
	if (GadgetTextEntryGetText(search).compare(wide) == 0)
		return;
	GadgetTextEntrySetText(search, wide);
	TheWindowManager->winSendSystemMsg(search->winGetOwner(), GEM_UPDATE_TEXT, (WindowMsgData)search, 0);
}

// The combos' own selection: GCM_SELECTED reaches GO's handler (a filter, or a room to join).
void RmlOnlineWelcomeScreen::onLobbyFilterChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *root = lobbyRoot();
	GameWindow *combo = root != nullptr ? lobbyChild(root, "WOLCustomLobby.wnd:ComboBoxLobbyFilter") : nullptr;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (combo == nullptr || value.empty() || m_model.lobbyBusy)
		return;
	const int position = atoi(value.c_str());
	Int current = -1;
	GadgetComboBoxGetSelectedPos(combo, &current);
	if (position != current)
		GadgetComboBoxSetSelectedPos(combo, position);
}

// Ronin @feature 19/12/2026 DX9: GO's Filters menu (GenOnlineLobbyFilterMenu.cpp). GO's list code hides the games that fail the
// saved filter (LobbyUtils.cpp lobbyPassesFilter), so a pick saves it and fills that list again; the menu stays open for more.
void RmlOnlineWelcomeScreen::lobbyShowFilter()
{
	const GenOnlineLobbyFilter &filter = GenOnlineServicesManager::Settings.Lobby_Filter();
	m_model.lobbyFilterMode = filter.mode;
	m_model.lobbyFilterToggles[0] = filter.openSlots;
	m_model.lobbyFilterToggles[1] = filter.hidePassworded;
	m_model.lobbyFilterToggles[2] = filter.anticheatOnly;
	m_model.lobbyFilterToggles[3] = filter.rankedOnly;
	m_model.lobbyFilterToggles[4] = filter.sameGame;
	m_model.lobbyFilterCount = filter.ActiveCount();
	m_model.lobbyFilterLabel = m_model.lobbyFilterCount > 0 ? "Filters (" + std::to_string(m_model.lobbyFilterCount) + ")" : "Filters";
	if (!m_modelHandle)
		return;
	m_modelHandle.DirtyVariable("lobby_filter_mode");
	for (const char *name : kFilterToggleNames)
		m_modelHandle.DirtyVariable(name);
	m_modelHandle.DirtyVariable("lobby_filter_count");
	m_modelHandle.DirtyVariable("lobby_filter_label");
}

// mode >= 0 picks a kind of game, toggle >= 0 flips that toggle, clear puts every filter back (GO's choose()).
void RmlOnlineWelcomeScreen::lobbySaveFilter(int mode, int toggle, bool clear)
{
	if (m_model.lobbyBusy)
		return;
	GenOnlineLobbyFilter filter = GenOnlineServicesManager::Settings.Lobby_Filter();
	if (clear)
		filter = GenOnlineLobbyFilter();
	else if (mode >= 0 && mode < GENONLINE_LOBBY_MODE_COUNT)
		filter.mode = mode;
	else if (toggle >= 0 && toggle < 5)
	{
		bool *const toggles[5] = { &filter.openSlots, &filter.hidePassworded, &filter.anticheatOnly, &filter.rankedOnly, &filter.sameGame };
		*toggles[toggle] = !*toggles[toggle];
	}
	GenOnlineServicesManager::Settings.Lobby_SetFilter(filter);	// saves only a change
	GenOnlineRefreshGameList(TRUE);
	lobbyShowFilter();
}

void RmlOnlineWelcomeScreen::onLobbyFilterMenu(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	m_model.lobbyFilterOpen = !m_model.lobbyFilterOpen && !m_model.lobbyBusy;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("lobby_filter_open");
}

void RmlOnlineWelcomeScreen::onLobbyFilterMode(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (!args.empty())
		lobbySaveFilter(args[0].Get<int>(), -1, false);
}

void RmlOnlineWelcomeScreen::onLobbyFilterToggle(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (!args.empty())
		lobbySaveFilter(-1, args[0].Get<int>(), false);
}

void RmlOnlineWelcomeScreen::onLobbyFilterClear(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_model.lobbyFilterCount > 0)
		lobbySaveFilter(-1, -1, true);
}

void RmlOnlineWelcomeScreen::onLobbyRoomChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *root = lobbyRoot();
	GameWindow *combo = root != nullptr ? lobbyChild(root, "WOLCustomLobby.wnd:ComboBoxGroupRooms") : nullptr;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (combo == nullptr || value.empty() || m_model.lobbyBusy)
		return;
	const int position = atoi(value.c_str());
	Int current = -1;
	GadgetComboBoxGetSelectedPos(combo, &current);
	if (position != current)
		GadgetComboBoxSetSelectedPos(combo, position);
}

// Enter in the entry (the change event's linebreak), as the Communicator's.
// Ronin @feature 01/01/2027 DX9: any other change of the text is typing, which GO's name completion follows
void RmlOnlineWelcomeScreen::onLobbyChatCommitted(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	const Rml::String text = ev.GetParameter<Rml::String>("value", m_model.lobbyChatText);
	if (!ev.GetParameter<bool>("linebreak", false))
	{
		GameWindow *root = lobbyRoot();
		RmlGOChatTyped(root != nullptr ? lobbyChild(root, kChatEntry) : nullptr, text);
		return;
	}
	m_model.lobbyChatText = text;
	lobbySendLine(ev);
}

// Ronin @feature 01/01/2027 DX9: Tab completes the name or command
void RmlOnlineWelcomeScreen::onLobbyChatKey(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *root = lobbyRoot();
	RmlGOChatKey(root != nullptr ? lobbyChild(root, kChatEntry) : nullptr, ev);
}

void RmlOnlineWelcomeScreen::onLobbySend(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	lobbySendLine(ev);
}

// A chat line's right press: GO's message menu (GenOnlineOpenMessageMenu()).
void RmlOnlineWelcomeScreen::onLobbyChatPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (!args.empty())
		lobbyListPress(kListboxChat, args[0].Get<int>(), ev);
}

// Ronin @feature 18/12/2026 DX9: GO's chatTooltip(): staff see a line's English text, or the text as written when it shows in English.
void RmlOnlineWelcomeScreen::onLobbyChatHover(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GameWindow *root = lobbyRoot();
	GameWindow *listbox = root != nullptr ? lobbyChild(root, kListboxChat) : nullptr;
	GenOnlineRoomsInterface *rooms = GenOnlineServicesManager::GetInterface<GenOnlineRoomsInterface>();
	const int row = args.empty() ? -1 : args[0].Get<int>();
	if (listbox == nullptr || rooms == nullptr || row < 0 || row >= GadgetListBoxGetNumEntries(listbox) || ev.GetCurrentElement() == nullptr)
		return;
	std::string messageID;
	int64_t authorID = 0;
	UnicodeString tip;
	if (rooms->FindChatMessage((uint32_t)reinterpret_cast<uintptr_t>(GadgetListBoxGetItemData(listbox, row, 0)), messageID, authorID))
		tip = ChatTranslationTooltipOfMessage(messageID);
	ev.GetCurrentElement()->SetAttribute("data-tooltip-text", unicodeToUtf8(tip));
}

// A player's right press: GO's player menus (buddy, non-buddy, own).
void RmlOnlineWelcomeScreen::onLobbyPlayerPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GenOnlineHidePlayerCard();	// Ronin @feature 04/12/2026 DX9: a menu may open where the card was
	if (!args.empty())
		lobbyListPress(kListboxPlayers, args[0].Get<int>(), ev);
}

// Ronin @feature 04/12/2026 DX9: a player row under the mouse: GO's hover card for that member (its list's tooltip).
void RmlOnlineWelcomeScreen::onLobbyPlayerHover(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GameWindow *root = lobbyRoot();
	GameWindow *listbox = root != nullptr ? lobbyChild(root, kListboxPlayers) : nullptr;
	GenOnlinePlayerCardInfo info;
	if (listbox == nullptr || args.empty() || !GenOnlineLobbyPlayerCardInfo(listbox, args[0].Get<int>(), info))
	{
		GenOnlineHidePlayerCard();
		return;
	}
	RmlGOPlayerCard::hoverRow(ev.GetCurrentElement(), info);
}
