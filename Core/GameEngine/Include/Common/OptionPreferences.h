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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////
// FILE: OptionPreferences.h
// Author: Matthew D. Campbell, April 2002
// Description: Saving/Loading of option preferences
///////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "WW3D2/ww3d.h"
#include "WW3D2/texturefilter.h"

#include "Common/UserPreferences.h"

typedef UnsignedInt CursorCaptureMode;
typedef UnsignedInt ScreenEdgeScrollMode;

//-----------------------------------------------------------------------------
// OptionsPreferences options menu class
//-----------------------------------------------------------------------------
class OptionPreferences : public UserPreferences
{
public:
	OptionPreferences();
	virtual ~OptionPreferences() override;

	enum AntiAliasingMode CPP_11(: Int)
	{
		AntiAliasingMode_OFF = 0,
		AntiAliasingMode_MSAA_2X,
		AntiAliasingMode_MSAA_4X,
		AntiAliasingMode_MSAA_8X,
		AntiAliasingMode_Count
	};

	Bool loadFromIniFile();

	Int getAntiAliasing() const;
	UnsignedInt getLANIPAddress();
	UnsignedInt getOnlineIPAddress();
	void setLANIPAddress(AsciiString IP);
	void setOnlineIPAddress(AsciiString IP);
	void setLANIPAddress(UnsignedInt IP);
	void setOnlineIPAddress(UnsignedInt IP);
	Bool getArchiveReplaysEnabled() const;
	Bool getAlternateMouseModeEnabled();
	Bool getRightMouseScrollWithAlternateMouseEnabled() const;	
	Int getAntiAliasingMode(void) const;
	Bool getRetaliationModeEnabled();
	Bool getDoubleClickAttackMoveEnabled();
	Int getJpegQuality() const;
	Real getScrollFactor();
	Bool getDrawScrollAnchor();
	Bool getMoveScrollAnchor();
	Bool getCursorCaptureEnabledInWindowedGame() const;
	Bool getCursorCaptureEnabledInWindowedMenu() const;
	Bool getCursorCaptureEnabledInFullscreenGame() const;
	Bool getCursorCaptureEnabledInFullscreenMenu() const;
	CursorCaptureMode getCursorCaptureMode() const;
	Bool getScreenEdgeScrollEnabledInWindowedApp() const;
	Bool getScreenEdgeScrollEnabledInFullscreenApp() const;
	ScreenEdgeScrollMode getScreenEdgeScrollMode() const;
	Int getFirewallBehavior();
	Short getFirewallPortAllocationDelta();
	UnsignedShort getFirewallPortOverride();
	Bool getFirewallNeedToRefresh();
	Bool usesSystemMapDir();
	AsciiString getPreferred3DProvider();
	AsciiString getSpeakerType();
	Real getSoundVolume();
	Real get3DSoundVolume();
	Real getSpeechVolume();
	Real getMusicVolume();
	Real getMoneyTransactionVolume() const;
	Bool getPlayAudioInBackground() const;
	Bool saveCameraInReplays();
	Bool useCameraInReplays();
	Bool getPlayerObserverEnabled() const;
	Int getStaticGameDetail();
	Int getIdealStaticGameDetail();
	Real getGammaValue();
	Int getTextureReduction();
	void getResolution(Int *xres, Int *yres);
	Bool get3DShadowsEnabled();
	Bool get2DShadowsEnabled();
	Bool getCloudShadowsEnabled();
	Bool getLightmapEnabled();
	Bool getSmoothWaterEnabled();
	Bool getTreesEnabled();
	Bool getExtraAnimationsDisabled();
	Bool getUseHeatEffects();
	Bool getDynamicLODEnabled();
	Bool getFPSLimitEnabled();
	Bool getBuildingOcclusionEnabled();
	// @feature Ronin 12/05/2026 Splat S20 / Normal-map N6: route the per-material weighted
	// terrain splat toggle (originally GameData.ini's DX9UseS20PerMaterialSplat) and the new
	// Parallax Occlusion Mapping toggle through Options.ini, mirroring the AntiAliasing pattern. 
	Bool getSplatPerMaterialEnabled() const;
	Bool getTerrainPOMEnabled() const;
	// Ronin @feature 24/08/2026 DX9: §29i.2 shadow quality ladder. Returns 0..3 (Off/Normal/High/Ultra),
	// or `dflt` when the key is absent; the retired names Low and Medium both map to Normal. The default
	// is PASSED IN, not read from TheGlobalData: this file compiles for the Generals target too, and that
	// tree's GlobalData has no m_shadowMapQuality.
	Int getShadowQuality(Int dflt) const;
	// Ronin @feature 13/09/2026 DX9: SSAO. 0..3 (Off/Normal/High/Ultra), or `dflt` when absent — passed in for the same reason.
	Int getSSAOQuality(Int dflt) const;
	// Ronin @feature 26/09/2026 DX9: DX9TAA = yes|no, or `dflt` when absent — passed in for the same reason.
	Bool getTAA(Bool dflt) const;
	// Ronin @feature 26/09/2026 DX9: DX9TAASharpness = 0..1 (CAS) and DX9TAAMipBias = -2..0, or `dflt` when absent.
	Real getTAASharpness(Real dflt) const;
	Real getTAAMipBias(Real dflt) const;
	// Ronin @feature 04/10/2026 DX9: DX9WaterReflections = yes|no, or `dflt` when absent.
	Bool getWaterReflections(Bool dflt) const;
	// Ronin @feature 30/10/2026 DX9: DX9Water = yes|no: the water type, 2 (the new water) or 0 (stock), or `dflt` when absent.
	Int getWaterType(Int dflt) const;
	// Ronin @feature 23/10/2026 DX9: DX9Lighting = yes|no (all the new lighting, HDR too) and DX9LightEffects = yes|no (the lamps),
	// each `dflt` when absent.
	Bool getLighting(Bool dflt) const;
	Bool getLightEffects(Bool dflt) const;
	// Ronin @feature 21/10/2026 DX9: DX9HDR = yes|no, or `dflt` when absent.
	Bool getHDR(Bool dflt) const;
	// Ronin @feature 05/12/2026 DX9: DisplayMode = Fullscreen|Borderless|Windowed as 0, 1, 2, or `dflt` when absent.
	Int getDisplayMode(Int dflt) const;
	// Ronin @feature 28/12/2026 DX9: VSync = yes|no and FrameRateLimit = 30 and up|Unlimited (RenderFpsPreset::UncappedFpsValue),
	// each `dflt` when absent.
	Bool getVSync(Bool dflt) const;
	Int getFrameRateLimit(Int dflt) const;
	void setFrameRateLimit(Int fps);
	// Ronin @feature 29/12/2026 DX12: Renderer = DX9|DX12 as 0, 1, or `dflt` when absent.
	Int getRenderer(Int dflt) const;
	// Ronin @feature 29/12/2026 DX9: CameraRotateSpeed, CameraPitchSpeed, CameraZoomSpeed = 1..100; 50, the 2003 speed, when absent.
	Int getCameraSpeed(const char *key) const;

	Int getParticleCap();

	Int getCampaignDifficulty();
	void setCampaignDifficulty(Int diff);

	Int getNetworkLatencyFontSize();
	Int getRenderFpsFontSize();
	Int getSystemTimeFontSize();
	Int getGameTimeFontSize();
	Int getPlayerInfoListFontSize();

	Real getResolutionFontAdjustment();

	Bool getShowMoneyPerMinute() const;

	Bool getShroudInterpolation() const;

	Real getGameWindowTransitionSpeedMultiplier() const;
};
