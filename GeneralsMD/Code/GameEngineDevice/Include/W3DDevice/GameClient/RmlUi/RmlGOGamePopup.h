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

// Ronin @feature 30/11/2026 DX9: GO's Create Game and password popups (PopupHostGame.wnd, PopupJoinGame.wnd) over the RmlUi hub.
// GO's code builds and answers its popup as before; this hides it, shows its fields and presses its buttons.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class ElementDocument; class Event; }
class GameWindow;

class RmlGOGamePopup
{
public:
	static RmlGOGamePopup &instance();
	static void tick();		// RmlUiManager::update(): follows GO's two overlays while the hub is up
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: GO's Cancel, as its popups' ESC

private:
	enum Kind { KIND_NONE, KIND_HOST, KIND_JOIN };

	RmlGOGamePopup() {}

	void load();
	void read(GameWindow *root);
	void readHost(GameWindow *root);
	void readJoin(GameWindow *root);
	void press(const char *buttonName);
	void join();

	void onNameChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPasswordChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onAccessChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCheckToggled(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCreate(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onCancel(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onJoinPasswordChanged(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onJoin(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	Kind m_kind = KIND_NONE;
	GameWindow *m_root = nullptr;		// GO's popup this hid; a new one fills the fields again
	int m_focusFrames = 0;				// the first field takes the keyboard once the card is laid out

	struct OptionModel
	{
		Rml::String label;
		int value = 0;
		bool used = true;
	};

	// One of GO's checkboxes: observers, limit armies, stats, Easy Anti-Cheat.
	struct CheckModel
	{
		Rml::String label;
		Rml::String tooltip;
		bool checked = false;
		bool enabled = true;
		bool shown = true;
		int index = 0;
		bool used = true;
	};

	struct Model
	{
		Rml::String kind;				// host, join
		Rml::String title;				// GO's TitleLabel: Create Game, or Edit Game
		Rml::String createLabel;		// GO's ButtonCreateGame: Create Game, or Save
		Rml::String cancelLabel;
		Rml::String nameLabel;
		Rml::String name;
		int nameMax = 0;
		Rml::String passwordLabel;
		Rml::String password;
		int passwordMax = 0;
		bool accessShown = false;
		Rml::String accessLabel;
		Rml::Vector<OptionModel> accessOptions;
		int access = 0;
		Rml::Vector<CheckModel> checks;
		Rml::String joinTitle;
		Rml::String gameName;			// the game the password is for
		Rml::String joinPassword;
		Rml::String joinLabel;
	} m_model;
};
