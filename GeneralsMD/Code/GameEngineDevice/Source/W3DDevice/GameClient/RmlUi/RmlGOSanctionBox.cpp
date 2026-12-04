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

// Ronin @feature 04/12/2026 DX9: GO's staff sanction dialog in RmlUi, as RmlGOSignInBox mirrors its sign-in dialog. GO's
// GenOnlineSanctionDialog.cpp keeps building, checking and sending; this hides its window and drives its gadgets.
#include "W3DDevice/GameClient/RmlUi/RmlGOSanctionBox.h"

#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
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
	const char *const kSanctionBoxKey = "RmlUi/GOSanctionBox";
	const char *const kRootName = "SanctionDialog.wnd:SanctionDialogRoot";
	const int kDurationButtons = 5;		// GO's ButtonDuration0-4 (SANCTION_DURATION_MAX_COUNT)

	GameWindow *child(GameWindow *root, const char *name)
	{
		return TheWindowManager->winGetWindowFromId(root, TheNameKeyGenerator->nameToKey(AsciiString(name)));
	}

	bool shown(GameWindow *window)
	{
		return window != nullptr && !window->winIsHidden();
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
}

//-------------------------------------------------------------------------------------------------
RmlGOSanctionBox &RmlGOSanctionBox::instance()
{
	static RmlGOSanctionBox s_box;
	return s_box;
}

// GenOnlineOpenSanctionDialog() makes the root; its finish() takes it. Only with the RmlUi shell (ModernUI) up.
void RmlGOSanctionBox::tick()
{
	RmlGOSanctionBox &box = instance();
	GameWindow *root = nullptr;
	if (TheWindowManager != nullptr && RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd")))
		root = child(nullptr, kRootName);

	if (root == nullptr)
	{
		if (box.isVisible())
			RmlUiScreenRegistry::close(AsciiString(kSanctionBoxKey));
		box.m_root = nullptr;
		return;
	}

	if (root != box.m_root)
	{
		box.m_root = root;	// GO's new dialog starts with an empty reason, and so does this
		set(box.m_modelHandle, "reason", box.m_model.reason, Rml::String());
	}
	if (!box.isVisible())
		RmlUiScreenRegistry::open(AsciiString(kSanctionBoxKey));
	if (!box.isVisible())
		return;	// no box (its document did not load): GO's own window stays up
	if (!root->winIsHidden())
		root->winHide(TRUE);	// its windows stay, unseen: GO's code still reads and writes them
	// GO focuses its reason entry; the IME manager follows the focus and takes every WM_CHAR ahead of RmlUi.
	if (inside(TheWindowManager->winGetFocus(), root))
		TheWindowManager->winSetFocus(nullptr);
	if (TheIMEManager != nullptr && inside(TheIMEManager->getWindow(), root))
		TheIMEManager->attach(nullptr);
	box.read(root);
}

void RmlGOSanctionBox::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("sanctionbox");
	if (constructor)
	{
		if (Rml::StructHandle<DurationModel> duration = constructor.RegisterStruct<DurationModel>())
		{
			duration.RegisterMember("label", &DurationModel::label);
			duration.RegisterMember("on", &DurationModel::on);
			duration.RegisterMember("index", &DurationModel::index);
		}
		constructor.RegisterArray<Rml::Vector<DurationModel>>();
		constructor.Bind("title", &m_model.title);
		constructor.Bind("show_durations", &m_model.showDurations);
		constructor.Bind("duration_label", &m_model.durationLabel);
		constructor.Bind("durations", &m_model.durations);
		constructor.Bind("reason_label", &m_model.reasonLabel);
		constructor.Bind("reason", &m_model.reason);
		constructor.Bind("message", &m_model.message);
		constructor.Bind("confirm_label", &m_model.confirmLabel);
		constructor.Bind("confirm_enabled", &m_model.confirmEnabled);
		constructor.Bind("cancel_label", &m_model.cancelLabel);

		constructor.BindEventCallback("duration", &RmlGOSanctionBox::onDuration, this);
		constructor.BindEventCallback("reason_changed", &RmlGOSanctionBox::onReasonChanged, this);
		constructor.BindEventCallback("confirm", &RmlGOSanctionBox::onConfirm, this);
		constructor.BindEventCallback("cancel", &RmlGOSanctionBox::onCancel, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/SanctionBox.rml");
}

// Modal, the reason field focused (its autofocus), as GO's dialog focuses its entry.
void RmlGOSanctionBox::open()
{
	load();
	if (!m_document)
		return;
	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::Modal, Rml::FocusFlag::Auto);
	m_document->PullToFront();
}

void RmlGOSanctionBox::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOSanctionBox::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlGOSanctionBox::back()
{
	press("SanctionDialog.wnd:ButtonCancel");
}

// GenOnlineOpenSanctionDialog(), showDurations(), setConfirming() and setMessage() write these gadgets; the reason is this
// box's own, written the other way (onReasonChanged()).
void RmlGOSanctionBox::read(GameWindow *root)
{
	GameWindow *durationLabel = child(root, "SanctionDialog.wnd:StaticTextDuration");
	GameWindow *confirm = child(root, "SanctionDialog.wnd:ButtonConfirm");
	GameWindow *cancel = child(root, "SanctionDialog.wnd:ButtonCancel");
	set(m_modelHandle, "title", m_model.title, staticText(child(root, "SanctionDialog.wnd:StaticTextTitle")));
	set(m_modelHandle, "show_durations", m_model.showDurations, shown(durationLabel));
	set(m_modelHandle, "duration_label", m_model.durationLabel, staticText(durationLabel));
	set(m_modelHandle, "reason_label", m_model.reasonLabel, staticText(child(root, "SanctionDialog.wnd:StaticTextReason")));
	set(m_modelHandle, "message", m_model.message, staticText(child(root, "SanctionDialog.wnd:StaticTextMessage")));
	set(m_modelHandle, "confirm_label", m_model.confirmLabel, confirm != nullptr ? unicodeToUtf8(confirm->winGetText()) : Rml::String());
	set(m_modelHandle, "confirm_enabled", m_model.confirmEnabled, confirm != nullptr && confirm->winGetEnabled() != FALSE);
	set(m_modelHandle, "cancel_label", m_model.cancelLabel, cancel != nullptr ? unicodeToUtf8(cancel->winGetText()) : Rml::String());

	// The durations GO shows for the action (none for a kick), the chosen one pressed.
	Rml::Vector<DurationModel> durations;
	for (int i = 0; i < kDurationButtons; ++i)
	{
		char name[48];
		_snprintf_s(name, sizeof(name), _TRUNCATE, "SanctionDialog.wnd:ButtonDuration%d", i);
		GameWindow *button = child(root, name);
		if (!shown(button))
			continue;
		DurationModel duration;
		duration.label = unicodeToUtf8(button->winGetText());
		duration.on = GadgetCheckLikeButtonIsChecked(button) != FALSE;
		duration.index = i;
		durations.push_back(duration);
	}
	bool same = durations.size() == m_model.durations.size();
	for (size_t i = 0; same && i < durations.size(); ++i)
		same = durations[i].label == m_model.durations[i].label && durations[i].on == m_model.durations[i].on
			&& durations[i].index == m_model.durations[i].index;
	if (!same)
	{
		m_model.durations.swap(durations);
		if (m_modelHandle)
			m_modelHandle.DirtyVariable("durations");
	}
}

// The press the .wnd's button would have made: GBM_SELECTED to the root's dialogSystem(). It may close the dialog.
void RmlGOSanctionBox::press(const char *buttonName)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *button = root ? child(root, buttonName) : nullptr;
	if (button == nullptr || button->winIsHidden())
		return;
	TheWindowManager->winSendSystemMsg(root, GBM_SELECTED, (WindowMsgData)button, button->winGetWindowId());
}

void RmlGOSanctionBox::onDuration(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index < 0 || index >= kDurationButtons)
		return;
	char name[48];
	_snprintf_s(name, sizeof(name), _TRUNCATE, "SanctionDialog.wnd:ButtonDuration%d", index);
	press(name);
}

// Each change goes into GO's entry, which its send() reads; Enter sends, as GO's GEM_EDIT_DONE does.
void RmlGOSanctionBox::onReasonChanged(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	m_model.reason = ev.GetParameter<Rml::String>("value", m_model.reason);
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	if (GameWindow *entry = root ? child(root, "SanctionDialog.wnd:TextEntryReason") : nullptr)
		GadgetTextEntrySetText(entry, utf8ToUnicode(m_model.reason));
	if (ev.GetParameter<bool>("linebreak", false) && m_model.confirmEnabled)
		press("SanctionDialog.wnd:ButtonConfirm");
}

void RmlGOSanctionBox::onConfirm(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("SanctionDialog.wnd:ButtonConfirm");
}

void RmlGOSanctionBox::onCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	press("SanctionDialog.wnd:ButtonCancel");
}
