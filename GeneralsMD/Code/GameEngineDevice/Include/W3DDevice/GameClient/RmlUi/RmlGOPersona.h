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

// Ronin @feature 04/12/2026 DX9: a player's persona from GO's stats, as GenOnlinePopulatePlayerInfoWindows() fills GO's popup:
// the hub's own persona and the Communicator's profile of any player read it the same way.
#pragma once

#include <RmlUi/Core/Types.h>

#include <vector>

class PSPlayerStats;

struct RmlGOPersonaHonor
{
	Rml::String image;		// mapped image
	Rml::String title;		// its tooltip's first line
	Rml::String text;		// the rest of the tooltip, on one line
	bool gained = false;
};

struct RmlGOPersona
{
	bool rankAtMax = false;
	Rml::String rankProgressWidthStyle = "0%";	// toward the next rank, as a width
	Rml::String rankImageName;
	bool showFactionImage = false;
	Rml::String factionImageName;
	Rml::String rankText;
	Rml::String nextRankText;
	Rml::String gamesText;
	Rml::String quickMatchText;
	Rml::String eloText;
	Rml::String monthlyEloText;
	Rml::String winsText;
	Rml::String lossesText;
	Rml::String winPercentText;
	Rml::String bestStreakText;
	Rml::String streakLabelText;
	Rml::String streakValueText;
	std::vector<RmlGOPersonaHonor> honors;	// populateBattleHonors(), Zero Hour's online set
	int honorsGained = 0;
};

// FALSE without the rank table (TheRankPointValues), when GO's popup shows nothing either.
bool RmlGOPersonaFill(const PSPlayerStats &stats, RmlGOPersona &persona);
