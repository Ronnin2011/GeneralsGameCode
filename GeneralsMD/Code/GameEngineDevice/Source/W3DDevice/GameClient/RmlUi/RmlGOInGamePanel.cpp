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

// Ronin @feature 18/12/2026 DX9: GO's in-game panel as an RmlUi card (RmlGOInGamePanel.h). GO's window stays open off the screen
// and keeps the keys; this reads its rows every frame (GenOnlineInGamePanelRead) and sends the clicks back to its actions.
#include "W3DDevice/GameClient/RmlUi/RmlGOInGamePanel.h"

#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GenOnlineInGamePanelView.h"
#include "GameClient/Mouse.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "W3DDevice/GameClient/RmlUi/RmlControlBarScreen.h"
#include "W3DDevice/GameClient/RmlUi/RmlGOChatSpans.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/ScrollTypes.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <windows.h>

namespace
{
	Rml::String hex(Int color)
	{
		char text[8];
		_snprintf_s(text, sizeof(text), _TRUNCATE, "#%02X%02X%02X", (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
		return Rml::String(text);
	}

	Rml::String number(int value)
	{
		char text[16];
		_snprintf_s(text, sizeof(text), _TRUNCATE, "%d", value);
		return Rml::String(text);
	}

	unsigned nowMs()
	{
		return (unsigned)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	// The physical button that is the primary one, as GetAsyncKeyState reads the buttons unswapped.
	bool primaryButtonDown()
	{
		return (::GetAsyncKeyState(::GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
	}

	// GO's RowKind order (GenOnlineInGamePanelViewKind), as the markup's names.
	const char *kindName(Int kind)
	{
		static const char *const names[] = { "section", "note", "delay", "chat", "conversation", "back", "line", "player", "setting", "buttons" };
		return kind >= 0 && kind < (Int)(sizeof(names) / sizeof(names[0])) ? names[kind] : "note";
	}

	// ConnectionRating::DrawBars()'s colours: green from 4 bars, amber from 2, red below.
	const char *barsColor(Int bars)
	{
		return bars >= 4 ? "#00C800" : (bars >= 2 ? "#FFBE00" : "#DC2828");
	}

	const unsigned kHoldDelayMs = 400;
	const unsigned kHoldRepeatMs = 70;
}

//-------------------------------------------------------------------------------------------------
RmlGOInGamePanel &RmlGOInGamePanel::instance()
{
	static RmlGOInGamePanel s_panel;
	return s_panel;
}

void RmlGOInGamePanel::tick()
{
	if (!TheRmlUiManager || !TheRmlUiManager->getContext() || !RmlUiScreenRegistry::isRegistered(AsciiString(GENONLINE_PANEL_RMLUI_KEY)))
		return;
	instance().refresh();
}

void RmlGOInGamePanel::load()
{
	if (m_document || m_loadFailed || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	if (!m_modelHandle)
	{
		Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("ingamepanel");
		if (!constructor)
		{
			m_loadFailed = true;
			return;
		}
		if (Rml::StructHandle<ActionModel> action = constructor.RegisterStruct<ActionModel>())
		{
			action.RegisterMember("action", &ActionModel::action);
			action.RegisterMember("label", &ActionModel::label);
			action.RegisterMember("icon", &ActionModel::icon);
			action.RegisterMember("on", &ActionModel::on);
			action.RegisterMember("focused", &ActionModel::focused);
		}
		constructor.RegisterArray<Rml::Vector<ActionModel>>();
		if (Rml::StructHandle<PartModel> part = constructor.RegisterStruct<PartModel>())
		{
			part.RegisterMember("text", &PartModel::text);
			part.RegisterMember("color", &PartModel::color);
		}
		constructor.RegisterArray<Rml::Vector<PartModel>>();
		if (Rml::StructHandle<RowModel> row = constructor.RegisterStruct<RowModel>())
		{
			row.RegisterMember("index", &RowModel::index);
			row.RegisterMember("kind", &RowModel::kind);
			row.RegisterMember("text", &RowModel::text);
			row.RegisterMember("text_color", &RowModel::textColor);
			row.RegisterMember("side", &RowModel::side);
			row.RegisterMember("side_color", &RowModel::sideColor);
			row.RegisterMember("player_color", &RowModel::playerColor);
			row.RegisterMember("side_icon", &RowModel::sideIcon);
			row.RegisterMember("side_name", &RowModel::sideName);
			row.RegisterMember("details", &RowModel::details);
			row.RegisterMember("tooltip", &RowModel::tooltip);
			row.RegisterMember("bars", &RowModel::bars);
			row.RegisterMember("bars_color", &RowModel::barsColor);
			row.RegisterMember("click", &RowModel::click);
			row.RegisterMember("hot", &RowModel::hot);
			row.RegisterMember("steps", &RowModel::steps);
			row.RegisterMember("toggle", &RowModel::toggle);
			row.RegisterMember("focused", &RowModel::focused);
			row.RegisterMember("parts", &RowModel::parts);
			row.RegisterMember("actions", &RowModel::actions);
		}
		constructor.RegisterArray<Rml::Vector<RowModel>>();
		if (Rml::StructHandle<TabModel> tab = constructor.RegisterStruct<TabModel>())
		{
			tab.RegisterMember("tab", &TabModel::tab);
			tab.RegisterMember("label", &TabModel::label);
			tab.RegisterMember("tip", &TabModel::tip);
			tab.RegisterMember("icon", &TabModel::icon);
			tab.RegisterMember("open", &TabModel::open);
			tab.RegisterMember("focused", &TabModel::focused);
			tab.RegisterMember("badge", &TabModel::badge);
		}
		constructor.RegisterArray<Rml::Vector<TabModel>>();
		constructor.Bind("tabs", &m_model.tabs);
		constructor.Bind("heading", &m_model.heading);
		constructor.Bind("close_tip", &m_model.closeTip);
		constructor.Bind("rows", &m_model.rows);
		constructor.Bind("keyboard", &m_model.keyboard);
		constructor.Bind("entry_shown", &m_model.entryShown);
		constructor.Bind("entry_focus", &m_model.entryFocus);
		constructor.Bind("entry_text", &m_model.entryText);
		constructor.Bind("entry_hint", &m_model.entryHint);
		constructor.Bind("fixed_page", &m_model.fixedPage);
		constructor.BindEventCallback("tab", &RmlGOInGamePanel::onTab, this);
		constructor.BindEventCallback("close", &RmlGOInGamePanel::onClose, this);
		constructor.BindEventCallback("act", &RmlGOInGamePanel::onAct, this);
		constructor.BindEventCallback("step_down", &RmlGOInGamePanel::onStepDown, this);
		constructor.BindEventCallback("step_out", &RmlGOInGamePanel::onStepOut, this);
		constructor.BindEventCallback("entry", &RmlGOInGamePanel::onEntry, this);
		constructor.BindEventCallback("title_down", &RmlGOInGamePanel::onTitleDown, this);
		constructor.BindEventCallback("scroll", &RmlGOInGamePanel::onScroll, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	m_document = TheRmlUiManager->loadScreen("Data/UI/InGamePanel.rml");
	m_loadFailed = m_document == nullptr;
}

// The registry's close: GO's panel closes, so the next tick does not show it again.
void RmlGOInGamePanel::close()
{
	GenOnlineInGamePanelClose();
	hide();
}

void RmlGOInGamePanel::hide()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
	m_signature.clear();
	m_dragging = false;
	m_holdRow = -1;
	m_pageKey.clear();
	m_pinBottom = true;
	m_olderAsked = false;
	m_scrollHeight = 0.0f;
	m_focusRow = -1;
	m_focusPending = false;
}

bool RmlGOInGamePanel::isVisible() const
{
	return m_document && m_document->IsVisible();
}

// GO's view, as its drawStrip() and drawPage() draw it: a new one goes into the model, laid out at this frame's update.
void RmlGOInGamePanel::refresh()
{
	dragTick();
	GenOnlineInGamePanelView view;
	if (!GenOnlineInGamePanelRead(view))
	{
		hide();
		return;
	}
	load();
	if (!m_document)
		return;

	const bool keyboard = view.keyboard != FALSE;
	Model next;
	for (Int i = 0; i < view.tabCount && i < 3; ++i)
	{
		TabModel tab;
		tab.tab = view.tabs[i];
		tab.label = unicodeToUtf8(view.tabLabels[i]);
		tab.tip = unicodeToUtf8(view.tabTips[i]);
		tab.icon = view.tabIcons[i];
		tab.open = view.tabs[i] == view.tab;
		tab.focused = tab.open && keyboard && view.focusRow < 0;
		if (view.tabs[i] == GENONLINE_PANEL_COMMUNICATOR && view.unread > 0)
			tab.badge = view.unread > 9 ? Rml::String("9+") : number(view.unread);
		next.tabs.push_back(tab);
	}
	next.heading = unicodeToUtf8(view.heading);
	next.closeTip = unicodeToUtf8(view.closeTip);
	next.keyboard = keyboard;
	next.entryShown = view.entryShown != FALSE;
	next.entryFocus = view.entryKeyboard != FALSE;
	next.entryText = RmlGOVisibleUtf8(view.entryText);
	next.entryHint = unicodeToUtf8(view.entryHint);
	next.fixedPage = view.fixedPage != FALSE;

	Rml::String pageKey;
	for (size_t i = 0; i < view.rows.size(); ++i)
	{
		const GenOnlineInGamePanelViewRow &in = view.rows[i];
		RowModel row;
		row.index = (int)i;
		row.kind = kindName(in.kind);
		row.text = RmlGOVisibleUtf8(in.text);
		row.textColor = hex(in.textColor);
		row.side = RmlGOVisibleUtf8(in.side);
		row.sideColor = hex(in.sideColor);
		row.playerColor = hex(in.playerColor);
		row.sideIcon = in.sideIcon;
		row.sideName = unicodeToUtf8(in.sideName);
		row.details = unicodeToUtf8(in.details);
		row.tooltip = unicodeToUtf8(in.tooltip);
		row.bars = in.bars;
		row.barsColor = barsColor(in.bars);
		row.steps = in.steps != FALSE;
		row.toggle = in.toggle != FALSE;
		row.focused = keyboard && view.focusRow == (Int)i;
		// GO's isFocusable() rows light under the mouse, its button row excepted (drawPage()).
		row.hot = in.kind != GENONLINE_PANEL_ROW_BUTTONS && (in.kind == GENONLINE_PANEL_ROW_SETTING || in.actionCount > 0);
		if (in.kind == GENONLINE_PANEL_ROW_SETTING && row.toggle)
			row.click = GENONLINE_PANEL_ACTION_TOGGLE;
		else if ((in.kind == GENONLINE_PANEL_ROW_MATCH_CHAT || in.kind == GENONLINE_PANEL_ROW_CONVERSATION || in.kind == GENONLINE_PANEL_ROW_BACK)
			&& in.actionCount > 0)
			row.click = in.actions[0];
		if (in.kind == GENONLINE_PANEL_ROW_PLAYER || in.kind == GENONLINE_PANEL_ROW_BUTTONS)
		{
			for (Int a = 0; a < in.actionCount && a < 3; ++a)
			{
				ActionModel action;
				action.action = in.actions[a];
				action.label = unicodeToUtf8(in.actionLabels[a]);
				action.icon = in.actionIcons[a];
				action.on = in.actionOn[a] != FALSE;
				action.focused = row.focused && view.focusColumn == a;
				row.actions.push_back(action);
			}
		}
		for (const GenOnlineInGamePanelViewPart &in_part : in.parts)
		{
			PartModel part;
			part.text = RmlGOVisibleUtf8(in_part.text);
			part.color = hex(in_part.color);
			row.parts.push_back(part);
		}
		if (in.kind == GENONLINE_PANEL_ROW_BACK && pageKey.empty())
			pageKey = row.text;
		next.rows.push_back(row);
	}

	// One string of everything shown: the model changes only when it does.
	Rml::String signature;
	auto add = [&signature](const Rml::String &text) { signature += text; signature += '\x1F'; };
	for (const TabModel &tab : next.tabs)
		add(number(tab.tab) + tab.label + '\x1E' + tab.tip + '\x1E' + tab.icon + (tab.open ? "o" : "-") + (tab.focused ? "f" : "-") + tab.badge);
	add(next.heading);
	add(next.closeTip);
	add(Rml::String(next.keyboard ? "k" : "-") + (next.entryShown ? "e" : "-") + (next.entryFocus ? "f" : "-") + (next.fixedPage ? "p" : "-"));
	add(next.entryText);
	add(next.entryHint);
	for (const RowModel &row : next.rows)
	{
		add(row.kind + '\x1E' + row.text + '\x1E' + row.textColor + row.side + '\x1E' + row.sideColor + row.playerColor + row.sideIcon
			+ '\x1E' + row.sideName + '\x1E' + row.details + '\x1E' + row.tooltip + '\x1E' + number(row.bars) + number(row.click)
			+ (row.hot ? "h" : "-") + (row.steps ? "s" : "-") + (row.toggle ? "t" : "-") + (row.focused ? "f" : "-"));
		for (const PartModel &part : row.parts)
			add(part.text + '\x1E' + part.color);
		for (const ActionModel &action : row.actions)
			add(number(action.action) + action.label + '\x1E' + action.icon + (action.on ? "o" : "-") + (action.focused ? "f" : "-"));
		signature += '\x1D';
	}
	if (signature != m_signature)
	{
		m_signature = signature;
		m_model = next;
		if (m_modelHandle)
			m_modelHandle.DirtyAllVariables();
	}

	// A new conversation starts at its newest line.
	if (pageKey != m_pageKey || !next.fixedPage)
	{
		m_pageKey = pageKey;
		m_pinBottom = true;
		m_olderAsked = false;
		m_scrollHeight = 0.0f;
	}

	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
	place(view.left, view.top, view.width, view.bottomLimit, view.screenBottom, view.minimumPage, view.fixedHeight, next.fixedPage);
	holdTick();
	scrollTick(next.fixedPage);
}

// GO's layoutPanel(): its width and wanted top, the page as tall as its rows up to the limit (GenOnlineInGamePanelPlace()), from
// this document's own strip and entry. The limit is GO's, or the top of our control bar's panels under the card, the higher.
void RmlGOInGamePanel::place(int left, int top, int width, int bottomLimit, int screenBottom, int minimumPage, int fixedHeight, bool fixedPage)
{
	Rml::Context *context = m_document->GetContext();
	Rml::Element *head = m_document->GetElementById("igp-head");
	Rml::Element *rows = m_document->GetElementById("igp-rows");
	Rml::Element *list = m_document->GetElementById("igp-list");
	if (!context || !head || !rows || !list)
		return;
	const Rml::Vector2i screen = context->GetDimensions();
	const float dp = context->GetDensityIndependentPixelRatio();
	const int x = (std::max)(0, (std::min)(left, screen.x - width));
	const int margin = (int)(6.0f * dp + 0.5f);

	Rml::ElementDocument *bar = RmlControlBarScreen::instance().document();
	if (bar && bar->IsVisible())
	{
		for (int i = 0; i < bar->GetNumChildren(); ++i)
		{
			Rml::Element *panel = bar->GetChild(i);
			if (!panel || panel->GetId() == "cb-tip" || panel->GetOffsetHeight() <= 0.0f)
				continue;
			const float panelTop = panel->GetAbsoluteTop();
			const float panelLeft = panel->GetAbsoluteLeft();
			if (panelTop < screen.y * 0.5f || panelLeft >= (float)(x + width) || panelLeft + panel->GetOffsetWidth() <= (float)x)
				continue;
			bottomLimit = (std::min)(bottomLimit, (int)panelTop - margin);
		}
	}

	Rml::Element *entry = m_document->GetElementById("igp-entry");	// data-if only hides it: the model says whether it shows
	const int gap = (int)(4.0f * dp + 0.5f);
	const int strip = (int)(head->GetOffsetHeight() + 0.5f) + gap;
	const int footer = entry && m_model.entryShown ? (int)(entry->GetOffsetHeight() + 0.5f) + gap : 0;
	const int content = fixedPage ? fixedHeight : (int)(list->GetOffsetHeight() + 0.5f);
	const GenOnlineInGamePanelPlacement placement = GenOnlineInGamePanelPlace(top, strip, content + footer, minimumPage, bottomLimit, screenBottom);
	const int maxPage = (std::max)(0, placement.pageHeight - footer);
	const int page = fixedPage ? maxPage : (std::min)(content, maxPage);

	rows->SetProperty(Rml::PropertyId::Height, Rml::Property((float)page, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Width, Rml::Property((float)width, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Left, Rml::Property((float)x, Rml::Unit::PX));
	m_document->SetProperty(Rml::PropertyId::Top, Rml::Property((float)placement.top, Rml::Unit::PX));
}

// GO's drawPage() hold: a held step repeats after 400 ms, every 70 ms, until the button comes up or the mouse leaves the step.
void RmlGOInGamePanel::holdTick()
{
	if (m_holdRow < 0)
		return;
	if (!primaryButtonDown())
	{
		m_holdRow = -1;		// the release's click still reads m_holdRepeated
		return;
	}
	const unsigned now = nowMs();
	if (now - m_holdStart >= kHoldDelayMs && now - m_holdLast >= kHoldRepeatMs)
	{
		m_holdLast = now;
		// the first step clicks and takes the focus as GO's press did, the repeats only step
		GenOnlineInGamePanelPerform(m_holdRow, m_holdAction, 0, 0, m_holdRepeated ? TRUE : FALSE);
		m_holdRepeated = true;
	}
}

// GO's title drag (stripInput()): the panel follows the mouse until the button comes up; GO keeps and clamps the place.
void RmlGOInGamePanel::dragTick()
{
	if (!m_dragging)
		return;
	const MouseIO *mouse = TheMouse ? TheMouse->getMouseStatus() : nullptr;
	if (!mouse || !primaryButtonDown())
	{
		m_dragging = false;
		return;
	}
	GenOnlineInGamePanelMoveTo(mouse->pos.x - m_dragX, mouse->pos.y - m_dragY);
}

// An open conversation keeps its newest line in view until scrolled up; older lines that came in above keep the view in place.
// GO's keyboard focus scrolls into view on the other pages, as its layoutPanel() moves the first row.
void RmlGOInGamePanel::scrollTick(bool fixedPage)
{
	Rml::Element *rows = m_document->GetElementById("igp-rows");
	if (!rows)
		return;
	const float height = rows->GetScrollHeight();
	if (fixedPage)
	{
		if (m_olderAsked && m_scrollHeight > 0.0f && height > m_scrollHeight + 0.5f)
		{
			rows->SetScrollTop(rows->GetScrollTop() + (height - m_scrollHeight));
			m_olderAsked = false;
		}
		else if (m_pinBottom)
			rows->SetScrollTop(height - rows->GetClientHeight());
	}
	m_scrollHeight = height;

	int focus = -1;
	for (const RowModel &row : m_model.rows)
		if (row.focused)
			focus = row.index;
	if (focus != m_focusRow)
	{
		m_focusRow = focus;
		m_focusPending = focus >= 0 && !fixedPage;
	}
	if (m_focusPending)
	{
		if (Rml::Element *focused = rows->QuerySelector(".igp-row.focused"))
		{
			focused->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest,
				Rml::ScrollBehavior::Instant, Rml::ScrollParentage::Closest));
			m_focusPending = false;
		}
	}
}

//-------------------------------------------------------------------------------------------------
void RmlGOInGamePanel::onTab(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	if (args.empty())
		return;
	GenOnlineInGamePanelSelect((GenOnlineInGamePanelTab)args[0].Get<int>());
}

void RmlGOInGamePanel::onClose(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	GenOnlineInGamePanelClose();
}

// A click on a row or one of its controls; a step that repeated while held does not step again on release (GO's pageInput()).
void RmlGOInGamePanel::onAct(Rml::DataModelHandle, Rml::Event &event, const Rml::VariantList &args)
{
	if (args.size() < 2 || event.GetParameter<int>("button", 0) != 0)
		return;
	const int row = args[0].Get<int>();
	const int action = args[1].Get<int>();
	if (action == GENONLINE_PANEL_ACTION_NONE)
		return;
	event.StopPropagation();	// the row's own click is the row's, not its control's
	if (action == GENONLINE_PANEL_ACTION_DOWN || action == GENONLINE_PANEL_ACTION_UP)
	{
		const bool repeated = m_holdRepeated;
		m_holdRow = -1;
		m_holdRepeated = false;
		if (repeated)
			return;
	}
	// the report menu opens under the icon, as GO's opens under its own
	int x = 0;
	int y = 0;
	if (Rml::Element *control = event.GetCurrentElement())
	{
		const Rml::Vector2f at = control->GetAbsoluteOffset(Rml::BoxArea::Border);
		x = (int)at.x;
		y = (int)(at.y + control->GetOffsetHeight());
	}
	GenOnlineInGamePanelPerform(row, action, x, y, FALSE);
}

void RmlGOInGamePanel::onStepDown(Rml::DataModelHandle, Rml::Event &event, const Rml::VariantList &args)
{
	if (args.size() < 2 || event.GetParameter<int>("button", 0) != 0)
		return;
	m_holdRow = args[0].Get<int>();
	m_holdAction = args[1].Get<int>();
	m_holdStart = nowMs();
	m_holdLast = m_holdStart;
	m_holdRepeated = false;
}

void RmlGOInGamePanel::onStepOut(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	m_holdRow = -1;
}

// The open conversation's field: GO's own text entry takes the keyboard, this one shows what it holds.
void RmlGOInGamePanel::onEntry(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	GenOnlineInGamePanelFocusEntry();
}

void RmlGOInGamePanel::onTitleDown(Rml::DataModelHandle, Rml::Event &event, const Rml::VariantList &)
{
	const MouseIO *mouse = TheMouse ? TheMouse->getMouseStatus() : nullptr;
	if (!mouse || !m_document || event.GetParameter<int>("button", 0) != 0)
		return;
	m_dragging = true;
	m_dragX = mouse->pos.x - (int)m_document->GetAbsoluteLeft();
	m_dragY = mouse->pos.y - (int)m_document->GetAbsoluteTop();
}

// Scrolled by the wheel or by scrollTick(): at the foot the conversation follows new lines again, at its top GO adds older ones.
void RmlGOInGamePanel::onScroll(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &)
{
	Rml::Element *rows = m_document ? m_document->GetElementById("igp-rows") : nullptr;
	if (!rows || !m_model.fixedPage)
		return;
	const float bottom = rows->GetScrollHeight() - rows->GetClientHeight();
	const float at = rows->GetScrollTop();
	m_pinBottom = at >= bottom - 2.0f;
	if (bottom > 0.0f && at <= 0.5f)
	{
		if (!m_olderAsked)
		{
			m_olderAsked = true;
			GenOnlineInGamePanelShowOlder();
		}
	}
	else if (at > 20.0f * m_document->GetContext()->GetDensityIndependentPixelRatio())
		m_olderAsked = false;	// away from the top: reaching it again asks again
}
