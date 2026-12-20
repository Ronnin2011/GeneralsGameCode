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

// Ronin @feature 20/12/2026 DX9: the in-game chat line as an RmlUi strip (RmlInGameChat.h). InGameChat.wnd stays open off the
// screen and keeps the keys; this reads its entry every frame and sends the clicks back to it.
#include "W3DDevice/GameClient/RmlUi/RmlInGameChat.h"

#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/DisplayString.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "W3DDevice/GameClient/RmlUi/RmlControlBarScreen.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"
#if defined(GENONLINE)
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#endif

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <algorithm>
#include <string>

namespace
{
	const char *const kParentName = "InGameChat.wnd:ParentInGameChat";
	const char *const kEntryName = "InGameChat.wnd:TextEntryChat";
	const char *const kTypeName = "InGameChat.wnd:StaticTextChatType";
	const char *const kClearName = "InGameChat.wnd:ButtonClear";

	GameWindow *chatWindow(const char *name)
	{
		return TheWindowManager && TheNameKeyGenerator ? TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey(name)) : nullptr;
	}

	// The typed text as it shows: GO's hidden marks out.
	Rml::String visible(const std::wstring &text)
	{
#if defined(GENONLINE)
		return unicodeToUtf8(UnicodeString(RmlGOVisibleText(text).c_str()));
#else
		return unicodeToUtf8(UnicodeString(text.c_str()));
#endif
	}

	// The label's colour: the chat type it names, or a whisper (GO's "To name:").
	const char *labelKind(const UnicodeString &label)
	{
		if (!TheGameText || label.isEmpty())
			return "everyone";
		if (label == TheGameText->fetch("Chat:Allies"))
			return "allies";
		if (label == TheGameText->fetch("Chat:Observers"))
			return "observers";
		if (label == TheGameText->fetch("Chat:Everyone") || label == TheGameText->fetch("Chat:Players"))
			return "everyone";
#if defined(GENONLINE)
		return "whisper";
#else
		return "everyone";
#endif
	}
}

//-------------------------------------------------------------------------------------------------
RmlInGameChat &RmlInGameChat::instance()
{
	static RmlInGameChat s_chat;
	return s_chat;
}

void RmlInGameChat::tick()
{
	if (!TheRmlUiManager || !TheRmlUiManager->getContext() || !RmlUiScreenRegistry::isRegistered(AsciiString(INGAMECHAT_RMLUI_KEY)))
		return;
	instance().refresh();
}

void RmlInGameChat::load()
{
	if (m_document || m_loadFailed || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	if (!m_modelHandle)
	{
		Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("ingamechat");
		if (!constructor)
		{
			m_loadFailed = true;
			return;
		}
		constructor.Bind("label", &m_model.label);
		constructor.Bind("kind", &m_model.kind);
		constructor.Bind("before", &m_model.before);
		constructor.Bind("selected", &m_model.selected);
		constructor.Bind("after", &m_model.after);
		constructor.Bind("caret_after_selection", &m_model.caretAfterSelection);
		constructor.Bind("hint", &m_model.hint);
		constructor.Bind("focus", &m_model.focus);
		constructor.Bind("has_text", &m_model.hasText);
		constructor.BindEventCallback("focus_entry", &RmlInGameChat::onFocus, this);
		constructor.BindEventCallback("clear_entry", &RmlInGameChat::onClear, this);
		m_modelHandle = constructor.GetModelHandle();
	}

	m_document = TheRmlUiManager->loadScreen("Data/UI/InGameChat.rml");
	if (!m_document)
		m_loadFailed = true;
}

void RmlInGameChat::close()
{
	if (IsInGameChatActive())
		HideInGameChat();
	hide();
}

void RmlInGameChat::hide()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
	m_signature.clear();
}

bool RmlInGameChat::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// InGameChat.cpp's line as its entry holds it: the chat type, the text around GO's caret and selection, the completion after it.
void RmlInGameChat::refresh()
{
	GameWindow *parent = chatWindow(kParentName);
	GameWindow *entry = chatWindow(kEntryName);
	if (!parent || !entry || !IsInGameChatActive())
	{
		hide();
		return;
	}

	load();
	if (!m_document)
		return;		// no strip: the 2003 line stays where it is

	// The 2003 line keeps the keyboard off the screen; this runs before the windows paint (W3DInGameUI::draw()), so it never shows.
	Int x = 0, y = 0;
	parent->winGetPosition(&x, &y);
	if (x > -5000)
		parent->winSetPosition(-10000, y);

	Model next;
	GameWindow *type = chatWindow(kTypeName);
	const UnicodeString label = type ? GadgetStaticTextGetText(type) : UnicodeString::TheEmptyString;
	next.label = unicodeToUtf8(label);
	next.kind = labelKind(label);

	const std::wstring text = GadgetTextEntryGetText(entry).str();
	const Int length = (Int)text.size();
	const EntryData *data = (const EntryData *)entry->winGetUserData();
	const Int caret = data ? (std::min)((Int)data->charPos, length) : length;
	Int first = caret;
	Int last = caret;
#if defined(GENONLINE)
	if (data && data->selectAnchor >= 0 && data->selectAnchor != caret)
	{
		const Int anchor = (std::min)((Int)data->selectAnchor, length);
		first = (std::min)(caret, anchor);
		last = (std::max)(caret, anchor);
	}
#endif
	next.before = visible(text.substr(0, first));
	next.selected = visible(text.substr(first, last - first));
	next.after = visible(text.substr(last));
	next.caretAfterSelection = last > first && caret == last;
	next.focus = TheWindowManager->winGetFocus() == entry;
	next.hasText = length > 0;
#if defined(GENONLINE)
	if (next.focus && first == last && caret == length && data && data->completionHint)
		next.hint = visible(data->completionHint->getText().str());
#endif

	const Rml::String signature = next.label + '\x1E' + next.kind + '\x1E' + next.before + '\x1E' + next.selected + '\x1E' + next.after
		+ '\x1E' + next.hint + (next.caretAfterSelection ? "a" : "-") + (next.focus ? "f" : "-") + (next.hasText ? "t" : "-");
	if (signature != m_signature)
	{
		m_signature = signature;
		m_model = next;
		if (m_modelHandle)
			m_modelHandle.DirtyAllVariables();
	}

	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
	place();
}

// The 2003 line's left and the top of our control bar's panels under it (as RmlGOInGamePanel::place()), the screen's foot without them.
void RmlInGameChat::place()
{
	Rml::Context *context = m_document->GetContext();
	if (!context)
		return;
	const Rml::Vector2i screen = context->GetDimensions();
	const float dp = context->GetDensityIndependentPixelRatio();
	const int margin = (int)(8.0f * dp + 0.5f);
	const int left = (int)(screen.x * 8.0f / 800.0f + 0.5f);	// InGameChat.wnd's left at 800x600
	const int width = (std::min)((int)(screen.x * 0.6f), (int)(900.0f * dp + 0.5f));
	const int height = (int)(36.0f * dp + 0.5f);
	int bottom = screen.y - margin;

	Rml::ElementDocument *bar = RmlControlBarScreen::instance().document();
	if (bar && bar->IsVisible())
	{
		for (int i = 0; i < bar->GetNumChildren(); ++i)
		{
			Rml::Element *panel = bar->GetChild(i);
			if (!panel || panel->GetId() == "cb-tip" || panel->GetOffsetHeight() <= 0.0f)
				continue;
			const float panelTop = panel->GetAbsoluteTop();
			const float panelLeft = panel->GetAbsoluteLeft();
			if (panelTop < screen.y * 0.5f || panelLeft >= (float)(left + width) || panelLeft + panel->GetOffsetWidth() <= (float)left)
				continue;
			bottom = (std::min)(bottom, (int)panelTop - margin);
		}
	}

	m_document->SetProperty(Rml::PropertyId::Width, Rml::Property((float)width, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Left, Rml::Property((float)left, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Top, Rml::Property((float)(bottom - height), Rml::Unit::PX));
}

// A click on the line gives GO's entry the keyboard back.
void RmlInGameChat::onFocus(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (GameWindow *entry = chatWindow(kEntryName))
		TheWindowManager->winSetFocus(entry);
}

// InGameChat.wnd's Clear: its own handler empties the entry and the kept line; the completion follows the empty text.
void RmlInGameChat::onClear(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	GameWindow *parent = chatWindow(kParentName);
	GameWindow *clear = chatWindow(kClearName);
	GameWindow *entry = chatWindow(kEntryName);
	if (!parent || !clear || !entry)
		return;
	TheWindowManager->winSendSystemMsg(parent, GBM_SELECTED, (WindowMsgData)clear, clear->winGetWindowId());
#if defined(GENONLINE)
	TheWindowManager->winSendSystemMsg(parent, GEM_UPDATE_TEXT, (WindowMsgData)entry, 0);
#endif
	TheWindowManager->winSetFocus(entry);
}
