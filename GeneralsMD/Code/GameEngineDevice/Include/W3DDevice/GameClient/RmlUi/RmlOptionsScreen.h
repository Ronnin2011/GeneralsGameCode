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

// Ronin @feature 29/10/2026 DX9: Options (Data/UI/Options.rml) in place of OptionsMenu.wnd: the game's settings through
// OptionsValues, and the DX9 renderer's on their own page. Nothing applies before Accept; after tintinhamans' (arctic/go/feat/rmlui).
#pragma once

#include "GameClient/GUI/GUICallbacks/Menus/OptionsValues.h"
#include "W3DDevice/GameClient/RmlUi/RmlHqStatus.h"
#include "W3DDevice/GameClient/RmlUi/RmlScreen.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

class OptionPreferences;
namespace Rml { class Event; }

class RmlOptionsScreen : public RmlScreen
{
public:
	static RmlOptionsScreen &instance();

	virtual void open() override;
	virtual void close() override;
	virtual bool isVisible() const override;
	virtual void back() override;			// Cancel
	virtual void update() override;			// an edited detail switch turns the preset to Custom; a preset picked shows its values
	virtual void reload() override;
	virtual void release() override;
	virtual Rml::ElementDocument *document() const override { return m_document; }

private:
	RmlOptionsScreen() {}

	void load();
	void readCurrent();
	void fillChoices();						// the resolution and IP lists
	void fillResolutions();					// Ronin @feature 29/12/2026 DX9: the modes of the chosen shape, and the chosen one
	void fillAntiAliasing();				// Ronin @feature 31/12/2026 DX9: the levels the card takes in the chosen display mode
	void accept();
	void finish();							// as the .wnd's Accept and Back leave: the overlay or the shell's layout goes
	void showDetail(const OptionsValues::DetailPresetValues &values);
	OptionsValues::DetailPresetValues shownDetail() const;
	void act(const Rml::String &what, const Rml::String &arg);	// what his document's events ask for
	bool applyDisplayModeChoice();			// Ronin @feature 05/12/2026 DX9: GO's optionDisplayModeApply(); false if it failed

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_model;
	OptionPreferences *m_pref = nullptr;		// Options.ini as it was on opening; written on Accept
	OptionsValues::DetailPresetValues m_detailShown;	// what this screen last put in the detail switches
	int m_detailLevelShown = 0;
	int m_scrollLoaded = 0;

	RmlHqStatus m_hq;	// the header's pill and clock

	struct Model
	{
		Rml::String tab = "video";			// his pages: video, graphics, audio, controls, network; ours: interface
		Rml::String graphicsView = "legacy";	// Graphics' switch: legacy (the 2003 detail) or enhanced (the DX9 renderer)
		int textLanguage = 0, interfaceWidth = 0;	// Generals Online's rows: kept, off until that merge
		bool restricted = false;			// in a match or online: no resolution, preset or network changes
		bool detailLocked = false;			// restricted and not Custom: the switches cannot change

		int resolution = 0;
		int aspectRatio = 0;				// Ronin @feature 29/12/2026 DX9: 4:3, 16:9, 16:10: filters the resolutions, not saved
		int displayMode = 0;				// Ronin @feature 05/12/2026 DX9: Fullscreen, Borderless, Windowed; the running one
		int brightness = 50;
		bool vsync = true;					// Ronin @feature 28/12/2026 DX9: Options.ini VSync and FrameRateLimit
		int fpsLimit = 1000000;				// RenderFpsPreset's values; UncappedFpsValue for none
		int renderer = 0;					// Ronin @feature 29/12/2026 DX12: Options.ini Renderer: 0 Direct3D 9Ex, 1 Direct3D 12
		bool rendererChoice = false;		// this exe has more than one
		Rml::String rendererNow;			// the one that runs, when it is another than the saved one

		int detailLevel = 0;
		int textureResolution = 2;
		int particleCap = 3000;
		bool shadow3D = false, shadow2D = false, cloudShadows = false, groundLighting = false, smoothWater = false;
		bool extraAnimations = false, noDynamicLod = false, heatEffects = false, buildingOcclusion = false, props = false;

		int antiAliasing = 0;				// 0 off, 1 TAA, 2..4 MSAA 2x 4x 8x
		int taaSharpness = 50;				// percent
		int taaMipBias = 0;					// tenths, -20..0: DX9TAAMipBias -2..0
		int shadowQuality = 2;				// 0 off .. 3 ultra
		int ssaoQuality = 1;
		bool lighting = true, lightEffects = true, hdr = false, waterReflections = true, shroudInterpolation = false;
		bool splat = true, pom = false;
		bool improvedWater = true;			// Options.ini DX9Water: WaterType 2 against the stock 0, switched on Accept
		bool modernUI = true;

		int music = 100, sfx = 100, voice = 100, money = 0;

		int scroll = 50;
		int cameraRotate = 50, cameraPitch = 50, cameraZoom = 50;	// Ronin @feature 29/12/2026 DX9: 1..100, 50 the 2003 speed
		bool alternateMouse = false, rightMouseScroll = false, retaliation = true, doubleClickAttackMove = false;
		bool drawAnchor = false, moveAnchor = false, edgeWindowed = false, edgeFullscreen = true;
		bool captureWindowedGame = false, captureWindowedMenu = false, captureFullscreenGame = true, captureFullscreenMenu = true;

		bool languageFilter = true, moneyPerMinute = false, playerObserver = true;
		bool archiveReplays = false, saveCamera = false, useCamera = false;
		// Ronin @feature 04/12/2026 DX9: each readout's Show box and font size (Options.ini: the size, 0 hidden)
		int fpsSize = 8, clockSize = 8, gameTimeSize = 8, latencySize = 8, playerListSize = 8;
		bool fpsShown = true, clockShown = true, gameTimeShown = true, latencyShown = true, playerListShown = true;
		int jpegQuality = 80, textScale = -100;	// JpegQuality; ResolutionFontAdjustment percent, -100 follows the screen
		int transitionSpeed = 10;				// tenths of GameWindowTransitionSpeedMultiplier, 10..50 on the slider

		int lanIP = 0, onlineIP = 0;
		Rml::String firewallPort;
	} m;

	OptionsValues::InterfaceValues m_interfaceLoaded;	// Options.ini's interface values on opening
	int m_transitionShown = 10;		// Ronin @feature 04/12/2026 DX9: the slider's first place: a saved speed past 5.0 stays unless moved
	int m_aspectShown = 0;			// Ronin @feature 29/12/2026 DX9: the shape the resolution list holds
	int m_aaModeShown = 0;			// Ronin @feature 31/12/2026 DX9: the display mode the antialiasing list is for
	int m_displayModeShown = 0;		// Ronin @feature 05/12/2026 DX9: the mode running on opening
	int m_rendererShown = 0;		// Ronin @feature 29/12/2026 DX12: the saved renderer on opening
};
