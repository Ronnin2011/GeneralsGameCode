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

// Ronin @feature 20/12/2026 DX9: the in-game chat line (Enter) as an RmlUi strip above our control bar. InGameChat.cpp keeps its
// window off the screen with the keys, chat types, whispers and Tab completion; this draws what its entry holds.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class ElementDocument; class Event; }

#define INGAMECHAT_RMLUI_KEY "RmlUi/InGameChat"

class RmlInGameChat
{
public:
	static RmlInGameChat &instance();
	static void tick();		// RmlUiManager::update(): the line while InGameChat.wnd is open, hidden otherwise
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); m_signature.clear(); m_loadFailed = false; }

	void close();
	bool isVisible() const;

private:
	RmlInGameChat() {}

	void load();
	void hide();
	void refresh();
	void place();

	void onFocus(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onClear(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	Rml::String m_signature;		// the line last put in the model
	bool m_loadFailed = false;		// one try: a document that failed waits for the next context

	struct Model
	{
		Rml::String label;			// the chat type: Everyone, Allies, Observers, or GO's "To name:" while whispering
		Rml::String kind;			// everyone, allies, observers, whisper: the label's colour
		Rml::String before;			// the text before the caret, or before the selection
		Rml::String selected;		// GO's shift selection
		Rml::String after;			// the rest of the text
		bool caretAfterSelection = false;
		Rml::String hint;			// GO's Tab completion, grey after the text while the caret is at its end
		bool focus = false;			// the entry has the keyboard: the caret blinks
		bool hasText = false;		// the clear button shows
	} m_model;
};
