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

// Ronin @feature 29/10/2026 DX9: tintinhamans' header status (GeneralsGameCode, arctic/go/feat/rmlui): the online pill and the
// clock. The pill is Generals Online's: off without GENONLINE, so it shows Offline.
// FILE: RmlHqStatus.h ///////////////////////////////////////////////////////
// The .hq-header strip's status (common.rcss): the online pill and the clock. A screen binds it into
// its own data model once, refreshes it on show, and ticks it from update().
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "GameClient/GameText.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiText.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Event.h>

#include <cstdio>
#include <ctime>

#ifdef GENONLINE
// Ronin @feature 21/11/2026 DX9: the pill goes live with the Generals Online merge; RmlOnlineWelcomeScreen.cpp reads them.
bool RmlOnlineLoggedIn();
Rml::String RmlOnlineDisplayName();
Int RmlOnlinePlayersOnline();
// Ronin @feature 30/11/2026 DX9: the local presence on the pill's dot, and its menu under the pill (RmlGOPresenceMenu.cpp).
Rml::String RmlOnlinePresence();
void RmlOnlineOpenPresenceMenu(Rml::Element *pill);
#endif

class RmlHqStatus
{
public:
	// logged_in, online_count_text, player_name, clock_text, presence; the pill's click is presence_menu.
	void bind(Rml::DataModelConstructor &constructor)
	{
		constructor.Bind("logged_in", &m_loggedIn);
		constructor.Bind("online_count_text", &m_onlineCountText);
		constructor.Bind("player_name", &m_playerName);
		constructor.Bind("clock_text", &m_clockText);
		constructor.Bind("presence", &m_presence);
		constructor.BindEventCallback("presence_menu", [](Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
			{
#ifdef GENONLINE
				RmlOnlineOpenPresenceMenu(ev.GetCurrentElement());
#else
				(void)ev;
#endif
			});
		m_lastTick = 0;
	}

	// At most once a second; force on show. The presence follows a pick at once.
	void refresh(Rml::DataModelHandle &handle, bool force = false)
	{
#ifdef GENONLINE
		set(handle, "presence", m_presence, RmlOnlineLoggedIn() ? RmlOnlinePresence() : Rml::String("online"), force);
#endif
		const std::time_t now = std::time(nullptr);
		if (!force && now == m_lastTick)
			return;
		m_lastTick = now;

		bool loggedIn = false;
		Rml::String name, count;
#ifdef GENONLINE
		loggedIn = RmlOnlineLoggedIn();
		if (loggedIn)
		{
			name = RmlOnlineDisplayName();
			const Int playersOnline = RmlOnlinePlayersOnline();
			if (playersOnline > 0)
			{
				char text[32];
				_snprintf_s(text, sizeof(text), _TRUNCATE, "%d online", playersOnline);
				count = text;
			}
		}
#endif

		std::tm local = {};
		localtime_s(&local, &now);
		const char clock[] = { char('0' + local.tm_hour / 10), char('0' + local.tm_hour % 10), ':',
			char('0' + local.tm_min / 10), char('0' + local.tm_min % 10), '\0' };

		set(handle, "logged_in", m_loggedIn, loggedIn, force);
		set(handle, "player_name", m_playerName, name, force);
		set(handle, "online_count_text", m_onlineCountText, count, force);
		set(handle, "clock_text", m_clockText, Rml::String(clock), force);
	}

private:
	template <typename T>
	static void set(Rml::DataModelHandle &handle, const char *name, T &field, const T &value, bool force)
	{
		if (field == value && !force)
			return;
		field = value;
		if (handle)
			handle.DirtyVariable(name);
	}

	bool m_loggedIn = false;
	Rml::String m_onlineCountText;
	Rml::String m_playerName;
	Rml::String m_clockText;
	Rml::String m_presence = "online";	// online, idle, do_not_disturb, invisible
	std::time_t m_lastTick = 0;
};
