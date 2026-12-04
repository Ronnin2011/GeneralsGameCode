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

// Ronin @feature 04/12/2026 DX9: GenOnlinePopulatePlayerInfoWindows() and populateBattleHonors() as text and image names
// (RmlGOPersona.h); out of the hub's requestPlayerCard() and fillHonors(), unchanged.
#include "W3DDevice/GameClient/RmlUi/RmlGOPersona.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"

#include "Common/AsciiString.h"
#include "Common/BattleHonors.h"
#include "Common/PlayerTemplate.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GameText.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/Image.h"
#include "GameNetwork/RankPointValue.h"

#include <cstdio>
#include <string>

namespace
{
	Rml::String numberText(const char *format, Int a, Int b = 0)
	{
		char text[64];
		_snprintf_s(text, sizeof(text), _TRUNCATE, format, a, b);
		return Rml::String(text);
	}

	// GenOnlinePlayerInfoOverlay.cpp's rankNames and lookupRankImage(), by name for <mappedimage>.
	const char *const kRankNames[] =
	{
		"Private", "Corporal", "Sergeant", "Lieutenant", "Captain",
		"Major", "Colonel", "General", "Brigadier", "Commander",
	};
	static_assert(sizeof(kRankNames) / sizeof(kRankNames[0]) == MAX_RANKS, "one name a rank");

	Rml::String rankImageName(AsciiString side, Int rank)
	{
		if (side.isEmpty())
			return "NewPlayer";
		if (rank < 0 || rank >= MAX_RANKS)
			return Rml::String();
		if (side == "USA")
			side = "_USA";
		else if (side == "China")
			side = "_China";
		else if (side == "GLA")
			side = "_GLA";
		else if (side == "Random")
			side = "Elite";
		AsciiString name;
		name.format("Rank_%s%s", kRankNames[rank], side.str());
		if (name.compare("Rank_PrivateElite") == 0)
			name = "Rank";
		return Rml::String(name.str());
	}

	// populateBattleHonors(), Zero Hour's online set: each medal lit or dimmed, its tooltip as its title and line.
	void fillHonors(const PSPlayerStats &stats, RmlGOPersona &persona)
	{
		Int numGames = 0;
		Int numDiscons = 0;
		Int totalWins = 0;
		PerGeneralMap::const_iterator it;
		for (it = stats.games.begin(); it != stats.games.end(); ++it)
			numGames += it->second;
		for (it = stats.discons.begin(); it != stats.discons.end(); ++it)
			numDiscons += it->second;
		for (it = stats.desyncs.begin(); it != stats.desyncs.end(); ++it)
			numDiscons += it->second;
		for (it = stats.wins.begin(); it != stats.wins.end(); ++it)
			totalWins += it->second;
		const Int bits = stats.battleHonors;

		persona.honors.clear();
		persona.honorsGained = 0;
		auto add = [&persona](const char *image, bool isGained, const char *tooltipKey)
			{
				RmlGOPersonaHonor row;
				row.image = image;
				row.gained = isGained;
				persona.honorsGained += isGained ? 1 : 0;
				// "Air Wing Honor \n Build 20+ aircraft..." - the first line is the title.
				const std::string tooltip = unicodeToUtf8(TheGameText->fetch(tooltipKey));
				const size_t cut = tooltip.find('\n');
				std::string title = cut == std::string::npos ? tooltip : tooltip.substr(0, cut);
				std::string text = cut == std::string::npos ? std::string() : tooltip.substr(cut + 1);
				for (size_t i = 0; i < text.size(); ++i)
					if (text[i] == '\n' || text[i] == '\r')
						text[i] = ' ';
				const size_t titleEnd = title.find_last_not_of(" \t");
				row.title = titleEnd == std::string::npos ? std::string() : title.substr(0, titleEnd + 1);
				const size_t textBegin = text.find_first_not_of(" \t");
				row.text = textBegin == std::string::npos ? std::string() : text.substr(textBegin);
				persona.honors.push_back(row);
			};

		const bool fairPlay = numGames >= 10 && numDiscons * 10 < numGames;
		add("FairPlay", fairPlay, fairPlay ? "TOOLTIP:BattleHonorFairPlay" : "TOOLTIP:BattleHonorFairPlayDisabled");
		const bool airWing = BitIsSet(bits, BATTLE_HONOR_AIR_WING);
		add("HonorAirWing", airWing, airWing ? "TOOLTIP:BattleHonorAirWing" : "TOOLTIP:BattleHonorAirWingDisabled");
		const bool battleTank = BitIsSet(bits, BATTLE_HONOR_BATTLE_TANK);
		add("HonorBattleTank", battleTank, battleTank ? "TOOLTIP:BattleHonorBattleTank" : "TOOLTIP:BattleHonorBattleTankDisabled");
		const bool apocalypse = BitIsSet(bits, BATTLE_HONOR_APOCALYPSE);
		add("Apocalypse", apocalypse, apocalypse ? "TOOLTIP:BattleHonorApocalypse" : "TOOLTIP:BattleHonorApocalypseDisabled");

		if (BitIsSet(bits, BATTLE_HONOR_BLITZ5))
			add("HonorBlitz5", true, "TOOLTIP:BattleHonorBlitz5");
		else if (BitIsSet(bits, BATTLE_HONOR_BLITZ10))
			add("HonorBlitz10", true, "TOOLTIP:BattleHonorBlitz10");
		else
			add("HonorBlitz10", false, "TOOLTIP:BattleHonorBlitzDisabled");

		// GO's listbox never passed the streak to its tooltip, so it always read "not earned"; this uses the count.
		const Int streak = stats.winsInARow;
		if (streak >= 1000)
			add("HonorStreak_1000", true, "TOOLTIP:BattleHonorStreak1000Online");
		else if (streak >= 500)
			add("HonorStreak_500", true, "TOOLTIP:BattleHonorStreak500Online");
		else if (streak >= 100)
			add("HonorStreak_100", true, "TOOLTIP:BattleHonorStreak100Online");
		else if (streak >= 25)
			add("HonorStreak_G", true, "TOOLTIP:BattleHonorStreak25Online");
		else if (streak >= 10)
			add("HonorStreak_S", true, "TOOLTIP:BattleHonorStreak10Online");
		else if (streak >= 3)
			add("HonorStreak_B", true, "TOOLTIP:BattleHonorStreak3Online");
		else
			add("HonorStreak_B", false, "TOOLTIP:BattleHonorStreakOnlineDisabled");

		if (totalWins >= 10000)
			add("Domination_10000", true, "TOOLTIP:BattleHonorDomination10000Online");
		else if (totalWins >= 1000)
			add("Domination_1000", true, "TOOLTIP:BattleHonorDomination1000Online");
		else if (totalWins >= 500)
			add("Domination_500", true, "TOOLTIP:BattleHonorDomination500Online");
		else if (totalWins >= 100)
			add("Domination_100", true, "TOOLTIP:BattleHonorDomination100Online");
		else
			add("Domination_100", false, "TOOLTIP:BattleHonorDominationOnlineDisabled");

		const bool globalGeneral = BitIsSet(bits, BATTLE_HONOR_GLOBAL_GENERAL);
		add("GlobalGen", globalGeneral, globalGeneral ? "TOOLTIP:BattleHonorGlobalGeneral" : "TOOLTIP:BattleHonorGlobalGeneralDisabled");
		add("OfficersClub", true, "TOOLTIP:BattleHonorOfficersClub");	// GO grants it to everyone (TODO_NGMP_STATS)
	}
}

bool RmlGOPersonaFill(const PSPlayerStats &stats, RmlGOPersona &persona)
{
	if (TheRankPointValues == nullptr)
		return false;

	const Int rankPoints = GenOnlineCalculateRank(stats);
	Int currentRank = 0;
	while (currentRank + 1 < MAX_RANKS && rankPoints >= TheRankPointValues->m_ranks[currentRank + 1])
		++currentRank;

	Int numWins = 0;
	Int numLosses = 0;
	Int numDiscons = 0;
	PerGeneralMap::const_iterator it;
	for (it = stats.wins.begin(); it != stats.wins.end(); ++it)
		numWins += it->second;
	for (it = stats.losses.begin(); it != stats.losses.end(); ++it)
		numLosses += it->second;
	for (it = stats.discons.begin(); it != stats.discons.end(); ++it)
		numDiscons += it->second;
	for (it = stats.desyncs.begin(); it != stats.desyncs.end(); ++it)
		numDiscons += it->second;
	const Int numGames = numWins + numLosses + numDiscons;

	// The favourite army: the most games; none before the first.
	const PlayerTemplate *favourite = nullptr;
	Int mostGames = 0;
	Int favouriteIndex = 0;
	for (it = stats.games.begin(); it != stats.games.end(); ++it)
	{
		if ((Int)it->second >= mostGames)
		{
			mostGames = it->second;
			favouriteIndex = it->first;
		}
	}
	if (mostGames > 0)
		favourite = ThePlayerTemplateStore->getNthPlayerTemplate(favouriteIndex);

	persona.rankAtMax = currentRank == MAX_RANKS - 1;
	if (!persona.rankAtMax)
	{
		const Real span = (Real)(TheRankPointValues->m_ranks[currentRank + 1] - TheRankPointValues->m_ranks[currentRank]);
		const Real progress = span > 0 ? 100.0f * (Real)(rankPoints - TheRankPointValues->m_ranks[currentRank]) / span : 0.0f;
		char width[16];
		_snprintf_s(width, sizeof(width), _TRUNCATE, "%.3f%%", progress);
		persona.rankProgressWidthStyle = width;
	}

	persona.rankImageName = rankPoints == 0 || favourite == nullptr ? Rml::String("NewPlayer") : rankImageName(favourite->getBaseSide(), currentRank);
	const Image *general = favourite != nullptr && rankPoints != 0 ? favourite->getGeneralImage() : nullptr;
	persona.showFactionImage = general != nullptr;
	persona.factionImageName = general != nullptr ? Rml::String(general->getName().str()) : Rml::String();

	AsciiString rankKey;
	rankKey.format("GUI:GSRank%d", currentRank);
	persona.rankText = unicodeToUtf8(TheGameText->fetch(rankKey));
	persona.nextRankText.clear();
	if (!persona.rankAtMax)
	{
		rankKey.format("GUI:GSRank%d", currentRank + 1);
		persona.nextRankText = "Next: " + unicodeToUtf8(TheGameText->fetch(rankKey));
	}

	// The .wnd's "12 (3 QM)" and "5 (Elo: 1000)" as separate numbers.
	persona.gamesText = numberText("%d", numGames);
	persona.quickMatchText = numberText("%d", (Int)stats.elo_num_matches);
	persona.eloText = numberText("%d", (Int)stats.elo_rating);
	persona.monthlyEloText = numberText("%d", (Int)stats.monthly_elo_rating);
	persona.winsText = numberText("%d", numWins);
	persona.lossesText = numberText("%d", numLosses);
	UnicodeString winPercent;
	winPercent.format(TheGameText->fetch("GUI:WinPercent"), numGames > 0 ? REAL_TO_INT(numWins / (Real)numGames * 100.0f) : 0);
	persona.winPercentText = unicodeToUtf8(winPercent);
	persona.bestStreakText = numberText("%d", (Int)stats.maxWinsInARow);
	persona.streakLabelText = stats.lossesInARow > 0 ? "Loss streak" : "Win streak";
	persona.streakValueText = numberText("%d", (Int)(stats.lossesInARow > stats.winsInARow ? stats.lossesInARow : stats.winsInARow));

	fillHonors(stats, persona);
	return true;
}
