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

// Ronin @feature 04/12/2026 DX9: GO's in-game camera menu as an RmlUi card (RmlGOCameraMenu.h). GO's file keeps the logic: this
// shows its values and runs its actions, so the card needs no .wnd from GO's data pack.
#include "W3DDevice/GameClient/RmlUi/RmlGOCameraMenu.h"

#include "Common/AsciiString.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GameText.h"
#include "GameClient/GenOnlineCameraMenu.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cstdio>

namespace
{
	const char *const kCameraMenuKey = "RmlUi/GOCameraMenu";	// GenOnlineCameraMenuToggle() opens and closes the card by this key

	// The card's press names, in GenOnlineCameraAction's order.
	const char *const kActions[] =
	{
		"height_down", "height_up", "pitch_down", "pitch_up", "rotation_down", "rotation_up",
		"jpeg_down", "jpeg_up", "save_default", "reset", "hide_interface", "screenshot",
	};
	static_assert(sizeof(kActions) / sizeof(kActions[0]) == GENONLINE_CAMERA_ACTION_COUNT, "one press name per camera action");

	// GO's words for its menu (GenOnlineCameraMenu.cpp setStaticTexts), its English when GO's strings lack them.
	Rml::String gameText(const char *label, const wchar_t *english)
	{
		return TheGameText ? unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE(label, english)) : Rml::String();
	}

	void assign(Rml::DataModelHandle handle, const char *name, Rml::String &field, const char *value)
	{
		if (field == value)
			return;
		field = value;
		if (handle)
			handle.DirtyVariable(name);
	}
}

//-------------------------------------------------------------------------------------------------
RmlGOCameraMenu &RmlGOCameraMenu::instance()
{
	static RmlGOCameraMenu s_menu;
	return s_menu;
}

void RmlGOCameraMenu::tick()
{
	RmlGOCameraMenu &menu = instance();
	if (menu.isVisible())
		menu.refresh();
}

void RmlGOCameraMenu::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	m_model.title = gameText("GUI:GOCameraTitle", L"Camera");
	m_model.heightLabel = gameText("GUI:GOCameraHeight", L"Height");
	m_model.pitchLabel = gameText("GUI:GOCameraPitch", L"Pitch");
	m_model.rotationLabel = gameText("GUI:GOCameraRotation", L"Rotation");
	m_model.saveLabel = gameText("GUI:GOCameraSaveDefault", L"Save as default");
	m_model.resetLabel = gameText("GUI:GOCameraReset", L"Reset");
	m_model.captureLabel = gameText("GUI:GOCameraCapture", L"Capture");
	m_model.jpegLabel = gameText("GUI:GOCameraJpegQuality", L"JPEG quality");
	m_model.hideLabel = gameText("GUI:GOCameraHideInterface", L"Hide interface");
	m_model.shotLabel = gameText("GUI:GOCameraScreenshot", L"Screenshot");
	m_model.hint = gameText("GUI:GOCameraHint", L"Insert shows or hides this menu");

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("cameramenu");
	if (constructor)
	{
		constructor.Bind("title", &m_model.title);
		constructor.Bind("height_label", &m_model.heightLabel);
		constructor.Bind("pitch_label", &m_model.pitchLabel);
		constructor.Bind("rotation_label", &m_model.rotationLabel);
		constructor.Bind("save_label", &m_model.saveLabel);
		constructor.Bind("reset_label", &m_model.resetLabel);
		constructor.Bind("capture_label", &m_model.captureLabel);
		constructor.Bind("jpeg_label", &m_model.jpegLabel);
		constructor.Bind("hide_label", &m_model.hideLabel);
		constructor.Bind("shot_label", &m_model.shotLabel);
		constructor.Bind("hint", &m_model.hint);
		constructor.Bind("height", &m_model.height);
		constructor.Bind("pitch", &m_model.pitch);
		constructor.Bind("rotation", &m_model.rotation);
		constructor.Bind("jpeg", &m_model.jpeg);
		constructor.BindEventCallback("press", &RmlGOCameraMenu::onPress, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/CameraMenu.rml");
}

// The world keeps the keyboard: no focus, so Insert and the game's keys still reach the game.
void RmlGOCameraMenu::open()
{
	load();
	if (!m_document)
		return;
	refresh();
	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
	m_document->PullToFront();
}

void RmlGOCameraMenu::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOCameraMenu::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// GO's values as its menu prints them (refreshValues); outside a match the card closes, as GO destroys its .wnd then.
void RmlGOCameraMenu::refresh()
{
	Real height = 0.0f;
	Real pitch = 0.0f;
	Real rotation = 0.0f;
	Int jpeg = 0;
	if (!GenOnlineCameraMenuValues(height, pitch, rotation, jpeg))
	{
		RmlUiScreenRegistry::close(AsciiString(kCameraMenuKey));
		return;
	}
	char value[32];
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%.0f", height);
	assign(m_modelHandle, "height", m_model.height, value);
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%.1f\xC2\xB0", pitch);
	assign(m_modelHandle, "pitch", m_model.pitch, value);
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%.0f\xC2\xB0", rotation);
	assign(m_modelHandle, "rotation", m_model.rotation, value);
	_snprintf_s(value, sizeof(value), _TRUNCATE, "%d", jpeg);
	assign(m_modelHandle, "jpeg", m_model.jpeg, value);
}

void RmlGOCameraMenu::onPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	const Rml::String name = args[0].Get<Rml::String>();
	for (int i = 0; i < GENONLINE_CAMERA_ACTION_COUNT; ++i)
	{
		if (name == kActions[i])
		{
			GenOnlineCameraMenuRun((GenOnlineCameraAction)i);
			refresh();
			return;
		}
	}
}
