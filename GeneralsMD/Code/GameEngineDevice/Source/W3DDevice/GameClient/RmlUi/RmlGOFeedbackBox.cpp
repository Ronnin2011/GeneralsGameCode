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

// Ronin @feature 18/12/2026 DX9: GO's feedback screen in RmlUi, as RmlGOSanctionBox mirrors its sanction dialog. GO's
// GenOnlineFeedbackDialog.cpp keeps reading the match, checking and sending; this hides its window and drives its gadgets.
#include "W3DDevice/GameClient/RmlUi/RmlGOFeedbackBox.h"

#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/IMEManager.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cstdio>

namespace
{
	// The registry's key: not a .wnd path, so GO's own winCreateLayout() of the dialog is never routed.
	const char *const kFeedbackBoxKey = "RmlUi/GOFeedbackBox";
	const char *const kRootName = "FeedbackDialog.wnd:FeedbackDialogRoot";
	const int kCategories = 4;		// GO's ButtonCategory0-3 (GenOnlineFeedback::CATEGORY_COUNT)
	const int kFactions = 4;		// GO's ButtonFaction0-3 (GenOnlineFeedback::FACTION_COUNT)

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

	Rml::String staticText(GameWindow *window)
	{
		return window != nullptr ? unicodeToUtf8(GadgetStaticTextGetText(window)) : Rml::String();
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

	// GO's row of check-like buttons <prefix><i>: their labels and the chosen one; dirties the list only when it changed.
	template <typename Choice>
	void readChoices(GameWindow *root, const char *prefix, int count, Rml::Vector<Choice> &field, Rml::DataModelHandle &handle, const char *name)
	{
		Rml::Vector<Choice> choices;
		for (int i = 0; i < count; ++i)
		{
			char buttonName[64];
			_snprintf_s(buttonName, sizeof(buttonName), _TRUNCATE, "%s%d", prefix, i);
			GameWindow *button = child(root, buttonName);
			if (button == nullptr)
				continue;
			Choice choice;
			choice.label = unicodeToUtf8(button->winGetText());
			choice.on = GadgetCheckLikeButtonIsChecked(button) != FALSE;
			choice.index = i;
			choices.push_back(choice);
		}
		bool same = choices.size() == field.size();
		for (size_t i = 0; same && i < choices.size(); ++i)
			same = choices[i].label == field[i].label && choices[i].on == field[i].on && choices[i].index == field[i].index;
		if (!same)
		{
			field.swap(choices);
			if (handle)
				handle.DirtyVariable(name);
		}
	}
}

//-------------------------------------------------------------------------------------------------
RmlGOFeedbackBox &RmlGOFeedbackBox::instance()
{
	static RmlGOFeedbackBox s_box;
	return s_box;
}

// GenOnlineOpenFeedbackDialog() makes the root; its finish() takes it. Only with the RmlUi shell (ModernUI) up.
void RmlGOFeedbackBox::tick()
{
	RmlGOFeedbackBox &box = instance();
	GameWindow *root = nullptr;
	if (TheWindowManager != nullptr && RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd")))
		root = child(nullptr, kRootName);

	if (root == nullptr)
	{
		if (box.isVisible())
			RmlUiScreenRegistry::close(AsciiString(kFeedbackBoxKey));
		box.m_root = nullptr;
		return;
	}

	if (root != box.m_root)
	{
		box.m_root = root;	// GO's new dialog starts with an empty description, and so does this
		set(box.m_modelHandle, "description", box.m_model.description, Rml::String());
	}
	if (!box.isVisible())
		RmlUiScreenRegistry::open(AsciiString(kFeedbackBoxKey));
	if (!box.isVisible())
		return;	// no box (its document did not load): GO's own window stays up
	if (!root->winIsHidden())
		root->winHide(TRUE);	// its windows stay, unseen: GO's code still reads and writes them
	// GO focuses its description entry; the IME manager follows the focus and takes every WM_CHAR ahead of RmlUi.
	if (inside(TheWindowManager->winGetFocus(), root))
		TheWindowManager->winSetFocus(nullptr);
	if (TheIMEManager != nullptr && inside(TheIMEManager->getWindow(), root))
		TheIMEManager->attach(nullptr);
	box.read(root);
}

void RmlGOFeedbackBox::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("feedbackbox");
	if (constructor)
	{
		if (Rml::StructHandle<ChoiceModel> choice = constructor.RegisterStruct<ChoiceModel>())
		{
			choice.RegisterMember("label", &ChoiceModel::label);
			choice.RegisterMember("on", &ChoiceModel::on);
			choice.RegisterMember("index", &ChoiceModel::index);
		}
		constructor.RegisterArray<Rml::Vector<ChoiceModel>>();
		constructor.Bind("title", &m_model.title);
		constructor.Bind("category_label", &m_model.categoryLabel);
		constructor.Bind("categories", &m_model.categories);
		constructor.Bind("faction_label", &m_model.factionLabel);
		constructor.Bind("factions", &m_model.factions);
		constructor.Bind("description_label", &m_model.descriptionLabel);
		constructor.Bind("description", &m_model.description);
		constructor.Bind("hint", &m_model.hint);
		constructor.Bind("message", &m_model.message);
		constructor.Bind("send_label", &m_model.sendLabel);
		constructor.Bind("send_enabled", &m_model.sendEnabled);
		constructor.Bind("cancel_label", &m_model.cancelLabel);

		constructor.BindEventCallback("category", &RmlGOFeedbackBox::onCategory, this);
		constructor.BindEventCallback("faction", &RmlGOFeedbackBox::onFaction, this);
		constructor.BindEventCallback("description_changed", &RmlGOFeedbackBox::onDescriptionChanged, this);
		constructor.BindEventCallback("send", &RmlGOFeedbackBox::onSend, this);
		constructor.BindEventCallback("cancel", &RmlGOFeedbackBox::onCancel, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	// GenOnlineOpenFeedbackDialog()'s hint, drawn by its drawDescription() and kept in GO's file
	m_model.hint = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOFeedbackHint", L"What happened, and what did you expect?"));
	m_document = TheRmlUiManager->loadScreen("Data/UI/FeedbackBox.rml");
}

// Modal, the description focused (its autofocus), as GO's dialog focuses its entry.
void RmlGOFeedbackBox::open()
{
	load();
	if (!m_document)
		return;
	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::Modal, Rml::FocusFlag::Auto);
	m_document->PullToFront();
}

void RmlGOFeedbackBox::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOFeedbackBox::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlGOFeedbackBox::back()
{
	press("FeedbackDialog.wnd:ButtonCancel");
}

// GenOnlineOpenFeedbackDialog(), showChoices(), setMessage() and send() write these gadgets; the description is this box's
// own, written the other way (onDescriptionChanged()).
void RmlGOFeedbackBox::read(GameWindow *root)
{
	GameWindow *sendButton = child(root, "FeedbackDialog.wnd:ButtonSend");
	GameWindow *cancel = child(root, "FeedbackDialog.wnd:ButtonCancel");
	set(m_modelHandle, "title", m_model.title, staticText(child(root, "FeedbackDialog.wnd:StaticTextTitle")));
	set(m_modelHandle, "category_label", m_model.categoryLabel, staticText(child(root, "FeedbackDialog.wnd:StaticTextCategory")));
	set(m_modelHandle, "faction_label", m_model.factionLabel, staticText(child(root, "FeedbackDialog.wnd:StaticTextFaction")));
	set(m_modelHandle, "description_label", m_model.descriptionLabel, staticText(child(root, "FeedbackDialog.wnd:StaticTextDescription")));
	set(m_modelHandle, "message", m_model.message, staticText(child(root, "FeedbackDialog.wnd:StaticTextMessage")));
	set(m_modelHandle, "send_label", m_model.sendLabel, sendButton != nullptr ? unicodeToUtf8(sendButton->winGetText()) : Rml::String());
	set(m_modelHandle, "send_enabled", m_model.sendEnabled, sendButton != nullptr && sendButton->winGetEnabled() != FALSE);
	set(m_modelHandle, "cancel_label", m_model.cancelLabel, cancel != nullptr ? unicodeToUtf8(cancel->winGetText()) : Rml::String());
	readChoices(root, "FeedbackDialog.wnd:ButtonCategory", kCategories, m_model.categories, m_modelHandle, "categories");
	readChoices(root, "FeedbackDialog.wnd:ButtonFaction", kFactions, m_model.factions, m_modelHandle, "factions");
}

// The press the .wnd's button would have made: GBM_SELECTED to the root's dialogSystem(). It may close the dialog.
void RmlGOFeedbackBox::press(const char *buttonName)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *button = root ? child(root, buttonName) : nullptr;
	if (button == nullptr)
		return;
	TheWindowManager->winSendSystemMsg(root, GBM_SELECTED, (WindowMsgData)button, button->winGetWindowId());
}

void RmlGOFeedbackBox::onCategory(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index < 0 || index >= kCategories)
		return;
	char name[64];
	_snprintf_s(name, sizeof(name), _TRUNCATE, "FeedbackDialog.wnd:ButtonCategory%d", index);
	press(name);
}

void RmlGOFeedbackBox::onFaction(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index < 0 || index >= kFactions)
		return;
	char name[64];
	_snprintf_s(name, sizeof(name), _TRUNCATE, "FeedbackDialog.wnd:ButtonFaction%d", index);
	press(name);
}

// Each change goes into GO's entry, which its send() reads. Enter is a new line here as in GO's box (its GEM_EDIT_DONE):
// a report goes out only from Send report.
void RmlGOFeedbackBox::onDescriptionChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.description = ev.GetParameter<Rml::String>("value", m_model.description);
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	if (GameWindow *entry = root ? child(root, "FeedbackDialog.wnd:TextEntryDescription") : nullptr)
		GadgetTextEntrySetText(entry, utf8ToUnicode(m_model.description));
}

void RmlGOFeedbackBox::onSend(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_model.sendEnabled)
		press("FeedbackDialog.wnd:ButtonSend");
}

void RmlGOFeedbackBox::onCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("FeedbackDialog.wnd:ButtonCancel");
}
