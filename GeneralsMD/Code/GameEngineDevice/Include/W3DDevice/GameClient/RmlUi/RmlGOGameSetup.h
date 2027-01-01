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

// Ronin @feature 30/11/2026 DX9: GO's game setup (GenOnlineGameOptionsMenu.wnd) in RmlUi. GO's menu runs as it does, its window
// hidden; the page draws the game GO holds and makes each change through GO's own controls, as GO's local API does.
#pragma once

#include "W3DDevice/GameClient/RmlUi/RmlGrowOnlyList.h"
#include "W3DDevice/GameClient/RmlUi/RmlHqStatus.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

#include <cstddef>

namespace Rml { class ElementDocument; class Event; }
class GameWindow;
struct StatsLobbyScreen;

class RmlGOGameSetup
{
public:
	static RmlGOGameSetup &instance();
	static void tick();		// RmlUiManager::update(): follows GO's game setup while it is the shell's top
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: GO's Back

private:
	RmlGOGameSetup() : m_chatRows(m_model.chatLines), m_infoRows(m_model.info) {}

	void load();
	void read(GameWindow *root);
	void rebuild(const StatsLobbyScreen &screen, GameWindow *root);
	void readControls(const StatsLobbyScreen &screen, GameWindow *root);
	void readChat(GameWindow *listbox);
	void readInfo(GameWindow *listbox);
	void press(GameWindow *button, bool right = false);
	void pressNamed(const char *name);
	bool selectComboData(GameWindow *combo, int data);	// GO's entry with that item data, as the local API picks it
	void sendLine(Rml::Event &ev);

	void onOccupantChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onOccupantPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onFillAI(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onFactionChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onColorPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onTeamPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMarkerClicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onMarkerMouseDown(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onKick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSlotHover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 04/12/2026 DX9: GO's card
	void onBan(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCashPicked(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCashSelected(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCameraCommitted(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCashTyped(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 19/12/2026 DX9: GO's typed cash
	void onSuperweaponsChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onObserversChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onLimitArmiesChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void setGoCheckBox(const char *name, bool checked);
	void onSelectMap(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onEditLobby(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSocial(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onFeedback(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 17/12/2026 DX9: GO's feedback screen
	void onStart(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onBackPressed(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatCommitted(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatKey(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);		// Ronin @feature 01/01/2027 DX9: GO's name completion
	void onSend(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onChatActivate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);	// Ronin @feature 18/12/2026 DX9: GO's double click
	void onChatHover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);		// and its tooltip

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	RmlHqStatus m_hq;
	GameWindow *m_root = nullptr;		// GO's menu root this hid
	size_t m_slotsSignature = 0;		// the slots and rules are rebuilt only when what GO holds changed
	int m_cashShown = -1;				// Ronin @feature 19/12/2026 DX9: the amount the typed field last showed (typing survives a rebuild)
	size_t m_chatSignature = 0;
	size_t m_infoSignature = 0;

	struct OptionModel
	{
		int value = 0;
		Rml::String label;
		Rml::String swatch;		// colours: "#RRGGBB", "transparent" for random
		Rml::String icon;		// armies: the army's image, empty for random and observer
		bool taken = false;		// colours: GO's list for this slot does not offer it
	};

	// One slot, as RmlLanGameSetupScreen's rows, with what GO adds: the connection, kick and keep out, its own army list.
	struct SlotRowModel
	{
		int slotIndex = 0;
		int occupantState = 0;		// SlotState
		bool isOccupied = false;
		bool isHumanOccupant = false;
		Rml::String occupantLabel;
		bool canEditOccupant = false;	// the host, every slot but its own (GO's player combo enabled)
		bool canFaction = false;		// GO's combos enabled for this slot
		bool canColor = false;
		bool canTeam = false;
		bool canEdit = false;			// any of the three
		Rml::String playerName;
		Rml::String playerRml;			// GO's styled slot name as RML
		Rml::String nameColor;			// GO's friend / blocked colours
		int playerTemplate = 0;
		Rml::String factionLabel;
		Rml::String factionTooltip;
		Rml::Vector<OptionModel> factionOptions;	// GO's army list for this slot
		int color = -1;
		Rml::String colorHex;
		Rml::String colorName;
		Rml::Vector<OptionModel> colorOptions;	// the whole palette; GO's list for this slot decides taken
		int teamNumber = -1;
		int startPosition = -1;
		bool accepted = false;
		bool hasMap = true;
		bool isHostSlot = false;
		bool isLocal = false;
		bool canKick = false;			// GO's row buttons, shown for the host on another human
		Rml::String connState;			// "", connecting, warning, bars
		int connBars = 0;
		int latencyMs = -1;
		bool unused = false;
		bool groupHead = false;
		int groupTeam = -1;
		bool foldHead = false;
	};

	struct StartMarkerModel
	{
		int position = 0;
		Rml::String xStyle;
		Rml::String yStyle;
		bool isOccupied = false;
		int slotNumber = 0;
		Rml::String colorHex;
		Rml::String tooltip;
		bool used = false;
	};

	struct LineModel
	{
		Rml::String text;
		Rml::String rml;		// Ronin @feature 02/12/2026 DX9: GO's line with its colour and style spans (RmlGOChatRml)
		Rml::String color;
		int index = 0;
		bool used = true;
	};

	// One of GO's Game panel rows (stats, anti-cheat, ready).
	struct InfoModel
	{
		Rml::String label;
		Rml::String value;
		bool used = true;
	};

	struct Model
	{
		Rml::Vector<SlotRowModel> slots;
		Rml::Vector<StartMarkerModel> startMarkers;
		Rml::String gameName;
		Rml::String mapName;
		Rml::String mapDisplayName;
		bool mapFound = false;
		int mapNumPlayers = 0;
		bool teamMode = false;
		int teamCount = 4;			// Ronin @feature 19/12/2026 DX9: GO's teams (GameSetupOptionsData::m_teamCount)
		int unusedCount = 0;
		bool showUnused = false;
		int colorPopoverSlot = -1;
		bool isHost = false;
		bool localAccepted = false;
		Rml::Vector<Rml::String> startBlockers;

		// GO's rules: starting cash (its combo), the camera height (its number field), the superweapon limit, and since GO's
		// 01/12 setup the host's Allow Observers and Limit Armies (Record Stats is GO's own Game panel row).
		Rml::Vector<OptionModel> cashOptions;
		int startingCash = 0;
		bool cashEnabled = false;
		Rml::String cashText;		// Ronin @feature 19/12/2026 DX9: GO's field takes any amount
		Rml::String cameraText;
		bool cameraShown = false;
		bool cameraEnabled = false;
		Rml::String cameraLabel;
		bool superweapons = false;
		bool superweaponsEnabled = false;
		bool observers = false;
		bool observersShown = false;
		bool observersEnabled = false;
		Rml::String observersLabel;		// GO's box text (GO sets it, with its own fallback)
		bool limitArmies = false;
		bool limitArmiesShown = false;
		bool limitArmiesEnabled = false;
		Rml::String limitArmiesLabel;
		Rml::Vector<InfoModel> info;

		// GO's buttons as it sets them: Start's text (Start, Accept, Connecting..., Retry connections) and each one's state.
		Rml::String startLabel;
		bool startEnabled = false;
		bool backEnabled = true;
		bool selectMapEnabled = false;
		bool suggestMap = false;		// Ronin @feature 18/12/2026 DX9: a player (not the host) may suggest a map
		Rml::String selectMapLabel;		// GO's button text: "Suggest map (12s)" while the limit runs
		bool editLobbyShown = false;
		bool editLobbyEnabled = false;
		bool socialEnabled = true;		// Ronin @feature 01/12/2026 DX9: off as GO's Communicator button is (the match starting)
		int socialCount = 0;			// unread messages and waiting requests
		bool showFeedback = false;		// Ronin @feature 17/12/2026 DX9: GO's Send feedback, while its service takes feedback
		Rml::String feedbackLabel;
		int countdown = -1;				// the match start countdown's seconds, -1 without one

		Rml::Vector<LineModel> chatLines;
		Rml::String chatText;
		Rml::String chatHint;		// Ronin @feature 01/01/2027 DX9: the grey rest of a name behind it
	} m_model;

	RmlGrowOnlyList<LineModel> m_chatRows;
	RmlGrowOnlyList<InfoModel> m_infoRows;
};
