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

// Ronin @feature 20/12/2026 DX9: the Diplomacy popup as an RmlUi card (RmlDiplomacy.h). Diplomacy.wnd stays open off the screen;
// this reads what PopulateInGameDiplomacyPopup() put in its rows every frame and sends the clicks back to DiplomacySystem.
#include "W3DDevice/GameClient/RmlUi/RmlDiplomacy.h"

#include "Common/AsciiString.h"
#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "GameNetwork/GameInfo.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"
#include <list>
#include "GameClient/Diplomacy.h"
#if defined(GENONLINE)
#include "GameClient/GenOnlineMenus.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#endif

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <algorithm>
#include <cstdio>

namespace
{
	const char *const kParentName = "Diplomacy.wnd:Parent";
	const char *const kSoloName = "Diplomacy.wnd:SoloParent";

	GameWindow *window(const char *name)
	{
		return TheWindowManager && TheNameKeyGenerator ? TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey(name)) : nullptr;
	}

	GameWindow *rowWindow(const char *control, int row)
	{
		char name[64];
		_snprintf_s(name, sizeof(name), _TRUNCATE, "Diplomacy.wnd:%s%d", control, row);
		return window(name);
	}

	bool shown(GameWindow *control)
	{
		return control != nullptr && !control->winIsHidden();
	}

	Rml::String hex(Color color)
	{
		char text[8];
		_snprintf_s(text, sizeof(text), _TRUNCATE, "#%02X%02X%02X", (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
		return Rml::String(text);
	}

	// A player's name as it shows: GO's hidden marks out.
	Rml::String visible(const UnicodeString &text)
	{
#if defined(GENONLINE)
		return RmlGOVisibleUtf8(text);
#else
		return unicodeToUtf8(text);
#endif
	}

	// PopulateInGameDiplomacyPopup()'s order: row n is the n-th occupied slot.
	Int slotOfRow(int row)
	{
		if (TheGameInfo == nullptr)
			return -1;
		int next = 0;
		for (Int slot = 0; slot < MAX_SLOTS; ++slot)
		{
			const GameSlot *gameSlot = TheGameInfo->getConstSlot(slot);
			if (gameSlot == nullptr || !gameSlot->isOccupied())
				continue;
			if (next == row)
				return slot;
			++next;
		}
		return -1;
	}

	// A row's button pressed as Diplomacy.wnd's own click: GBM_SELECTED to DiplomacySystem on the layout's parent.
	void press(GameWindow *button)
	{
		GameWindow *parent = window(kParentName);
		if (parent == nullptr || !shown(button))
			return;
		TheWindowManager->winSendSystemMsg(parent, GBM_SELECTED, (WindowMsgData)button, button->winGetWindowId());
	}

	int rowArg(const Rml::VariantList &args)
	{
		return args.empty() ? -1 : args[0].Get<int>();
	}
}

//-------------------------------------------------------------------------------------------------
RmlDiplomacy &RmlDiplomacy::instance()
{
	static RmlDiplomacy s_diplomacy;
	return s_diplomacy;
}

void RmlDiplomacy::tick()
{
	if (!TheRmlUiManager || !TheRmlUiManager->getContext() || !RmlUiScreenRegistry::isRegistered(AsciiString(DIPLOMACY_RMLUI_KEY)))
		return;
	instance().refresh();
}

void RmlDiplomacy::load()
{
	if (m_document || m_loadFailed || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	if (!m_modelHandle)
	{
		Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("diplomacy");
		if (!constructor)
		{
			m_loadFailed = true;
			return;
		}
		if (Rml::StructHandle<RowModel> row = constructor.RegisterStruct<RowModel>())
		{
			row.RegisterMember("row", &RowModel::row);
			row.RegisterMember("name", &RowModel::name);
			row.RegisterMember("army", &RowModel::army);
			row.RegisterMember("team", &RowModel::team);
			row.RegisterMember("status", &RowModel::status);
			row.RegisterMember("color", &RowModel::color);
			row.RegisterMember("status_color", &RowModel::statusColor);
			row.RegisterMember("mute", &RowModel::mute);
			row.RegisterMember("unmute", &RowModel::unmute);
			row.RegisterMember("report", &RowModel::report);
			row.RegisterMember("block", &RowModel::block);
			row.RegisterMember("block_label", &RowModel::blockLabel);
			row.RegisterMember("report_label", &RowModel::reportLabel);
		}
		constructor.RegisterArray<Rml::Vector<RowModel>>();
		constructor.RegisterArray<Rml::Vector<Rml::String>>();
		constructor.Bind("solo", &m_model.solo);
		constructor.Bind("rows", &m_model.rows);
		constructor.Bind("briefing", &m_model.briefing);
		constructor.Bind("mute_label", &m_model.muteLabel);
		constructor.Bind("unmute_label", &m_model.unmuteLabel);
		constructor.BindEventCallback("close", &RmlDiplomacy::onClose, this);
		constructor.BindEventCallback("mute", &RmlDiplomacy::onMute, this);
		constructor.BindEventCallback("unmute", &RmlDiplomacy::onUnmute, this);
		constructor.BindEventCallback("block", &RmlDiplomacy::onBlock, this);
		constructor.BindEventCallback("report", &RmlDiplomacy::onReport, this);
		m_modelHandle = constructor.GetModelHandle();
	}

	m_document = TheRmlUiManager->loadScreen("Data/UI/Diplomacy.rml");
	if (!m_document)
		m_loadFailed = true;
}

void RmlDiplomacy::close()
{
	GameWindow *parent = window(kParentName);
	if (shown(parent))
		HideDiplomacy(TRUE);
	hide();
}

void RmlDiplomacy::hide()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
	m_signature.clear();
}

bool RmlDiplomacy::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// Diplomacy.wnd as PopulateInGameDiplomacyPopup() left it: each shown row's texts and colours and its shown buttons; a
// campaign shows its briefing (SoloParent) instead.
void RmlDiplomacy::refresh()
{
	GameWindow *parent = window(kParentName);
	if (!shown(parent))
	{
		hide();
		return;
	}

	load();
	if (!m_document)
		return;		// no card: the 2003 popup stays where it is

	// The 2003 popup stays open off the screen; this runs before the windows paint (W3DInGameUI::draw()), so it never shows,
	// and its slide-in (AnimateWindowManager) is put back off the screen each frame.
	Int x = 0, y = 0;
	parent->winGetPosition(&x, &y);
	if (x > -5000)
		parent->winSetPosition(-10000, y);

	Model next;
	next.solo = shown(window(kSoloName));
	next.muteLabel = TheGameText ? unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Mute", L"Mute")) : Rml::String("Mute");
	next.unmuteLabel = TheGameText ? unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:UnMute", L"Unmute")) : Rml::String("Unmute");
	Rml::String signature = next.solo ? "s" : "m";
	if (next.solo)
	{
		if (BriefingList *briefing = GetBriefingTextList())
			for (const AsciiString &line : *briefing)
			{
				next.briefing.push_back(TheGameText ? unicodeToUtf8(TheGameText->fetch(line)) : Rml::String(line.str()));
				signature += next.briefing.back() + '\x1E';
			}
	}
	else
	{
		for (int row = 0; row < MAX_SLOTS; ++row)
		{
			GameWindow *player = rowWindow("StaticTextPlayer", row);
			if (!shown(player))
				continue;
			RowModel model;
			model.row = row;
			model.name = visible(GadgetStaticTextGetText(player));
			model.color = hex(player->winGetEnabledTextColor());
			if (GameWindow *side = rowWindow("StaticTextSide", row))
				model.army = unicodeToUtf8(GadgetStaticTextGetText(side));
			if (GameWindow *team = rowWindow("StaticTextTeam", row))
				model.team = unicodeToUtf8(GadgetStaticTextGetText(team));
			GameWindow *status = rowWindow("StaticTextStatus", row);
			if (shown(status))
			{
				model.status = unicodeToUtf8(GadgetStaticTextGetText(status));
				model.statusColor = hex(status->winGetEnabledTextColor());
			}
			model.mute = shown(rowWindow("ButtonMute", row));
			model.unmute = shown(rowWindow("ButtonUnMute", row));
#if defined(GENONLINE)
			GameWindow *report = rowWindow("ButtonReport", row);
			GameWindow *block = rowWindow("ButtonBlock", row);
			model.report = shown(report);
			model.block = shown(block);
			if (model.report)
				model.reportLabel = unicodeToUtf8(report->winGetText());
			if (model.block)
				model.blockLabel = unicodeToUtf8(block->winGetText());
#endif
			signature += model.name + '\x1E' + model.color + model.army + '\x1E' + model.team + '\x1E' + model.status + model.statusColor
				+ (model.mute ? "m" : "-") + (model.unmute ? "u" : "-") + (model.report ? "r" : "-") + (model.block ? "b" : "-")
				+ model.blockLabel + '\x1E' + model.reportLabel + '\x1D';
			next.rows.push_back(model);
		}
	}

	if (signature != m_signature)
	{
		m_signature = signature;
		m_model = next;
		if (m_modelHandle)
			m_modelHandle.DirtyAllVariables();
	}

	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
	place();
}

// Centred over the battlefield, under our control bar's top strip.
void RmlDiplomacy::place()
{
	Rml::Context *context = m_document->GetContext();
	if (!context)
		return;
	const Rml::Vector2i screen = context->GetDimensions();
	const float dp = context->GetDensityIndependentPixelRatio();
	const int width = (std::min)((int)(screen.x * 0.92f), (int)(900.0f * dp + 0.5f));
	m_document->SetProperty(Rml::PropertyId::Width, Rml::Property((float)width, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Left, Rml::Property((float)((screen.x - width) / 2), Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Top, Rml::Property(64.0f * dp, Rml::Unit::PX));
}

// Diplomacy.wnd's Hide, at once: the 2003 popup's slide-out would keep this card up for its 200 ms.
void RmlDiplomacy::onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	close();
}

void RmlDiplomacy::onMute(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	press(rowWindow("ButtonMute", rowArg(args)));
}

void RmlDiplomacy::onUnmute(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	press(rowWindow("ButtonUnMute", rowArg(args)));
}

void RmlDiplomacy::onBlock(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
#if defined(GENONLINE)
	press(rowWindow("ButtonBlock", rowArg(args)));
#else
	(void)args;
#endif
}

// GO's report menu opens under the pressed control (DiplomacySystem's GBM_SELECTED would put it under the window off the
// screen): the same call, at this card's button.
void RmlDiplomacy::onReport(Rml::DataModelHandle, Rml::Event &event, const Rml::VariantList &args)
{
#if defined(GENONLINE)
	const int row = rowArg(args);
	const Int slot = slotOfRow(row);
	Rml::Element *button = event.GetCurrentElement();
	if (slot < 0 || button == nullptr || TheGameInfo == nullptr || !shown(rowWindow("ButtonReport", row)))
		return;
	const Int x = (Int)(button->GetAbsoluteLeft() + 0.5f);
	const Int y = (Int)(button->GetAbsoluteTop() + button->GetOffsetHeight() + 0.5f);
	GenOnlineOpenMatchReportMenu(slot, TheGameInfo->getConstSlot(slot)->getName(), x, y);
#else
	(void)event;
	(void)args;
#endif
}
