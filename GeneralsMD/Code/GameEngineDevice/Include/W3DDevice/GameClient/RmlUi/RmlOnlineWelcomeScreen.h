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

// Ronin @feature 21/11/2026 DX9: the Generals Online hub for GenOnlineWelcomeMenu.wnd, the first screen after sign-in (from
// tintinhamans' arctic/go/feat/rmlui). Filled straight from GO, as GenOnlineWelcomeMenu.cpp fills the .wnd; its Init/Update never run.
#pragma once

#include "W3DDevice/GameClient/RmlUi/RmlGrowOnlyList.h"
#include "W3DDevice/GameClient/RmlUi/RmlHqStatus.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace Rml { class Context; class DataModelConstructor; class ElementDocument; class Event; }
class GameWindow;
class PSPlayerStats;
struct RmlGOPersona;

//-------------------------------------------------------------------------------------------------
class RmlOnlineWelcomeScreen
{
public:
	static RmlOnlineWelcomeScreen &instance();
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_context = nullptr; m_modelHandle = Rml::DataModelHandle(); m_lobbyMode = false; }

	void load(Rml::Context *context);
	void show();
	void hide();
	bool isVisible() const;
	void onBack();		// the way back: a silent logout, back to the main menu; asks first while a search runs
	void update();		// GenOnlineWelcomeMenuUpdate() and GenOnlineQuickMatchMenuUpdate(): teardown, buddies, the search's timers
	void openCustomMatch();	// the Custom Match tab's way (asks first while a search runs); the Communicator's invite Join

	// Ronin @feature 29/11/2026 DX9: Custom Match as this hub's tab over GO's lobby menu, which runs hidden (RmlOnlineWelcomeLobby.cpp).
	static void lobbyTick();	// RmlUiManager::update(): follows GO's lobby menu while it is the shell's top
	bool inLobby() const { return m_lobbyMode; }

private:
	RmlOnlineWelcomeScreen()
		: m_motdIntroRows(m_model.motdIntro), m_motdLeftRows(m_model.motdLeft), m_motdRightRows(m_model.motdRight),
		m_factionRows(m_model.factionStats), m_playlistRows(m_model.qmPlaylists), m_sideRows(m_model.qmSides),
		m_colorRows(m_model.qmColors), m_disconnectRows(m_model.qmDisconnects), m_mapRows(m_model.qmMaps),
		m_honorRows(m_model.honors), m_lobbyGameRows(m_model.lobbyGames), m_lobbyMemberRows(m_model.lobbyMembers),
		m_lobbyFilterRows(m_model.lobbyFilters), m_lobbyRoomRows(m_model.lobbyRooms), m_lobbyChatRows(m_model.lobbyChat),
		m_lobbyPlayerRows(m_model.lobbyPlayers) {}

	// Ronin @feature 29/11/2026 DX9: the Custom Match tab. GO's lobby .wnd stays up, hidden; this reads its gadgets each frame and
	// sends its presses to them, so GO's searches, filters, sorts, joins and popups stay its own.
	void lobbyBind(Rml::DataModelConstructor &constructor);
	void enterLobby();
	void leaveLobby();
	void lobbyRead(GameWindow *root);
	void lobbyReadGames(GameWindow *listbox);
	void lobbyFillDetails(int64_t lobbyID, const Rml::String &mapName);	// -1: nothing selected
	void lobbyReadCombo(GameWindow *combo, bool rooms);
	void lobbyReadChat(GameWindow *listbox);
	void lobbyReadPlayers(GameWindow *listbox);
	void lobbyPress(const char *buttonName);
	void lobbyListPress(const char *listboxName, int row, Rml::Event &ev);
	void lobbyExit(const char *tab);	// GO's Back, then this tab once the hub is the welcome menu again
	void lobbySendLine(Rml::Event &ev);

	void onLobbyRefresh(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyCreate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyGamePress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyGameActivate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbySort(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbySearchChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyFilterChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void lobbyShowFilter();	// Ronin @feature 19/12/2026 DX9: GO's Filters menu: the saved filter, and a pick saved
	void lobbySaveFilter(int mode, int toggle, bool clear);
	void onLobbyFilterMenu(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyFilterMode(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyFilterToggle(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyFilterClear(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyRoomChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyChatCommitted(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyChatKey(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);		// Ronin @feature 01/01/2027 DX9: GO's name completion
	void onLobbySend(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyChatPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyChatHover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 18/12/2026 DX9
	void onLobbyPlayerPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLobbyPlayerHover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 04/12/2026 DX9: GO's card

	bool m_lobbyMode = false;			// the page stands for GO's lobby menu
	Rml::String m_lobbyExitTab;			// the tab a way out of the lobby asked for
	size_t m_lobbyGamesSignature = 0;	// each list is rebuilt only when what GO shows changed
	size_t m_lobbyFiltersSignature = 0;
	size_t m_lobbyRoomsSignature = 0;
	size_t m_lobbyChatSignature = 0;
	size_t m_lobbyPlayersSignature = 0;

	void fillMotd();
	void fillFactionStats();
	void requestFactionStats();
	void requestPlayerCard();
	void setBuddiesCount(int numNotifications);
	void leaveToMainMenu();

	// Ronin @feature 22/11/2026 DX9: My Persona as the hub's left panel: what GO's PopupPlayerInfo.wnd shows the player beyond the
	// card - the battle honors, and Log Out (its Delete Account button, relabelled for the local player).
	void fillHonors(const RmlGOPersona &persona);
	static void confirmedLogOut();

	// Ronin @feature 22/11/2026 DX9: Quick Match as a tab of the hub, GenOnlineQuickMatchMenu.cpp's search without its screen.
	// The search lives as long as the hub: Home and Quick Match share it; Custom Match and Main Menu ask to cancel it first.
	enum QmState { QM_IDLE, QM_STARTING, QM_SEARCHING, QM_MATCH_FOUND };
	void qmReset();					// the log's opening lines, the playlists and maps (on show, when no search runs)
	void qmFillMaps();
	void qmPollQueue();		// Ronin @feature 18/12/2026 DX9: GO's pollQueue() and drawQueue()'s text
	void qmFillOptions();			// army, colour, max disconnects: GO's populateQMSideComboBox() and friends
	void qmUpdateArmy();			// the playlist decides whether the army is the player's to pick
	void qmMapsChanged();
	void qmUpdateMapsText();
	void qmSavePrefs();
	void qmLog(const Rml::String &text, int color);
	void qmSetState(QmState state);
	void qmCancelSearch();
	bool qmBusy() const { return m_qmState != QM_IDLE; }
	void qmRegisterCallbacks();
	void qmDeregisterCallbacks();
	static void qmConfirmedToLobby();	// message box answers
	static void qmConfirmedToMainMenu();

	void onBackPressed(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	// Ronin @feature 02/12/2026 DX9: GO's name change, as its user section's pencil and field (GenOnlineUserSection.cpp).
	void onNameEdit(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onNameCommitted(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void openNameEdit();
	void closeNameEdit();
	void submitName(const Rml::String &text);
	bool m_nameFocusPending = false;	// the field is made by its data-if on the next update: focus it then
	void onMotdLink(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 01/01/2027 DX9: a MOTD link
	unsigned m_motdLinkOpenedAt = 0;
	void onHome(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQuickMatch(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMyInfo(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCustomMatch(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onBuddies(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onFeedback(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 17/12/2026 DX9: GO's feedback screen
	void onLogOut(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmStart(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmStop(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmWiden(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmPlaylistChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmSideChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmMapToggle(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmMapHover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmAllMaps(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onQmNoMaps(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::Context *m_context = nullptr;
	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	RmlHqStatus m_hq;			// .hq-header status
	unsigned m_opening = 0;		// a stats reply for an earlier opening is dropped
	bool m_raiseBoxes = false;	// GenOnlineWelcomeMenuUpdate()'s raiseMessageBoxes
	// Ronin @feature 02/12/2026 DX9: the MOTD's images (GenOnlineMotdImages): asked for once per MOTD revision, as GO's hub does
	// (its Prune drops every request in flight); one that arrives refills the MOTD on the next frame.
	struct MotdImage
	{
		Rml::String name;
		int width = 0;
		int height = 0;
	};
	std::map<std::string, MotdImage> m_motdImages;
	int m_motdRevision = -1;
	bool m_motdDirty = false;

	QmState m_qmState = QM_IDLE;
	bool m_qmWidenAvailable = false;	// once per search; the matchmaker's requeue gives it back
	bool m_qmEloPending = false;		// the log's Elo line comes with the player card's stats
	int m_qmLogCount = 0;
	int m_qmScrollFrames = 0;			// frames left to hold the log at its newest line
	unsigned m_qmTimeoutStart = 0;		// GenOnlineQuickMatchMenu.cpp's match-found timeout and start countdown
	int m_qmTimeoutMs = 0;
	int m_qmCountdownMs = 0;
	int m_qmCountdownLastSecond = 0;
	int m_qmQueue = -1;					// Ronin @feature 18/12/2026 DX9: GO's quickmatchQueue, -1 until a reply
	unsigned m_qmQueueNextPoll = 0;

	// One message-of-the-day line, coloured as the .wnd's listbox colours it. Ronin @feature 22/11/2026 DX9: isSection is a
	// server "===== Title =====" line, shown as a heading.
	struct MotdLineModel
	{
		Rml::String text;
		Rml::String rml;			// Ronin @feature 02/12/2026 DX9: GO's markup (colour, bold, headings) as RmlUi spans
		Rml::String image;			// GO's cached MOTD image (a mapped image name), empty for a text row
		Rml::String imageWidth = "0dp";
		Rml::String imageHeight = "0dp";
		Rml::String colorHex;
		Rml::String align = "left";	// Ronin @feature 01/01/2027 DX9: GO's side for the row: left, center or right
		Rml::String link;			// the web address its text opens, empty without one
		bool isHeading = false;
		bool isSection = false;
		bool used = true;	// grow-only storage, see RmlGrowOnlyList.h; hidden via data-if when false
	};

	// One army's daily win rate: the .wnd's PercentXxx checkbox (its silver medallion and SIDE: name).
	struct FactionStatModel
	{
		Rml::String icon;
		Rml::String tooltipText;
		Rml::String percentText;
		bool used = true;
	};

	// Ronin @feature 22/11/2026 DX9: one entry of a Quick Match setup list (playlist, army, colour, disconnects), its map list
	// (position = the map's place in the playlist, what StartMatchmaking() takes) and its progress log.
	struct QmOptionModel
	{
		Rml::String label;
		Rml::String colorHex;
		int value = 0;
		bool used = true;
	};

	struct QmMapModel
	{
		Rml::String file;
		Rml::String name;
		Rml::String players;
		bool selected = false;
		int index = 0;
		int position = 0;
		bool used = true;
	};

	struct QmLogLineModel
	{
		Rml::String text;
		Rml::String colorHex;
		bool used = true;
	};

	// One battle honor: GO's populateBattleHonors() medal, its tooltip split into the title and the line under it.
	struct HonorModel
	{
		Rml::String image;
		Rml::String title;
		Rml::String text;
		bool gained = false;
		bool used = true;
	};

	// Ronin @feature 29/11/2026 DX9: Custom Match rows - a game of GO's list (its row, its lobby's flags and ping), a member of the
	// selected game, a room chat line, a player in the room.
	struct LobbyGameModel
	{
		Rml::String name;
		Rml::String host;
		Rml::String map;
		Rml::String players;		// GO's "2/4"
		Rml::String nameColor;		// GO's row colour where it means something (a friend's game, another version); else empty
		Rml::String playersColor;	// GO's full / almost full colours
		Rml::String eacImage;		// GO's shield for an Easy Anti-Cheat game, dimmed without it here
		bool locked = false;
		bool observers = false;
		bool stats = false;
		int pingBars = 0;			// GO's five bars
		Rml::String pingClass;		// good, ok, bad
		bool selected = false;
		int index = 0;				// GO's list row
		bool used = true;
	};

	struct LobbyMemberModel
	{
		Rml::String name;
		bool host = false;
		bool human = true;
		bool used = true;
	};

	struct LobbyLineModel
	{
		Rml::String text;
		Rml::String rml;			// Ronin @feature 02/12/2026 DX9: GO's line with its colour and style spans (RmlGOChatRml)
		Rml::String color;
		int index = 0;
		bool used = true;
	};

	struct LobbyPlayerModel
	{
		Rml::String name;
		Rml::String rml;			// Ronin @bugfix 18/12/2026 DX9: GO's styled name (role box, clan, bold name, #tag) as RML
		Rml::String heading;		// Ronin @feature 18/12/2026 DX9: GO's group heading row (FRIENDS · 2), empty for a player
		Rml::String color;
		Rml::String dot;			// Ronin @feature 02/12/2026 DX9: GO's presence dot colour, empty without one
		Rml::String rank;			// GO's rank icon in the row
		bool selected = false;
		int index = 0;
		bool used = true;
	};

	// Ronin @feature 22/11/2026 DX9: the hub's model - the MOTD in three lists, the record as separate numbers, the badge count,
	// the open tab and the Quick Match panel.
	struct Model
	{
		Rml::String tab = "home";			// home, qm, persona (My Persona's panel), or custom (GO's lobby menu, hidden)
		int buddiesCount = 0;
		bool showFeedback = false;			// Ronin @feature 17/12/2026 DX9: GO's Send feedback, while its service takes feedback
		Rml::String feedbackLabel;
		Rml::Vector<HonorModel> honors;
		Rml::String honorsText;
		Rml::Vector<MotdLineModel> motdIntro;	// before the first section
		Rml::Vector<MotdLineModel> motdLeft;	// the sections, in two columns
		Rml::Vector<MotdLineModel> motdRight;
		Rml::Vector<FactionStatModel> factionStats;	// a row per side: the side, then its three generals
		// Ronin @feature 20/12/2026 DX9: GO's counts row (GlobalStats): online, lobbies, in a match, matches today; "-" unknown
		Rml::String countOnline = "-", countLobbies = "-", countInMatch = "-", countMatchesToday = "-";

		// The player card: the .wnd's RankBorder cluster plus the career record PopupPlayerInfo.wnd shows.
		bool rankAtMax = false;
		Rml::String rankProgressWidthStyle = "0%";	// data-style-width can't bind a raw number
		Rml::String rankImageName;
		bool showFactionImage = false;
		Rml::String factionImageName;
		Rml::String rankText;
		Rml::String nextRankText;
		bool hasStats = false;
		// Ronin @feature 02/12/2026 DX9: GO's name change (its user section's pencil): the field over the name, GO's refusal under it.
		bool nameEditing = false;
		Rml::String nameEditText;
		Rml::String nameError;
		Rml::String gamesText;
		Rml::String quickMatchText;
		Rml::String eloText;
		Rml::String monthlyEloText;
		Rml::String winsText;
		Rml::String lossesText;
		Rml::String winPercentText;
		Rml::String bestStreakText;
		Rml::String streakLabelText;
		Rml::String streakValueText;

		// Quick Match. GO's setup panel as GO sets it: ladder, max ping, max disconnects and colour stay off ("not supported in
		// GO"); the army opens for a playlist that lets players choose it.
		Rml::Vector<QmOptionModel> qmPlaylists;
		int qmPlaylist = 0;
		Rml::Vector<QmOptionModel> qmSides;
		int qmSide = -1;
		bool qmArmyEnabled = false;
		Rml::Vector<QmOptionModel> qmColors;
		int qmColor = 0;
		Rml::Vector<QmOptionModel> qmDisconnects;
		int qmMaxDisconnects = 0;
		Rml::Vector<QmMapModel> qmMaps;
		Rml::String qmMapsText;
		Rml::String qmQueueLabel;		// Ronin @feature 18/12/2026 DX9: GO's queue count, "In queue" and "3 players"
		Rml::String qmQueueText;
		Rml::Vector<QmLogLineModel> qmLog;
		bool qmSearching = false;		// Cancel in Start's place
		bool qmStartEnabled = false;
		bool qmStopEnabled = true;
		bool qmWidenEnabled = false;
		bool qmSetupEnabled = true;
		bool qmLocked = false;			// a match is being set up: no way out until it starts, requeues or times out

		// Ronin @feature 29/11/2026 DX9: Custom Match - GO's games list, its search, filter and sort, the selected game's card,
		// the room's chat and players. lobbyBusy: GO's lobby menu is closing, its presses are spent.
		Rml::Vector<LobbyGameModel> lobbyGames;
		int lobbyGameCount = 0;
		Rml::String lobbyNotice;		// GO's notice row ("Searching for public lobbies...")
		Rml::String lobbySearch;
		Rml::Vector<QmOptionModel> lobbyFilters;
		int lobbyFilter = 0;
		bool lobbyFilterShown = false;	// Ronin @bugfix 02/12/2026 DX9: GO's 01/12 list hides its game-mode filter
		// Ronin @feature 19/12/2026 DX9: GO's Filters menu (GenOnlineLobbyFilterMenu.cpp) over the saved lobby.filters
		bool lobbyFilterOpen = false;
		int lobbyFilterMode = 0;			// GenOnlineLobbyMode, 0 every kind
		bool lobbyFilterToggles[5] = {};	// open slots, no password, Easy Anti-Cheat, record stats, Zero Hour only
		int lobbyFilterCount = 0;			// ActiveCount()
		Rml::String lobbyFilterLabel = "Filters";
		Rml::Vector<QmOptionModel> lobbyRooms;
		int lobbyRoom = 0;
		Rml::String lobbySort;			// map, players, ping, or empty for GO's newest first
		bool lobbySortDesc = false;
		bool lobbyBusy = false;
		bool lobbyJoinEnabled = false;
		Rml::String lobbyIconLock;
		Rml::String lobbyIconObserver;
		Rml::String lobbyIconStats;
		bool lobbyDetails = false;		// a game is selected: its card in the player card's place
		Rml::String lobbyDetailName;
		Rml::String lobbyDetailHost;
		Rml::String lobbyDetailPing;
		Rml::String lobbyDetailPingClass;
		Rml::String lobbyDetailMap;
		Rml::String lobbyDetailMapFile;
		Rml::String lobbyDetailPlayers;
		Rml::String lobbyDetailCash;
		Rml::String lobbyDetailSuperweapons;
		Rml::String lobbyDetailObservers;
		Rml::String lobbyDetailStats;
		Rml::String lobbyDetailAnticheat;
		Rml::String lobbyDetailCamera;		// Ronin @feature 19/12/2026 DX9: GO's game card's camera height and armies
		Rml::String lobbyDetailArmies;
		Rml::Vector<LobbyMemberModel> lobbyMembers;
		Rml::Vector<LobbyLineModel> lobbyChat;
		Rml::String lobbyChatText;
		Rml::String lobbyChatHint;		// Ronin @feature 01/01/2027 DX9: the grey rest of a name behind it
		Rml::Vector<LobbyPlayerModel> lobbyPlayers;
		int lobbyPlayerCount = 0;
	} m_model;

	RmlGrowOnlyList<MotdLineModel> m_motdIntroRows;
	RmlGrowOnlyList<MotdLineModel> m_motdLeftRows;
	RmlGrowOnlyList<MotdLineModel> m_motdRightRows;
	RmlGrowOnlyList<FactionStatModel> m_factionRows;
	RmlGrowOnlyList<QmOptionModel> m_playlistRows;
	RmlGrowOnlyList<QmOptionModel> m_sideRows;
	RmlGrowOnlyList<QmOptionModel> m_colorRows;
	RmlGrowOnlyList<QmOptionModel> m_disconnectRows;
	RmlGrowOnlyList<QmMapModel> m_mapRows;
	RmlGrowOnlyList<HonorModel> m_honorRows;
	RmlGrowOnlyList<LobbyGameModel> m_lobbyGameRows;
	RmlGrowOnlyList<LobbyMemberModel> m_lobbyMemberRows;
	RmlGrowOnlyList<QmOptionModel> m_lobbyFilterRows;
	RmlGrowOnlyList<QmOptionModel> m_lobbyRoomRows;
	RmlGrowOnlyList<LobbyLineModel> m_lobbyChatRows;
	RmlGrowOnlyList<LobbyPlayerModel> m_lobbyPlayerRows;
};

// Registry entry point (see RmlUiManager::registerScreens()).
void OpenRmlOnlineWelcomeScreen();
void CloseRmlOnlineWelcomeScreen();
