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

// Ronin @feature 04/12/2026 DX9: GO's staff sanction dialog (GenOnlineSanctionDialog.wnd: Kick, Mute, Ban) drawn by RmlUi. GO's
// code runs unchanged: this hides its window, shows what it holds, types the reason into it and presses its buttons.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class ElementDocument; class Event; }
class GameWindow;

class RmlGOSanctionBox
{
public:
	static RmlGOSanctionBox &instance();
	static void tick();		// RmlUiManager::update(): opens with GO's dialog window, follows it, closes when it goes
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: the dialog's Cancel, as its dialogInput()

private:
	RmlGOSanctionBox() {}

	void load();
	void read(GameWindow *root);
	void press(const char *buttonName);

	void onDuration(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onReasonChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onConfirm(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	GameWindow *m_root = nullptr;		// GO's dialog shown: a new one (another player, another action) starts with no reason

	struct DurationModel
	{
		Rml::String label;
		bool on = false;			// GO's chosen duration (its check-like button's pressed look)
		int index = 0;				// GO's ButtonDuration<index>
	};

	struct Model
	{
		Rml::String title;			// "Ban <player>"
		bool showDurations = false;	// Kick has none
		Rml::String durationLabel;
		Rml::Vector<DurationModel> durations;
		Rml::String reasonLabel;	// "Reason", or "Reason (optional)" but for a ban
		Rml::String reason;			// typed here, written into GO's text entry
		Rml::String message;		// GO's line: what is missing, the ban's question, Sending..., a refusal
		Rml::String confirmLabel;	// the action, then "Confirm ban"
		bool confirmEnabled = true;	// off while the request runs
		Rml::String cancelLabel;
	} m_model;
};
