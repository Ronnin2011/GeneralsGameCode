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

// Ronin @feature 04/12/2026 DX9: GO's in-game camera menu (Insert) as an RmlUi card, with no .wnd: GO's toggle opens it through the
// screen registry, its presses run GO's own actions and it shows GO's values (GenOnlineCameraMenuRun / GenOnlineCameraMenuValues).
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class ElementDocument; class Event; }

class RmlGOCameraMenu
{
public:
	static RmlGOCameraMenu &instance();
	static void tick();		// RmlUiManager::update(): the live values while the card is up
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;

private:
	RmlGOCameraMenu() {}

	void load();
	void refresh();
	void onPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;

	struct Model
	{
		Rml::String title;
		Rml::String heightLabel;
		Rml::String pitchLabel;
		Rml::String rotationLabel;
		Rml::String saveLabel;
		Rml::String resetLabel;
		Rml::String captureLabel;
		Rml::String jpegLabel;
		Rml::String hideLabel;
		Rml::String shotLabel;
		Rml::String hint;
		Rml::String height;		// GO's units: 4:3 heights, degrees, the JPEG quality
		Rml::String pitch;
		Rml::String rotation;
		Rml::String jpeg;
	} m_model;
};
