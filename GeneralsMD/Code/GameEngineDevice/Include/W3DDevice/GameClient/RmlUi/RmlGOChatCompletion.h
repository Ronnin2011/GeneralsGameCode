/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2027 The Generals Online Team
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

// FILE: RmlGOChatCompletion.h
// Author: Ronin, January 2027

// Ronin @feature 01/01/2027 DX9: GO's completion of names and commands (ChatCompletion.cpp) for a page's chat field. GO's menu finds
// the matches for its own hidden entry, which follows the field's text; the page shows its grey rest and sends it the Tab key.

#pragma once

#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/DisplayString.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Input.h>
#include <RmlUi/Core/StringUtilities.h>

// The field's text changed: GO's entry gets it, and GO's handler (GEM_UPDATE_TEXT) works out the rest of the name or command.
// A text GO's entry holds already is GO's own completion (below), which a new search would end.
inline void RmlGOChatTyped(GameWindow *entry, const Rml::String &text)
{
	const UnicodeString typed = utf8ToUnicode(text);
	if (entry == nullptr || GadgetTextEntryGetText(entry).compare(typed) == 0)
		return;
	GadgetTextEntrySetText(entry, typed);
	TheWindowManager->winSendSystemMsg(entry->winGetOwner(), GEM_UPDATE_TEXT, (WindowMsgData)entry, 0);
}

// Tab at the end of the text completes it, each further Tab takes the next match, with Shift the one before. As in GO's entry,
// Tab never leaves the field.
inline void RmlGOChatKey(GameWindow *entry, Rml::Event &ev)
{
	if (ev.GetParameter<int>("key_identifier", 0) != Rml::Input::KI_TAB)
		return;
	ev.StopPropagation();
	Rml::ElementFormControlInput *field = rmlui_dynamic_cast<Rml::ElementFormControlInput *>(ev.GetCurrentElement());
	Rml::Context *context = field != nullptr ? field->GetContext() : nullptr;
	if (entry == nullptr || context == nullptr)
		return;
	const Rml::String typed = field->GetValue();
	int caret = 0;
	field->GetSelection(nullptr, &caret, nullptr);
	if (caret < (int)Rml::StringUtilities::LengthUTF8(typed))
		return;
	TheWindowManager->winSendSystemMsg(entry->winGetOwner(), GEM_TAB_COMPLETE, (WindowMsgData)entry,
		(WindowMsgData)ev.GetParameter<bool>("shift_key", false));
	const Rml::String completed = unicodeToUtf8(GadgetTextEntryGetText(entry));
	if (completed == typed)
		return;
	// Typed over the old text, so the field moves its caret and scrolls as it does for any typing.
	field->Select();
	context->ProcessTextInput(completed);
}

// Each frame: the rest GO would draw in grey behind the text; only in the focused field, with the caret at the end of its text.
inline Rml::String RmlGOChatHint(GameWindow *entry, Rml::ElementDocument *document)
{
	const EntryData *data = entry != nullptr ? (const EntryData *)entry->winGetUserData() : nullptr;
	if (data == nullptr || data->completionHint == nullptr || data->completionHint->getTextLength() == 0)
		return Rml::String();
	Rml::Context *context = document != nullptr ? document->GetContext() : nullptr;
	Rml::ElementFormControlInput *field = context != nullptr
		? rmlui_dynamic_cast<Rml::ElementFormControlInput *>(context->GetFocusElement()) : nullptr;
	if (field == nullptr || field->GetOwnerDocument() != document || !field->IsClassSet("chat-input"))
		return Rml::String();
	int first = 0, last = 0;
	field->GetSelection(&first, &last, nullptr);
	if (first != last || last < (int)Rml::StringUtilities::LengthUTF8(field->GetValue()))
		return Rml::String();
	return unicodeToUtf8(data->completionHint->getText());
}
