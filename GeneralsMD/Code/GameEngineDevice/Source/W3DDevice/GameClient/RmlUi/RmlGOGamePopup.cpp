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

// Ronin @feature 30/11/2026 DX9: GO's Create Game and password popups in RmlUi, over the hub. GenOnlinePopupHostGame.cpp and
// GenOnlinePopupJoinGame.cpp keep building and answering their .wnd; this hides it (which also lifts its modal hold), shows its
// fields each frame, writes what is typed into its entries and sends its buttons' presses to the popup's root.
#include "W3DDevice/GameClient/RmlUi/RmlGOGamePopup.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOGameSetup.h"

#include "Common/NameKeyGenerator.h"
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
#include "GameClient/IMEManager.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cstdlib>

namespace
{
	// The registry's key: not a .wnd path, so GO's own winCreateLayout() of either popup is never routed.
	const char *const kGamePopupKey = "RmlUi/GOGamePopup";
	const char *const kHostRoot = "PopupHostGame.wnd:ParentHostPopUp";
	const char *const kJoinRoot = "PopupJoinGame.wnd:ParentJoinPopUp";

	// GenOnlinePopupHostGameInit()'s checkboxes, in the order the card lays them out.
	const char *const kHostChecks[] =
	{
		"PopupHostGame.wnd:CheckBoxAllowObservers",
		"PopupHostGame.wnd:CheckBoxUseStats",
		"PopupHostGame.wnd:CheckBoxLimitArmies",
		"PopupHostGame.wnd:CheckBoxRequireEac",
	};
	const int kHostCheckCount = (int)(sizeof(kHostChecks) / sizeof(kHostChecks[0]));

	GameWindow *child(GameWindow *root, const char *name)
	{
		return TheWindowManager->winGetWindowFromId(root, TheNameKeyGenerator->nameToKey(AsciiString(name)));
	}

	bool shown(GameWindow *window)
	{
		return window != nullptr && !window->winIsHidden();
	}

	bool enabled(GameWindow *window)
	{
		return window != nullptr && BitIsSet(window->winGetStatus(), WIN_STATUS_ENABLED);
	}

	// The length GO lets its entry hold (GENONLINE_LOBBY_MAX_PASSWORD_LENGTH for the password).
	int entryMax(GameWindow *entry)
	{
		EntryData *data = entry != nullptr ? (EntryData *)entry->winGetUserData() : nullptr;
		return data != nullptr ? data->maxTextLen : 0;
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

	// The popup that is open: GO keeps an overlay's layout only while it is up (GameSpyCloseOverlay() destroys it).
	const char *openRoot(int &kind)
	{
		kind = GameSpyIsOverlayOpen(GSOVERLAY_GAMEOPTIONS) ? 1 : GameSpyIsOverlayOpen(GSOVERLAY_GAMEPASSWORD) ? 2 : 0;
		return kind == 1 ? kHostRoot : kind == 2 ? kJoinRoot : nullptr;
	}

	bool inside(GameWindow *window, GameWindow *root)
	{
		for (; window != nullptr; window = window->winGetParent())
			if (window == root)
				return true;
		return false;
	}

	// Ronin @bugfix 30/11/2026 DX9: GO's Init focuses its entry and the IME manager attaches to it, then takes every WM_CHAR
	// ahead of RmlUi. Hiding drops the focus without telling the entry, so it is dropped as a focus change, and the IME let go.
	void releaseKeyboard(GameWindow *root)
	{
		if (inside(TheWindowManager->winGetFocus(), root))
			TheWindowManager->winSetFocus(nullptr);
		if (TheIMEManager != nullptr && inside(TheIMEManager->getWindow(), root))
			TheIMEManager->attach(nullptr);
	}
}

//-------------------------------------------------------------------------------------------------
RmlGOGamePopup &RmlGOGamePopup::instance()
{
	static RmlGOGamePopup s_popup;
	return s_popup;
}

// Over the hub, and (Ronin @feature 30/11/2026 DX9) over the RmlUi game setup, whose Edit Lobby opens the host popup.
void RmlGOGamePopup::tick()
{
	RmlGOGamePopup &popup = instance();
	int kind = 0;
	const char *rootName = openRoot(kind);
	GameWindow *root = nullptr;
	if (rootName != nullptr && TheWindowManager != nullptr && RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd")))
		root = child(nullptr, rootName);
	const bool overPage = RmlUiScreenRegistry::isOpen(AsciiString("Menus/GenOnlineWelcomeMenu.wnd")) || RmlGOGameSetup::instance().isVisible();

	if (root == nullptr || !overPage)
	{
		if (popup.isVisible())
			RmlUiScreenRegistry::close(AsciiString(kGamePopupKey));
		// The hub went while GO's popup stays: its own window again, modal as GO made it.
		if (root != nullptr && root == popup.m_root && root->winIsHidden())
		{
			root->winHide(FALSE);
			TheWindowManager->winSetModal(root);
		}
		popup.m_root = nullptr;
		popup.m_kind = KIND_NONE;
		return;
	}

	if (!popup.isVisible())
		RmlUiScreenRegistry::open(AsciiString(kGamePopupKey));
	if (!popup.isVisible())
		return;	// no card (its document did not load): GO's own popup stays up
	releaseKeyboard(root);
	if (!root->winIsHidden())
		root->winHide(TRUE);	// GameWindowManager::windowHiding() lifts its modal hold
	if (root != popup.m_root || (Kind)kind != popup.m_kind)
	{
		// A new popup: its fields as GO's Init filled them.
		popup.m_root = root;
		popup.m_kind = (Kind)kind;
		popup.m_model.name.clear();
		popup.m_model.password.clear();
		popup.m_model.joinPassword.clear();
		if (GameWindow *name = child(root, "PopupHostGame.wnd:TextEntryGameName"))
			popup.m_model.name = unicodeToUtf8(GadgetTextEntryGetText(name));
		if (GameWindow *password = child(root, "PopupHostGame.wnd:TextEntryGamePassword"))
			popup.m_model.password = unicodeToUtf8(GadgetTextEntryGetText(password));
		popup.m_model.kind = kind == KIND_HOST ? "host" : "join";
		popup.m_focusFrames = 2;
		if (popup.m_modelHandle)
			popup.m_modelHandle.DirtyAllVariables();
	}
	popup.read(root);

	// The first field takes the keyboard, as GO's Init focuses its entry; two frames: the card is laid out on the first.
	if (popup.m_focusFrames > 0 && --popup.m_focusFrames == 0 && popup.m_document != nullptr)
	{
		if (Rml::Element *field = popup.m_document->GetElementById(kind == KIND_HOST ? "gp_name" : "gp_join_password"))
			field->Focus();
	}
}

void RmlGOGamePopup::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("gamepopup");
	if (constructor)
	{
		Rml::StructHandle<OptionModel> optionHandle = constructor.RegisterStruct<OptionModel>();
		if (optionHandle)
		{
			optionHandle.RegisterMember("label", &OptionModel::label);
			optionHandle.RegisterMember("value", &OptionModel::value);
			optionHandle.RegisterMember("used", &OptionModel::used);
		}
		constructor.RegisterArray<Rml::Vector<OptionModel>>();

		Rml::StructHandle<CheckModel> checkHandle = constructor.RegisterStruct<CheckModel>();
		if (checkHandle)
		{
			checkHandle.RegisterMember("label", &CheckModel::label);
			checkHandle.RegisterMember("tooltip", &CheckModel::tooltip);
			checkHandle.RegisterMember("checked", &CheckModel::checked);
			checkHandle.RegisterMember("enabled", &CheckModel::enabled);
			checkHandle.RegisterMember("shown", &CheckModel::shown);
			checkHandle.RegisterMember("index", &CheckModel::index);
			checkHandle.RegisterMember("used", &CheckModel::used);
		}
		constructor.RegisterArray<Rml::Vector<CheckModel>>();

		constructor.Bind("kind", &m_model.kind);
		constructor.Bind("title", &m_model.title);
		constructor.Bind("create_label", &m_model.createLabel);
		constructor.Bind("cancel_label", &m_model.cancelLabel);
		constructor.Bind("name_label", &m_model.nameLabel);
		constructor.Bind("name", &m_model.name);
		constructor.Bind("name_max", &m_model.nameMax);
		constructor.Bind("password_label", &m_model.passwordLabel);
		constructor.Bind("password", &m_model.password);
		constructor.Bind("password_max", &m_model.passwordMax);
		constructor.Bind("access_shown", &m_model.accessShown);
		constructor.Bind("access_label", &m_model.accessLabel);
		constructor.Bind("access_options", &m_model.accessOptions);
		constructor.Bind("access", &m_model.access);
		constructor.Bind("checks", &m_model.checks);
		constructor.Bind("join_title", &m_model.joinTitle);
		constructor.Bind("game_name", &m_model.gameName);
		constructor.Bind("join_password", &m_model.joinPassword);
		constructor.Bind("join_label", &m_model.joinLabel);

		constructor.BindEventCallback("name_changed", &RmlGOGamePopup::onNameChanged, this);
		constructor.BindEventCallback("password_changed", &RmlGOGamePopup::onPasswordChanged, this);
		constructor.BindEventCallback("access_changed", &RmlGOGamePopup::onAccessChanged, this);
		constructor.BindEventCallback("check_toggled", &RmlGOGamePopup::onCheckToggled, this);
		constructor.BindEventCallback("create", &RmlGOGamePopup::onCreate, this);
		constructor.BindEventCallback("cancel", &RmlGOGamePopup::onCancel, this);
		constructor.BindEventCallback("join_password_changed", &RmlGOGamePopup::onJoinPasswordChanged, this);
		constructor.BindEventCallback("join", &RmlGOGamePopup::onJoin, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/GamePopup.rml");
}

void RmlGOGamePopup::open()
{
	load();
	if (!m_document)
		return;
	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::Modal);
	m_document->PullToFront();
}

void RmlGOGamePopup::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOGamePopup::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlGOGamePopup::back()
{
	press(m_kind == KIND_HOST ? "PopupHostGame.wnd:ButtonCancel" : "PopupJoinGame.wnd:ButtonCancel");
}

//-------------------------------------------------------------------------------------------------
void RmlGOGamePopup::read(GameWindow *root)
{
	set(m_modelHandle, "cancel_label", m_model.cancelLabel, unicodeToUtf8(TheGameText->fetch("GUI:Cancel")));
	set(m_modelHandle, "password_label", m_model.passwordLabel, unicodeToUtf8(TheGameText->fetch("GUI:Password")));
	set(m_modelHandle, "name_label", m_model.nameLabel, unicodeToUtf8(TheGameText->fetch("GUI:GameName")));
	if (m_kind == KIND_HOST)
		readHost(root);
	else
		readJoin(root);
}

// GenOnlinePopupHostGameInit() and its update: the title and button (Create Game, or Edit Game / Save for the host's own lobby),
// the access list, and each checkbox's text, tooltip, state and whether GO lets it change (stats games limit no armies).
void RmlGOGamePopup::readHost(GameWindow *root)
{
	GameWindow *title = child(root, "PopupHostGame.wnd:TitleLabel");
	GameWindow *create = child(root, "PopupHostGame.wnd:ButtonCreateGame");
	GameWindow *name = child(root, "PopupHostGame.wnd:TextEntryGameName");
	GameWindow *password = child(root, "PopupHostGame.wnd:TextEntryGamePassword");
	GameWindow *accessLabel = child(root, "PopupHostGame.wnd:LobbyAccessLabel");
	GameWindow *access = child(root, "PopupHostGame.wnd:ComboBoxLobbyAccess");

	set(m_modelHandle, "title", m_model.title, title ? unicodeToUtf8(GadgetStaticTextGetText(title)) : Rml::String());
	set(m_modelHandle, "create_label", m_model.createLabel, create ? unicodeToUtf8(create->winGetText()) : Rml::String());
	set(m_modelHandle, "name_max", m_model.nameMax, entryMax(name));
	set(m_modelHandle, "password_max", m_model.passwordMax, entryMax(password));
	set(m_modelHandle, "access_shown", m_model.accessShown, shown(access));
	set(m_modelHandle, "access_label", m_model.accessLabel, accessLabel ? unicodeToUtf8(GadgetStaticTextGetText(accessLabel)) : Rml::String());

	if (GameWindow *list = access != nullptr ? GadgetComboBoxGetListBox(access) : nullptr)
	{
		const Int count = GadgetListBoxGetNumEntries(list);
		bool changed = count != (Int)m_model.accessOptions.size();
		for (Int row = 0; row < count && !changed; ++row)
			changed = m_model.accessOptions[row].label != unicodeToUtf8(GadgetListBoxGetText(list, row, 0));
		if (changed)
		{
			// GO fills it once, at Init: the list is rebuilt whole, never shrinking under a shown <option>.
			m_model.accessOptions.clear();
			for (Int row = 0; row < count; ++row)
			{
				OptionModel option;
				option.label = unicodeToUtf8(GadgetListBoxGetText(list, row, 0));
				option.value = row;
				m_model.accessOptions.push_back(option);
			}
			if (m_modelHandle)
				m_modelHandle.DirtyVariable("access_options");
		}
		Int selected = 0;
		GadgetComboBoxGetSelectedPos(access, &selected);
		set(m_modelHandle, "access", m_model.access, selected >= 0 ? (int)selected : 0);
	}

	if ((int)m_model.checks.size() != kHostCheckCount)
	{
		m_model.checks.resize(kHostCheckCount);
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("checks");
	}
	bool checksChanged = false;
	for (int i = 0; i < kHostCheckCount; ++i)
	{
		GameWindow *box = child(root, kHostChecks[i]);
		CheckModel now;
		now.index = i;
		now.used = box != nullptr;
		now.shown = shown(box);
		now.enabled = enabled(box);
		now.checked = box != nullptr && GadgetCheckBoxIsChecked(box);
		now.label = box != nullptr ? unicodeToUtf8(box->winGetText()) : Rml::String();
		now.tooltip = box != nullptr ? unicodeToUtf8(box->winGetInstanceData()->getTooltipText()) : Rml::String();
		CheckModel &was = m_model.checks[i];
		if (was.label != now.label || was.tooltip != now.tooltip || was.checked != now.checked || was.enabled != now.enabled
			|| was.shown != now.shown || was.used != now.used || was.index != now.index)
		{
			was = now;
			checksChanged = true;
		}
	}
	if (checksChanged && m_modelHandle)
		m_modelHandle.DirtyVariable("checks");
}

// GenOnlinePopupJoinGameInit(): the game the password is for.
void RmlGOGamePopup::readJoin(GameWindow *root)
{
	GameWindow *gameName = child(root, "PopupJoinGame.wnd:StaticTextGameName");
	GameWindow *password = child(root, "PopupJoinGame.wnd:TextEntryGamePassword");
	set(m_modelHandle, "join_title", m_model.joinTitle, unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:JoinGame", L"Join Game")));
	set(m_modelHandle, "join_label", m_model.joinLabel, unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Join", L"Join")));
	set(m_modelHandle, "game_name", m_model.gameName, gameName ? unicodeToUtf8(GadgetStaticTextGetText(gameName)) : Rml::String());
	set(m_modelHandle, "password_max", m_model.passwordMax, entryMax(password));
}

//-------------------------------------------------------------------------------------------------
// The press the .wnd's button would have made: GBM_SELECTED to the popup's root. GO may close the popup inside it.
void RmlGOGamePopup::press(const char *buttonName)
{
	if (m_root == nullptr || m_kind == KIND_NONE)
		return;
	GameWindow *button = child(m_root, buttonName);
	if (button == nullptr)
		return;
	TheWindowManager->winSendSystemMsg(m_root, GBM_SELECTED, (WindowMsgData)button, button->winGetWindowId());
}

// The password popup has no button: GO joins on its entry's GEM_EDIT_DONE (Enter), which this sends.
void RmlGOGamePopup::join()
{
	GameWindow *entry = m_root != nullptr && m_kind == KIND_JOIN ? child(m_root, "PopupJoinGame.wnd:TextEntryGamePassword") : nullptr;
	if (entry == nullptr || m_model.joinPassword.empty())
		return;
	GadgetTextEntrySetText(entry, utf8ToUnicode(m_model.joinPassword));
	m_model.joinPassword.clear();
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("join_password");
	TheWindowManager->winSendSystemMsg(m_root, GEM_EDIT_DONE, (WindowMsgData)entry, 0);
}

// Typing goes into GO's entry, with its GEM_UPDATE_TEXT (it drops leading spaces from the name); Create reads GO's entries.
void RmlGOGamePopup::onNameChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *entry = m_root != nullptr && m_kind == KIND_HOST ? child(m_root, "PopupHostGame.wnd:TextEntryGameName") : nullptr;
	if (entry == nullptr)
		return;
	m_model.name = ev.GetParameter<Rml::String>("value", m_model.name);
	GadgetTextEntrySetText(entry, utf8ToUnicode(m_model.name));
	TheWindowManager->winSendSystemMsg(m_root, GEM_UPDATE_TEXT, (WindowMsgData)entry, 0);
}

void RmlGOGamePopup::onPasswordChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *entry = m_root != nullptr && m_kind == KIND_HOST ? child(m_root, "PopupHostGame.wnd:TextEntryGamePassword") : nullptr;
	if (entry == nullptr)
		return;
	m_model.password = ev.GetParameter<Rml::String>("value", m_model.password);
	GadgetTextEntrySetText(entry, utf8ToUnicode(m_model.password));
}

// The combo's own selection (its GCM_SELECTED reaches GO's handler, which has nothing to do for access).
void RmlGOGamePopup::onAccessChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	GameWindow *combo = m_root != nullptr && m_kind == KIND_HOST ? child(m_root, "PopupHostGame.wnd:ComboBoxLobbyAccess") : nullptr;
	const Rml::String value = ev.GetParameter<Rml::String>("value", "");
	if (combo == nullptr || value.empty())
		return;
	GadgetComboBoxSetSelectedPos(combo, atoi(value.c_str()));
}

// GO's box takes the state the card's box now has; its update then applies its rule (stats on: armies unlimited).
// Ronin @bugfix 30/11/2026 DX9: RmlUi sends "change" for every checked change, the card's own copy of GO's state too: a toggle
// here flipped GO's box each frame. Only a state GO's box lacks is set.
void RmlGOGamePopup::onCheckToggled(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args)
{
	if (args.empty() || m_root == nullptr || m_kind != KIND_HOST)
		return;
	const int index = args[0].Get<int>();
	GameWindow *box = index >= 0 && index < kHostCheckCount ? child(m_root, kHostChecks[index]) : nullptr;
	const bool checked = ev.GetParameter<bool>("checked", false);
	if (box != nullptr && shown(box) && enabled(box) && (GadgetCheckBoxIsChecked(box) != FALSE) != checked)
		GadgetCheckBoxSetChecked(box, checked ? TRUE : FALSE);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("checks");	// the box shows GO's state again, even when GO refused
}

void RmlGOGamePopup::onCreate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("PopupHostGame.wnd:ButtonCreateGame");
}

void RmlGOGamePopup::onCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	back();
}

// Enter in the password joins, as in GO's popup.
void RmlGOGamePopup::onJoinPasswordChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.joinPassword = ev.GetParameter<Rml::String>("value", m_model.joinPassword);
	if (ev.GetParameter<bool>("linebreak", false))
		join();
}

void RmlGOGamePopup::onJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	join();
}
