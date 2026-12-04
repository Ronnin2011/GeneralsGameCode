#pragma once

#include "Lib/BaseType.h"

// The in-game camera menu that Insert opens: the live camera height, pitch and rotation, Save as default, and the capture tools.
// It only reads and moves the local camera and hides the local interface, so it never reaches the simulation.

// Opens or closes the menu during a match or replay. While the interface is hidden it shows the interface again instead.
void GenOnlineCameraMenuToggle();

// Runs once per engine update and applies the saved default view once per match.
void GenOnlineCameraMenuUpdate();

// Moves the camera to the view saved by Save as default. FALSE when no view is saved.
Bool GenOnlineCameraMenuApplyDefaultView();

// TRUE while the menu hides the interface and the unit icons.
Bool GenOnlineCameraMenuIsInterfaceHidden();

// Ronin @feature 04/12/2026 DX9: the menu's buttons and values for the RmlUi card (RmlGOCameraMenu), which needs no .wnd.
enum GenOnlineCameraAction
{
	GENONLINE_CAMERA_HEIGHT_DOWN,
	GENONLINE_CAMERA_HEIGHT_UP,
	GENONLINE_CAMERA_PITCH_DOWN,
	GENONLINE_CAMERA_PITCH_UP,
	GENONLINE_CAMERA_ROTATION_DOWN,
	GENONLINE_CAMERA_ROTATION_UP,
	GENONLINE_CAMERA_JPEG_DOWN,
	GENONLINE_CAMERA_JPEG_UP,
	GENONLINE_CAMERA_SAVE_DEFAULT,
	GENONLINE_CAMERA_RESET,
	GENONLINE_CAMERA_HIDE_INTERFACE,
	GENONLINE_CAMERA_SCREENSHOT,
	GENONLINE_CAMERA_ACTION_COUNT
};

// Runs a button's action as the menu's own press does; nothing outside a match.
void GenOnlineCameraMenuRun(GenOnlineCameraAction action);

// The values the menu shows: the height in 4:3 units, the pitch and rotation in degrees, the JPEG quality. FALSE outside a match.
Bool GenOnlineCameraMenuValues(Real& height, Real& pitch, Real& rotation, Int& jpegQuality);