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

// Ronin @feature 30/11/2026 DX9: the presence menu under the header pill (GenOnlineUserSection.cpp's status dropdown). The status is
// GO's setting (Settings.Social_PresenceStatus); a pick goes through SetLocalPresenceStatus(), which saves it and tells the service.
#include "W3DDevice/GameClient/RmlUi/RmlGOPresenceMenu.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/GenOnlineSocialInterface.h"

#include "Common/UnicodeUtf8.h"
#include "GameClient/GameText.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "W3DDevice/GameClient/RmlUi/RmlHqStatus.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <cstdio>

namespace
{
	const char *const kPresenceMenuKey = "RmlUi/GOPresenceMenu";

	// GenOnlineUserSection.cpp's STATUSES: GO's wire value, its string, its English; and what each does for the others.
	struct StatusSpec
	{
		const char *value;
		const char *key;
		const wchar_t *text;
		const char *hint;
	};

	const StatusSpec kStatuses[] =
	{
		{ "online", "GUI:GOPresenceOnline", L"Online", "Friends see you online" },
		{ "idle", "GUI:GOPresenceIdle", L"Idle", "Friends see you as idle" },
		{ "do_not_disturb", "GUI:GOPresenceDoNotDisturb", L"Do not disturb", "No notification popups; Social still counts them" },
		{ "invisible", "GUI:GOPresenceInvisible", L"Invisible", "Others see you offline" },
	};
	const int kStatusCount = (int)(sizeof(kStatuses) / sizeof(kStatuses[0]));

	bool isUndercover()
	{
		GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
		return social != nullptr && social->IsUndercover();
	}
}

//-------------------------------------------------------------------------------------------------
// RmlHqStatus.h: the pill's dot follows GO's saved status; an empty or unknown one reads as online, as GO's dock draws it.
Rml::String RmlOnlinePresence()
{
	const std::string &status = GenOnlineServicesManager::Settings.Social_PresenceStatus();
	for (int i = 0; i < kStatusCount; ++i)
		if (status == kStatuses[i].value)
			return Rml::String(status);
	return Rml::String("online");
}

void RmlOnlineOpenPresenceMenu(Rml::Element *pill)
{
	if (pill != nullptr && RmlOnlineLoggedIn())
		RmlGOPresenceMenu::instance().openUnder(pill);
}

//-------------------------------------------------------------------------------------------------
RmlGOPresenceMenu &RmlGOPresenceMenu::instance()
{
	static RmlGOPresenceMenu s_menu;
	return s_menu;
}

void RmlGOPresenceMenu::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("presencemenu");
	if (constructor)
	{
		Rml::StructHandle<StatusModel> statusHandle = constructor.RegisterStruct<StatusModel>();
		if (statusHandle)
		{
			statusHandle.RegisterMember("value", &StatusModel::value);
			statusHandle.RegisterMember("label", &StatusModel::label);
			statusHandle.RegisterMember("hint", &StatusModel::hint);
			statusHandle.RegisterMember("current", &StatusModel::current);
			statusHandle.RegisterMember("index", &StatusModel::index);
		}
		constructor.RegisterArray<Rml::Vector<StatusModel>>();
		constructor.Bind("statuses", &m_model.statuses);
		constructor.Bind("undercover", &m_model.undercover);
		constructor.Bind("undercover_label", &m_model.undercoverLabel);
		constructor.Bind("undercover_state", &m_model.undercoverState);
		constructor.BindEventCallback("toggle_undercover", &RmlGOPresenceMenu::onUndercover, this);
		constructor.BindEventCallback("pick", &RmlGOPresenceMenu::onPick, this);
		constructor.BindEventCallback("inside", &RmlGOPresenceMenu::onInside, this);
		constructor.BindEventCallback("outside", &RmlGOPresenceMenu::onOutside, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/PresenceMenu.rml");
}

// The four statuses, the saved one marked. A fixed list: the vector keeps its size.
void RmlGOPresenceMenu::fill()
{
	const Rml::String current = RmlOnlinePresence();
	m_model.statuses.resize(kStatusCount);
	for (int i = 0; i < kStatusCount; ++i)
	{
		StatusModel &status = m_model.statuses[i];
		status.value = kStatuses[i].value;
		status.label = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE(kStatuses[i].key, kStatuses[i].text));
		status.hint = kStatuses[i].hint;
		status.current = status.value == current;
		status.index = i;
	}
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("statuses");
	fillUndercover();
}

// Ronin @feature 01/01/2027 DX9: GO's Undercover row (GenOnlineUserSection.cpp's panel): its label left, On or Off right.
void RmlGOPresenceMenu::fillUndercover()
{
	m_model.undercover = isUndercover();
	m_model.undercoverLabel = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOUndercover", L"Undercover"));
	m_model.undercoverState = unicodeToUtf8(m_model.undercover ? TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOUndercoverOn", L"On")
		: TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOUndercoverOff", L"Off"));
	if (m_modelHandle)
	{
		m_modelHandle.DirtyVariable("undercover");
		m_modelHandle.DirtyVariable("undercover_label");
		m_modelHandle.DirtyVariable("undercover_state");
	}
}

void RmlGOPresenceMenu::tick()
{
	RmlGOPresenceMenu &menu = instance();
	if (menu.isVisible() && isUndercover() != menu.m_model.undercover)
		menu.fillUndercover();
}

// Under the pill, right edges together: the pill sits at the screen's right, the menu opens leftwards from there.
void RmlGOPresenceMenu::openUnder(Rml::Element *pill)
{
	Rml::Context *context = TheRmlUiManager != nullptr ? TheRmlUiManager->getContext() : nullptr;
	if (context == nullptr)
		return;
	m_right = (float)context->GetDimensions().x - (pill->GetAbsoluteLeft() + pill->GetOffsetWidth());
	m_top = pill->GetAbsoluteTop() + pill->GetOffsetHeight() + 6.0f;
	RmlUiScreenRegistry::open(AsciiString(kPresenceMenuKey));
}

void RmlGOPresenceMenu::open()
{
	load();
	if (!m_document)
		return;
	fill();
	m_pressInside = false;
	if (Rml::Element *box = m_document->GetElementById("presence_menu"))
	{
		char value[32];
		_snprintf_s(value, sizeof(value), _TRUNCATE, "%.0fpx", m_right > 0.0f ? m_right : 0.0f);
		box->SetProperty("right", value);
		_snprintf_s(value, sizeof(value), _TRUNCATE, "%.0fpx", m_top);
		box->SetProperty("top", value);
	}
	if (!m_document->IsVisible())
		m_document->Show();
	m_document->PullToFront();
}

void RmlGOPresenceMenu::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOPresenceMenu::isVisible() const
{
	return m_document && m_document->IsVisible();
}

//-------------------------------------------------------------------------------------------------
// The dock's ACTION_STATUS: GO saves the status and sends it; the pill's dot follows on its next refresh.
void RmlGOPresenceMenu::onPick(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (social != nullptr && index >= 0 && index < kStatusCount && RmlOnlinePresence() != kStatuses[index].value)
		social->SetLocalPresenceStatus(kStatuses[index].value);
	RmlUiScreenRegistry::close(AsciiString(kPresenceMenuKey));
}

// Ronin @feature 01/01/2027 DX9: the panel's ACTION_UNDERCOVER: the service keeps the choice; tick() shows its answer.
void RmlGOPresenceMenu::onUndercover(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	GenOnlineSocialInterface *social = GenOnlineServicesManager::GetInterface<GenOnlineSocialInterface>();
	if (social != nullptr)
		social->SetUndercover(!social->IsUndercover());
}

void RmlGOPresenceMenu::onInside(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	m_pressInside = true;
}

// A press anywhere else closes it, as GO's dropdown's catcher does.
void RmlGOPresenceMenu::onOutside(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	if (m_pressInside)
	{
		m_pressInside = false;
		return;
	}
	RmlUiScreenRegistry::close(AsciiString(kPresenceMenuKey));
}
