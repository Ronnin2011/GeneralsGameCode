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

// Ronin @feature 31/10/2026 DX9: tintinhamans' (GeneralsGameCode, arctic/go/feat/rmlui), ported as he wrote it.
#include "W3DDevice/GameClient/RmlUi/RmlLanGameSetupScreen.h"
#include "W3DDevice/GameClient/RmlUi/RmlChatInput.h"

#include "Common/AsciiString.h"
#include "Common/MultiplayerSettings.h"
#include "Common/PlayerTemplate.h"
#include "Common/QuotedPrintable.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "Common/UserPreferences.h"
#include "GameClient/GameText.h"
#include "GameClient/GUI/GUICallbacks/Menus/LanGameSetupActions.h"
#include "GameClient/GUI/GUICallbacks/Menus/LanGameSetupData.h"
#include "GameClient/MapUtil.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameClient/Shell.h"
#include "W3DDevice/GameClient/RmlUi/RmlTransitionSounds.h"
#include "GameNetwork/FirewallHelper.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/LANAPICallbacks.h"
#include "GameNetwork/LANGameInfo.h"
#include "GameNetwork/LANPlayer.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"
#if defined(GENONLINE)
#include "GameClient/GenOnlineStartingCash.h"	// Ronin @feature 19/12/2026 DX9: GO's typed cash and camera height rules
#include "GameNetwork/GenOnline/GenOnlineDefines.h"
#include "GameNetwork/GenOnline/GenOnlineReadyLock.h"	// Ronin @feature 31/12/2026 GO: the 3 second lock
#include "GameNetwork/GenOnline/GenOnlineSlotValidation.h"
#endif

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <string>
#include <windows.h>

#include <Utility/algorithm_adapter.h>

//-------------------------------------------------------------------------------------------------
static Rml::String rgbToHex(UnsignedInt rgb)
{
	char hex[8];
	_snprintf_s(hex, sizeof(hex), _TRUNCATE, "#%02X%02X%02X",
		(rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
	return Rml::String(hex);
}

// Fallback for an unset/unmatched color, see RmlSkirmishSetupScreen.cpp's kNoColorHex.
static const char *const kNoColorHex = "transparent";

// Mirrors playerTemplateComboBoxTooltip()/playerTemplateListBoxTooltip() (LobbyUtils.cpp): the
// "Army Tooltip" text for a faction dropdown entry.
static Rml::String factionTooltipFor(Int playerTemplate)
{
	if (playerTemplate == PLAYERTEMPLATE_RANDOM)
		return unicodeToUtf8(TheGameText->fetch("TOOLTIP:BioStrategyLong_Random"));

	const PlayerTemplate *tmpl = ThePlayerTemplateStore ? ThePlayerTemplateStore->getNthPlayerTemplate(playerTemplate) : nullptr;
	if (tmpl)
		return unicodeToUtf8(TheGameText->fetch(tmpl->getTooltip()));
	return Rml::String();
}

// Mirrors playerTooltip()/setLANPlayerTooltip() (LanGameOptionsMenu.cpp): the LAN identity tooltip
// for an occupied human slot.
static Rml::String lanPlayerTooltipFor(LANPlayer *player)
{
	if (!player)
		return Rml::String();

	UnicodeString tooltip;
	if (!player->getLogin().isEmpty() || !player->getHost().isEmpty())
		tooltip.format(TheGameText->fetch("TOOLTIP:LANPlayer"), player->getLogin().str(), player->getHost().str());

#if defined(RTS_DEBUG)
	UnicodeString ip;
	ip.format(L" - %d.%d.%d.%d", PRINTF_IP_AS_4_INTS(player->getIP()));
	tooltip.concat(ip);
#endif

	return unicodeToUtf8(tooltip);
}

// Ronin @feature 31/12/2026 GO: UpdateSlotList()'s rule for a client's own fields: locked while ready (GO: for 3 seconds, and
// through the start countdown), or without a map the host cannot send. seconds: what is left of the 3.
static bool clientFieldsLocked(LANGameInfo *game, int &seconds)
{
	seconds = 0;
	const Int local = game ? game->getLocalSlotNum() : -1;
	if (local < 0 || game->amIHost())
		return false;
	const Int lockMs = GenOnlineReadyFieldLockMs(game);	// asked in every state: it also notes when the ready begins
	if (game->getConstSlot(local)->isAccepted() && lockMs != 0)
	{
		seconds = GenOnlineReadyLockSeconds(lockMs);
		return true;
	}
	if (game->getConstSlot(local)->hasMap() || !TheMapCache)
		return false;
	const MapMetaData *map = TheMapCache->findMap(game->getMap());
	return !(map ? !map->m_isOfficial : WouldMapTransfer(game->getMap()));
}

// Ronin @feature 31/12/2026 GO: LanGameOptionsMenu.cpp's savedObserver(): the last LAN game was watched
static bool savedObserver(LANPreferences &pref)
{
	LANPreferences::const_iterator saved = pref.find("PlayerTemplate");
	return saved != pref.end() && atoi(saved->second.str()) == PLAYERTEMPLATE_OBSERVER;
}

//-------------------------------------------------------------------------------------------------
RmlLanGameSetupScreen &RmlLanGameSetupScreen::instance()
{
	static RmlLanGameSetupScreen s_screen;
	return s_screen;
}

void RmlLanGameSetupScreen::load(Rml::Context *context)
{
	if (m_document)
		return;

	m_context = context;

	Rml::DataModelConstructor constructor = context->CreateDataModel("langamesetup");
	if (constructor)
	{
		m_hq.bind(constructor);

		// Registered before the slot rows, which hold a per-row list of these.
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
			rowHandle.RegisterMember("can_edit", &SlotRowModel::canEdit);
			rowHandle.RegisterMember("can_edit_occupant", &SlotRowModel::canEditOccupant);
			rowHandle.RegisterMember("can_pick", &SlotRowModel::canPick);	// Ronin @bugfix 31/12/2026 DX9
			rowHandle.RegisterMember("player_name", &SlotRowModel::playerName);
			rowHandle.RegisterMember("player_template", &SlotRowModel::playerTemplate);
			rowHandle.RegisterMember("faction_label", &SlotRowModel::factionLabel);
			rowHandle.RegisterMember("faction_tooltip", &SlotRowModel::factionTooltip);
			rowHandle.RegisterMember("color", &SlotRowModel::color);
			rowHandle.RegisterMember("color_hex", &SlotRowModel::colorHex);
			rowHandle.RegisterMember("color_name", &SlotRowModel::colorName);
			rowHandle.RegisterMember("color_options", &SlotRowModel::colorOptions);
			rowHandle.RegisterMember("team_number", &SlotRowModel::teamNumber);
			rowHandle.RegisterMember("start_position", &SlotRowModel::startPosition);
			rowHandle.RegisterMember("unused", &SlotRowModel::unused);
			rowHandle.RegisterMember("group_head", &SlotRowModel::groupHead);
			rowHandle.RegisterMember("group_team", &SlotRowModel::groupTeam);
			rowHandle.RegisterMember("fold_head", &SlotRowModel::foldHead);
			rowHandle.RegisterMember("accepted", &SlotRowModel::accepted);
			rowHandle.RegisterMember("has_map", &SlotRowModel::hasMap);
			rowHandle.RegisterMember("show_accept", &SlotRowModel::showAccept);
			rowHandle.RegisterMember("is_host_slot", &SlotRowModel::isHostSlot);
			rowHandle.RegisterMember("is_local", &SlotRowModel::isLocal);
			rowHandle.RegisterMember("can_manage", &SlotRowModel::canManage);	// Ronin @feature 19/12/2026 DX9
			rowHandle.RegisterMember("player_tooltip", &SlotRowModel::playerTooltip);
		}

		Rml::StructHandle<StartMarkerModel> markerHandle = constructor.RegisterStruct<StartMarkerModel>();
		if (markerHandle)
		{
			markerHandle.RegisterMember("position", &StartMarkerModel::position);
			markerHandle.RegisterMember("x_style", &StartMarkerModel::xStyle);
			markerHandle.RegisterMember("y_style", &StartMarkerModel::yStyle);
			markerHandle.RegisterMember("is_occupied", &StartMarkerModel::isOccupied);
			markerHandle.RegisterMember("slot_number", &StartMarkerModel::slotNumber);
			markerHandle.RegisterMember("tooltip", &StartMarkerModel::tooltip);
			markerHandle.RegisterMember("color_hex", &StartMarkerModel::colorHex);
			markerHandle.RegisterMember("used", &StartMarkerModel::used);
		}

		constructor.RegisterArray<Rml::Vector<SlotRowModel>>();
		constructor.RegisterArray<Rml::Vector<StartMarkerModel>>();
		constructor.RegisterArray<Rml::Vector<Rml::String>>();
		// Ronin @bugfix 31/10/2026 DX9: chat lines carry their colour (emotes, player colours)
		Rml::StructHandle<ChatLineModel> chatLineHandle = constructor.RegisterStruct<ChatLineModel>();
		if (chatLineHandle)
		{
			chatLineHandle.RegisterMember("text", &ChatLineModel::text);
			chatLineHandle.RegisterMember("color", &ChatLineModel::color);
		}
		constructor.RegisterArray<Rml::Vector<ChatLineModel>>();

		constructor.Bind("slots", &m_model.slots);
		constructor.Bind("start_markers", &m_model.startMarkers);
		constructor.Bind("faction_options", &m_model.factionOptions);
		constructor.Bind("starting_cash_options", &m_model.startingCashOptions);
		constructor.Bind("map_name", &m_model.mapName);
		constructor.Bind("map_display_name", &m_model.mapDisplayName);
		constructor.Bind("map_found", &m_model.mapFound);
		constructor.Bind("starting_cash", &m_model.startingCash);
		constructor.Bind("superweapons_restricted", &m_model.superweaponsRestricted);
		constructor.Bind("cash_text", &m_model.cashText);	// Ronin @feature 19/12/2026 DX9: GO's LAN rules
		constructor.Bind("camera_text", &m_model.cameraText);
		constructor.Bind("camera_label", &m_model.cameraLabel);
		constructor.Bind("limit_armies", &m_model.limitArmies);
		constructor.Bind("limit_armies_label", &m_model.limitArmiesLabel);
		constructor.Bind("allow_observers", &m_model.allowObservers);
		constructor.Bind("observers_label", &m_model.observersLabel);
		constructor.Bind("go_rules", &m_model.goRules);
		constructor.Bind("is_host", &m_model.isHost);
		constructor.Bind("map_num_players", &m_model.mapNumPlayers);
		constructor.Bind("team_mode", &m_model.teamMode);
		constructor.Bind("team_count", &m_model.teamCount);	// Ronin @feature 19/12/2026 DX9: GO's teams (GameSetupOptionsData::m_teamCount)
		constructor.Bind("unused_count", &m_model.unusedCount);
		constructor.Bind("show_unused", &m_model.showUnused);
		constructor.Bind("color_popover_slot", &m_model.colorPopoverSlot);
		constructor.Bind("start_blockers", &m_model.startBlockers);
		constructor.Bind("start_enabled", &m_model.startEnabled);
		constructor.Bind("game_name", &m_model.gameName);
		constructor.Bind("local_accepted", &m_model.localAccepted);
		constructor.Bind("local_locked", &m_locked);	// Ronin @feature 31/12/2026 GO
		constructor.Bind("accept_label", &m_model.acceptLabel);
		constructor.Bind("chat_lines", &m_model.chatLines);
		constructor.Bind("chat_entry_text", &m_model.chatEntryText);

		constructor.BindEventCallback("slot_occupant_changed", &RmlLanGameSetupScreen::onSlotOccupantChanged, this);
		constructor.BindEventCallback("slot_occupant_picked", &RmlLanGameSetupScreen::onSlotOccupantPicked, this);
		constructor.BindEventCallback("slot_color_picked", &RmlLanGameSetupScreen::onSlotColorPicked, this);
		constructor.BindEventCallback("slot_team_picked", &RmlLanGameSetupScreen::onSlotTeamPicked, this);
		constructor.BindEventCallback("starting_cash_picked", &RmlLanGameSetupScreen::onStartingCashPicked, this);
		constructor.BindEventCallback("starting_cash_selected", &RmlLanGameSetupScreen::onStartingCashSelected, this);
		constructor.BindEventCallback("slot_faction_changed", &RmlLanGameSetupScreen::onSlotFactionChanged, this);
		constructor.BindEventCallback("slot_color_changed", &RmlLanGameSetupScreen::onSlotColorChanged, this);
		constructor.BindEventCallback("slot_team_changed", &RmlLanGameSetupScreen::onSlotTeamChanged, this);
		constructor.BindEventCallback("start_marker_clicked", &RmlLanGameSetupScreen::onStartPositionMarkerClick, this);
		constructor.BindEventCallback("start_marker_mousedown", &RmlLanGameSetupScreen::onStartPositionMarkerMouseDown, this);
		constructor.BindEventCallback("starting_cash_changed", &RmlLanGameSetupScreen::onStartingCashChanged, this);
		constructor.BindEventCallback("superweapons_changed", &RmlLanGameSetupScreen::onSuperweaponsChanged, this);
		constructor.BindEventCallback("select_map", &RmlLanGameSetupScreen::onSelectMap, this);
		constructor.BindEventCallback("fill_ai", &RmlLanGameSetupScreen::onFillAI, this);
		constructor.BindEventCallback("start", &RmlLanGameSetupScreen::onStart, this);
		constructor.BindEventCallback("back", &RmlLanGameSetupScreen::onBackPressed, this);
		constructor.BindEventCallback("chat_entry_committed", &RmlLanGameSetupScreen::onChatEntryCommitted, this);
		constructor.BindEventCallback("send_emote", &RmlLanGameSetupScreen::onSendEmote, this);
		constructor.BindEventCallback("slot_remove", &RmlLanGameSetupScreen::onSlotRemove, this);	// Ronin @feature 19/12/2026 DX9
		constructor.BindEventCallback("slot_keep_out", &RmlLanGameSetupScreen::onSlotKeepOut, this);
		constructor.BindEventCallback("slot_make_host", &RmlLanGameSetupScreen::onSlotMakeHost, this);
		constructor.BindEventCallback("chat_line_dblclick", &RmlLanGameSetupScreen::onChatLineDoubleClick, this);
		constructor.BindEventCallback("cash_typed", &RmlLanGameSetupScreen::onCashTyped, this);
		constructor.BindEventCallback("camera_committed", &RmlLanGameSetupScreen::onCameraCommitted, this);
		constructor.BindEventCallback("limit_armies_changed", &RmlLanGameSetupScreen::onLimitArmiesChanged, this);
		constructor.BindEventCallback("observers_changed", &RmlLanGameSetupScreen::onObserversChanged, this);

		m_modelHandle = constructor.GetModelHandle();
	}

	m_document = TheRmlUiManager->loadScreen("Data/UI/LanGameOptions.rml");	// Ronin @feature 31/10/2026 DX9: our documents live in Data/UI
}

//-------------------------------------------------------------------------------------------------
void RmlLanGameSetupScreen::connectSignals()
{
	m_connections.disconnect();
	m_connections.add(LanGameSetupSignals::slotsChanged().connect([this](LANGameInfo *game) { onSlotsChanged(game); }));
	m_connections.add(LanGameSetupSignals::optionsChanged().connect([this](LANGameInfo *game) { onOptionsChanged(game); }));
	m_connections.add(LanGameSetupSignals::startButton().connect([this](Bool enabled) { onStartButtonEnabledChanged(enabled == TRUE); }));
	m_connections.add(LanGameSetupSignals::chatLine().connect([this](const UnicodeString &line, Color color) { onChatLine(unicodeToUtf8(line), RmlChatColorHex(color)); }));
}

//-------------------------------------------------------------------------------------------------
void RmlLanGameSetupScreen::refreshFromGameState()
{
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	LanGameSetupData data = LanGameSetupData::build(game, m_model.startEnabled);

	m_model.isHost = data.m_isHost == TRUE;
	m_model.gameName = game ? unicodeToUtf8(game->getName()) : Rml::String();
	m_model.localAccepted = false;
	m_locked = clientFieldsLocked(game, m_lockSeconds);	// Ronin @feature 31/12/2026 GO
	UnicodeString accept = TheGameText->fetch("GUI:Accept");
	if (m_lockSeconds > 0)
		accept.format(L"%ls (%d)", TheGameText->fetch("GUI:Accept").str(), m_lockSeconds);
	m_model.acceptLabel = unicodeToUtf8(accept);

	Rml::Vector<SlotRowModel> rows;
	std::vector<GameSetupSlotRow> bases;
	for (size_t i = 0; i < data.m_slots.size(); ++i)
	{
		const LanGameSetupSlotRow &src = data.m_slots[i];
		bases.push_back(src.m_base);
		const GameSetupSlotRow &base = src.m_base;

		SlotRowModel row;
		row.slotIndex = (int)i;
		row.occupantState = (int)base.m_state;
		row.isOccupied = base.m_state != SLOT_OPEN && base.m_state != SLOT_CLOSED;
		row.isHumanOccupant = base.m_state == SLOT_PLAYER;
		row.occupantLabel = unicodeToUtf8(base.m_name);
		row.canEdit = base.m_canEdit == TRUE && !(base.m_isLocalSlot && m_locked);
		row.canPick = row.canEdit && base.m_playerTemplate != PLAYERTEMPLATE_OBSERVER;	// Ronin @bugfix 31/12/2026 DX9: an observer has neither
		row.canEditOccupant = base.m_canEditOccupant == TRUE;
		row.playerName = unicodeToUtf8(base.m_name);
		row.playerTemplate = base.m_playerTemplate;
		row.color = base.m_color;
		row.colorHex = kNoColorHex;
		row.teamNumber = base.m_teamNumber;
		row.startPosition = base.m_startPosition;
		row.accepted = src.m_accepted == TRUE;
		row.hasMap = src.m_hasMap == TRUE;
		row.showAccept = (i == 0);
		row.isHostSlot = (i == 0) && row.isHumanOccupant;
		row.isLocal = base.m_isLocalSlot == TRUE;
		if (row.isLocal)
			m_model.localAccepted = row.accepted;
#if defined(GENONLINE)
		row.canManage = m_model.isHost && row.isHumanOccupant && !row.isLocal;	// Ronin @feature 19/12/2026 DX9: GO's LAN host actions
#endif
		row.factionTooltip = factionTooltipFor(base.m_playerTemplate);

		for (const GameSetupFactionOption &faction : data.m_options.m_factionOptions)
		{
			if (faction.m_playerTemplate == base.m_playerTemplate)
			{
				row.factionLabel = unicodeToUtf8(faction.m_displayName);
				break;
			}
		}
		for (const GameSetupColorOption &color : data.m_options.m_colorOptions)
		{
			if (color.m_color == base.m_color)
			{
				row.colorName = unicodeToUtf8(color.m_name);
				if (color.m_color >= 0)
					row.colorHex = rgbToHex(color.m_rgb);
			}
			// Every row lists the whole palette in the same order so the swatches never move; a
			// color missing from m_colorChoices (PopulateColorComboBox()'s filter) is shown taken.
			bool offered = false;
			for (Int choice : base.m_colorChoices)
				offered = offered || choice == color.m_color;
			OptionModel option{ color.m_color, unicodeToUtf8(color.m_name), color.m_color >= 0 ? rgbToHex(color.m_rgb) : Rml::String(kNoColorHex) };
			option.taken = !offered;
			row.colorOptions.push_back(option);
		}

		if (row.isHumanOccupant && game)
		{
			LANGameSlot *slot = game->getLANSlot((Int)i);
			row.playerTooltip = lanPlayerTooltipFor(slot ? slot->getUser() : nullptr);
		}

		rows.push_back(row);
	}

	// The list's order: in capacity first (grouped by team in team mode), unused ones folded last.
	Bool teamMode = FALSE;
	Int unusedCount = 0;
	m_model.slots.clear();
	for (const GameSetupDisplayRow &at : GameSetupData::displayOrder(bases, data.m_options, &teamMode, &unusedCount))
	{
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

	// Why the host's Start would be refused (a client's Accept has no checks).
	m_model.startBlockers.clear();
	if (m_model.isHost)
		for (const UnicodeString &reason : GameSetupData::startBlockers(game, TRUE))
			m_model.startBlockers.push_back(unicodeToUtf8(reason));

	m_model.startMarkers.clear();
	for (const GameSetupStartPositionMarker &marker : data.m_options.m_startPositionMarkers)
	{
		StartMarkerModel markerModel;
		markerModel.position = marker.m_position;
		markerModel.used = marker.m_used == TRUE;
		char xBuf[16], yBuf[16];
		_snprintf_s(xBuf, sizeof(xBuf), _TRUNCATE, "%.3f%%", marker.m_xFraction * 100.0f);
		_snprintf_s(yBuf, sizeof(yBuf), _TRUNCATE, "%.3f%%", marker.m_yFraction * 100.0f);
		markerModel.xStyle = xBuf;
		markerModel.yStyle = yBuf;
		markerModel.isOccupied = markerModel.used && marker.m_occupantSlot >= 0;
		markerModel.slotNumber = markerModel.isOccupied ? marker.m_occupantSlot + 1 : 0;
		markerModel.colorHex = rgbToHex(markerModel.isOccupied ? marker.m_occupantColor : 0xFFFFFF);
		markerModel.tooltip = unicodeToUtf8(GameSetupData::startPositionTooltip(marker));

		m_model.startMarkers.push_back(markerModel);
	}

	m_model.factionOptions.clear();
	for (const GameSetupFactionOption &faction : data.m_options.m_factionOptions)
		m_model.factionOptions.push_back(OptionModel{ faction.m_playerTemplate, unicodeToUtf8(faction.m_displayName), Rml::String(), faction.m_iconImage.str() });

	m_model.startingCashOptions.clear();
	for (const GameSetupStartingCashOption &cash : data.m_options.m_startingCashOptions)
		m_model.startingCashOptions.push_back(OptionModel{ cash.m_amount, unicodeToUtf8(cash.m_label) });

	m_model.mapName = data.m_options.m_mapName.str();
	m_model.mapDisplayName = unicodeToUtf8(data.m_options.m_mapDisplayName);
	m_model.mapFound = data.m_options.m_mapFound == TRUE;
	m_model.startingCash = (int)data.m_options.m_startingCash.countMoney();
	m_model.superweaponsRestricted = data.m_options.m_superweaponsRestricted == TRUE;
#if defined(GENONLINE)
	// Ronin @feature 19/12/2026 DX9: GO's LAN rules; a field takes the game's value only when it changed, so typing survives a refresh
	m_model.goRules = true;
	if (game != nullptr)
	{
		if (m_model.startingCash != m_cashShown)
		{
			m_cashShown = m_model.startingCash;
			m_model.cashText = std::to_string(m_model.startingCash);
		}
		const int camera = game->getMaxCameraHeight() > 0 ? game->getMaxCameraHeight() : GENONLINE_DEFAULT_LOBBY_CAMERA_ZOOM;
		if (camera != m_cameraShown)
		{
			m_cameraShown = camera;
			m_model.cameraText = std::to_string(camera);
		}
		m_model.limitArmies = game->oldFactionsOnly() == TRUE;
		m_model.allowObservers = game->getAllowObservers() == TRUE;
	}
#endif

	// Per-variable Dirty*() instead of DirtyAllVariables() -- see RmlSkirmishSetupScreen::
	// refreshFromGameState()'s comment for why (start_markers is fixed-size but slots'/markers'
	// per-row contents still change shape often enough that dirtying only what changed matters).
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("slots");
		m_modelHandle.DirtyVariable("start_markers");
		m_modelHandle.DirtyVariable("faction_options");
		m_modelHandle.DirtyVariable("starting_cash_options");
		m_modelHandle.DirtyVariable("map_name");
		m_modelHandle.DirtyVariable("map_display_name");
		m_modelHandle.DirtyVariable("map_found");
		m_modelHandle.DirtyVariable("starting_cash");
		m_modelHandle.DirtyVariable("superweapons_restricted");
		for (const char *variable : { "cash_text", "camera_text", "limit_armies", "allow_observers", "go_rules" })	// Ronin @feature 19/12/2026 DX9
			m_modelHandle.DirtyVariable(variable);
		m_modelHandle.DirtyVariable("is_host");
		m_modelHandle.DirtyVariable("game_name");
		m_modelHandle.DirtyVariable("local_accepted");
		m_modelHandle.DirtyVariable("local_locked");
		m_modelHandle.DirtyVariable("accept_label");
		m_modelHandle.DirtyVariable("map_num_players");
		m_modelHandle.DirtyVariable("team_mode");
		m_modelHandle.DirtyVariable("team_count");
		m_modelHandle.DirtyVariable("unused_count");
		m_modelHandle.DirtyVariable("start_blockers");
	}
}

//-------------------------------------------------------------------------------------------------
void RmlLanGameSetupScreen::show()
{
	// Shell::doPush() opens a routed screen more than once, and the shell reopens its top layout
	// later too. Setting up again would wipe the chat log.
	if (!m_document || !TheLAN || m_document->IsVisible())
		return;

	LANGameInfo *game = TheLAN->GetMyGame();
	if (!game)
		return;

	if (game->isGameInProgress())
	{
		// Same as LanGameOptionsMenuInit(): returning here after a match means going straight back
		// to the lobby.
		if (TheShell)
			TheShell->popImmediate();
		return;
	}

	m_model.chatLines.clear();
	m_model.chatEntryText.clear();
	m_model.startEnabled = true;
	m_model.showUnused = false;
	m_model.colorPopoverSlot = -1;
#if defined(GENONLINE)
	// Ronin @feature 19/12/2026 DX9: GO's rule labels; the fields show the game's values again
	m_model.cameraLabel = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GenOnlineCameraHeight", L"Camera height"));
	m_model.limitArmiesLabel = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:LimitArmies", L"Limit Armies"));
	m_model.observersLabel = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:AllowObservers", L"Allow Observers"));
	m_cashShown = m_cameraShown = -1;
#endif
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("show_unused");
		m_modelHandle.DirtyVariable("color_popover_slot");
		for (const char *variable : { "camera_label", "limit_armies_label", "observers_label" })
			m_modelHandle.DirtyVariable(variable);
	}

	TheMapCache->updateCache();

	if (TheLAN->AmIHost())
	{
		LANGameSlot *slot = game->getLANSlot(0);
		LANPreferences pref;
		slot->setColor(pref.getPreferredColor());
		slot->setPlayerTemplate(pref.getPreferredFaction());
#if defined(GENONLINE)
		if (game->getAllowObservers() && savedObserver(pref))	// Ronin @feature 31/12/2026 GO
		{
			slot->setPlayerTemplate(PLAYERTEMPLATE_OBSERVER);
			slot->setColor(-1);
			slot->setStartPos(-1);
			slot->setTeamNumber(-1);
		}
#endif
		slot->setNATBehavior(FirewallHelperClass::FIREWALL_TYPE_SIMPLE);
		game->setMap(pref.getPreferredMap());
		game->setStartingCash(pref.getStartingCash());
		game->setSuperweaponRestriction(pref.getSuperweaponRestricted() ? 1 : 0);

		AsciiString lowerMap = pref.getPreferredMap();
		lowerMap.toLower();
		std::map<AsciiString, MapMetaData>::iterator it = TheMapCache->find(lowerMap);
		if (it != TheMapCache->end())
		{
			game->getSlot(0)->setMapAvailability(true);
			game->setMapCRC(it->second.m_CRC);
			game->setMapSize(it->second.m_filesize);
			game->adjustSlotsForMap();
		}

		TheLAN->RequestGameOptions(GenerateGameOptionsString(), true);
		TheLAN->RequestGameAnnounce();
	}
	else
	{
		game->setMapCRC(game->getMapCRC()); // force a recheck
		game->setMapSize(game->getMapSize()); // of if we have the map
		TheLAN->RequestHasMap();
#if defined(GENONLINE)
		LANPreferences pref;	// Ronin @feature 31/12/2026 GO: a client asks the host for the observer seat
		const Int localNum = game->getLocalSlotNum();
		if (localNum >= 0 && game->getAllowObservers() && game->getConstSlot(localNum)->getPlayerTemplate() != PLAYERTEMPLATE_OBSERVER && savedObserver(pref))
		{
			AsciiString options;
			options.format("PlayerTemplate=%d", PLAYERTEMPLATE_OBSERVER);
			TheLAN->RequestGameOptions(options, true);
		}
#endif
	}

	refreshFromGameState();

	connectSignals();

	m_hq.refresh(m_modelHandle, true);
	m_document->Show();

	// LanGameOptionsMenuInit()'s entrance group, and LanGameOptionsMenuShutdown()'s reverse below.
	TransitionSounds::play("LanGameOptionsFade");
}

void RmlLanGameSetupScreen::hide()
{
	if (m_document && m_document->IsVisible())
		TransitionSounds::play("LanGameOptionsFade", TRUE);
	if (m_document)
		m_document->Hide();

	m_connections.disconnect();
}

bool RmlLanGameSetupScreen::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlLanGameSetupScreen::update()
{
	m_hq.refresh(m_modelHandle);
	// Ronin @feature 31/12/2026 GO: LanGameOptionsMenuUpdate(): the count on Accept, and the fields as they lock and unlock
	int seconds = 0;
	const bool locked = clientFieldsLocked(TheLAN ? TheLAN->GetMyGame() : nullptr, seconds);
	if (locked != m_locked || seconds != m_lockSeconds)
		refreshFromGameState();
}

// Ronin @bugfix 31/12/2026 DX9: EnableAcceptControls(): the start spots answer neither a locked player nor one who only watches
bool RmlLanGameSetupScreen::canPickSpot() const
{
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	const Int local = game ? game->getLocalSlotNum() : -1;
	if (local < 0 || m_locked)
		return false;
	bool can = game->getConstSlot(local)->getPlayerTemplate() != PLAYERTEMPLATE_OBSERVER;
	for (Int i = 0; i < MAX_SLOTS && !can && game->amIHost(); ++i)
		can = game->getConstSlot(i) && game->getConstSlot(i)->isAI();
	return can && game->getConstSlot(local)->hasMap();
}

// Ronin @bugfix 31/12/2026 DX9: a greyed button still sends its click, so the handlers ask the row (pick: the colour, the team)
bool RmlLanGameSetupScreen::rowOpen(int slotIndex, bool pick) const
{
	for (const SlotRowModel &row : m_model.slots)
		if (row.slotIndex == slotIndex)
			return pick ? row.canPick : row.canEdit;
	return false;
}

void RmlLanGameSetupScreen::onBack()
{
	LanGameSetupActions::leaveGame();
	hide();
	if (TheShell)
		TheShell->pop();
}

//-------------------------------------------------------------------------------------------------
void RmlLanGameSetupScreen::onSlotOccupantChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (args.empty() || !TheLAN)
		return;
	Int slotIndex = args[0].Get<int>();
	Int state = atoi(ev.GetParameter<Rml::String>("value", "0").c_str());
	Bool isAIChanged = FALSE;
	LanGameSetupActions::selectPlayerState(TheLAN->GetMyGame(), slotIndex, (SlotState)state, &isAIChanged);
	refreshFromGameState();
}

// "Fill with AI" (host): the open slots, in order, up to the map's player count, each the same as its
// own Add AI button.
void RmlLanGameSetupScreen::onFillAI(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if (args.empty() || !game || !TheLAN->AmIHost())
		return;
	const SlotState state = (SlotState)args[0].Get<int>();
	if (state < SLOT_EASY_AI || state > SLOT_BRUTAL_AI)
		return;

	const GameSetupData data = GameSetupData::build(game, TRUE);
	const Int capacity = data.m_options.m_mapFound && data.m_options.m_mapNumPlayers > 0 ? data.m_options.m_mapNumPlayers : MAX_SLOTS;
	Int players = 0;
	for (const GameSetupSlotRow &slot : data.m_slots)
		players += (slot.m_state != SLOT_OPEN && slot.m_state != SLOT_CLOSED) ? 1 : 0;
	for (Int i = 0; i < (Int)data.m_slots.size() && players < capacity; ++i)
	{
		if (data.m_slots[i].m_state != SLOT_OPEN || !data.m_slots[i].m_canEditOccupant)
			continue;
		Bool isAIChanged = FALSE;
		LanGameSetupActions::selectPlayerState(game, i, state, &isAIChanged);
		++players;
	}
	refreshFromGameState();
}

// An open slot's Add AI buttons: the same path as its occupant select.
void RmlLanGameSetupScreen::onSlotOccupantPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.size() < 2 || !TheLAN)
		return;
	Bool isAIChanged = FALSE;
	LanGameSetupActions::selectPlayerState(TheLAN->GetMyGame(), args[0].Get<int>(), (SlotState)args[1].Get<int>(), &isAIChanged);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onSlotColorPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.size() < 2 || !TheLAN || !rowOpen(args[0].Get<int>(), true))
		return;
	LanGameSetupActions::selectColor(TheLAN->GetMyGame(), args[0].Get<int>(), args[1].Get<int>(), FALSE);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onSlotTeamPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.size() < 2 || !TheLAN || !rowOpen(args[0].Get<int>(), true))
		return;
	LanGameSetupActions::selectTeam(TheLAN->GetMyGame(), args[0].Get<int>(), args[1].Get<int>(), FALSE);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onStartingCashPicked(Rml::DataModelHandle handle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (args.empty() || !m_model.isHost)
		return;
	m_model.startingCash = args[0].Get<int>();
	onStartingCashChanged(handle, ev, args);
}

// The dropdown for a long cash list. It also reports the value it is handed, so only a different
// amount counts as a pick.
void RmlLanGameSetupScreen::onStartingCashSelected(Rml::DataModelHandle handle, Rml::Event &ev, const Rml::VariantList &)
{
	const int amount = atoi(ev.GetParameter<Rml::String>("value", "").c_str());
	if (amount <= 0 || amount == m_model.startingCash)
		return;
	Rml::VariantList args;
	args.push_back(Rml::Variant(amount));
	onStartingCashPicked(handle, ev, args);
}

void RmlLanGameSetupScreen::onSlotFactionChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (args.empty() || !TheLAN || !rowOpen(args[0].Get<int>(), false))
		return;
	Int slotIndex = args[0].Get<int>();
	Int playerTemplate = atoi(ev.GetParameter<Rml::String>("value", "0").c_str());
	Bool observerChanged = FALSE;
	LanGameSetupActions::selectPlayerTemplate(TheLAN->GetMyGame(), slotIndex, playerTemplate, FALSE, &observerChanged);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onSlotColorChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (args.empty() || !TheLAN || !rowOpen(args[0].Get<int>(), true))
		return;
	Int slotIndex = args[0].Get<int>();
	Int color = atoi(ev.GetParameter<Rml::String>("value", "-1").c_str());
	LanGameSetupActions::selectColor(TheLAN->GetMyGame(), slotIndex, color, FALSE);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onSlotTeamChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (args.empty() || !TheLAN || !rowOpen(args[0].Get<int>(), true))
		return;
	Int slotIndex = args[0].Get<int>();
	Int team = atoi(ev.GetParameter<Rml::String>("value", "-1").c_str());
	LanGameSetupActions::selectTeam(TheLAN->GetMyGame(), slotIndex, team, FALSE);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onStartPositionMarkerClick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty() || !TheLAN || !canPickSpot())	// Ronin @bugfix 31/12/2026 DX9
		return;
	Int position = args[0].Get<int>();
	LanGameSetupActions::handleStartPositionMarkerClick(TheLAN->GetMyGame(), position);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onStartPositionMarkerMouseDown(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	// GBM_SELECTED_RIGHT equivalent: RmlUi only synthesizes "click" for the left button,
	// so the right-click marker clear has to be caught on the raw mousedown (button 1).
	if (args.empty() || !TheLAN || ev.GetParameter<int>("button", 0) != 1 || !canPickSpot())
		return;
	Int position = args[0].Get<int>();
	LanGameSetupActions::handleStartPositionMarkerRightClick(TheLAN->GetMyGame(), position);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onStartingCashChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (!TheLAN)
		return;
	Money money;
	money.deposit((UnsignedInt)std::max(0, m_model.startingCash), FALSE, FALSE);
	LanGameSetupActions::setStartingCash(TheLAN->GetMyGame(), money, FALSE);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onSuperweaponsChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (!TheLAN)
		return;
	LanGameSetupActions::setSuperweaponRestriction(TheLAN->GetMyGame(), m_model.superweaponsRestricted ? TRUE : FALSE, FALSE);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onSelectMap(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	// Same as LanGameOptionsMenu.cpp's ButtonSelectMap: hide this screen while the map-select
	// overlay is up, same shape as the .wnd's showLANGameOptionsUnderlyingGUIElements(FALSE).
	hide();
	RmlUiScreenRegistry::open("Menus/LanMapSelectMenu.wnd");
}

void RmlLanGameSetupScreen::onStart(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (!TheLAN)
		return;
	LANGameInfo *game = TheLAN->GetMyGame();
	if (!game)
		return;

	if (TheLAN->AmIHost())
	{
		if (LanGameSetupActions::validateStart(game) == LanGameSetupActions::STARTVALIDATION_READY)
		{
			LanGameSetupActions::startGame(game);
			m_model.startEnabled = false;
			if (m_modelHandle)
				m_modelHandle.DirtyVariable("start_enabled");
		}
		// else: validateStart() already sent whatever chat notice/RequestAccept() applies.
	}
	else if (!m_model.localAccepted && !m_locked)
	{
		// Ronin @feature 31/12/2026 GO: Accept only makes a client ready; an own field changed after the lock takes it back
		LanGameSetupActions::requestAccept(game);
		m_model.colorPopoverSlot = -1;
		m_modelHandle.DirtyVariable("color_popover_slot");
	}
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onBackPressed(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	onBack();
}

void RmlLanGameSetupScreen::onChatEntryCommitted(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	// Change fires on every edit; only Enter (linebreak) commits, like the .wnd's GEM_EDIT_DONE.
	if (!ev.GetParameter<bool>("linebreak", false))
		return;

	if (TheLAN)
	{
		UnicodeString text = utf8ToUnicode(m_model.chatEntryText);
		text.trim();
		if (!text.isEmpty())
			TheLAN->RequestPlayerChat(text);	// Ronin @bugfix 31/10/2026 DX9: as upstream's .wnd screens: player chat, a line starting "/me " goes as an emote
	}
	m_model.chatEntryText.clear();
	RmlClearChatInput(ev);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("chat_entry_text");
}

void RmlLanGameSetupScreen::onSendEmote(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	// Ronin @bugfix 31/10/2026 DX9: the button beside the entry, as upstream's .wnd ButtonEmote (now buttonChat): player chat.
	if (TheLAN)
	{
		UnicodeString text = utf8ToUnicode(m_model.chatEntryText);
		text.trim();
		if (!text.isEmpty())
			TheLAN->RequestPlayerChat(text);
	}
	m_model.chatEntryText.clear();
	RmlClearChatInput(ev);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("chat_entry_text");
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 19/12/2026 DX9: GO's host actions (LanGameOptionsMenu.cpp, the player's drop-down): Remove opens the slot,
// Keep out refuses the address first, Make host trades slot 0 with the player.
void RmlLanGameSetupScreen::onSlotRemove(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if (args.empty() || game == nullptr || !TheLAN->AmIHost())
		return;
	const Int slot = args[0].Get<int>();
	if (slot <= 0 || slot >= MAX_SLOTS || !game->getLANSlot(slot)->isHuman())
		return;
	Bool isAIChanged = FALSE;
	LanGameSetupActions::selectPlayerState(game, slot, SLOT_OPEN, &isAIChanged);
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onSlotKeepOut(Rml::DataModelHandle handle, Rml::Event &ev, const Rml::VariantList &args)
{
#if defined(GENONLINE)
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if (args.empty() || game == nullptr || !TheLAN->AmIHost())
		return;
	const Int slot = args[0].Get<int>();
	if (slot <= 0 || slot >= MAX_SLOTS || !game->getLANSlot(slot)->isHuman())
		return;
	TheLAN->KeepOut(game->getIP(slot));
	onSlotRemove(handle, ev, args);
#endif
}

void RmlLanGameSetupScreen::onSlotMakeHost(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
#if defined(GENONLINE)
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if (args.empty() || game == nullptr || !TheLAN->AmIHost())
		return;
	TheLAN->MakeHost(args[0].Get<int>());
	refreshFromGameState();
#endif
}

// GO's host takes a player's suggestion ("<name> suggests <map>") with a double click on its chat line.
void RmlLanGameSetupScreen::onChatLineDoubleClick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (game == nullptr || !TheLAN->AmIHost() || index < 0 || index >= (int)m_model.chatLines.size() || TheMapCache == nullptr)
		return;
	const std::wstring line = utf8ToUnicode(m_model.chatLines[index].text).str();
	const std::wstring marker = L" suggests ";
	const size_t at = line.find(marker);
	if (at == std::wstring::npos)
		return;
	std::wstring name = line.substr(at + marker.size());
	name.erase(std::remove(name.begin(), name.end(), L'\n'), name.end());
	for (std::map<AsciiString, MapMetaData>::const_iterator it = TheMapCache->begin(); it != TheMapCache->end(); ++it)
	{
		if (name == it->second.m_displayName.str())
		{
			LanGameSetupActions::applySelectedMap(game, it->first);
			refreshFromGameState();
			return;
		}
	}
}

//-------------------------------------------------------------------------------------------------
// Ronin @feature 19/12/2026 DX9: GO's LAN rules (LanGameOptionsMenu.cpp), the host's. A typed field applies on Enter or when it
// loses the focus, and then shows what the game took.
namespace
{
	// The digits typed, or empty: GO's fields take digits only, ours drop the rest.
	std::wstring typedDigits(const Rml::String &text)
	{
		std::wstring digits;
		for (const WideChar c : std::wstring(utf8ToUnicode(text).str()))
			if (c >= L'0' && c <= L'9')
				digits += c;
		return digits;
	}
}

void RmlLanGameSetupScreen::sendRulesChange()
{
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if (game == nullptr)
		return;
	game->resetAccepted();
	if (game->amIHost())
	{
		TheLAN->RequestGameOptions(GenerateGameOptionsString(), true);
		lanUpdateSlotList();
	}
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onCashTyped(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
#if defined(GENONLINE)
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if ((ev.GetType() == "change" && !ev.GetParameter<bool>("linebreak", false)) || game == nullptr || !TheLAN->AmIHost())
		return;
	// GO's GenOnlineStartingCashParse(): the nearest 5,000; no digits keep the amount
	const UnsignedInt current = game->getStartingCash().countMoney();
	UnsignedInt value = GenOnlineStartingCashParse(UnicodeString(typedDigits(m_model.cashText).c_str()));
	if (value == 0)
		value = current;
	m_cashShown = -1;
	if (value != current)
	{
		Money money;
		money.deposit(value, FALSE, FALSE);
		LanGameSetupActions::setStartingCash(game, money, FALSE);
	}
	refreshFromGameState();
#endif
}

void RmlLanGameSetupScreen::onCameraCommitted(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
#if defined(GENONLINE)
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if ((ev.GetType() == "change" && !ev.GetParameter<bool>("linebreak", false)) || game == nullptr || !TheLAN->AmIHost())
		return;
	// GO's GenOnlineCameraFieldRead(): 100 to 1000 in tens; an empty field keeps the height
	const Int current = game->getMaxCameraHeight() > 0 ? game->getMaxCameraHeight() : GENONLINE_DEFAULT_LOBBY_CAMERA_ZOOM;
	const std::wstring digits = typedDigits(m_model.cameraText);
	const Int height = digits.empty() ? current : GenOnlineLobbyCameraHeightInRange(_wtoi(digits.c_str()));
	m_cameraShown = -1;
	if (height != current)
	{
		game->setMaxCameraHeight(height);
		sendRulesChange();
		return;
	}
	refreshFromGameState();
#endif
}

// GO's Limit Armies: a slot on an army the limit leaves out goes to Random. A binding sync also fires change: only a
// different state counts.
void RmlLanGameSetupScreen::onLimitArmiesChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
#if defined(GENONLINE)
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if (game == nullptr || !TheLAN->AmIHost() || (game->oldFactionsOnly() != FALSE) == m_model.limitArmies)
		return;
	game->setOldFactionsOnly(m_model.limitArmies ? TRUE : FALSE);
	for (Int i = 0; i < MAX_SLOTS && game->oldFactionsOnly(); ++i)
	{
		GameSlot *slot = game->getSlot(i);
		const PlayerTemplate *army = (slot != nullptr && slot->getPlayerTemplate() >= 0) ? ThePlayerTemplateStore->getNthPlayerTemplate(slot->getPlayerTemplate()) : nullptr;
		if (army != nullptr && !army->isOldFaction())
			slot->setPlayerTemplate(PLAYERTEMPLATE_RANDOM);
	}
	sendRulesChange();
#endif
}

// GO's Allow Observers: a slot on Observer goes to Random once the host stops allowing them.
void RmlLanGameSetupScreen::onObserversChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
#if defined(GENONLINE)
	LANGameInfo *game = TheLAN ? TheLAN->GetMyGame() : nullptr;
	if (game == nullptr || !TheLAN->AmIHost() || (game->getAllowObservers() != FALSE) == m_model.allowObservers)
		return;
	game->setAllowObservers(m_model.allowObservers ? TRUE : FALSE);
	for (Int i = 0; i < MAX_SLOTS && !game->getAllowObservers(); ++i)
	{
		GameSlot *slot = game->getSlot(i);
		if (slot != nullptr && slot->getPlayerTemplate() == PLAYERTEMPLATE_OBSERVER)
			slot->setPlayerTemplate(PLAYERTEMPLATE_RANDOM);
	}
	sendRulesChange();
#endif
}

//-------------------------------------------------------------------------------------------------
// LanGameSetupSignals::slotsChanged/optionsChanged targets: full snapshot rebuild, same
// reasoning as RmlLanLobbyScreen::onPlayerListChanged()/onGameListChanged().
void RmlLanGameSetupScreen::onSlotsChanged(LANGameInfo * /*game*/)
{
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onOptionsChanged(LANGameInfo * /*game*/)
{
	refreshFromGameState();
}

void RmlLanGameSetupScreen::onStartButtonEnabledChanged(bool enabled)
{
	m_model.startEnabled = enabled;
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("start_enabled");
}

// LanGameSetupSignals::chatLine target. No echo-on-send: LAN chat is a broadcast the sender receives too,
// same as RmlLanLobbyScreen::onChatLine().
void RmlLanGameSetupScreen::onChatLine(const Rml::String &line, const Rml::String &color)
{
	ChatLineModel row;
	row.text = line;
	row.color = color;
	m_model.chatLines.push_back(row);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("chat_lines");
}

void RmlLanGameSetupScreen::returnFromMapSelect()
{
	if (!m_document)
		return;
	refreshFromGameState();

	connectSignals();

	m_hq.refresh(m_modelHandle, true);
	m_document->Show();
}

//-------------------------------------------------------------------------------------------------
void OpenRmlLanGameSetupScreen()
{
	if (!TheRmlUiManager)
		return;
	// Ronin @feature 31/10/2026 DX9: our shell's push / pop closes the screen before; no current-screen slot here.
	RmlLanGameSetupScreen &screen = RmlLanGameSetupScreen::instance();
	screen.load(TheRmlUiManager->getContext());
	screen.show();
}

void CloseRmlLanGameSetupScreen()
{
	if (RmlLanGameSetupScreen::instance().isVisible())
		RmlLanGameSetupScreen::instance().hide();
}

void ReturnToRmlLanGameSetupScreen()
{
	RmlLanGameSetupScreen::instance().returnFromMapSelect();
}
