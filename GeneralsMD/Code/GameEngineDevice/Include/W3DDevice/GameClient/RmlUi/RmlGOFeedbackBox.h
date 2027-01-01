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

// Ronin @feature 18/12/2026 DX9: GO's feedback screen (GenOnlineFeedbackDialog.wnd) drawn by RmlUi, as RmlGOSanctionBox. GO's
// code runs unchanged: this hides its window, shows what it holds, types the description into it and presses its buttons.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class ElementDocument; class Event; }
class GameWindow;

class RmlGOFeedbackBox
{
public:
	static RmlGOFeedbackBox &instance();
	static void tick();		// RmlUiManager::update(): opens with GO's dialog window, follows it, closes when it goes
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: the dialog's Cancel, as its dialogInput()

private:
	RmlGOFeedbackBox() {}

	void load();
	void read(GameWindow *root);
	void press(const char *buttonName);

	void onCategory(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onFaction(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onDescriptionChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSend(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	GameWindow *m_root = nullptr;		// GO's dialog shown: a new one starts with an empty description

	struct ChoiceModel
	{
		Rml::String label;
		bool on = false;			// GO's chosen one (its check-like button's pressed look)
		int index = 0;				// GO's ButtonCategory<index> / ButtonFaction<index>
	};

	struct Model
	{
		Rml::String title;
		Rml::String categoryLabel;
		Rml::Vector<ChoiceModel> categories;
		Rml::String factionLabel;
		Rml::Vector<ChoiceModel> factions;
		Rml::String descriptionLabel;
		Rml::String description;	// typed here, written into GO's text entry
		Rml::String hint;			// GO's hint while the description is empty
		Rml::String message;		// GO's line: what is missing, Sending..., a refusal
		Rml::String sendLabel;
		bool sendEnabled = true;	// off while the report is on its way
		Rml::String cancelLabel;
	} m_model;
};

// Ronin @feature 01/01/2027 DX9: GO's appeal of a ban (GenOnlineAppealDialog.wnd), the same way: what GO's dialog says about
// the ban, the text while the ban can be appealed, and its buttons.
class RmlGOAppealBox
{
public:
	static RmlGOAppealBox &instance();
	static void tick();		// RmlUiManager::update(), as the feedback box
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: the dialog's Close, as its dialogInput()

private:
	RmlGOAppealBox() {}

	void load();
	void read(GameWindow *root);
	void press(const char *buttonName);

	void onTextChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onSend(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onWebPage(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	GameWindow *m_root = nullptr;		// GO's dialog shown: a new one starts with an empty text
	bool m_focusText = false;			// the text just appeared: it takes the focus, as GO's entry does

	struct Model
	{
		Rml::String title;
		Rml::String info;			// GO's word on the ban: why to write, or why it cannot be appealed
		bool canAppeal = false;		// GO shows its entry and Send only then
		Rml::String text;			// typed here, written into GO's text entry
		Rml::String hint;			// GO's hint while the text is empty
		Rml::String message;		// GO's line: what is missing, Sending..., a refusal
		Rml::String sendLabel;
		bool sendEnabled = true;	// off while the appeal is on its way
		bool showWebPage = false;
		Rml::String webPageLabel;
		Rml::String closeLabel;
	} m_model;
};

// Ronin @feature 01/01/2027 DX9: GO's list of the reports the player sent and what became of them
// (GenOnlineMyReportsDialog.wnd), the same way.
class RmlGOReportsBox
{
public:
	static RmlGOReportsBox &instance();
	static void tick();		// RmlUiManager::update(), as the feedback box
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: the dialog's Close, as its dialogInput()

private:
	RmlGOReportsBox() {}

	void load();
	void read(GameWindow *root);

	void onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;

	struct ReportModel
	{
		Rml::String date;
		Rml::String category;
		Rml::String outcome;
		bool waiting = false;		// no moderator decided yet: GO's muted colour
	};

	struct Model
	{
		Rml::String title;
		Rml::Vector<ReportModel> reports;	// newest first, as GO's list
		Rml::String message;		// GO's line: loading, none, how long they stay, a failure
		Rml::String closeLabel;
	} m_model;
};
