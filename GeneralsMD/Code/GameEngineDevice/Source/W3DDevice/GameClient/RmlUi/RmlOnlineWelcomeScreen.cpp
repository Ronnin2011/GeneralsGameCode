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

// Ronin @feature 21/11/2026 DX9: Generals Online's welcome hub, read from its current backend: the MOTD, win rates and buddy
// count as GenOnlineWelcomeMenu.cpp reads them, the player card as GenOnlinePopulatePlayerInfoWindows() does.
#include "W3DDevice/GameClient/RmlUi/RmlOnlineWelcomeScreen.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (the engine's own headers have it).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/Provider/GenOnlineGameHooks.h"

#include "Common/AsciiString.h"
#include "Common/AudioEventRTS.h"
#include "Common/BattleHonors.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/GlobalData.h"
#include "Common/GameSpyMiscPreferences.h"
#include "Common/GOUIColors.h"
#include "Common/MultiplayerSettings.h"
#include "Common/PlayerTemplate.h"
#include "Common/QuickmatchPreferences.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/ChallengeGenerals.h"
#include "GameClient/Display.h"
#include "GameClient/GameText.h"
#include "GameClient/GenOnlineChatWrap.h"
#include "GameClient/GenOnlineFeedbackDialog.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/GenOnlineMotd.h"
#include "GameClient/GenOnlineMotdImages.h"
#include "GameClient/Image.h"
#include "GameClient/MapUtil.h"
#include "GameClient/MessageBox.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameClient/Shell.h"
#include "GameClient/ShellHooks.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/FirewallHelper.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "GameNetwork/GameSpy/PeerDefs.h"
#include "GameNetwork/NAT.h"
#include "GameNetwork/RankPointValue.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOPersona.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOPlayerCard.h"
#include "W3DDevice/GameClient/RmlUi/RmlTransitionSounds.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>

#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

namespace
{
	Rml::String colorHex(Color color)
	{
		char hex[8];
		_snprintf_s(hex, sizeof(hex), _TRUNCATE, "#%02X%02X%02X", (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
		return Rml::String(hex);
	}

	Rml::String numberText(const char *format, Int a, Int b = 0, Int c = 0)
	{
		char text[64];
		_snprintf_s(text, sizeof(text), _TRUNCATE, format, a, b, c);
		return Rml::String(text);
	}

	// The image each PercentXxx checkbox of the .wnd draws (its silver medallion), in the global stats' index order.
	const char *const kFactionStatIcons[] =
	{
		"USAGeneral_slvr", "ChinaGeneral_slvr", "GLAGeneral_slvr",
		"SuperWGeneral_slvr", "LaserGeneral_slvr", "AirGeneral_slvr",
		"TankGeneral_slvr", "InfantryGeneral_slvr", "NukeGeneral_slvr",
		"ToxinGeneral_slvr", "DemoGeneral_slvr", "StealthGeneral_slvr",
	};
	const int kFactionStatIconCount = (int)(sizeof(kFactionStatIcons) / sizeof(kFactionStatIcons[0]));

	// Ronin @feature 22/11/2026 DX9: the card's army rows, a side then its three generals, as GO's .wnd orders its checkboxes.
	const int kFactionDisplayOrder[] = { 0, 3, 4, 5, 1, 6, 7, 8, 2, 9, 10, 11 };

	// The army's own name, as the .wnd's checkbox tooltip names it ("SIDE:America" for the stats' "USA").
	UnicodeString factionName(int serviceIndex)
	{
		std::unordered_map<int, std::string>::const_iterator side = g_mapServiceIndexToPlayerTemplateString.find(serviceIndex);
		if (side == g_mapServiceIndexToPlayerTemplateString.end())
			return UnicodeString();
		AsciiString key;
		key.format("SIDE:%s", side->second == "USA" ? "America" : side->second.c_str());
		return TheGameText->fetch(key);
	}

	// A server section line, "========= Useful Links =========": its title, or false.
	bool sectionTitle(const std::string &line, std::string &title)
	{
		if (line.size() < 3 || line.front() != '=' || line.back() != '=')
			return false;
		const size_t begin = line.find_first_not_of("= ");
		const size_t end = line.find_last_not_of("= ");
		if (begin == std::string::npos || end < begin)
			return false;
		title = line.substr(begin, end - begin + 1);
		return true;
	}

	struct MotdLine
	{
		Rml::String rml;
		Rml::String colorHex;
		bool section = false;
		int length = 0;				// its plain text's characters
		const char *align = "left";
		Rml::String link;
		Rml::String image;			// a mapped image name, empty for text
		Rml::String imageWidth = "0dp";
		Rml::String imageHeight = "0dp";
	};

	// Ronin @feature 01/01/2027 DX9: a MOTD line's RML, GO's violet link colour marked for the page's own (.go-span[url]).
	Rml::String motdRml(const UnicodeString &text)
	{
		Rml::String rml = RmlGOChatRml(text);
		const Rml::String goColor = " style=\"color: " + colorHex(GOUIColor(GOUICOLOR_TOOLTIP_BORDER, GameMakeColor(98, 109, 250, 255))) + ";\"";
		for (size_t at = rml.find(goColor); at != Rml::String::npos; at = rml.find(goColor, at))
			rml.replace(at, goColor.size(), " url=\"1\"");
		return rml;
	}

	// Rough rows a line takes in a column, to balance the two.
	int motdWeight(const std::vector<MotdLine> &lines)
	{
		int rows = 0;
		for (size_t i = 0; i < lines.size(); ++i)
			rows += !lines[i].image.empty() ? 8 : lines[i].section ? 2 : 1 + lines[i].length / 60;
		return rows;
	}

	// Ronin @feature 02/12/2026 DX9: a MOTD image at its own size, never up, within 480 by 320 (GO's fits its list's width).
	void motdImageSize(int width, int height, Rml::String &widthStyle, Rml::String &heightStyle)
	{
		float scale = 1.0f;
		if (width > 480)
			scale = 480.0f / (float)width;
		if ((float)height * scale > 320.0f)
			scale = 320.0f / (float)height;
		char text[32];
		_snprintf_s(text, sizeof(text), _TRUNCATE, "%ddp", (int)((float)width * scale + 0.5f));
		widthStyle = text;
		_snprintf_s(text, sizeof(text), _TRUNCATE, "%ddp", (int)((float)height * scale + 0.5f));
		heightStyle = text;
	}

	// Ronin @feature 22/11/2026 DX9: GenOnlineQuickMatchMenu.cpp's constants and colours.
	const int kQmLobbyTimeoutMs = 10000;
	const int kQmDefaultCountdownMs = 5000;

	Color qmNoticeColor() { return GOUIColor(GOUICOLOR_NOTICE, GameMakeColor(255, 194, 25, 255)); }

	// A playlist's own index past the cached list comes back with PlaylistID still at its default.
	bool qmValidPlaylist(const PlaylistEntry &playlist)
	{
		return playlist.PlaylistID != (uint16_t)-1;
	}
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 21/11/2026 DX9: the header pill's Generals Online state (RmlHqStatus.h).
bool RmlOnlineLoggedIn()
{
	GenOnlineAuthInterface *auth = GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	return auth != nullptr && auth->IsLoggedIn();
}

Rml::String RmlOnlineDisplayName()
{
	GenOnlineAuthInterface *auth = GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	return auth != nullptr ? unicodeToUtf8(UnicodeString(auth->GetDisplayNameW().c_str())) : Rml::String();
}

// Ronin @bugfix 02/12/2026 DX9: GO's 01/12 service sends the count in its global stats (requestFactionStats() keeps it).
static Int s_playersOnline = -1;

// The global stats' count; an older service's MOTD line "There are currently 1668 player(s) online."; 0 without either.
Int RmlOnlinePlayersOnline()
{
	if (s_playersOnline > 0)
		return s_playersOnline;
	GenOnlineServicesManager *services = GenOnlineServicesManager::GetInstance();
	if (services == nullptr)
		return 0;
	const std::string &motd = services->GetMOTD();
	const size_t tag = motd.find("player(s) online");
	if (tag == std::string::npos)
		return 0;
	size_t end = tag;
	while (end > 0 && motd[end - 1] == ' ')
		--end;
	size_t begin = end;
	while (begin > 0 && motd[begin - 1] >= '0' && motd[begin - 1] <= '9')
		--begin;
	return begin == end ? 0 : atoi(motd.substr(begin, end - begin).c_str());
}

//-------------------------------------------------------------------------------------------------
RmlOnlineWelcomeScreen &RmlOnlineWelcomeScreen::instance()
{
	static RmlOnlineWelcomeScreen s_screen;
	return s_screen;
}

void RmlOnlineWelcomeScreen::load(Rml::Context *context)
{
	if (m_document)
		return; // already loaded

	m_context = context;

	Rml::DataModelConstructor constructor = context->CreateDataModel("onlinewelcome");
	if (constructor)
	{
		m_hq.bind(constructor);
		Rml::StructHandle<MotdLineModel> motdHandle = constructor.RegisterStruct<MotdLineModel>();
		if (motdHandle)
		{
			motdHandle.RegisterMember("text", &MotdLineModel::text);
			motdHandle.RegisterMember("rml", &MotdLineModel::rml);
			motdHandle.RegisterMember("image", &MotdLineModel::image);
			motdHandle.RegisterMember("image_width", &MotdLineModel::imageWidth);
			motdHandle.RegisterMember("image_height", &MotdLineModel::imageHeight);
			motdHandle.RegisterMember("color_hex", &MotdLineModel::colorHex);
			motdHandle.RegisterMember("align", &MotdLineModel::align);
			motdHandle.RegisterMember("link", &MotdLineModel::link);
			motdHandle.RegisterMember("is_heading", &MotdLineModel::isHeading);
			motdHandle.RegisterMember("is_section", &MotdLineModel::isSection);
			motdHandle.RegisterMember("used", &MotdLineModel::used);
		}
		constructor.RegisterArray<Rml::Vector<MotdLineModel>>();

		Rml::StructHandle<FactionStatModel> factionHandle = constructor.RegisterStruct<FactionStatModel>();
		if (factionHandle)
		{
			factionHandle.RegisterMember("icon", &FactionStatModel::icon);
			factionHandle.RegisterMember("tooltip_text", &FactionStatModel::tooltipText);
			factionHandle.RegisterMember("percent_text", &FactionStatModel::percentText);
			factionHandle.RegisterMember("used", &FactionStatModel::used);
		}
		constructor.RegisterArray<Rml::Vector<FactionStatModel>>();

		Rml::StructHandle<QmOptionModel> optionHandle = constructor.RegisterStruct<QmOptionModel>();
		if (optionHandle)
		{
			optionHandle.RegisterMember("label", &QmOptionModel::label);
			optionHandle.RegisterMember("color_hex", &QmOptionModel::colorHex);
			optionHandle.RegisterMember("value", &QmOptionModel::value);
			optionHandle.RegisterMember("used", &QmOptionModel::used);
		}
		constructor.RegisterArray<Rml::Vector<QmOptionModel>>();

		Rml::StructHandle<QmMapModel> mapHandle = constructor.RegisterStruct<QmMapModel>();
		if (mapHandle)
		{
			mapHandle.RegisterMember("file", &QmMapModel::file);
			mapHandle.RegisterMember("name", &QmMapModel::name);
			mapHandle.RegisterMember("players", &QmMapModel::players);
			mapHandle.RegisterMember("selected", &QmMapModel::selected);
			mapHandle.RegisterMember("index", &QmMapModel::index);
			mapHandle.RegisterMember("used", &QmMapModel::used);
		}
		constructor.RegisterArray<Rml::Vector<QmMapModel>>();

		Rml::StructHandle<QmLogLineModel> logHandle = constructor.RegisterStruct<QmLogLineModel>();
		if (logHandle)
		{
			logHandle.RegisterMember("text", &QmLogLineModel::text);
			logHandle.RegisterMember("color_hex", &QmLogLineModel::colorHex);
			logHandle.RegisterMember("used", &QmLogLineModel::used);
		}
		constructor.RegisterArray<Rml::Vector<QmLogLineModel>>();

		Rml::StructHandle<HonorModel> honorHandle = constructor.RegisterStruct<HonorModel>();
		if (honorHandle)
		{
			honorHandle.RegisterMember("image", &HonorModel::image);
			honorHandle.RegisterMember("title", &HonorModel::title);
			honorHandle.RegisterMember("text", &HonorModel::text);
			honorHandle.RegisterMember("gained", &HonorModel::gained);
			honorHandle.RegisterMember("used", &HonorModel::used);
		}
		constructor.RegisterArray<Rml::Vector<HonorModel>>();
		constructor.Bind("honors", &m_model.honors);
		constructor.Bind("honors_text", &m_model.honorsText);

		constructor.Bind("tab", &m_model.tab);
		constructor.Bind("qm_playlists", &m_model.qmPlaylists);
		constructor.Bind("qm_playlist", &m_model.qmPlaylist);
		constructor.Bind("qm_sides", &m_model.qmSides);
		constructor.Bind("qm_side", &m_model.qmSide);
		constructor.Bind("qm_army_enabled", &m_model.qmArmyEnabled);
		constructor.Bind("qm_colors", &m_model.qmColors);
		constructor.Bind("qm_color", &m_model.qmColor);
		constructor.Bind("qm_disconnects", &m_model.qmDisconnects);
		constructor.Bind("qm_max_disconnects", &m_model.qmMaxDisconnects);
		constructor.Bind("qm_maps", &m_model.qmMaps);
		constructor.Bind("qm_maps_text", &m_model.qmMapsText);
		constructor.Bind("qm_queue_label", &m_model.qmQueueLabel);
		constructor.Bind("qm_queue_text", &m_model.qmQueueText);
		constructor.Bind("qm_log", &m_model.qmLog);
		constructor.Bind("qm_searching", &m_model.qmSearching);
		constructor.Bind("qm_start_enabled", &m_model.qmStartEnabled);
		constructor.Bind("qm_stop_enabled", &m_model.qmStopEnabled);
		constructor.Bind("qm_widen_enabled", &m_model.qmWidenEnabled);
		constructor.Bind("qm_setup_enabled", &m_model.qmSetupEnabled);
		constructor.Bind("qm_locked", &m_model.qmLocked);
		constructor.Bind("monthly_elo_text", &m_model.monthlyEloText);

		constructor.Bind("buddies_count", &m_model.buddiesCount);
		constructor.Bind("motd_intro", &m_model.motdIntro);
		constructor.Bind("motd_left", &m_model.motdLeft);
		constructor.Bind("motd_right", &m_model.motdRight);
		constructor.Bind("faction_stats", &m_model.factionStats);
		constructor.Bind("count_online", &m_model.countOnline);	// Ronin @feature 20/12/2026 DX9: GO's counts row
		constructor.Bind("count_lobbies", &m_model.countLobbies);
		constructor.Bind("count_in_match", &m_model.countInMatch);
		constructor.Bind("count_matches_today", &m_model.countMatchesToday);

		constructor.Bind("rank_at_max", &m_model.rankAtMax);
		constructor.Bind("rank_progress_width_style", &m_model.rankProgressWidthStyle);
		constructor.Bind("rank_image_name", &m_model.rankImageName);
		constructor.Bind("show_faction_image", &m_model.showFactionImage);
		constructor.Bind("faction_image_name", &m_model.factionImageName);
		constructor.Bind("rank_text", &m_model.rankText);
		constructor.Bind("next_rank_text", &m_model.nextRankText);
		constructor.Bind("has_stats", &m_model.hasStats);
		constructor.Bind("name_editing", &m_model.nameEditing);
		constructor.Bind("name_edit_text", &m_model.nameEditText);
		constructor.Bind("name_error", &m_model.nameError);
		constructor.BindEventCallback("name_edit", &RmlOnlineWelcomeScreen::onNameEdit, this);
		constructor.BindEventCallback("name_committed", &RmlOnlineWelcomeScreen::onNameCommitted, this);
		constructor.Bind("games_text", &m_model.gamesText);
		constructor.Bind("quick_match_text", &m_model.quickMatchText);
		constructor.Bind("elo_text", &m_model.eloText);
		constructor.Bind("wins_text", &m_model.winsText);
		constructor.Bind("losses_text", &m_model.lossesText);
		constructor.Bind("win_percent_text", &m_model.winPercentText);
		constructor.Bind("best_streak_text", &m_model.bestStreakText);
		constructor.Bind("streak_label_text", &m_model.streakLabelText);
		constructor.Bind("streak_value_text", &m_model.streakValueText);

		constructor.BindEventCallback("back", &RmlOnlineWelcomeScreen::onBackPressed, this);
		constructor.BindEventCallback("home", &RmlOnlineWelcomeScreen::onHome, this);
		constructor.BindEventCallback("motd_link", &RmlOnlineWelcomeScreen::onMotdLink, this);
		constructor.BindEventCallback("quick_match", &RmlOnlineWelcomeScreen::onQuickMatch, this);
		constructor.BindEventCallback("my_info", &RmlOnlineWelcomeScreen::onMyInfo, this);
		constructor.BindEventCallback("custom_match", &RmlOnlineWelcomeScreen::onCustomMatch, this);
		constructor.BindEventCallback("buddies", &RmlOnlineWelcomeScreen::onBuddies, this);
		constructor.Bind("show_feedback", &m_model.showFeedback);	// Ronin @feature 17/12/2026 DX9: GO's feedback screen
		constructor.Bind("feedback_label", &m_model.feedbackLabel);
		constructor.BindEventCallback("feedback", &RmlOnlineWelcomeScreen::onFeedback, this);
		constructor.BindEventCallback("log_out", &RmlOnlineWelcomeScreen::onLogOut, this);
		constructor.BindEventCallback("qm_start", &RmlOnlineWelcomeScreen::onQmStart, this);
		constructor.BindEventCallback("qm_stop", &RmlOnlineWelcomeScreen::onQmStop, this);
		constructor.BindEventCallback("qm_widen", &RmlOnlineWelcomeScreen::onQmWiden, this);
		constructor.BindEventCallback("qm_playlist_changed", &RmlOnlineWelcomeScreen::onQmPlaylistChanged, this);
		constructor.BindEventCallback("qm_side_changed", &RmlOnlineWelcomeScreen::onQmSideChanged, this);
		constructor.BindEventCallback("qm_map_toggle", &RmlOnlineWelcomeScreen::onQmMapToggle, this);
		constructor.BindEventCallback("qm_map_hover", &RmlOnlineWelcomeScreen::onQmMapHover, this);
		constructor.BindEventCallback("qm_all_maps", &RmlOnlineWelcomeScreen::onQmAllMaps, this);
		constructor.BindEventCallback("qm_no_maps", &RmlOnlineWelcomeScreen::onQmNoMaps, this);
		lobbyBind(constructor);	// Ronin @feature 29/11/2026 DX9: the Custom Match tab

		m_modelHandle = constructor.GetModelHandle();
	}

	m_document = TheRmlUiManager->loadScreen("Data/UI/OnlineWelcome.rml");
}

//-------------------------------------------------------------------------------------------------
// GenOnlineWelcomeMenuInit(): the MOTD, the armies, the buddy count; the two stats requests reply later. The greeting's name is
// the header status's player_name.
void RmlOnlineWelcomeScreen::show()
{
	if (!m_document)
		return;

	++m_opening;
	m_raiseBoxes = true;

	m_motdRevision = -1;	// each opening asks for the MOTD's images again, as GO's Init does
	fillMotd();
	fillFactionStats();
	m_model.hasStats = false;
	m_model.rankAtMax = false;
	m_model.rankProgressWidthStyle = "0%";
	m_model.rankImageName.clear();
	m_model.showFactionImage = false;
	m_model.rankText.clear();
	m_model.nextRankText.clear();

	// The buddy count comes to one menu at a time: each GenOnline menu takes it over as it opens.
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	setBuddiesCount(social != nullptr ? social->GetNumTotalNotifications() : 0);
	if (social != nullptr)
	{
		const unsigned opening = m_opening;
		social->RegisterForCallback_OnNumberGlobalNotificationsChanged([opening](int numNotifications)
			{
				RmlOnlineWelcomeScreen &screen = instance();
				if (screen.m_opening == opening)
					screen.setBuddiesCount(numNotifications);
			});
	}

	// Ronin @feature 22/11/2026 DX9: Quick Match, GenOnlineQuickMatchMenuInit()'s part. The tab stays as left (a match brings its
	// player back to it); hide() ended any search unless the screen closed for the match, so the panel starts over here.
	qmRegisterCallbacks();
	if (TheGenOnlineGame == nullptr || !TheGenOnlineGame->isGameInProgress())
		qmReset();
	m_qmQueue = -1;	// Ronin @feature 18/12/2026 DX9: the queue count asks again, as GO's Init resets it
	m_qmQueueNextPoll = 0;
	m_model.qmQueueText.clear();

	// Ronin @feature 29/11/2026 DX9: back from GO's lobby menu: the tab its way out asked for, Home when none did.
	if (m_lobbyMode || m_model.tab == "custom")
		m_model.tab = m_lobbyExitTab.empty() ? Rml::String("home") : m_lobbyExitTab;
	m_lobbyMode = false;
	m_lobbyExitTab.clear();
	m_model.lobbyDetails = false;

	if (m_modelHandle)
		m_modelHandle.DirtyAllVariables();

	m_hq.refresh(m_modelHandle, true);
	m_document->Show();
	TheShell->showShellMap(TRUE);

	// GenOnlineWelcomeMenuInit()'s entrance group, and GenOnlineWelcomeMenuShutdown()'s reverse in hide().
	TransitionSounds::play("WOLWelcomeMenuFade");

	requestFactionStats();
	requestPlayerCard();
}

void RmlOnlineWelcomeScreen::hide()
{
	++m_opening;	// replies still on their way are dropped
	RmlGOPlayerCard::endMap();	// Ronin @feature 18/12/2026 DX9: GO's Shutdown hides its map card too
	if (m_document && m_document->IsVisible())
		TransitionSounds::play("WOLWelcomeMenuFade", TRUE);
	if (m_document)
		m_document->Hide();

	// GenOnlineQuickMatchMenuShutdown(): a search ends with the screen, unless the screen closes for the match itself.
	if (qmBusy() && (TheGenOnlineGame == nullptr || !TheGenOnlineGame->isGameInProgress()))
		qmCancelSearch();
	qmDeregisterCallbacks();
	if (!TheGameEngine->getQuitting())
		qmSavePrefs();

	// GenOnlineWelcomeMenuShutdown()
	delete TheFirewallHelper;
	TheFirewallHelper = nullptr;
	RaiseGSMessageBox();
}

bool RmlOnlineWelcomeScreen::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// The way back: while a search runs it asks first; while a match is being set up there is no way out (the .wnd disables Back).
void RmlOnlineWelcomeScreen::onBack()
{
	// Ronin @feature 02/12/2026 DX9: Escape in the name field closes the field, not the hub.
	if (m_model.nameEditing)
	{
		closeNameEdit();
		return;
	}
	if (m_model.lobbyFilterOpen)	// Ronin @feature 19/12/2026 DX9: Escape closes GO's Filters menu first, as its popup
	{
		m_model.lobbyFilterOpen = false;
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("lobby_filter_open");
		return;
	}
	// Ronin @feature 29/11/2026 DX9: from Custom Match, GO's own way out of its lobby menu: the silent teardown its update takes.
	if (m_lobbyMode)
	{
		GenOnlineServicesManager *services = GenOnlineServicesManager::GetInstance();
		if (services != nullptr && !m_model.lobbyBusy)
			services->SetPendingFullTeardown(EGOTearDownReason::USER_REQUESTED_SILENT);
		return;
	}
	if (m_qmState == QM_MATCH_FOUND)
		return;
	if (qmBusy())
	{
		MessageBoxYesNo(TheGameText->fetch("GUI:QuickMatch"), UnicodeString(L"Cancel the search and return to the main menu?"),
			&RmlOnlineWelcomeScreen::qmConfirmedToMainMenu, nullptr);
		return;
	}
	leaveToMainMenu();
}

// ButtonBack: a silent teardown, and the pop. The .wnd's update ended the teardown during its fade; this screen is closed by then.
void RmlOnlineWelcomeScreen::leaveToMainMenu()
{
	m_model.tab = "home";
	GenOnlineServicesManager *services = GenOnlineServicesManager::GetInstance();
	if (services != nullptr)
	{
		services->SetPendingFullTeardown(EGOTearDownReason::USER_REQUESTED_SILENT);
		services->ConsumePendingFullTeardown();
	}
	TheShell->pop();
	if (services != nullptr)
		TearDownGenOnline();
}

// GenOnlineWelcomeMenuUpdate(), and GenOnlineQuickMatchMenuUpdate()'s countdown and match-setup timeout.
void RmlOnlineWelcomeScreen::update()
{
	m_hq.refresh(m_modelHandle);

	if (m_raiseBoxes)
	{
		RaiseGSMessageBox();
		m_raiseBoxes = false;
	}

	GenOnlineServicesManager *services = GenOnlineServicesManager::GetInstance();
	if (services != nullptr && services->IsPendingFullTeardown())
	{
		services->ConsumePendingFullTeardown();
		TheShell->pop();
		TearDownGenOnline();
		return;
	}

	// Ronin @feature 02/12/2026 DX9: a new MOTD (GO's hub follows its revision), or one of its images that came in.
	if (m_motdDirty || (services != nullptr && services->GetMOTDRevision() != m_motdRevision))
		fillMotd();

	// Ronin @feature 02/12/2026 DX9: the name field its data-if made last update: focused, its text selected for retyping.
	if (m_nameFocusPending && m_document != nullptr)
	{
		if (Rml::ElementFormControlInput *field = rmlui_dynamic_cast<Rml::ElementFormControlInput *>(m_document->QuerySelector("input.wc-name-input")))
		{
			field->Focus();
			field->Select();
			m_nameFocusPending = false;
		}
	}

	if (TheGameLogic->isInShellGame() && TheGameLogic->getFrame() == 1)
		SignalUIInteraction(SHELL_SCRIPT_HOOK_GENERALS_ONLINE_ENTERED_FROM_GAME);

	GenOnlineHandleBuddyResponses();

	// Ronin @feature 17/12/2026 DX9: GenOnlineUpdateMenuFeedbackButton()'s show/hide, checked each update as GO's
	const bool showFeedback = GenOnlineFeedbackAvailable() == TRUE;
	if (showFeedback != m_model.showFeedback)
	{
		m_model.showFeedback = showFeedback;
		m_model.feedbackLabel = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOFeedbackEscMenu", L"Send feedback"));
		if (m_modelHandle)
		{
			m_modelHandle.DirtyVariable("show_feedback");
			m_modelHandle.DirtyVariable("feedback_label");
		}
	}

	if (m_model.tab == "qm")
		qmPollQueue();

	if (m_qmCountdownLastSecond > 0)
	{
		const int elapsedMs = (int)(::GetTickCount() - m_qmTimeoutStart);
		const int remainingMs = m_qmCountdownMs - elapsedMs;
		const int secondsRemaining = remainingMs > 0 ? (remainingMs + 999) / 1000 : 0;
		if (secondsRemaining > 0 && secondsRemaining < m_qmCountdownLastSecond)
		{
			UnicodeString message;
			message.format(TheGameText->fetch(secondsRemaining == 1 ? "LAN:GameStartTimerSingular" : "LAN:GameStartTimerPlural"),
				secondsRemaining);
			qmLog(unicodeToUtf8(message), GOUIColor(GOUICOLOR_MUTED, GameMakeColor(192, 192, 192, 255)));
			m_qmCountdownLastSecond = secondsRemaining;
		}
	}

	// Leave time for the server's START_GAME event to arrive.
	const int timeoutMs = m_qmTimeoutMs < kQmLobbyTimeoutMs ? kQmLobbyTimeoutMs : m_qmTimeoutMs;
	if (m_qmTimeoutStart != 0 && (int)(::GetTickCount() - m_qmTimeoutStart) >= timeoutMs)
	{
		m_qmTimeoutStart = 0;
		qmSetState(QM_SEARCHING);
		qmLog("Match setup timed out. You may cancel or continue waiting.", qmNoticeColor());
	}

	// The log holds its newest line in view (two frames: the new row is laid out on the first).
	if (m_qmScrollFrames > 0 && m_document)
	{
		--m_qmScrollFrames;
		if (Rml::Element *log = m_document->GetElementById("qm_log"))
			log->SetScrollTop(log->GetScrollHeight());
	}
}

//-------------------------------------------------------------------------------------------------
// updateNumPlayersOnline()'s listbox: the heading lines, then the MOTD. Ronin @feature 22/11/2026 DX9: lines before the first
// "=====" section open the panel; the sections go to the shorter of two columns.
void RmlOnlineWelcomeScreen::fillMotd()
{
	m_motdDirty = false;	// before the image requests: one answered from the cache at once marks it again
	m_motdIntroRows.beginUpdate();

	// The shipped heading still has its "%d players"; the .wnd formats it with no argument, this with the MOTD's count.
	const Color headingColor = GameSpyColor[GSCOLOR_MOTD_HEADING];
	UnicodeString heading, line;
	heading.format(TheGameText->fetch("MOTD:NumPlayersHeading"), RmlOnlinePlayersOnline());
	while (heading.nextToken(&line, L"\n"))
	{
		if (!line.isEmpty() && line.getCharAt(line.getLength() - 1) == '\r')
			line.removeLastChar();
		line.trim();
		if (line.isEmpty())
			continue;
		MotdLineModel &row = m_motdIntroRows.next();
		row.text = unicodeToUtf8(line);
		row.rml = RmlGOChatRml(line);
		row.colorHex = colorHex(headingColor);
		row.isHeading = true;
	}

	// Ronin @feature 02/12/2026 DX9: GO's 01/12 markup as its hub reads it (GenOnlineMotdRows: colours, [b], [link], "# Heading",
	// the retail "\\aarrggbb" prefix, [img=id]); an image row shows GO's cached image once GO has it.
	std::vector<GenOnlineMotdRow> rows;
	GenOnlineServicesManager *services = GenOnlineServicesManager::GetInstance();
	GenOnlineMotdRows(services == nullptr ? AsciiString() : AsciiString(services->GetMOTD().c_str()), GameSpyColor[GSCOLOR_MOTD], rows);

	const auto fillRow = [](MotdLineModel &row, const MotdLine &line)
	{
		row.rml = line.rml;
		row.colorHex = line.colorHex;
		row.align = line.align;
		row.link = line.link;
		row.isSection = line.section;
		row.image = line.image;
		row.imageWidth = line.imageWidth;
		row.imageHeight = line.imageHeight;
	};

	std::vector<std::string> imageIds;
	std::vector<std::vector<MotdLine> > sections;
	for (const GenOnlineMotdRow &motdRow : rows)
	{
		MotdLine line;
		// Ronin @feature 01/01/2027 DX9: GO's side (text left, an image centred, unless its line names one) and web address.
		line.align = motdRow.align < 0 ? "left" : motdRow.align > 0 ? "right" : "center";
		line.link = motdRow.linkUrl.str();
		if (!motdRow.imageId.isEmpty())
		{
			imageIds.push_back(motdRow.imageId.str());
			const std::map<std::string, MotdImage>::const_iterator image = m_motdImages.find(motdRow.imageId.str());
			if (image == m_motdImages.end())
				continue;	// its row comes when GO has the image
			line.image = image->second.name;
			motdImageSize(image->second.width, image->second.height, line.imageWidth, line.imageHeight);
		}
		else
		{
			UnicodeString plain = GenOnlineStripSpans(motdRow.text);
			plain.trim();
			if (plain.isEmpty())
				continue;
			line.rml = motdRml(motdRow.text);
			line.colorHex = colorHex(motdRow.color);
			line.length = plain.getLength();
			std::string title;
			if (sectionTitle(unicodeToUtf8(plain), title))
			{
				line.section = true;
				line.rml.clear();
				RmlGOAppendEscaped(line.rml, std::wstring(utf8ToUnicode(title).str()));
				sections.push_back(std::vector<MotdLine>());
				sections.back().push_back(line);
				continue;
			}
		}
		if (sections.empty())
			fillRow(m_motdIntroRows.next(), line);
		else
			sections.back().push_back(line);
	}
	m_motdIntroRows.endUpdate();

	// Each section to the column with fewer rows so far, in the server's order.
	m_motdLeftRows.beginUpdate();
	m_motdRightRows.beginUpdate();
	int leftRows = 0;
	int rightRows = 0;
	for (size_t s = 0; s < sections.size(); ++s)
	{
		const bool left = leftRows <= rightRows;
		RmlGrowOnlyList<MotdLineModel> &column = left ? m_motdLeftRows : m_motdRightRows;
		(left ? leftRows : rightRows) += motdWeight(sections[s]);
		for (size_t l = 0; l < sections[s].size(); ++l)
			fillRow(column.next(), sections[s][l]);
	}
	m_motdLeftRows.endUpdate();
	m_motdRightRows.endUpdate();
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("motd_intro");
		m_modelHandle.DirtyVariable("motd_left");
		m_modelHandle.DirtyVariable("motd_right");
	}

	// GO's hub asks for the images once per MOTD: its Prune drops every request in flight and the cached files no MOTD names.
	const int revision = services != nullptr ? services->GetMOTDRevision() : -1;
	if (revision == m_motdRevision)
		return;
	m_motdRevision = revision;
	GenOnlineMotdImages::Prune(imageIds);
	for (const std::string &id : imageIds)
	{
		if (m_motdImages.find(id) != m_motdImages.end())
			continue;
		GenOnlineMotdImages::Request(id, [id](const Image *image, int width, int height)
			{
				if (image == nullptr)
					return;
				RmlOnlineWelcomeScreen &screen = instance();
				MotdImage &entry = screen.m_motdImages[id];
				entry.name = image->getName().str();
				entry.width = width;
				entry.height = height;
				screen.m_motdDirty = true;
			});
	}
}

// Ronin @feature 01/01/2027 DX9: GO's click on a MOTD row: its web address in the browser, once for a double click.
void RmlOnlineWelcomeScreen::onMotdLink(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const Rml::String url = args.empty() ? Rml::String() : args[0].Get<Rml::String>();
	if (!GenOnlineMotdLinkUrl(utf8ToUnicode(url)) || ::GetTickCount() - m_motdLinkOpenedAt <= ::GetDoubleClickTime())
		return;
	m_motdLinkOpenedAt = ::GetTickCount();
	::ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// The 12 medallions before the stats reply: each army's name, its rate unknown.
void RmlOnlineWelcomeScreen::fillFactionStats()
{
	m_factionRows.beginUpdate();
	for (int slot = 0; slot < (int)(sizeof(kFactionDisplayOrder) / sizeof(kFactionDisplayOrder[0])); ++slot)
	{
		const int i = kFactionDisplayOrder[slot];
		FactionStatModel &row = m_factionRows.next();
		row.icon = i < kFactionStatIconCount ? kFactionStatIcons[i] : "";
		row.tooltipText = unicodeToUtf8(factionName(i));
		row.percentText = "-";
	}
	m_factionRows.endUpdate();
}

// updateOverallStats(): each army's wins over its own games; the count goes to the tooltip.
void RmlOnlineWelcomeScreen::requestFactionStats()
{
	GenOnlineStatsInterface *statsInterface = GenOnlineServicesManager::GetInterface<GenOnlineStatsInterface>();
	if (statsInterface == nullptr)
		return;

	const unsigned opening = m_opening;
	statsInterface->GetGlobalStats([opening](GlobalStats stats)
		{
			if (stats.playersOnline >= 0)
				s_playersOnline = stats.playersOnline;
			RmlOnlineWelcomeScreen &screen = instance();
			if (screen.m_opening != opening)
				return;

			// Ronin @feature 20/12/2026 DX9: GO's counts row (drawCounts(): the number, "-" when the service has none)
			const std::pair<Int, Rml::String *> counts[] = { { stats.playersOnline, &screen.m_model.countOnline },
				{ stats.lobbies, &screen.m_model.countLobbies }, { stats.playersInMatch, &screen.m_model.countInMatch },
				{ stats.matchesToday, &screen.m_model.countMatchesToday } };
			for (const auto &count : counts)
				*count.second = count.first >= 0 ? numberText("%d", count.first) : Rml::String("-");
			if (screen.m_modelHandle)
				for (const char *name : { "count_online", "count_lobbies", "count_in_match", "count_matches_today" })
					screen.m_modelHandle.DirtyVariable(name);

			screen.m_factionRows.beginUpdate();
			for (int slot = 0; slot < (int)(sizeof(kFactionDisplayOrder) / sizeof(kFactionDisplayOrder[0])); ++slot)
			{
				const int i = kFactionDisplayOrder[slot];
				FactionStatModel &row = screen.m_factionRows.next();
				row.icon = i < kFactionStatIconCount ? kFactionStatIcons[i] : "";
				const Rml::String name = unicodeToUtf8(factionName(i));
				if (stats.matches.find(i) == stats.matches.end())
				{
					row.tooltipText = name;
					row.percentText = "-";
					continue;
				}
				const Int wins = (Int)stats.wins[i];
				const Int matches = (Int)stats.matches[i];
				const Int percent = (Int)(100.f * ((float)wins / (float)(matches > 0 ? matches : 1)));
				row.percentText = numberText("%d%%", percent);
				row.tooltipText = name + numberText(": %d of %d games", wins, matches);
			}
			screen.m_factionRows.endUpdate();

			if (screen.m_modelHandle)
				screen.m_modelHandle.DirtyVariable("faction_stats");
		});
}

// GenOnlinePopulatePlayerInfoWindows() for the local player: the rank, its art and progress, the career record.
void RmlOnlineWelcomeScreen::requestPlayerCard()
{
	GenOnlineAuthInterface *auth = GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	GenOnlineStatsInterface *statsInterface = GenOnlineServicesManager::GetInterface<GenOnlineStatsInterface>();
	if (auth == nullptr || statsInterface == nullptr)
		return;

	const int64_t localID = auth->GetUserID();
	const unsigned opening = m_opening;
	statsInterface->findPlayerStatsByID(localID, [opening, localID](bool success, PSPlayerStats stats)
		{
			RmlOnlineWelcomeScreen &screen = instance();
			// Ronin @tweak 04/12/2026 DX9: read by RmlGOPersonaFill(), which the Communicator's profile shares.
			RmlGOPersona persona;
			if (!success || screen.m_opening != opening || !RmlGOPersonaFill(stats, persona))
				return;

			Model &m = screen.m_model;
			m.rankAtMax = persona.rankAtMax;
			if (!m.rankAtMax)
				m.rankProgressWidthStyle = persona.rankProgressWidthStyle;
			m.rankImageName = persona.rankImageName;
			m.showFactionImage = persona.showFactionImage;
			m.factionImageName = persona.factionImageName;
			m.rankText = persona.rankText;
			m.nextRankText = persona.nextRankText;
			m.hasStats = true;
			m.gamesText = persona.gamesText;
			m.quickMatchText = persona.quickMatchText;
			m.eloText = persona.eloText;
			m.monthlyEloText = persona.monthlyEloText;
			m.winsText = persona.winsText;
			m.lossesText = persona.lossesText;
			m.winPercentText = persona.winPercentText;
			m.bestStreakText = persona.bestStreakText;
			m.streakLabelText = persona.streakLabelText;
			m.streakValueText = persona.streakValueText;

			if (screen.m_modelHandle)
			{
				for (const char *name : { "rank_at_max", "rank_progress_width_style", "rank_image_name", "show_faction_image",
						"faction_image_name", "rank_text", "next_rank_text", "has_stats", "games_text", "quick_match_text",
						"elo_text", "monthly_elo_text", "wins_text", "losses_text", "win_percent_text", "best_streak_text",
						"streak_label_text", "streak_value_text" })
					screen.m_modelHandle.DirtyVariable(name);
			}

			screen.fillHonors(persona);

			// GenOnlineQuickMatchMenuInit()'s Elo line, once per fresh log.
			if (screen.m_qmEloPending)
			{
				screen.m_qmEloPending = false;
				UnicodeString elo;
#if defined(WORLD_SERIES_CLIENT)
				elo.format(L"Your current Elo rating is %d (World Series: %d) after %d match(es)", stats.elo_rating, stats.monthly_elo_rating, stats.elo_num_matches);
#else
				elo.format(L"Your current Elo rating is %d (monthly: %d) after %d match(es)", stats.elo_rating, stats.monthly_elo_rating, stats.elo_num_matches);
#endif
				screen.qmLog(unicodeToUtf8(elo), qmNoticeColor());
			}
		}, EStatsRequestPolicy::BYPASS_CACHE_FORCE_REQUEST);
}

// Ronin @feature 22/11/2026 DX9: Social's badge; the .wnd wrote "Buddies [3]" on its button.
void RmlOnlineWelcomeScreen::setBuddiesCount(int numNotifications)
{
	m_model.buddiesCount = numNotifications > 0 ? numNotifications : 0;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("buddies_count");
}

//-------------------------------------------------------------------------------------------------
void RmlOnlineWelcomeScreen::onBackPressed(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	onBack();
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 02/12/2026 DX9: GO's name change (GenOnlineUserSection.cpp): its pencil opens a field over the name and closes it
// again; Enter sends the name by GO's rules, Escape (onBack) closes it.
void RmlOnlineWelcomeScreen::onNameEdit(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_model.nameEditing)
		closeNameEdit();
	else
		openNameEdit();
}

void RmlOnlineWelcomeScreen::openNameEdit()
{
	m_model.nameEditing = true;
	m_model.nameEditText = RmlOnlineDisplayName();
	m_model.nameError.clear();
	m_nameFocusPending = true;
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("name_editing");
		m_modelHandle.DirtyVariable("name_edit_text");
		m_modelHandle.DirtyVariable("name_error");
	}
}

void RmlOnlineWelcomeScreen::closeNameEdit()
{
	m_model.nameEditing = false;
	m_nameFocusPending = false;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("name_editing");
}

void RmlOnlineWelcomeScreen::onNameCommitted(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	if (ev.GetParameter<bool>("linebreak", false))
		submitName(ev.GetParameter<Rml::String>("value", m_model.nameEditText));
}

// submitName(): the service checks the name, so only the /name command's length rule is applied before it goes.
void RmlOnlineWelcomeScreen::submitName(const Rml::String &text)
{
	UnicodeString name = utf8ToUnicode(text);
	name.trim();
	if (unicodeToUtf8(name) == RmlOnlineDisplayName())
	{
		closeNameEdit();
		return;
	}
	Rml::String error;
	std::shared_ptr<WebSocket> socket = GenOnlineServicesManager::GetWebSocket();
	if (name.getLength() < 3 || name.getLength() > 16)
		error = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GONameLength", L"Your new name must be between 3 and 16 characters."));
	else if (socket == nullptr)
		error = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GONotConnected", L"Not connected to Generals Online."));
	if (!error.empty())
	{
		m_model.nameError = error;
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("name_error");
		return;
	}
	const unsigned opening = m_opening;
	socket->SendData_ChangeName(name, [opening](std::wstring failure)
		{
			RmlOnlineWelcomeScreen &screen = instance();
			if (screen.m_opening != opening)
				return;
			screen.m_model.nameError = unicodeToUtf8(UnicodeString(failure.c_str()));
			if (screen.m_modelHandle)
				screen.m_modelHandle.DirtyVariable("name_error");
		});
	m_model.nameError.clear();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("name_error");
	closeNameEdit();
}

// Ronin @feature 22/11/2026 DX9: the tabs. Home and Quick Match are this screen; Custom Match is GO's lobby (the .wnd's
// nextScreen + pop, which comes back here the same way), and asks to cancel a running search first.
void RmlOnlineWelcomeScreen::onHome(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_lobbyMode)
	{
		lobbyExit("home");	// Ronin @feature 29/11/2026 DX9: out of GO's lobby menu, as its Back
		return;
	}
	if (m_model.tab == "home")
		return;
	m_model.tab = "home";
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("tab");
}

void RmlOnlineWelcomeScreen::onQuickMatch(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_lobbyMode)
	{
		lobbyExit("qm");
		return;
	}
	if (m_model.tab == "qm")
		return;
	m_model.tab = "qm";
	m_qmScrollFrames = 2;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("tab");
}

// Ronin @feature 22/11/2026 DX9: My Persona opens its panel on the left in place of GO's popup; again, back to Home.
void RmlOnlineWelcomeScreen::onMyInfo(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_lobbyMode)
	{
		lobbyExit("persona");
		return;
	}
	m_model.tab = m_model.tab == "persona" ? "home" : "persona";
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("tab");
}

// The popup's Delete Account button, which GO relabels LOGOUT for the player's own persona, and its question.
void RmlOnlineWelcomeScreen::onLogOut(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_qmState == QM_MATCH_FOUND)
		return;
	MessageBoxYesNo(UnicodeString(L"Log Out"), UnicodeString(L"Are you sure you want to log out?"),
		&RmlOnlineWelcomeScreen::confirmedLogOut, nullptr);
}

// GenOnlinePlayerInfoOverlay.cpp's messageBoxYes(): the teardown waits for the logout, which cancels the session's requests;
// update() then sees it, as for any teardown.
void RmlOnlineWelcomeScreen::confirmedLogOut()
{
	RmlOnlineWelcomeScreen &screen = instance();
	if (screen.m_qmState == QM_MATCH_FOUND)
		return;
	if (screen.qmBusy())
		screen.qmCancelSearch();
	screen.m_model.tab = "home";
	GenOnlineAuthInterface *auth = GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	if (auth != nullptr)
	{
		auth->LogoutOfMyAccount([]()
			{
				if (GenOnlineServicesManager::GetInstance() != nullptr)
					GenOnlineServicesManager::GetInstance()->SetPendingFullTeardown(EGOTearDownReason::USER_LOGOUT);
			});
	}
}

// populateBattleHonors(), Zero Hour's online set (RmlGOPersonaFill()): each medal lit or dimmed, its tooltip as its title and line.
void RmlOnlineWelcomeScreen::fillHonors(const RmlGOPersona &persona)
{
	m_honorRows.beginUpdate();
	for (const RmlGOPersonaHonor &honor : persona.honors)
	{
		HonorModel &row = m_honorRows.next();
		row.image = honor.image;
		row.title = honor.title;
		row.text = honor.text;
		row.gained = honor.gained;
	}
	m_honorRows.endUpdate();

	m_model.honorsText = numberText("%d of %d earned", persona.honorsGained, m_honorRows.liveCount());
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("honors");
		m_modelHandle.DirtyVariable("honors_text");
	}
}

void RmlOnlineWelcomeScreen::onCustomMatch(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	openCustomMatch();
}

void RmlOnlineWelcomeScreen::openCustomMatch()
{
	if (m_lobbyMode || m_qmState == QM_MATCH_FOUND)
		return;
	if (qmBusy())
	{
		MessageBoxYesNo(TheGameText->fetch("GUI:QuickMatch"), UnicodeString(L"Cancel the search and open Custom Match?"),
			&RmlOnlineWelcomeScreen::qmConfirmedToLobby, nullptr);
		return;
	}
	RmlUiScreenRegistry::popTo("Menus/GenOnlineCustomLobby.wnd");
}

void RmlOnlineWelcomeScreen::qmConfirmedToLobby()
{
	RmlOnlineWelcomeScreen &screen = instance();
	if (screen.m_qmState == QM_MATCH_FOUND)
		return;	// a match turned up while the box was open
	if (screen.qmBusy())
		screen.qmCancelSearch();
	RmlUiScreenRegistry::popTo("Menus/GenOnlineCustomLobby.wnd");
}

void RmlOnlineWelcomeScreen::qmConfirmedToMainMenu()
{
	RmlOnlineWelcomeScreen &screen = instance();
	if (screen.m_qmState == QM_MATCH_FOUND)
		return;
	if (screen.qmBusy())
		screen.qmCancelSearch();
	screen.leaveToMainMenu();
}

void RmlOnlineWelcomeScreen::onBuddies(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	GameSpyToggleOverlay(GSOVERLAY_BUDDY);
}

// Ronin @feature 17/12/2026 DX9: GenOnlineWelcomeMenu.cpp's and GenOnlineLobbyMenu.cpp's feedback button (Custom Match is this hub)
void RmlOnlineWelcomeScreen::onFeedback(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_model.showFeedback)
		GenOnlineOpenFeedbackDialog();	// RmlGOFeedbackBox draws it, modal, its description focused
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 22/11/2026 DX9: Quick Match, from GenOnlineQuickMatchMenu.cpp. GO's own screen leaves army, colour, ladder,
// max ping and max disconnects disabled ("not supported in GO"); StartMatchmaking() takes the playlist and the maps only.

// GenOnlineQuickMatchMenuInit(): a fresh log, the playlists (the service's), the maps they allow.
void RmlOnlineWelcomeScreen::qmReset()
{
	m_qmState = QM_IDLE;
	m_qmWidenAvailable = false;
	m_qmTimeoutStart = 0;
	m_qmTimeoutMs = kQmLobbyTimeoutMs;
	m_qmCountdownLastSecond = 0;

	delete TheNAT;
	TheNAT = nullptr;
	if (TheGenOnlineGame != nullptr && !TheGenOnlineGame->isGameInProgress())
		TheGenOnlineGame->reset();

	for (size_t i = 0; i < m_model.qmLog.size(); ++i)
		m_model.qmLog[i].used = false;
	m_qmLogCount = 0;
	qmLog("Welcome to QuickMatch. Pick a playlist and your maps, then start matchmaking.", qmNoticeColor());
	qmLog("Special thanks to map makers Tanso, ReLaX, cncHD, Specovik, Mp3, Jundiyy & Bamovich for making quickmatch possible.",
		qmNoticeColor());
	m_qmEloPending = true;

	qmFillOptions();
	qmFillMaps();	// from the cached playlists, until the service answers
	qmSetState(QM_IDLE);

	GenOnlineMatchmakingInterface *matchmaking = GenOnlineServicesManager::GetInterface<GenOnlineMatchmakingInterface>();
	if (matchmaking == nullptr)
		return;
	const unsigned opening = m_opening;
	matchmaking->RetrievePlaylists([opening](std::vector<PlaylistEntry> playlists)
		{
			RmlOnlineWelcomeScreen &screen = instance();
			if (screen.m_opening != opening)
				return;

			screen.m_playlistRows.beginUpdate();
			for (size_t i = 0; i < playlists.size(); ++i)
			{
				QmOptionModel &row = screen.m_playlistRows.next();
				row.label = playlists[i].Name;
				row.value = (int)i;
			}
			screen.m_playlistRows.endUpdate();
			// An <option> takes no data-if beside its data-for: a playlist gone since the last opening keeps its row, unnamed.
			for (size_t i = playlists.size(); i < screen.m_model.qmPlaylists.size(); ++i)
				screen.m_model.qmPlaylists[i].label.clear();

			QuickMatchPreferences pref;
			const int saved = pref.getNumPlayers();
			screen.m_model.qmPlaylist = saved >= 0 && saved < (int)playlists.size() ? saved : 0;
			screen.qmFillMaps();
			screen.qmSetState(screen.m_qmState);
			if (screen.m_modelHandle)
			{
				screen.m_modelHandle.DirtyVariable("qm_playlists");
				screen.m_modelHandle.DirtyVariable("qm_playlist");
			}
		});
}

// populateQuickMatchMapSelectListbox(): the playlist's maps this install has, big enough for its player count.
void RmlOnlineWelcomeScreen::qmFillMaps()
{
	m_mapRows.beginUpdate();
	GenOnlineMatchmakingInterface *matchmaking = GenOnlineServicesManager::GetInterface<GenOnlineMatchmakingInterface>();
	if (matchmaking != nullptr && TheMapCache != nullptr)
	{
		const PlaylistEntry playlist = matchmaking->GetCachedPlaylistFromIndex(m_model.qmPlaylist);
		if (qmValidPlaylist(playlist))
		{
			QuickMatchPreferences pref;
			for (size_t position = 0; position < playlist.Maps.size(); ++position)
			{
				const PlaylistMapEntry &entry = playlist.Maps[position];
				AsciiString path;
				if (entry.Custom)
					path.format("%smaps\\%s\\%s.map", TheGlobalData->getPath_UserData().str(), entry.Path.c_str(), entry.Path.c_str());
				else
					path.format("maps\\%s\\%s.map", entry.Path.c_str(), entry.Path.c_str());
				path.toLower();

				const MapMetaData *md = TheMapCache->findMap(path);
				if (md == nullptr || md->m_numPlayers < playlist.MinPlayers)
					continue;
				QmMapModel &row = m_mapRows.next();
				row.file = md->m_fileName.str();
				row.name = unicodeToUtf8(md->m_displayName);
				row.players = numberText("%d players", md->m_numPlayers);
				row.selected = pref.isMapSelected(path) == TRUE;
				row.index = m_mapRows.liveCount() - 1;
				row.position = (int)position;
			}
		}
	}
	m_mapRows.endUpdate();
	qmUpdateMapsText();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("qm_maps");
}

// Ronin @feature 18/12/2026 DX9: GO's queue count - asked every 10 s while the Quick Match tab is open, its text as drawQueue()'s.
void RmlOnlineWelcomeScreen::qmPollQueue()
{
	const unsigned now = ::GetTickCount();
	if (m_qmQueueNextPoll == 0 || (int)(now - m_qmQueueNextPoll) >= 0)
	{
		m_qmQueueNextPoll = now + 10000;
		if (GenOnlineStatsInterface *stats = GenOnlineServicesManager::GetInterface<GenOnlineStatsInterface>())
		{
			const unsigned opening = m_opening;
			stats->GetGlobalStats([opening](GlobalStats reply)
				{
					RmlOnlineWelcomeScreen &screen = instance();
					if (screen.m_opening == opening)
						screen.m_qmQueue = reply.quickmatchQueue;
				});
		}
	}

	UnicodeString value;
	if (m_qmQueue < 0)
		value = UnicodeString(L"...");
	else if (m_qmQueue == 1)
		value = TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOQuickMatchQueueOne", L"1 player");
	else
		value.format(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOQuickMatchQueueMany", L"%d players").str(), m_qmQueue);
	const Rml::String text = unicodeToUtf8(value);
	if (text == m_model.qmQueueText)
		return;
	// GO's label ends in a colon; our field headings carry none.
	Rml::String label = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOQuickMatchInQueue", L"In Queue:"));
	while (!label.empty() && (label.back() == ':' || label.back() == ' '))
		label.pop_back();
	m_model.qmQueueLabel = label;
	m_model.qmQueueText = text;
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("qm_queue_label");
		m_modelHandle.DirtyVariable("qm_queue_text");
	}
}

// populateQMSideComboBox(), populateQMColorComboBox() and the max disconnects list, from the saved choices.
void RmlOnlineWelcomeScreen::qmFillOptions()
{
	QuickMatchPreferences pref;

	// Random, then each playable side once, without the generals that start locked.
	m_sideRows.beginUpdate();
	QmOptionModel &random = m_sideRows.next();
	random.label = unicodeToUtf8(TheGameText->fetch("GUI:Random"));
	random.value = PLAYERTEMPLATE_RANDOM;
	m_model.qmSide = PLAYERTEMPLATE_RANDOM;
	std::set<AsciiString> seenSides;
	for (Int c = 0; ThePlayerTemplateStore != nullptr && c < ThePlayerTemplateStore->getPlayerTemplateCount(); ++c)
	{
		const PlayerTemplate *fac = ThePlayerTemplateStore->getNthPlayerTemplate(c);
		if (fac == nullptr || fac->getStartingBuilding().isEmpty())
			continue;
		AsciiString side;
		side.format("SIDE:%s", fac->getSide().str());
		if (seenSides.find(side) != seenSides.end())
			continue;
		const GeneralPersona *general = TheChallengeGenerals ? TheChallengeGenerals->getGeneralByTemplateName(fac->getName()) : nullptr;
		if (general != nullptr && !general->isStartingEnabled())
			continue;
		seenSides.insert(side);
		QmOptionModel &row = m_sideRows.next();
		row.label = unicodeToUtf8(TheGameText->fetch(side));
		row.value = c;
		if (c == pref.getSide())
			m_model.qmSide = c;
	}
	m_sideRows.endUpdate();

	// The ??? random colour, then the multiplayer colours, each in its own colour; the saved choice is a list position.
	m_colorRows.beginUpdate();
	const Int numColors = TheMultiplayerSettings ? TheMultiplayerSettings->getNumColors() : 0;
	MultiplayerColorDefinition *def = TheMultiplayerSettings ? TheMultiplayerSettings->getColor(PLAYERTEMPLATE_RANDOM) : nullptr;
	QmOptionModel &unknown = m_colorRows.next();
	unknown.label = unicodeToUtf8(TheGameText->fetch("GUI:???"));
	unknown.colorHex = def ? colorHex(def->getColor()) : Rml::String();
	unknown.value = 0;
	for (Int c = 0; c < numColors; ++c)
	{
		def = TheMultiplayerSettings->getColor(c);
		if (def == nullptr)
			continue;
		QmOptionModel &row = m_colorRows.next();
		// Ronin @bugfix 19/12/2026 DX9: GO's populateQMColorComboBox: a name missing from the game text (colours 9-12) shows its key after the colon
		const char *rawName = strchr(def->getTooltipName().str(), ':');
		UnicodeString placeholder;
		placeholder.format(L"%hs", rawName != nullptr ? rawName + 1 : def->getTooltipName().str());
		row.label = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE(def->getTooltipName().str(), placeholder.str()));
		row.colorHex = colorHex(def->getColor());
		row.value = m_colorRows.liveCount() - 1;
	}
	m_colorRows.endUpdate();
	m_model.qmColor = pref.getColor() >= 0 && pref.getColor() < m_colorRows.liveCount() ? pref.getColor() : 0;

	// Any, 5, 10, 25, 50.
	static const Int kMaxDisconnects[] = { 0, 5, 10, 25, 50 };
	m_disconnectRows.beginUpdate();
	for (int i = 0; i < (int)(sizeof(kMaxDisconnects) / sizeof(kMaxDisconnects[0])); ++i)
	{
		QmOptionModel &row = m_disconnectRows.next();
		row.label = i == 0 ? unicodeToUtf8(TheGameText->fetch("GUI:Any")) : numberText("%d", kMaxDisconnects[i]);
		row.value = i;
	}
	m_disconnectRows.endUpdate();
	m_model.qmMaxDisconnects = pref.getMaxDisconnects() > 0 && pref.getMaxDisconnects() < m_disconnectRows.liveCount()
		? pref.getMaxDisconnects() : 0;

	if (m_modelHandle)
	{
		for (const char *name : { "qm_sides", "qm_side", "qm_colors", "qm_color", "qm_disconnects", "qm_max_disconnects" })
			m_modelHandle.DirtyVariable(name);
	}
}

// selectedPlaylistLocksArmy(): a playlist that plays random armies shows Random and keeps the list shut.
void RmlOnlineWelcomeScreen::qmUpdateArmy()
{
	bool allowed = false;
	GenOnlineMatchmakingInterface *matchmaking = GenOnlineServicesManager::GetInterface<GenOnlineMatchmakingInterface>();
	if (matchmaking != nullptr)
	{
		const PlaylistEntry playlist = matchmaking->GetCachedPlaylistFromIndex(m_model.qmPlaylist);
		allowed = qmValidPlaylist(playlist) && playlist.AllowArmySelection;
	}
	m_model.qmArmyEnabled = allowed && m_qmState == QM_IDLE;
	if (!allowed)
		m_model.qmSide = PLAYERTEMPLATE_RANDOM;
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("qm_army_enabled");
		m_modelHandle.DirtyVariable("qm_side");
	}
}

// saveQuickMatchOptions(): the playlist, the map choices, and the setup lists as GO writes them.
void RmlOnlineWelcomeScreen::qmSavePrefs()
{
	QuickMatchPreferences pref;
	pref.setNumPlayers(m_model.qmPlaylist);
	for (int i = 0; i < m_mapRows.liveCount(); ++i)
		pref.setMapSelected(AsciiString(m_model.qmMaps[i].file.c_str()), m_model.qmMaps[i].selected ? TRUE : FALSE);
	if (m_model.qmArmyEnabled)
		pref.setSide(m_model.qmSide > 0 ? m_model.qmSide : 0);	// GO's max(0, side): Random is saved as 0
	pref.setColor(m_model.qmColor);
	pref.setMaxDisconnects(m_model.qmMaxDisconnects);
	pref.write();
}

// GadgetListBoxAddEntryText() on the progress box: the log only grows while the screen is open.
void RmlOnlineWelcomeScreen::qmLog(const Rml::String &text, int color)
{
	if (m_qmLogCount < (int)m_model.qmLog.size())
	{
		QmLogLineModel &row = m_model.qmLog[m_qmLogCount];
		row.text = text;
		row.colorHex = colorHex(color);
		row.used = true;
	}
	else
	{
		QmLogLineModel row;
		row.text = text;
		row.colorHex = colorHex(color);
		m_model.qmLog.push_back(row);
	}
	++m_qmLogCount;
	m_qmScrollFrames = 2;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("qm_log");
}

// The .wnd's button juggling as one state: Start or Cancel, Widen, the setup, and the way out.
void RmlOnlineWelcomeScreen::qmSetState(QmState state)
{
	m_qmState = state;
	bool anySelected = false;
	for (int i = 0; i < m_mapRows.liveCount() && !anySelected; ++i)
		anySelected = m_model.qmMaps[i].selected;

	m_model.qmSearching = state == QM_SEARCHING || state == QM_MATCH_FOUND;
	m_model.qmStartEnabled = state == QM_IDLE && anySelected;
	m_model.qmStopEnabled = state == QM_SEARCHING;
	m_model.qmWidenEnabled = state == QM_SEARCHING && m_qmWidenAvailable;
	m_model.qmSetupEnabled = state == QM_IDLE;
	m_model.qmLocked = state == QM_MATCH_FOUND;
	if (m_modelHandle)
	{
		for (const char *name : { "qm_searching", "qm_start_enabled", "qm_stop_enabled", "qm_widen_enabled", "qm_setup_enabled",
				"qm_locked" })
			m_modelHandle.DirtyVariable(name);
	}
	qmUpdateArmy();
}

// ButtonStop.
void RmlOnlineWelcomeScreen::qmCancelSearch()
{
	m_qmTimeoutStart = 0;
	m_qmCountdownLastSecond = 0;
	m_qmWidenAvailable = false;
	qmLog(unicodeToUtf8(TheGameText->fetch("GUI:QMAborted")), GameSpyColor[GSCOLOR_DEFAULT]);
	GenOnlineMatchmakingInterface *matchmaking = GenOnlineServicesManager::GetInterface<GenOnlineMatchmakingInterface>();
	if (matchmaking != nullptr)
		matchmaking->CancelMatchmaking();
	qmSetState(QM_IDLE);
}

// GenOnlineQuickMatchMenuInit()'s lobby callbacks, each one slot GO's screens take over in turn; dropped again in hide().
void RmlOnlineWelcomeScreen::qmRegisterCallbacks()
{
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	if (lobby == nullptr)
		return;

	lobby->RegisterForCannotConnectToLobbyCallback([]()
		{
			// don't cancel: racing a server-issued requeue could unregister us from its bucket
			RmlOnlineWelcomeScreen &screen = instance();
			screen.qmLog("Could not connect to a player, waiting for the matchmaker...", GameSpyColor[GSCOLOR_DEFAULT]);
			screen.m_qmTimeoutStart = 0;
			screen.m_qmCountdownLastSecond = 0;
			screen.qmSetState(QM_SEARCHING);
		});

	lobby->RegisterForMatchmakingMessageCallback([](std::string message)
		{
			instance().qmLog(message, GameSpyColor[GSCOLOR_DEFAULT]);	// UTF-8 already
		});

	lobby->RegisterForMatchmakingMatchFoundCallback([]()
		{
			RmlOnlineWelcomeScreen &screen = instance();
			screen.m_qmTimeoutMs = kQmLobbyTimeoutMs;
			screen.m_qmTimeoutStart = ::GetTickCount();
			screen.m_qmCountdownLastSecond = 0;
			screen.qmSetState(QM_MATCH_FOUND);
			if (TheAudio)
			{
				AudioEventRTS sound("GUICommunicatorOpen");
				TheAudio->addAudioEvent(&sound);
			}
		});

	lobby->RegisterForMatchmakingRequeueCallback([]()
		{
			RmlOnlineWelcomeScreen &screen = instance();
			screen.m_qmTimeoutStart = 0;
			screen.m_qmTimeoutMs = kQmLobbyTimeoutMs;
			screen.m_qmCountdownLastSecond = 0;
			screen.m_qmWidenAvailable = true;
			screen.qmSetState(QM_SEARCHING);
		});

	// The service took the player out of the queue: back to the start, as Stop.
	lobby->RegisterForMatchmakingLeftCallback([]()
		{
			RmlOnlineWelcomeScreen &screen = instance();
			screen.m_qmTimeoutStart = 0;
			screen.m_qmTimeoutMs = kQmLobbyTimeoutMs;
			screen.m_qmCountdownLastSecond = 0;
			screen.m_qmWidenAvailable = false;
			screen.qmSetState(QM_IDLE);
		});

	lobby->RegisterForMatchmakingSetupProgressCallback([](int timeoutMs, int countdownMs)
		{
			// Mirror the service-owned countdown; older services don't send its length, so a short timeout means the countdown.
			RmlOnlineWelcomeScreen &screen = instance();
			screen.m_qmTimeoutMs = timeoutMs;
			screen.m_qmTimeoutStart = ::GetTickCount();
			if (countdownMs < 0)
				countdownMs = timeoutMs < kQmLobbyTimeoutMs ? kQmDefaultCountdownMs : 0;
			screen.m_qmCountdownMs = countdownMs;
			screen.m_qmCountdownLastSecond = countdownMs > 0 ? (countdownMs + 999) / 1000 : 0;
		});

	lobby->RegisterForMatchmakingStartGameCallback([]()
		{
			RmlOnlineWelcomeScreen &screen = instance();
			screen.m_qmTimeoutStart = 0;
			screen.m_qmCountdownLastSecond = 0;
			if (TheGenOnlineGame == nullptr)
				return;

			// Everyone has the map: Quick Match allows no custom maps and no transfers.
			for (int i = 0; i < MAX_SLOTS; ++i)
			{
				GameSlot *slot = TheGenOnlineGame->getSlot(i);
				if (slot != nullptr)
					slot->setMapAvailability(TRUE);
			}

			GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
			GenOnlineGame *myGame = lobby == nullptr ? nullptr : lobby->GetCurrentGame();
			if (lobby == nullptr || myGame == nullptr || !myGame->isInGame())
				return;

			GameSpyCloseOverlay(GSOVERLAY_BUDDY);
			GameSpyCloseOverlay(GSOVERLAY_PLAYERINFO);
			*TheGenOnlineGame = *myGame;
			TheGenOnlineGame->startGame(0);
		});

	lobby->RegisterForJoinLobbyCallback([](EJoinLobbyResult result)
		{
			RmlOnlineWelcomeScreen &screen = instance();
			GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
			if (result != EJoinLobbyResult::JoinLobbyResult_Success || lobby == nullptr || !lobby->IsInLobby())
			{
				screen.qmLog("Could not join the match lobby, waiting for the matchmaker...", GameSpyColor[GSCOLOR_DEFAULT]);
				screen.m_qmTimeoutStart = 0;
				screen.m_qmCountdownLastSecond = 0;
				screen.qmSetState(QM_SEARCHING);
				return;
			}
			if (TheGenOnlineGame == nullptr)
			{
				TheGenOnlineGame = new GenOnlineGame();
				TheGenOnlineGame->markGameAsQM();
			}
			lobby->UpdateRoomDataCache([](bool) {});
		});
}

void RmlOnlineWelcomeScreen::qmDeregisterCallbacks()
{
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	if (lobby == nullptr)
		return;
	lobby->DeregisterForMatchmakingMessageCallback();
	lobby->DeRegisterForMatchmakingMatchFoundCallback();
	lobby->DeregisterForMatchmakingRequeueCallback();
	lobby->DeregisterForMatchmakingLeftCallback();
	lobby->DeregisterForMatchmakingSetupProgressCallback();
	lobby->DeregisterForMatchmakingStartGameCallback();
	lobby->DeregisterForJoinLobbyCallback();
	lobby->DeregisterForCannotConnectToLobbyCallback();
}

// ButtonStart: the 2003 resolution lock (off unless QMResLock is set), the playlist's minimum of maps, then the service.
void RmlOnlineWelcomeScreen::onQmStart(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_qmState != QM_IDLE)
		return;
	GameSpyMiscPreferences mPref;
	if ((TheDisplay->getWidth() != 800 || TheDisplay->getHeight() != 600) && mPref.getQuickMatchResLocked())
	{
		GSMessageBoxOk(TheGameText->fetch("GUI:GSErrorTitle"), TheGameText->fetch("GUI:QuickMatch800x600"));
		return;
	}

	GenOnlineMatchmakingInterface *matchmaking = GenOnlineServicesManager::GetInterface<GenOnlineMatchmakingInterface>();
	if (matchmaking == nullptr)
		return;
	const PlaylistEntry playlist = matchmaking->GetCachedPlaylistFromIndex(m_model.qmPlaylist);
	if (!qmValidPlaylist(playlist))
	{
		qmLog("Failed to start matchmaking.", GameSpyColor[GSCOLOR_DEFAULT]);
		return;
	}
	std::vector<int> positions;
	for (int i = 0; i < m_mapRows.liveCount(); ++i)
		if (m_model.qmMaps[i].selected)
			positions.push_back(m_model.qmMaps[i].position);
	if ((int)positions.size() < playlist.MinSelectedMaps)
	{
		qmLog(numberText("You must select at least %d maps.", playlist.MinSelectedMaps), GameSpyColor[GSCOLOR_DEFAULT]);
		return;
	}

	qmSavePrefs();
	m_qmWidenAvailable = false;
	qmSetState(QM_STARTING);
	const unsigned opening = m_opening;
	matchmaking->StartMatchmaking(playlist.PlaylistID, positions, [opening](bool success)
		{
			RmlOnlineWelcomeScreen &screen = instance();
			if (screen.m_opening != opening || screen.m_qmState != QM_STARTING)
				return;	// closed, or cancelled meanwhile
			if (success)
			{
				screen.m_qmWidenAvailable = true;
				screen.qmSetState(QM_SEARCHING);
			}
			else
			{
				screen.qmLog("Failed to start matchmaking.", GameSpyColor[GSCOLOR_DEFAULT]);
				screen.qmSetState(QM_IDLE);
			}
		});
}

void RmlOnlineWelcomeScreen::onQmStop(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_qmState == QM_SEARCHING)
		qmCancelSearch();
}

void RmlOnlineWelcomeScreen::onQmWiden(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_qmState != QM_SEARCHING || !m_qmWidenAvailable)
		return;
	qmLog(unicodeToUtf8(TheGameText->fetch("QM:WIDENINGSEARCH")), GameSpyColor[GSCOLOR_DEFAULT]);
	GenOnlineMatchmakingInterface *matchmaking = GenOnlineServicesManager::GetInterface<GenOnlineMatchmakingInterface>();
	if (matchmaking != nullptr)
		matchmaking->WidenSearch();
	m_qmWidenAvailable = false;
	qmSetState(QM_SEARCHING);
}

// The select's own value, as RmlLanGameSetupScreen reads its dropdowns.
void RmlOnlineWelcomeScreen::onQmPlaylistChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	if (m_qmState != QM_IDLE)
		return;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (value.empty())
		return;
	const int playlist = atoi(value.c_str());
	if (playlist == m_model.qmPlaylist)
		return;
	m_model.qmPlaylist = playlist;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("qm_playlist");
	qmFillMaps();
	qmSetState(QM_IDLE);
	qmSavePrefs();
}

// The army, for a playlist that lets the player choose it.
void RmlOnlineWelcomeScreen::onQmSideChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	if (!m_model.qmArmyEnabled)
		return;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (value.empty())
		return;
	m_model.qmSide = atoi(value.c_str());
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("qm_side");
	qmSavePrefs();
}

void RmlOnlineWelcomeScreen::onQmMapToggle(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (m_qmState != QM_IDLE || args.empty())
		return;
	const int index = args[0].Get<int>();
	if (index < 0 || index >= m_mapRows.liveCount())
		return;
	m_model.qmMaps[index].selected = !m_model.qmMaps[index].selected;
	qmMapsChanged();
}

// Ronin @feature 18/12/2026 DX9: a map row under the mouse: GO's map card (GenOnlineUpdateMapHoverPreview()).
void RmlOnlineWelcomeScreen::onQmMapHover(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index >= 0 && index < m_mapRows.liveCount())
		RmlGOPlayerCard::hoverMap(ev.GetCurrentElement(), m_model.qmMaps[index].file);
}

void RmlOnlineWelcomeScreen::onQmAllMaps(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_qmState != QM_IDLE)
		return;
	for (int i = 0; i < m_mapRows.liveCount(); ++i)
		m_model.qmMaps[i].selected = true;
	qmMapsChanged();
}

void RmlOnlineWelcomeScreen::onQmNoMaps(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_qmState != QM_IDLE)
		return;
	for (int i = 0; i < m_mapRows.liveCount(); ++i)
		m_model.qmMaps[i].selected = false;
	qmMapsChanged();
}

// A map choice changed: the count, Start, the saved choices.
void RmlOnlineWelcomeScreen::qmMapsChanged()
{
	qmUpdateMapsText();
	qmSetState(QM_IDLE);
	qmSavePrefs();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("qm_maps");
}

// "3 of 12 selected - at least 2": the playlist's minimum, which Start enforces.
void RmlOnlineWelcomeScreen::qmUpdateMapsText()
{
	int minSelected = 0;
	GenOnlineMatchmakingInterface *matchmaking = GenOnlineServicesManager::GetInterface<GenOnlineMatchmakingInterface>();
	if (matchmaking != nullptr)
	{
		const PlaylistEntry playlist = matchmaking->GetCachedPlaylistFromIndex(m_model.qmPlaylist);
		if (qmValidPlaylist(playlist))
			minSelected = playlist.MinSelectedMaps;
	}
	int selected = 0;
	for (int i = 0; i < m_mapRows.liveCount(); ++i)
		selected += m_model.qmMaps[i].selected ? 1 : 0;
	char text[96];
	if (minSelected > 0)
		_snprintf_s(text, sizeof(text), _TRUNCATE, "%d of %d selected - at least %d", selected, m_mapRows.liveCount(), minSelected);
	else
		_snprintf_s(text, sizeof(text), _TRUNCATE, "%d of %d selected", selected, m_mapRows.liveCount());
	m_model.qmMapsText = text;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("qm_maps_text");
}

//-------------------------------------------------------------------------------------------------
void OpenRmlOnlineWelcomeScreen()
{
	if (!TheRmlUiManager)
		return;
	RmlOnlineWelcomeScreen &screen = RmlOnlineWelcomeScreen::instance();
	if (screen.isVisible() && !screen.inLobby())
		return;	// the shell's bringForward() after its runInit(); up for GO's lobby menu, it opens as the welcome again
	screen.load(TheRmlUiManager->getContext());
	screen.show();
}

void CloseRmlOnlineWelcomeScreen()
{
	if (RmlOnlineWelcomeScreen::instance().isVisible())
		RmlOnlineWelcomeScreen::instance().hide();
}
