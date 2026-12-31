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

// Ronin @feature 30/11/2026 DX9: the local presence (GO's dock dropdown: Online, Idle, Do not disturb, Invisible) as a menu under the
// header pill, on every RmlUi screen that shows it. The pick is GO's own SetLocalPresenceStatus().
#pragma once

#include "W3DDevice/GameClient/RmlUi/RmlGrowOnlyList.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class Element; class ElementDocument; class Event; }

class RmlGOPresenceMenu
{
public:
	static RmlGOPresenceMenu &instance();
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void openUnder(Rml::Element *pill);	// the menu under the pill, its right edge on the pill's
	void open();
	void close();
	bool isVisible() const;
	static void tick();	// Ronin @feature 01/01/2027 DX9: the Undercover row follows the service's answer while the menu is open

private:
	RmlGOPresenceMenu() {}

	void load();
	void fill();
	void fillUndercover();

	void onPick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onUndercover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onInside(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onOutside(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	bool m_pressInside = false;	// a press on the menu reaches it before the layer behind it
	float m_right = 0.0f;		// where the pill ends and starts below, in pixels
	float m_top = 0.0f;

	struct StatusModel
	{
		Rml::String value;		// GO's wire value: online, idle, do_not_disturb, invisible
		Rml::String label;
		Rml::String hint;
		bool current = false;
		int index = 0;
	};

	struct Model
	{
		Rml::Vector<StatusModel> statuses;
		bool undercover = false;	// Ronin @feature 01/01/2027 DX9: GO's switch that hides the clan tag and the role badges
		Rml::String undercoverLabel;
		Rml::String undercoverState;
	} m_model;
};
