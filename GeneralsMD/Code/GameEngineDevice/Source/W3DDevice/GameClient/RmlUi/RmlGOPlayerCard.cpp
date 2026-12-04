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

// Ronin @feature 04/12/2026 DX9: GO's hover card as an RmlUi card (RmlGOPlayerCard.h). GO's file keeps the content, its delay and
// when it ends (GenOnlinePlayerCardRead); this draws it and follows the mouse, as GO's drawCard() places its window.
#include "W3DDevice/GameClient/RmlUi/RmlGOPlayerCard.h"

#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GenOnlineMenus.h"
#include "GameClient/GenOnlineMiniProfile.h"
#include "GameClient/Mouse.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <cstdio>

namespace
{
	Rml::String hex(Int color)
	{
		char text[8];
		_snprintf_s(text, sizeof(text), _TRUNCATE, "#%02X%02X%02X", (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
		return Rml::String(text);
	}

	void addLines(const std::vector<GenOnlineProfileLine> &lines, Rml::String &signature)
	{
		for (const GenOnlineProfileLine &line : lines)
			signature += unicodeToUtf8(line.label) + '\x1F' + unicodeToUtf8(line.value) + '\x1E';
	}
}

//-------------------------------------------------------------------------------------------------
RmlGOPlayerCard &RmlGOPlayerCard::instance()
{
	static RmlGOPlayerCard s_card;
	return s_card;
}

void RmlGOPlayerCard::tick()
{
	RmlGOPlayerCard &card = instance();
	if (card.m_active && card.m_document)
		card.refresh();
}

void RmlGOPlayerCard::hoverRow(Rml::Element *row, const GenOnlinePlayerCardInfo &info)
{
	if (!row)
		return;
	const Rml::Vector2f at = row->GetAbsoluteOffset(Rml::BoxArea::Border);
	GenOnlineShowPlayerCard(info, (Int)at.x, (Int)at.y, (Int)(at.x + row->GetOffsetWidth()), (Int)(at.y + row->GetOffsetHeight()));
}

void RmlGOPlayerCard::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("playercard");
	if (constructor)
	{
		if (Rml::StructHandle<LineModel> line = constructor.RegisterStruct<LineModel>())
		{
			line.RegisterMember("label", &LineModel::label);
			line.RegisterMember("value", &LineModel::value);
		}
		constructor.RegisterArray<Rml::Vector<LineModel>>();
		constructor.Bind("name", &m_model.name);
		constructor.Bind("name_color", &m_model.nameColor);
		constructor.Bind("tag", &m_model.tag);
		constructor.Bind("dot_color", &m_model.dotColor);
		constructor.Bind("second", &m_model.second);
		constructor.Bind("second_color", &m_model.secondColor);
		constructor.Bind("rank", &m_model.rank);
		constructor.Bind("rank_image", &m_model.rankImage);
		constructor.Bind("general_image", &m_model.generalImage);
		constructor.Bind("stats", &m_model.stats);
		constructor.Bind("lines", &m_model.lines);
		constructor.Bind("extra", &m_model.extra);
		constructor.Bind("user_id_label", &m_model.userIDLabel);
		constructor.Bind("user_id", &m_model.userID);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/PlayerCard.rml");
}

// Opened by GO's GenOnlineShowPlayerCard() on each new player: nothing shows until GO's delay passed (as its drawCard()).
void RmlGOPlayerCard::open()
{
	load();
	if (!m_document)
		return;
	m_active = true;
	hide();
}

void RmlGOPlayerCard::close()
{
	m_active = false;
	hide();
}

// Show() and Hide() set the document's visibility, so a shown card is a visible one.
void RmlGOPlayerCard::hide()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
	m_signature.clear();
}

bool RmlGOPlayerCard::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// GO's content: a new one is laid out hidden at this frame's update and shown at the next tick, placed by its own size.
void RmlGOPlayerCard::refresh()
{
	GenOnlinePlayerCardContent content;
	if (!GenOnlinePlayerCardRead(content))
	{
		hide();
		return;
	}

	Rml::String signature = unicodeToUtf8(content.name) + '\x1E' + unicodeToUtf8(content.tag) + '\x1E' + unicodeToUtf8(content.second)
		+ '\x1E' + unicodeToUtf8(content.rank) + '\x1E' + content.presence + '\x1E' + content.rankImage + '\x1E' + content.generalImage
		+ '\x1E' + hex(content.nameColor) + hex(content.secondColor) + unicodeToUtf8(content.userID.value) + '\x1E';
	for (int i = 0; i < 3; ++i)
		signature += unicodeToUtf8(content.statValues[i]) + '\x1F' + unicodeToUtf8(content.statLabels[i]) + '\x1E';
	addLines(content.lines, signature);
	signature += '\x1D';
	addLines(content.extra, signature);
	if (signature != m_signature)
	{
		m_signature = signature;
		m_model.name = unicodeToUtf8(content.name);
		m_model.nameColor = hex(content.nameColor);
		m_model.tag = unicodeToUtf8(content.tag);
		m_model.dotColor = content.presence.empty() ? Rml::String() : hex(GenOnlinePresenceColor(content.presence.c_str()));
		m_model.second = unicodeToUtf8(content.second);
		m_model.secondColor = hex(content.secondColor);
		m_model.rank = unicodeToUtf8(content.rank);
		m_model.rankImage = content.rankImage;
		m_model.generalImage = content.generalImage;
		m_model.stats.resize(3);
		for (int i = 0; i < 3; ++i)
		{
			m_model.stats[i].value = unicodeToUtf8(content.statValues[i]);
			m_model.stats[i].label = unicodeToUtf8(content.statLabels[i]);
		}
		auto fill = [](const std::vector<GenOnlineProfileLine> &from, Rml::Vector<LineModel> &to)
		{
			to.resize(from.size());
			for (size_t i = 0; i < from.size(); ++i)
			{
				to[i].label = unicodeToUtf8(from[i].label);
				to[i].value = unicodeToUtf8(from[i].value);
			}
		};
		fill(content.lines, m_model.lines);
		fill(content.extra, m_model.extra);
		m_model.userIDLabel = unicodeToUtf8(content.userID.label);
		m_model.userID = unicodeToUtf8(content.userID.value);
		if (m_modelHandle)
			m_modelHandle.DirtyAllVariables();
		if (!m_document->IsVisible())
			return;	// a hidden document still lays out (measured: rmlcard harness)
	}
	place();
	if (!m_document->IsVisible())
	{
		m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
		m_document->PullToFront();
	}
}

// Below and right of the cursor, clear of its arrow; the other side where the screen ends (GO's drawCard()).
void RmlGOPlayerCard::place()
{
	Rml::Context *context = m_document->GetContext();
	if (!context || !TheMouse)
		return;
	const MouseIO *mouse = TheMouse->getMouseStatus();
	const float dp = context->GetDensityIndependentPixelRatio();
	const float clearance = 18.0f * dp;
	const float gap = 8.0f * dp;
	const float width = m_document->GetOffsetWidth();
	const float height = m_document->GetOffsetHeight();
	const Rml::Vector2i screen = context->GetDimensions();
	float left = (float)mouse->pos.x + clearance;
	if (left + width > (float)screen.x)
		left = (std::max)(0.0f, (float)mouse->pos.x - gap - width);
	float top = (float)mouse->pos.y + clearance;
	if (top + height > (float)screen.y)
		top = (std::max)(0.0f, (float)mouse->pos.y - gap - height);
	m_document->SetProperty(Rml::PropertyId::Left, Rml::Property(left, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Top, Rml::Property(top, Rml::Unit::PX));
}
