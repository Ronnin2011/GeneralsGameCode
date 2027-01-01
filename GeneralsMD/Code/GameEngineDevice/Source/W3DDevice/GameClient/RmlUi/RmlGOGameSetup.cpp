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

// Ronin @feature 30/11/2026 DX9: GO's game setup in RmlUi. GenOnlineGameSetupMenu.cpp keeps running its .wnd; this hides it, draws the
// game GO holds (GameSetupData, as the LAN screen) and makes each change through GO's controls the way GO's local API does
// (GenOnlineGameSetupMenuStatsLobby(), LocalApiLobby.cpp): a combo entry selected, a button pressed, its handler doing the rest.
#include "W3DDevice/GameClient/RmlUi/RmlGOGameSetup.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOMapSelect.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOPlayerCard.h"	// Ronin @feature 04/12/2026 DX9: GO's hover card
#include "GameClient/GenOnlineMiniProfile.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/GenOnlineGame.h"
#include "GameNetwork/GenOnline/GenOnlineLobbyInterface.h"
#include "GameNetwork/GenOnline/GenOnlineModeration.h"
#include "GameNetwork/GenOnline/GenOnlineSocialInterface.h"
#include "GameNetwork/GenOnline/NetworkMesh.h"

#include "Common/AudioAffect.h"
#include "Common/AudioEventInfo.h"
#include "Common/AudioEventRTS.h"
#include "Common/GameAudio.h"
#include "Common/LocalApiLobby.h"
#include "Common/MultiplayerSettings.h"
#include "Common/NameKeyGenerator.h"
#include "Common/OptionPreferences.h"
#include "Common/PlayerTemplate.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GenOnlineFeedbackDialog.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/GUI/GUICallbacks/Menus/GameSetupData.h"
#include "GameClient/IMEManager.h"
#include "GameClient/MapUtil.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameClient/Shell.h"
#include "GameClient/WindowLayout.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/GameSpy/PeerDefs.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "W3DDevice/GameClient/RmlUi/RmlChatInput.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatCompletion.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOCommunicator.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>

extern void GenOnlineCloseRightClickMenus();	// GenOnlineBuddyOverlay.cpp: a click elsewhere closes GO's right-click menu

namespace
{
	// The registry's key: not a .wnd path, so the shell still builds GO's setup .wnd.
	const char *const kSetupKey = "RmlUi/GOGameSetup";
	const char *const kSetupLayout = "Menus/GenOnlineGameOptionsMenu.wnd";
	const char *const kSetupLayout12 = "Menus/GenOnlineGameOptionsMenu12.wnd";
	const char *const kSetupRoot = "GameSpyGameOptionsMenu.wnd:GameSpyGameOptionsMenuParent";
	const char *const kChatList = "GameSpyGameOptionsMenu.wnd:ListboxChatWindowGameSpyGameSetup";
	const char *const kChatEntry = "GameSpyGameOptionsMenu.wnd:TextEntryChat";
	const char *const kNoColorHex = "transparent";

	GameWindow *child(GameWindow *root, const char *name)
	{
		return TheWindowManager->winGetWindowFromId(root, TheNameKeyGenerator->nameToKey(AsciiString(name)));
	}

	GameWindow *rowButton(GameWindow *root, const char *kind, int slot)
	{
		char name[64];
		_snprintf_s(name, sizeof(name), _TRUNCATE, "GameSpyGameOptionsMenu.wnd:Button%s%d", kind, slot);
		return root != nullptr ? child(root, name) : nullptr;
	}

	bool shown(GameWindow *window)
	{
		return window != nullptr && !window->winIsHidden();
	}

	// LocalApiLobby.cpp's usable(): a control the player could operate now (shown and enabled).
	bool usable(GameWindow *window)
	{
		return window != nullptr && !window->winIsHidden() && window->winGetEnabled();
	}

	bool inside(GameWindow *window, GameWindow *root)
	{
		for (; window != nullptr; window = window->winGetParent())
			if (window == root)
				return true;
		return false;
	}

	// GO's Init focuses its chat entry and the IME manager follows it, taking every WM_CHAR ahead of RmlUi (RmlGOGamePopup.cpp).
	void releaseKeyboard(GameWindow *root)
	{
		if (inside(TheWindowManager->winGetFocus(), root))
			TheWindowManager->winSetFocus(nullptr);
		if (TheIMEManager != nullptr && inside(TheIMEManager->getWindow(), root))
			TheIMEManager->attach(nullptr);
	}

	Rml::String rgbToHex(UnsignedInt rgb)
	{
		char hex[8];
		_snprintf_s(hex, sizeof(hex), _TRUNCATE, "#%02X%02X%02X", (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
		return Rml::String(hex);
	}

	// playerTemplateComboBoxTooltip()'s text, as RmlLanGameSetupScreen.cpp shows it.
	Rml::String factionTooltipFor(Int playerTemplate)
	{
		if (playerTemplate == PLAYERTEMPLATE_RANDOM)
			return unicodeToUtf8(TheGameText->fetch("TOOLTIP:BioStrategyLong_Random"));
		const PlayerTemplate *tmpl = playerTemplate >= 0 && ThePlayerTemplateStore ? ThePlayerTemplateStore->getNthPlayerTemplate(playerTemplate) : nullptr;
		return tmpl ? unicodeToUtf8(TheGameText->fetch(tmpl->getTooltip())) : Rml::String();
	}

	// A combo's entries: its list's text and each entry's item data.
	void comboEntries(GameWindow *combo, std::vector<std::pair<Rml::String, int>> &out)
	{
		out.clear();
		GameWindow *list = combo != nullptr ? GadgetComboBoxGetListBox(combo) : nullptr;
		if (list == nullptr)
			return;
		const Int count = GadgetComboBoxGetLength(combo);
		for (Int i = 0; i < count; ++i)
			out.push_back(std::make_pair(unicodeToUtf8(GadgetListBoxGetText(list, i, 0)), (int)(intptr_t)GadgetComboBoxGetItemData(combo, i)));
	}

	void addSignature(std::wstring &signature, int value)
	{
		signature += (wchar_t)(value & 0xFFFF);
		signature += (wchar_t)((value >> 16) & 0xFFFF);
	}

	void addSignature(std::wstring &signature, const UnicodeString &text)
	{
		signature += text.str();
		signature += L'\x1F';
	}

	void addSignature(std::wstring &signature, const AsciiString &text)
	{
		for (const char *c = text.str(); *c != '\0'; ++c)
			signature += (wchar_t)(unsigned char)*c;
		signature += L'\x1F';
	}

	// WOLRefreshConnectionIndicators(): a remote human's link - connecting, a warning when it failed, else 1..5 bars.
	int connectionCode(GenOnlineGame *game, Int slotIndex, Int localSlot)
	{
		GenOnlineGameSlot *slot = game != nullptr ? game->getGameSpySlot(slotIndex) : nullptr;
		if (slot == nullptr || !slot->isHuman() || slotIndex == localSlot)
			return 0;
		NetworkMesh *mesh = GenOnlineServicesManager::GetNetworkMesh();
		PlayerConnection *connection = mesh != nullptr ? mesh->GetConnectionForUser(slot->m_userID) : nullptr;
		if (connection == nullptr)
			return -1;
		const EConnectionState state = connection->GetState();
		if (state == EConnectionState::CONNECTION_FAILED || state == EConnectionState::CONNECTION_DISCONNECTED)
			return -2;
		const int bars = connection->ComputeConnectionRating();
		return state != EConnectionState::CONNECTED_DIRECT || bars < 0 ? -1 : bars;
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

	// GO's screen and its controls, for a change made now; FALSE while GO's screen opens, leaves, starts or shows its map list.
	bool usableScreen(StatsLobbyScreen &screen)
	{
		return GenOnlineGameSetupMenuStatsLobby(screen) && screen.game != nullptr && screen.blocked == nullptr && !screen.game->isGameInProgress();
	}
}

//-------------------------------------------------------------------------------------------------
RmlGOGameSetup &RmlGOGameSetup::instance()
{
	static RmlGOGameSetup s_setup;
	return s_setup;
}

// GO's setup is the shell's top (ModernUI): the page stands for it, its root hidden. Gone (back to the lobby, into the game): closed.
void RmlGOGameSetup::tick()
{
	RmlGOGameSetup &setup = instance();
	GameWindow *root = nullptr;
	WindowLayout *top = TheShell != nullptr ? TheShell->top() : nullptr;
	// Ronin @bugfix 01/12/2026 DX9: the match start's hideShell() keeps GO's setup on top of the stack; an inactive shell is gone.
	// Ronin @bugfix 18/12/2026 DX9: GO's lobby opens the 12-row variant for every online game (12 slots); same window names.
	if (TheWindowManager != nullptr && top != nullptr && TheShell->isShellActive()
		&& (top->getFilename().compareNoCase(kSetupLayout) == 0 || top->getFilename().compareNoCase(kSetupLayout12) == 0)
		&& RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd")))
		root = child(nullptr, kSetupRoot);
	if (root == nullptr)
	{
		if (setup.isVisible())
			RmlUiScreenRegistry::close(AsciiString(kSetupKey));
		setup.m_root = nullptr;
		return;
	}
	// The map select is a page of its own over GO's screen: this one waits behind it, and opens again (refreshed) after it.
	if (RmlGOMapSelect::instance().isVisible())
	{
		if (setup.isVisible())
			RmlUiScreenRegistry::close(AsciiString(kSetupKey));
		return;
	}

	if (!setup.isVisible())
		RmlUiScreenRegistry::open(AsciiString(kSetupKey));
	if (!setup.isVisible())
		return;	// no page (its document did not load): GO's own screen stays up
	releaseKeyboard(root);
	if (!root->winIsHidden())
		root->winHide(TRUE);	// its gadgets stay, unseen: GO's code still fills and reads them
	if (root != setup.m_root)
	{
		setup.m_root = root;
		setup.m_slotsSignature = setup.m_chatSignature = setup.m_infoSignature = 0;
		setup.m_model.chatText.clear();
		setup.m_model.showUnused = false;
		setup.m_model.colorPopoverSlot = -1;
		if (setup.m_modelHandle)
			setup.m_modelHandle.DirtyAllVariables();
	}
	setup.m_hq.refresh(setup.m_modelHandle);
	setup.read(root);
}

void RmlGOGameSetup::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("gogamesetup");
	if (constructor)
	{
		m_hq.bind(constructor);

		Rml::StructHandle<OptionModel> optionHandle = constructor.RegisterStruct<OptionModel>();
		if (optionHandle)
		{
			optionHandle.RegisterMember("value", &OptionModel::value);
			optionHandle.RegisterMember("label", &OptionModel::label);
			optionHandle.RegisterMember("swatch", &OptionModel::swatch);
			optionHandle.RegisterMember("icon", &OptionModel::icon);
			optionHandle.RegisterMember("taken", &OptionModel::taken);
		}
		constructor.RegisterArray<Rml::Vector<OptionModel>>();

		Rml::StructHandle<SlotRowModel> rowHandle = constructor.RegisterStruct<SlotRowModel>();
		if (rowHandle)
		{
			rowHandle.RegisterMember("slot_index", &SlotRowModel::slotIndex);
			rowHandle.RegisterMember("occupant_state", &SlotRowModel::occupantState);
			rowHandle.RegisterMember("is_occupied", &SlotRowModel::isOccupied);
			rowHandle.RegisterMember("is_human_occupant", &SlotRowModel::isHumanOccupant);
			rowHandle.RegisterMember("occupant_label", &SlotRowModel::occupantLabel);
			rowHandle.RegisterMember("can_edit_occupant", &SlotRowModel::canEditOccupant);
			rowHandle.RegisterMember("can_faction", &SlotRowModel::canFaction);
			rowHandle.RegisterMember("can_color", &SlotRowModel::canColor);
			rowHandle.RegisterMember("can_team", &SlotRowModel::canTeam);
			rowHandle.RegisterMember("can_edit", &SlotRowModel::canEdit);
			rowHandle.RegisterMember("player_name", &SlotRowModel::playerName);
			rowHandle.RegisterMember("player_rml", &SlotRowModel::playerRml);
			rowHandle.RegisterMember("name_color", &SlotRowModel::nameColor);
			rowHandle.RegisterMember("player_template", &SlotRowModel::playerTemplate);
			rowHandle.RegisterMember("faction_label", &SlotRowModel::factionLabel);
			rowHandle.RegisterMember("faction_tooltip", &SlotRowModel::factionTooltip);
			rowHandle.RegisterMember("faction_options", &SlotRowModel::factionOptions);
			rowHandle.RegisterMember("color", &SlotRowModel::color);
			rowHandle.RegisterMember("color_hex", &SlotRowModel::colorHex);
			rowHandle.RegisterMember("color_name", &SlotRowModel::colorName);
			rowHandle.RegisterMember("color_options", &SlotRowModel::colorOptions);
			rowHandle.RegisterMember("team_number", &SlotRowModel::teamNumber);
			rowHandle.RegisterMember("start_position", &SlotRowModel::startPosition);
			rowHandle.RegisterMember("accepted", &SlotRowModel::accepted);
			rowHandle.RegisterMember("has_map", &SlotRowModel::hasMap);
			rowHandle.RegisterMember("is_host_slot", &SlotRowModel::isHostSlot);
			rowHandle.RegisterMember("is_local", &SlotRowModel::isLocal);
			rowHandle.RegisterMember("can_kick", &SlotRowModel::canKick);
			rowHandle.RegisterMember("conn_state", &SlotRowModel::connState);
			rowHandle.RegisterMember("conn_bars", &SlotRowModel::connBars);
			rowHandle.RegisterMember("unused", &SlotRowModel::unused);
			rowHandle.RegisterMember("group_head", &SlotRowModel::groupHead);
			rowHandle.RegisterMember("group_team", &SlotRowModel::groupTeam);
			rowHandle.RegisterMember("fold_head", &SlotRowModel::foldHead);
		}
		constructor.RegisterArray<Rml::Vector<SlotRowModel>>();

		Rml::StructHandle<StartMarkerModel> markerHandle = constructor.RegisterStruct<StartMarkerModel>();
		if (markerHandle)
		{
			markerHandle.RegisterMember("position", &StartMarkerModel::position);
			markerHandle.RegisterMember("x_style", &StartMarkerModel::xStyle);
			markerHandle.RegisterMember("y_style", &StartMarkerModel::yStyle);
			markerHandle.RegisterMember("is_occupied", &StartMarkerModel::isOccupied);
			markerHandle.RegisterMember("slot_number", &StartMarkerModel::slotNumber);
			markerHandle.RegisterMember("color_hex", &StartMarkerModel::colorHex);
			markerHandle.RegisterMember("tooltip", &StartMarkerModel::tooltip);
			markerHandle.RegisterMember("used", &StartMarkerModel::used);
		}
		constructor.RegisterArray<Rml::Vector<StartMarkerModel>>();

		Rml::StructHandle<LineModel> lineHandle = constructor.RegisterStruct<LineModel>();
		if (lineHandle)
		{
			lineHandle.RegisterMember("text", &LineModel::text);
			lineHandle.RegisterMember("rml", &LineModel::rml);
			lineHandle.RegisterMember("color", &LineModel::color);
			lineHandle.RegisterMember("index", &LineModel::index);
			lineHandle.RegisterMember("used", &LineModel::used);
		}
		constructor.RegisterArray<Rml::Vector<LineModel>>();

		Rml::StructHandle<InfoModel> infoHandle = constructor.RegisterStruct<InfoModel>();
		if (infoHandle)
		{
			infoHandle.RegisterMember("label", &InfoModel::label);
			infoHandle.RegisterMember("value", &InfoModel::value);
			infoHandle.RegisterMember("used", &InfoModel::used);
		}
		constructor.RegisterArray<Rml::Vector<InfoModel>>();
		constructor.RegisterArray<Rml::Vector<Rml::String>>();

		constructor.Bind("slots", &m_model.slots);
		constructor.Bind("start_markers", &m_model.startMarkers);
		constructor.Bind("game_name", &m_model.gameName);
		constructor.Bind("map_name", &m_model.mapName);
		constructor.Bind("map_display_name", &m_model.mapDisplayName);
		constructor.Bind("map_found", &m_model.mapFound);
		constructor.Bind("map_num_players", &m_model.mapNumPlayers);
		constructor.Bind("team_mode", &m_model.teamMode);
		constructor.Bind("team_count", &m_model.teamCount);	// Ronin @feature 19/12/2026 DX9: GO's teams (GameSetupOptionsData::m_teamCount)
		constructor.Bind("unused_count", &m_model.unusedCount);
		constructor.Bind("show_unused", &m_model.showUnused);
		constructor.Bind("color_popover_slot", &m_model.colorPopoverSlot);
		constructor.Bind("is_host", &m_model.isHost);
		constructor.Bind("local_accepted", &m_model.localAccepted);
		constructor.Bind("start_blockers", &m_model.startBlockers);
		constructor.Bind("cash_options", &m_model.cashOptions);
		constructor.Bind("starting_cash", &m_model.startingCash);
		constructor.Bind("cash_enabled", &m_model.cashEnabled);
		constructor.Bind("cash_text", &m_model.cashText);	// Ronin @feature 19/12/2026 DX9
		constructor.Bind("camera_text", &m_model.cameraText);
		constructor.Bind("camera_shown", &m_model.cameraShown);
		constructor.Bind("camera_enabled", &m_model.cameraEnabled);
		constructor.Bind("camera_label", &m_model.cameraLabel);
		constructor.Bind("superweapons", &m_model.superweapons);
		constructor.Bind("superweapons_enabled", &m_model.superweaponsEnabled);
		constructor.Bind("observers", &m_model.observers);
		constructor.Bind("observers_shown", &m_model.observersShown);
		constructor.Bind("observers_enabled", &m_model.observersEnabled);
		constructor.Bind("observers_label", &m_model.observersLabel);
		constructor.Bind("limit_armies", &m_model.limitArmies);
		constructor.Bind("limit_armies_shown", &m_model.limitArmiesShown);
		constructor.Bind("limit_armies_enabled", &m_model.limitArmiesEnabled);
		constructor.Bind("limit_armies_label", &m_model.limitArmiesLabel);
		constructor.Bind("info", &m_model.info);
		constructor.Bind("start_label", &m_model.startLabel);
		constructor.Bind("start_enabled", &m_model.startEnabled);
		constructor.Bind("back_enabled", &m_model.backEnabled);
		constructor.Bind("select_map_enabled", &m_model.selectMapEnabled);
		constructor.Bind("edit_lobby_shown", &m_model.editLobbyShown);
		constructor.Bind("edit_lobby_enabled", &m_model.editLobbyEnabled);
		constructor.Bind("social_enabled", &m_model.socialEnabled);
		constructor.Bind("social_count", &m_model.socialCount);
		constructor.Bind("countdown", &m_model.countdown);
		constructor.Bind("chat_lines", &m_model.chatLines);
		constructor.Bind("chat_text", &m_model.chatText);
		constructor.Bind("chat_hint", &m_model.chatHint);	// Ronin @feature 01/01/2027 DX9

		constructor.BindEventCallback("occupant_changed", &RmlGOGameSetup::onOccupantChanged, this);
		constructor.BindEventCallback("occupant_picked", &RmlGOGameSetup::onOccupantPicked, this);
		constructor.BindEventCallback("fill_ai", &RmlGOGameSetup::onFillAI, this);
		constructor.BindEventCallback("faction_changed", &RmlGOGameSetup::onFactionChanged, this);
		constructor.BindEventCallback("color_picked", &RmlGOGameSetup::onColorPicked, this);
		constructor.BindEventCallback("team_picked", &RmlGOGameSetup::onTeamPicked, this);
		constructor.BindEventCallback("marker_clicked", &RmlGOGameSetup::onMarkerClicked, this);
		constructor.BindEventCallback("marker_mousedown", &RmlGOGameSetup::onMarkerMouseDown, this);
		constructor.BindEventCallback("kick", &RmlGOGameSetup::onKick, this);
		constructor.BindEventCallback("slot_hover", &RmlGOGameSetup::onSlotHover, this);	// Ronin @feature 04/12/2026 DX9
		constructor.BindEventCallback("ban", &RmlGOGameSetup::onBan, this);
		constructor.BindEventCallback("cash_picked", &RmlGOGameSetup::onCashPicked, this);
		constructor.BindEventCallback("cash_selected", &RmlGOGameSetup::onCashSelected, this);
		constructor.BindEventCallback("camera_committed", &RmlGOGameSetup::onCameraCommitted, this);
		constructor.BindEventCallback("cash_typed", &RmlGOGameSetup::onCashTyped, this);	// Ronin @feature 19/12/2026 DX9
		constructor.BindEventCallback("superweapons_changed", &RmlGOGameSetup::onSuperweaponsChanged, this);
		constructor.BindEventCallback("observers_changed", &RmlGOGameSetup::onObserversChanged, this);
		constructor.BindEventCallback("limit_armies_changed", &RmlGOGameSetup::onLimitArmiesChanged, this);
		constructor.BindEventCallback("select_map", &RmlGOGameSetup::onSelectMap, this);
		constructor.BindEventCallback("edit_lobby", &RmlGOGameSetup::onEditLobby, this);
		constructor.BindEventCallback("social", &RmlGOGameSetup::onSocial, this);
		constructor.Bind("show_feedback", &m_model.showFeedback);	// Ronin @feature 17/12/2026 DX9: GO's feedback screen
		constructor.Bind("feedback_label", &m_model.feedbackLabel);
		constructor.BindEventCallback("feedback", &RmlGOGameSetup::onFeedback, this);
		constructor.BindEventCallback("start", &RmlGOGameSetup::onStart, this);
		constructor.BindEventCallback("back", &RmlGOGameSetup::onBackPressed, this);
		constructor.BindEventCallback("chat_committed", &RmlGOGameSetup::onChatCommitted, this);
		constructor.BindEventCallback("chat_key", &RmlGOGameSetup::onChatKey, this);	// Ronin @feature 01/01/2027 DX9
		constructor.BindEventCallback("send", &RmlGOGameSetup::onSend, this);
		constructor.BindEventCallback("chat_press", &RmlGOGameSetup::onChatPress, this);
		constructor.BindEventCallback("chat_activate", &RmlGOGameSetup::onChatActivate, this);	// Ronin @feature 18/12/2026 DX9
		constructor.BindEventCallback("chat_hover", &RmlGOGameSetup::onChatHover, this);
		constructor.Bind("suggest_map", &m_model.suggestMap);
		constructor.Bind("select_map_label", &m_model.selectMapLabel);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/OnlineGameSetup.rml");
}

void RmlGOGameSetup::open()
{
	load();
	if (!m_document)
		return;
	m_slotsSignature = m_chatSignature = m_infoSignature = 0;
	if (!m_document->IsVisible())
		m_document->Show();
	m_document->PullToFront();
	m_hq.refresh(m_modelHandle, true);
}

void RmlGOGameSetup::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
	m_model.colorPopoverSlot = -1;
}

bool RmlGOGameSetup::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlGOGameSetup::back()
{
	pressNamed("GameSpyGameOptionsMenu.wnd:ButtonBack");
}

//-------------------------------------------------------------------------------------------------
void RmlGOGameSetup::read(GameWindow *root)
{
	readChat(child(root, kChatList));
	readInfo(child(root, "GameSpyGameOptionsMenu.wnd:ListboxInfo"));

	// Ronin @feature 01/01/2027 DX9: the rest of the name or command being typed
	const Rml::String hint = RmlGOChatHint(child(root, kChatEntry), m_document);
	if (hint != m_model.chatHint)
	{
		m_model.chatHint = hint;
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("chat_hint");
	}

	StatsLobbyScreen screen;
	if (!GenOnlineGameSetupMenuStatsLobby(screen) || screen.game == nullptr)
		return;	// GO's screen is opening or leaving: the page holds as it is
	readControls(screen, root);

	// What the rows and rules show, and GO's controls' states behind them: rebuilt when any of it changed.
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	GenOnlineGame *game = lobby != nullptr ? lobby->GetCurrentGame() : nullptr;
	std::wstring signature;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		GameSlot *slot = screen.game->getSlot(i);
		if (slot == nullptr)
			continue;
		addSignature(signature, (int)slot->getState());
		addSignature(signature, slot->getName());
		addSignature(signature, screen.comboPlayer[i] != nullptr ? GadgetComboBoxGetText(screen.comboPlayer[i]) : UnicodeString::TheEmptyString);
		addSignature(signature, slot->getPlayerTemplate());
		addSignature(signature, slot->getColor());
		addSignature(signature, slot->getTeamNumber());
		addSignature(signature, slot->getStartPos());
		addSignature(signature, (slot->isAccepted() ? 1 : 0) | (slot->hasMap() ? 2 : 0) | (usable(screen.comboPlayer[i]) ? 4 : 0)
			| (usable(screen.comboTemplate[i]) ? 8 : 0) | (usable(screen.comboColor[i]) ? 16 : 0) | (usable(screen.comboTeam[i]) ? 32 : 0)
			| (shown(rowButton(root, "Kick", i)) ? 64 : 0));
		addSignature(signature, screen.comboTemplate[i] != nullptr ? GadgetComboBoxGetLength(screen.comboTemplate[i]) : 0);
		addSignature(signature, screen.comboColor[i] != nullptr ? GadgetComboBoxGetLength(screen.comboColor[i]) : 0);
		addSignature(signature, connectionCode(game, i, screen.localSlot));
	}
	addSignature(signature, screen.game->getMap());
	addSignature(signature, (int)screen.game->getStartingCash().countMoney());
	addSignature(signature, (screen.isHost ? 1 : 0) | (screen.blocked != nullptr ? 2 : 0) | (usable(screen.comboStartingCash) ? 4 : 0)
		| (usable(screen.checkLimitSuperweapons) ? 8 : 0)
		| (screen.checkLimitSuperweapons != nullptr && GadgetCheckBoxIsChecked(screen.checkLimitSuperweapons) ? 16 : 0));
	addSignature(signature, screen.localSlot);
	// Ronin @bugfix 02/12/2026 DX9: GO's 01/12 setup - the camera height as a number field, Allow Observers and Limit Armies as boxes.
	GameWindow *camera = child(root, "GameSpyGameOptionsMenu.wnd:TextEntryMaxCameraHeight");
	if (camera != nullptr)
		addSignature(signature, GadgetTextEntryGetText(camera));
	addSignature(signature, (usable(camera) ? 1 : 0) | (shown(camera) ? 2 : 0));
	for (const char *name : { "GameSpyGameOptionsMenu.wnd:CheckBoxAllowObservers", "GameSpyGameOptionsMenu.wnd:CheckBoxLimitArmies" })
	{
		GameWindow *box = child(root, name);
		addSignature(signature, (box != nullptr && GadgetCheckBoxIsChecked(box) ? 1 : 0) | (usable(box) ? 2 : 0) | (shown(box) ? 4 : 0));
	}
	if (lobby != nullptr)
		addSignature(signature, UnicodeString(from_utf8(lobby->GetCurrentLobby().name).c_str()));
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_slotsSignature)
		return;
	m_slotsSignature = hash;
	rebuild(screen, root);
}

// GameSetupData's snapshot of GO's game (RmlLanGameSetupScreen::refreshFromGameState()'s rows), with what each slot's controls in
// GO's screen allow: its own army list, the colours its list offers, whether this machine may change it.
void RmlGOGameSetup::rebuild(const StatsLobbyScreen &screen, GameWindow *root)
{
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	GenOnlineGame *game = lobby != nullptr ? lobby->GetCurrentGame() : nullptr;
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	const bool allowObservers = game != nullptr && game->getAllowObservers();
	GameSetupData data = GameSetupData::build(screen.game, allowObservers ? TRUE : FALSE);

	m_model.isHost = screen.isHost != FALSE;
	m_model.gameName = lobby != nullptr ? Rml::String(lobby->GetCurrentLobby().name) : Rml::String();
	m_model.localAccepted = false;

	std::vector<std::pair<Rml::String, int>> entries;
	Rml::Vector<SlotRowModel> rows;
	for (size_t i = 0; i < data.m_slots.size() && i < (size_t)MAX_SLOTS; ++i)
	{
		const GameSetupSlotRow &base = data.m_slots[i];
		GameSlot *slot = screen.game->getSlot((Int)i);
		SlotRowModel row;
		row.slotIndex = (int)i;
		row.occupantState = (int)base.m_state;
		row.isOccupied = base.m_state != SLOT_OPEN && base.m_state != SLOT_CLOSED;
		row.isHumanOccupant = base.m_state == SLOT_PLAYER;
		row.occupantLabel = unicodeToUtf8(base.m_name);
		row.playerName = unicodeToUtf8(base.m_name);
		// Ronin @feature 18/12/2026 DX9: the name as GO's slot combo shows it - role box, clan tag, #tag for a shared name.
		const UnicodeString styled = row.isHumanOccupant && screen.comboPlayer[i] != nullptr ? GadgetComboBoxGetText(screen.comboPlayer[i]) : UnicodeString::TheEmptyString;
		row.playerRml = RmlGOChatRml(styled.isEmpty() ? base.m_name : styled);
		row.canEditOccupant = screen.isHost && (Int)i != screen.localSlot && !row.isHumanOccupant && usable(screen.comboPlayer[i]);
		row.canFaction = usable(screen.comboTemplate[i]);
		row.canColor = usable(screen.comboColor[i]);
		row.canTeam = usable(screen.comboTeam[i]);
		row.canEdit = row.canFaction || row.canColor || row.canTeam;
		row.playerTemplate = base.m_playerTemplate;
		row.factionTooltip = factionTooltipFor(base.m_playerTemplate);
		row.color = base.m_color;
		row.colorHex = kNoColorHex;
		row.teamNumber = base.m_teamNumber;
		row.startPosition = base.m_startPosition;
		row.accepted = slot != nullptr && slot->isAccepted();
		row.hasMap = slot == nullptr || slot->hasMap();
		row.isHostSlot = i == 0 && row.isHumanOccupant;
		row.isLocal = (Int)i == screen.localSlot;
		row.canKick = shown(rowButton(root, "Kick", (int)i));
		if (row.isLocal)
			m_model.localAccepted = row.accepted;

		// GenOnlineDisplaySlotList()'s name colours: a friend, a blocked player.
		GenOnlineGameSlot *goSlot = game != nullptr ? game->getGameSpySlot((Int)i) : nullptr;
		if (row.isHumanOccupant && goSlot != nullptr && social != nullptr)
		{
			if (social->IsUserFriend(goSlot->m_userID))
				row.nameColor = RmlChatColorHex(GameSpyColor[GSCOLOR_PLAYER_BUDDY]);
			else if (social->IsUserIgnored(goSlot->m_userID))
				row.nameColor = RmlChatColorHex(GameSpyColor[GSCOLOR_PLAYER_IGNORED]);
		}
		const int connection = connectionCode(game, (Int)i, screen.localSlot);
		row.connState = connection == 0 ? "" : connection == -1 ? "connecting" : connection == -2 ? "warning" : "bars";
		row.connBars = connection > 0 ? connection : 0;

		// The army list GO's combo holds for this slot (observers for humans when allowed, the three sides under Limit Armies).
		comboEntries(screen.comboTemplate[i], entries);
		if (entries.empty())
			for (const GameSetupFactionOption &faction : data.m_options.m_factionOptions)
				entries.push_back(std::make_pair(unicodeToUtf8(faction.m_displayName), faction.m_playerTemplate));
		bool current = false;
		for (const std::pair<Rml::String, int> &entry : entries)
		{
			OptionModel option;
			option.value = entry.second;
			option.label = entry.first;
			for (const GameSetupFactionOption &faction : data.m_options.m_factionOptions)
				if (faction.m_playerTemplate == entry.second)
					option.icon = faction.m_iconImage.str();
			current = current || option.value == row.playerTemplate;
			if (option.value == row.playerTemplate)
				row.factionLabel = option.label;
			row.factionOptions.push_back(option);
		}
		if (!current)
		{
			// A select must hold its value (RmlUi sends a phantom change for one it lacks).
			OptionModel option;
			option.value = row.playerTemplate;
			for (const GameSetupFactionOption &faction : data.m_options.m_factionOptions)
				if (faction.m_playerTemplate == row.playerTemplate)
				{
					option.label = unicodeToUtf8(faction.m_displayName);
					option.icon = faction.m_iconImage.str();
				}
			row.factionLabel = option.label;
			row.factionOptions.push_back(option);
		}

		// The whole palette in one order (the swatches never move); taken = GO's list for this slot does not offer it.
		comboEntries(screen.comboColor[i], entries);
		for (const GameSetupColorOption &color : data.m_options.m_colorOptions)
		{
			if (color.m_color == base.m_color)
			{
				row.colorName = unicodeToUtf8(color.m_name);
				if (color.m_color >= 0)
					row.colorHex = rgbToHex(color.m_rgb);
			}
			bool offered = false;
			if (!entries.empty())
			{
				for (const std::pair<Rml::String, int> &entry : entries)
					offered = offered || entry.second == color.m_color;
			}
			else
			{
				for (Int choice : base.m_colorChoices)
					offered = offered || choice == color.m_color;
			}
			OptionModel option;
			option.value = color.m_color;
			option.label = unicodeToUtf8(color.m_name);
			option.swatch = color.m_color >= 0 ? rgbToHex(color.m_rgb) : Rml::String(kNoColorHex);
			option.taken = !offered;
			row.colorOptions.push_back(option);
		}
		rows.push_back(row);
	}

	// The list's order: in capacity first (grouped by team in team mode), unused ones folded last.
	std::vector<GameSetupSlotRow> bases(data.m_slots.begin(), data.m_slots.end());
	Bool teamMode = FALSE;
	Int unusedCount = 0;
	m_model.slots.clear();
	for (const GameSetupDisplayRow &at : GameSetupData::displayOrder(bases, data.m_options, &teamMode, &unusedCount))
	{
		if (at.m_slot < 0 || at.m_slot >= (Int)rows.size())
			continue;
		SlotRowModel row = rows[at.m_slot];
		row.unused = at.m_unused == TRUE;
		row.groupHead = at.m_groupHead == TRUE;
		row.groupTeam = at.m_groupTeam;
		row.foldHead = at.m_foldHead == TRUE;
		m_model.slots.push_back(row);
	}
	m_model.teamMode = teamMode == TRUE;
	m_model.teamCount = data.m_options.m_teamCount;
	m_model.unusedCount = unusedCount;
	m_model.mapNumPlayers = data.m_options.m_mapFound ? data.m_options.m_mapNumPlayers : 0;

	m_model.startBlockers.clear();
	if (m_model.isHost)
		for (const UnicodeString &reason : GameSetupData::startBlockers(screen.game, TRUE))
			m_model.startBlockers.push_back(unicodeToUtf8(reason));

	m_model.startMarkers.clear();
	for (const GameSetupStartPositionMarker &marker : data.m_options.m_startPositionMarkers)
	{
		StartMarkerModel model;
		model.position = marker.m_position;
		model.used = marker.m_used == TRUE;
		char x[16], y[16];
		_snprintf_s(x, sizeof(x), _TRUNCATE, "%.3f%%", marker.m_xFraction * 100.0f);
		_snprintf_s(y, sizeof(y), _TRUNCATE, "%.3f%%", marker.m_yFraction * 100.0f);
		model.xStyle = x;
		model.yStyle = y;
		model.isOccupied = model.used && marker.m_occupantSlot >= 0;
		model.slotNumber = model.isOccupied ? marker.m_occupantSlot + 1 : 0;
		model.colorHex = rgbToHex(model.isOccupied ? marker.m_occupantColor : 0xFFFFFF);
		model.tooltip = unicodeToUtf8(GameSetupData::startPositionTooltip(marker));
		m_model.startMarkers.push_back(model);
	}

	m_model.mapName = data.m_options.m_mapName.str();
	m_model.mapDisplayName = unicodeToUtf8(data.m_options.m_mapDisplayName);
	m_model.mapFound = data.m_options.m_mapFound == TRUE;

	// GO's rules: its starting cash list (the amount in each entry's data), its camera heights, the superweapon box.
	comboEntries(screen.comboStartingCash, entries);
	m_model.cashOptions.clear();
	for (const std::pair<Rml::String, int> &entry : entries)
	{
		OptionModel option;
		option.value = entry.second;
		option.label = entry.first;
		m_model.cashOptions.push_back(option);
	}
	m_model.startingCash = (int)screen.game->getStartingCash().countMoney();
	m_model.cashEnabled = usable(screen.comboStartingCash);
	// Ronin @feature 19/12/2026 DX9: a typed amount GO's list lacks joins it (an unmatched select value fires a phantom change,
	// which would pick another amount); the typed field takes the amount only when it changed, so typing survives a rebuild.
	bool listed = false;
	for (const OptionModel &option : m_model.cashOptions)
		listed = listed || option.value == m_model.startingCash;
	if (!listed && m_model.startingCash > 0)
	{
		UnicodeString label;
		label.format(TheGameText->fetch("GUI:StartingMoneyFormat"), (UnsignedInt)m_model.startingCash);
		OptionModel option;
		option.value = m_model.startingCash;
		option.label = unicodeToUtf8(label);
		m_model.cashOptions.push_back(option);
	}
	if (m_model.startingCash != m_cashShown)
	{
		m_cashShown = m_model.startingCash;
		m_model.cashText = std::to_string(m_model.startingCash);
	}

	// Ronin @bugfix 02/12/2026 DX9: GO's 01/12 setup - the camera height is a number field GO keeps on the lobby's value, and the
	// host's Allow Observers and Limit Armies are its boxes.
	GameWindow *camera = child(root, "GameSpyGameOptionsMenu.wnd:TextEntryMaxCameraHeight");
	GameWindow *cameraLabel = child(root, "GameSpyGameOptionsMenu.wnd:MaxCameraHeightLabel");
	m_model.cameraText = camera != nullptr ? unicodeToUtf8(GadgetTextEntryGetText(camera)) : Rml::String();
	m_model.cameraShown = shown(camera);
	m_model.cameraEnabled = usable(camera);
	m_model.cameraLabel = cameraLabel != nullptr ? unicodeToUtf8(GadgetStaticTextGetText(cameraLabel)) : Rml::String();

	m_model.superweapons = screen.checkLimitSuperweapons != nullptr && GadgetCheckBoxIsChecked(screen.checkLimitSuperweapons);
	m_model.superweaponsEnabled = usable(screen.checkLimitSuperweapons);
	GameWindow *observers = child(root, "GameSpyGameOptionsMenu.wnd:CheckBoxAllowObservers");
	m_model.observers = observers != nullptr && GadgetCheckBoxIsChecked(observers);
	m_model.observersShown = shown(observers);
	m_model.observersEnabled = usable(observers);
	m_model.observersLabel = observers != nullptr ? unicodeToUtf8(observers->winGetText()) : Rml::String();
	GameWindow *limitArmies = child(root, "GameSpyGameOptionsMenu.wnd:CheckBoxLimitArmies");
	m_model.limitArmies = limitArmies != nullptr && GadgetCheckBoxIsChecked(limitArmies);
	m_model.limitArmiesShown = shown(limitArmies);
	m_model.limitArmiesEnabled = usable(limitArmies);
	m_model.limitArmiesLabel = limitArmies != nullptr ? unicodeToUtf8(limitArmies->winGetText()) : Rml::String();

	if (m_modelHandle)
	{
		for (const char *variable : { "slots", "start_markers", "game_name", "map_name", "map_display_name", "map_found", "map_num_players",
			"team_mode", "team_count", "unused_count", "is_host", "local_accepted", "start_blockers", "cash_options", "starting_cash", "cash_enabled", "cash_text",
			"camera_text", "camera_shown", "camera_enabled", "camera_label", "superweapons", "superweapons_enabled",
			"observers", "observers_shown", "observers_enabled", "observers_label", "limit_armies", "limit_armies_shown",
			"limit_armies_enabled", "limit_armies_label" })
			m_modelHandle.DirtyVariable(variable);
	}
}

// UpdateStartControls()'s buttons as GO sets them each frame, and the match start countdown.
void RmlGOGameSetup::readControls(const StatsLobbyScreen &screen, GameWindow *root)
{
	GameWindow *back = child(root, "GameSpyGameOptionsMenu.wnd:ButtonBack");
	GameWindow *editLobby = child(root, "GameSpyGameOptionsMenu.wnd:ButtonEditLobby");
	const bool locked = screen.blocked != nullptr;
	set(m_modelHandle, "start_label", m_model.startLabel, screen.buttonStart != nullptr ? unicodeToUtf8(screen.buttonStart->winGetText()) : Rml::String());
	set(m_modelHandle, "start_enabled", m_model.startEnabled, usable(screen.buttonStart) && !locked);
	set(m_modelHandle, "back_enabled", m_model.backEnabled, usable(back) && !locked);
	set(m_modelHandle, "select_map_enabled", m_model.selectMapEnabled, usable(screen.buttonSelectMap) && !locked);
	// Ronin @feature 18/12/2026 DX9: GO's map suggestions - a player's button, "Suggest map (12s)" while the limit runs.
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	set(m_modelHandle, "suggest_map", m_model.suggestMap, lobby != nullptr && lobby->CanSuggestMap());
	set(m_modelHandle, "select_map_label", m_model.selectMapLabel,
		screen.buttonSelectMap != nullptr ? unicodeToUtf8(screen.buttonSelectMap->winGetText()) : Rml::String());
	set(m_modelHandle, "edit_lobby_shown", m_model.editLobbyShown, shown(editLobby));
	set(m_modelHandle, "edit_lobby_enabled", m_model.editLobbyEnabled, usable(editLobby) && !locked);
	// Ronin @feature 01/12/2026 DX9: Social as GO's Communicator button (GO hides it for its dock, so its enable state only).
	GameWindow *communicator = child(root, "GameSpyGameOptionsMenu.wnd:ButtonCommunicator");
	set(m_modelHandle, "social_enabled", m_model.socialEnabled, (communicator == nullptr || communicator->winGetEnabled()) && !locked);
	set(m_modelHandle, "social_count", m_model.socialCount, RmlGOCommunicator::notificationCount());
	// Ronin @feature 17/12/2026 DX9: GenOnlineUpdateMenuFeedbackButton()'s show/hide, checked each update as GO's
	if (m_model.feedbackLabel.empty())
		set(m_modelHandle, "feedback_label", m_model.feedbackLabel, unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOFeedbackEscMenu", L"Send feedback")));
	set(m_modelHandle, "show_feedback", m_model.showFeedback, GenOnlineFeedbackAvailable() == TRUE);

	int countdown = -1;
	if (TheGenOnlineGame != nullptr && TheGenOnlineGame->GetStartPhase() == EStartPhase::Countdown)
	{
		const int64_t remaining = TheGenOnlineGame->GetCountdownRemainingMs();
		countdown = remaining > 0 ? (int)((remaining + 999) / 1000) : 0;
	}
	// Ronin @feature 02/12/2026 DX9: a beep with each second of the countdown (GO's own setup posts its chat line only): the
	// beep of our own (Data/INI/SoundEffects/RoninUI.ini, played once; the game's beeps were a tick or a looping alarm).
	if (countdown > 0 && countdown != m_model.countdown && TheAudio != nullptr)
	{
		AudioEventRTS beep("RoninCountdownBeep");
		TheAudio->getInfoForAudioEvent(&beep);
		// Ronin @bugfix 03/12/2026 DX9: the shell map's scripts duck effects to 5% behind the menus and lift the GUI sounds
		// back by override; the beep is lifted out of the duck the same way, so it follows the SFX setting alone.
		const Real setting = OptionPreferences().getSoundVolume() / 100.0f;
		const Real current = TheAudio->getVolume(AudioAffect_Sound);
		if (beep.getAudioEventInfo() != nullptr && current > 0.0f && current < setting)
			beep.setVolume(beep.getAudioEventInfo()->m_volume * setting / current);
		TheAudio->addAudioEvent(&beep);
	}
	set(m_modelHandle, "countdown", m_model.countdown, countdown);
}

// The setup chat as GO's list holds it; lines come at the end, or the list starts over.
void RmlGOGameSetup::readChat(GameWindow *listbox)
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
		addSignature(signature, GadgetListBoxGetTextAndColor(listbox, &color, row, 0));
		addSignature(signature, (int)color);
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
		line.rml = RmlGOChatLineRml(text);
		line.color = RmlChatColorHex(color);
		line.index = row;
	}
	m_chatRows.endUpdate();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("chat_lines");
}

// GO's Game panel (stats, anti-cheat, ready): each row's label and value, as GO rewrites them.
void RmlGOGameSetup::readInfo(GameWindow *listbox)
{
	if (listbox == nullptr)
		return;
	const Int count = GadgetListBoxGetNumEntries(listbox);
	std::wstring signature;
	for (Int row = 0; row < count; ++row)
	{
		addSignature(signature, GadgetListBoxGetText(listbox, row, 0));
		addSignature(signature, GadgetListBoxGetNumColumns(listbox) > 2 ? GadgetListBoxGetText(listbox, row, 2) : UnicodeString::TheEmptyString);
	}
	const size_t hash = std::hash<std::wstring>()(signature);
	if (hash == m_infoSignature)
		return;
	m_infoSignature = hash;

	m_infoRows.beginUpdate();
	for (Int row = 0; row < count; ++row)
	{
		InfoModel &info = m_infoRows.next();
		info.label = unicodeToUtf8(GadgetListBoxGetText(listbox, row, 0));
		info.value = GadgetListBoxGetNumColumns(listbox) > 2 ? unicodeToUtf8(GadgetListBoxGetText(listbox, row, 2)) : Rml::String();
	}
	m_infoRows.endUpdate();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("info");
}

//-------------------------------------------------------------------------------------------------
// The press a click on the button sends its owner (GadgetPushButton: GBM_SELECTED, or GBM_SELECTED_RIGHT for the right button).
void RmlGOGameSetup::press(GameWindow *button, bool right)
{
	if (button == nullptr)
		return;
	TheWindowManager->winSendSystemMsg(button->winGetOwner(), right ? GBM_SELECTED_RIGHT : GBM_SELECTED, (WindowMsgData)button,
		button->winGetWindowId());
}

void RmlGOGameSetup::pressNamed(const char *name)
{
	GameWindow *button = m_root != nullptr ? child(m_root, name) : nullptr;
	if (usable(button))
		press(button);
}

// LocalApiLobby.cpp's comboItemWithData() and GadgetComboBoxSetSelectedPos(): GO's GCM_SELECTED handler applies the change.
bool RmlGOGameSetup::selectComboData(GameWindow *combo, int data)
{
	if (!usable(combo))
		return false;
	const Int count = GadgetComboBoxGetLength(combo);
	for (Int i = 0; i < count; ++i)
	{
		if ((int)(intptr_t)GadgetComboBoxGetItemData(combo, i) != data)
			continue;
		Int current = -1;
		GadgetComboBoxGetSelectedPos(combo, &current);
		if (current != i)
			GadgetComboBoxSetSelectedPos(combo, i);
		return true;
	}
	return false;
}

// The line to GO's chat entry, then its GEM_EDIT_DONE: GO's slash commands, or the line to the lobby.
void RmlGOGameSetup::sendLine(Rml::Event &ev)
{
	GameWindow *entry = m_root != nullptr ? child(m_root, kChatEntry) : nullptr;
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

//-------------------------------------------------------------------------------------------------
// The host's occupant list for an AI, open or closed slot: its entry number is the SlotState (LocalApiLobby.cpp's changeSlotState()).
// A select whose value equals the slot's state is RmlUi's echo, not a pick.
void RmlGOGameSetup::onOccupantChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (args.empty() || value.empty() || !usableScreen(screen) || !screen.isHost)
		return;
	const int slot = args[0].Get<int>();
	const int state = atoi(value.c_str());
	if (slot < 0 || slot >= MAX_SLOTS || slot == screen.localSlot || state < SLOT_OPEN || state > SLOT_BRUTAL_AI)
		return;
	GameSlot *gameSlot = screen.game->getSlot(slot);
	if (gameSlot == nullptr || gameSlot->isHuman() || (int)gameSlot->getState() == state || !usable(screen.comboPlayer[slot]))
		return;
	GadgetComboBoxSetSelectedPos(screen.comboPlayer[slot], state);
}

void RmlGOGameSetup::onOccupantPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.size() < 2 || !usableScreen(screen) || !screen.isHost)
		return;
	const int slot = args[0].Get<int>();
	const int state = args[1].Get<int>();
	if (slot < 0 || slot >= MAX_SLOTS || slot == screen.localSlot || state < SLOT_OPEN || state > SLOT_BRUTAL_AI)
		return;
	GameSlot *gameSlot = screen.game->getSlot(slot);
	if (gameSlot != nullptr && !gameSlot->isHuman() && (int)gameSlot->getState() != state && usable(screen.comboPlayer[slot]))
		GadgetComboBoxSetSelectedPos(screen.comboPlayer[slot], state);
}

// "Fill with AI": every open slot the map has room for, through each slot's own list.
void RmlGOGameSetup::onFillAI(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.empty() || !usableScreen(screen) || !screen.isHost)
		return;
	const int state = args[0].Get<int>();
	if (state < SLOT_EASY_AI || state > SLOT_BRUTAL_AI)
		return;
	const int capacity = m_model.mapNumPlayers > 0 ? m_model.mapNumPlayers : MAX_SLOTS;
	for (int slot = 0; slot < capacity && slot < MAX_SLOTS; ++slot)
	{
		GameSlot *gameSlot = screen.game->getSlot(slot);
		if (slot != screen.localSlot && gameSlot != nullptr && gameSlot->getState() == SLOT_OPEN && usable(screen.comboPlayer[slot]))
			GadgetComboBoxSetSelectedPos(screen.comboPlayer[slot], state);
	}
}

void RmlGOGameSetup::onFactionChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (args.empty() || value.empty() || !usableScreen(screen))
		return;
	const int slot = args[0].Get<int>();
	const int playerTemplate = atoi(value.c_str());
	if (slot < 0 || slot >= MAX_SLOTS || screen.game->getSlot(slot) == nullptr || screen.game->getSlot(slot)->getPlayerTemplate() == playerTemplate)
		return;
	selectComboData(screen.comboTemplate[slot], playerTemplate);
}

void RmlGOGameSetup::onColorPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.size() < 2 || !usableScreen(screen))
		return;
	const int slot = args[0].Get<int>();
	const int color = args[1].Get<int>();
	if (slot >= 0 && slot < MAX_SLOTS && screen.game->getSlot(slot) != nullptr && screen.game->getSlot(slot)->getColor() != color)
		selectComboData(screen.comboColor[slot], color);
}

void RmlGOGameSetup::onTeamPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.size() < 2 || !usableScreen(screen))
		return;
	const int slot = args[0].Get<int>();
	const int team = args[1].Get<int>();
	if (slot >= 0 && slot < MAX_SLOTS && screen.game->getSlot(slot) != nullptr && screen.game->getSlot(slot)->getTeamNumber() != team)
		selectComboData(screen.comboTeam[slot], team);
}

// A start spot is GO's ButtonMapStartPositionN: a left click takes it (or passes it on), a right click frees it.
void RmlGOGameSetup::onMarkerClicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.empty() || !usableScreen(screen) || screen.buttonStartPosition == nullptr)
		return;
	const int position = args[0].Get<int>();
	if (position >= 0 && position < MAX_SLOTS && usable(screen.buttonStartPosition[position]))
		press(screen.buttonStartPosition[position]);
}

void RmlGOGameSetup::onMarkerMouseDown(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.empty() || ev.GetParameter<int>("button", 0) != 1 || !usableScreen(screen) || screen.buttonStartPosition == nullptr)
		return;
	const int position = args[0].Get<int>();
	if (position >= 0 && position < MAX_SLOTS && usable(screen.buttonStartPosition[position]))
		press(screen.buttonStartPosition[position], true);
}

// Ronin @feature 04/12/2026 DX9: a player's name under the mouse: GO's hover card for the slot (its playerTooltip()).
void RmlGOGameSetup::onSlotHover(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GenOnlinePlayerCardInfo info;
	if (args.empty() || !GenOnlineGameSetupPlayerCardInfo(args[0].Get<int>(), info))
	{
		GenOnlineHidePlayerCard();
		return;
	}
	RmlGOPlayerCard::hoverRow(ev.GetCurrentElement(), info);
}

// GO's row buttons: Kick removes the player; Keep Out asks first (GO's message box) and bans.
void RmlGOGameSetup::onKick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.empty() || !usableScreen(screen))
		return;
	GameWindow *button = rowButton(m_root, "Kick", args[0].Get<int>());
	if (shown(button))
		press(button);
}

void RmlGOGameSetup::onBan(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.empty() || !usableScreen(screen))
		return;
	GameWindow *button = rowButton(m_root, "Ban", args[0].Get<int>());
	if (shown(button))
		press(button);
}

void RmlGOGameSetup::onCashPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	StatsLobbyScreen screen;
	if (args.empty() || !usableScreen(screen) || !screen.isHost)
		return;
	const int amount = args[0].Get<int>();
	if ((int)screen.game->getStartingCash().countMoney() != amount)
		selectComboData(screen.comboStartingCash, amount);
}

void RmlGOGameSetup::onCashSelected(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	StatsLobbyScreen screen;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (value.empty() || !usableScreen(screen) || !screen.isHost)
		return;
	const int amount = atoi(value.c_str());
	if ((int)screen.game->getStartingCash().countMoney() != amount)
		selectComboData(screen.comboStartingCash, amount);
}

// Ronin @feature 19/12/2026 DX9: GO's typed starting cash on Enter or blur: the digits into GO's field, then its GCM_SELECTED -
// GO's handleStartingCashSelection() rounds them to 5,000 and tells the lobby; the amount comes back here.
void RmlGOGameSetup::onCashTyped(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	StatsLobbyScreen screen;
	if ((ev.GetType() == "change" && !ev.GetParameter<bool>("linebreak", false)) || !usableScreen(screen) || !screen.isHost
		|| !usable(screen.comboStartingCash))
		return;
	std::wstring digits;
	for (const WideChar c : std::wstring(utf8ToUnicode(m_model.cashText).str()))
		if (c >= L'0' && c <= L'9')
			digits += c;
	m_cashShown = -1;
	m_slotsSignature = 0;
	if (digits.empty())
		return;
	GadgetComboBoxSetText(screen.comboStartingCash, UnicodeString(digits.c_str()));
	TheWindowManager->winSendSystemMsg(screen.comboStartingCash->winGetOwner(), GCM_SELECTED, (WindowMsgData)screen.comboStartingCash, 0);
}

// Ronin @bugfix 02/12/2026 DX9: Enter, or the field losing the focus: the number into GO's field, then its GEM_EDIT_DONE - GO's
// commitCameraHeight() clamps it to 100..1000, sets the lobby's height and shows the result, which comes back here.
void RmlGOGameSetup::onCameraCommitted(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	StatsLobbyScreen screen;
	GameWindow *entry = m_root != nullptr ? child(m_root, "GameSpyGameOptionsMenu.wnd:TextEntryMaxCameraHeight") : nullptr;
	if (ev.GetType() == "change" && !ev.GetParameter<bool>("linebreak", false))
		return;
	if (entry == nullptr || !usable(entry) || !usableScreen(screen))
		return;
	const UnicodeString typed = utf8ToUnicode(m_model.cameraText);
	if (typed.compare(GadgetTextEntryGetText(entry)) == 0)
		return;
	GadgetTextEntrySetText(entry, typed);
	TheWindowManager->winSendSystemMsg(entry->winGetOwner(), GEM_EDIT_DONE, (WindowMsgData)entry, 0);
	m_slotsSignature = 0;	// read GO's field again: it holds the height as GO took it
}

// Ronin @bugfix 02/12/2026 DX9: GO's box takes the page's state when it differs (a binding sync sends "change" too); its GBM_SELECTED
// runs GO's handler, which tells the lobby and keeps the choice for the next lobby.
void RmlGOGameSetup::setGoCheckBox(const char *name, bool checked)
{
	StatsLobbyScreen screen;
	GameWindow *box = m_root != nullptr ? child(m_root, name) : nullptr;
	if (box == nullptr || !usable(box) || !usableScreen(screen))
		return;
	if ((GadgetCheckBoxIsChecked(box) != FALSE) != checked)
		GadgetCheckBoxSetChecked(box, checked ? TRUE : FALSE);
	m_slotsSignature = 0;
}

void RmlGOGameSetup::onObserversChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	setGoCheckBox("GameSpyGameOptionsMenu.wnd:CheckBoxAllowObservers", ev.GetParameter<bool>("checked", false));
}

void RmlGOGameSetup::onLimitArmiesChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	setGoCheckBox("GameSpyGameOptionsMenu.wnd:CheckBoxLimitArmies", ev.GetParameter<bool>("checked", false));
}

// GO's box takes the page's state when it differs (a binding sync sends "change" too); its GBM_SELECTED runs GO's handler.
void RmlGOGameSetup::onSuperweaponsChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	StatsLobbyScreen screen;
	if (!usableScreen(screen) || !screen.isHost || !usable(screen.checkLimitSuperweapons))
		return;
	const bool checked = ev.GetParameter<bool>("checked", false);
	if ((GadgetCheckBoxIsChecked(screen.checkLimitSuperweapons) != FALSE) != checked)
		GadgetCheckBoxSetChecked(screen.checkLimitSuperweapons, checked ? TRUE : FALSE);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("superweapons");
}

// GO's map list (GenOnlineMapSelectMenu.wnd) opens over the page as its own window.
void RmlGOGameSetup::onSelectMap(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	StatsLobbyScreen screen;
	if (usableScreen(screen) && usable(screen.buttonSelectMap))
		press(screen.buttonSelectMap);
}

// The host's edit popup: GO's Create Game popup filled with the lobby, shown as the RmlUi card (RmlGOGamePopup).
void RmlGOGameSetup::onEditLobby(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	pressNamed("GameSpyGameOptionsMenu.wnd:ButtonEditLobby");
}

// Ronin @feature 01/12/2026 DX9: GO's Communicator, as the hub's Social; RmlGOCommunicator shows it over this page.
void RmlGOGameSetup::onSocial(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_model.socialEnabled)
		GameSpyToggleOverlay(GSOVERLAY_BUDDY);
}

// Ronin @feature 17/12/2026 DX9: GenOnlineGameSetupMenu.cpp's feedback button
void RmlGOGameSetup::onFeedback(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_model.showFeedback)
		GenOnlineOpenFeedbackDialog();	// RmlGOFeedbackBox draws it, modal, its description focused
}

void RmlGOGameSetup::onStart(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	StatsLobbyScreen screen;
	if (usableScreen(screen) && usable(screen.buttonStart))
		press(screen.buttonStart);
}

void RmlGOGameSetup::onBackPressed(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	back();
}

// Enter in the entry (the change event's linebreak), as the lobby chat.
// Ronin @feature 01/01/2027 DX9: any other change of the text is typing, which GO's name completion follows
void RmlGOGameSetup::onChatCommitted(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	const Rml::String text = ev.GetParameter<Rml::String>("value", m_model.chatText);
	if (!ev.GetParameter<bool>("linebreak", false))
	{
		RmlGOChatTyped(m_root != nullptr ? child(m_root, kChatEntry) : nullptr, text);
		return;
	}
	m_model.chatText = text;
	sendLine(ev);
}

// Ronin @feature 01/01/2027 DX9: Tab completes the name or command
void RmlGOGameSetup::onChatKey(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	RmlGOChatKey(m_root != nullptr ? child(m_root, kChatEntry) : nullptr, ev);
}

void RmlGOGameSetup::onSend(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	sendLine(ev);
}

// A chat line's right press: GO's message menu (its GLM_RIGHT_CLICKED with the row and the pointer).
void RmlGOGameSetup::onChatPress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GameWindow *listbox = m_root != nullptr ? child(m_root, kChatList) : nullptr;
	if (args.empty() || listbox == nullptr || ev.GetParameter<int>("button", 0) != 1)
		return;
	const int row = args[0].Get<int>();
	if (row < 0 || row >= GadgetListBoxGetNumEntries(listbox))
		return;
	GenOnlineCloseRightClickMenus();
	RightClickStruct rc;
	rc.mouseX = ev.GetParameter<int>("mouse_x", 0);
	rc.mouseY = ev.GetParameter<int>("mouse_y", 0);
	rc.pos = row;
	TheWindowManager->winSendSystemMsg(listbox->winGetOwner(), GLM_RIGHT_CLICKED, (WindowMsgData)listbox, (WindowMsgData)&rc);
}

// Ronin @feature 18/12/2026 DX9: a chat line's double click: GO's GLM_DOUBLE_CLICKED, where the host takes a suggested map.
void RmlGOGameSetup::onChatActivate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	GameWindow *listbox = m_root != nullptr ? child(m_root, kChatList) : nullptr;
	if (args.empty() || listbox == nullptr)
		return;
	const int row = args[0].Get<int>();
	if (row < 0 || row >= GadgetListBoxGetNumEntries(listbox))
		return;
	TheWindowManager->winSendSystemMsg(listbox->winGetOwner(), GLM_DOUBLE_CLICKED, (WindowMsgData)listbox, (WindowMsgData)row);
}

// Ronin @feature 18/12/2026 DX9: GO's chat tooltip: staff see a line's English text, or the text as written when it shows in English.
void RmlGOGameSetup::onChatHover(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	GameWindow *listbox = m_root != nullptr ? child(m_root, kChatList) : nullptr;
	GenOnlineLobbyInterface *lobby = GenOnlineServicesManager::GetInterface<GenOnlineLobbyInterface>();
	const int row = args.empty() ? -1 : args[0].Get<int>();
	if (listbox == nullptr || lobby == nullptr || row < 0 || row >= GadgetListBoxGetNumEntries(listbox) || ev.GetCurrentElement() == nullptr)
		return;
	std::string messageID;
	int64_t authorID = 0;
	UnicodeString tip;
	if (lobby->FindChatMessage((uint32_t)reinterpret_cast<uintptr_t>(GadgetListBoxGetItemData(listbox, row, 0)), messageID, authorID))
		tip = ChatTranslationTooltipOfMessage(messageID);
	ev.GetCurrentElement()->SetAttribute("data-tooltip-text", unicodeToUtf8(tip));
}
