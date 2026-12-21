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

// Ronin @feature 02/12/2026 DX9: GO's 01/12 chat lines (GenOnlineChatLine()) carry span markers that colour and style their
// parts (time, role, name); this turns a line into RML for an element's data-rml, each run an RmlUi span.
#pragma once

#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/GenOnlineChatWrap.h"

#include <RmlUi/Core/Types.h>

#include <cstdio>
#include <string>

// render2dsentence.h's span markers (its WWLib string header clashes with the RmlUi files' CRT headers).
enum
{
	RMLGO_SPAN_COLOR = 0xE000,		// three channel characters (red, green, blue) follow it
	RMLGO_SPAN_RESET = 0xE001,		// back to the line's own colour and style
	RMLGO_SPAN_STYLE = 0xE002,		// one channel character of style flags follows it
	RMLGO_SPAN_CHANNEL = 0xE100,
	RMLGO_STYLE_SMALL = 1,
	RMLGO_STYLE_BOLD = 2,
	RMLGO_STYLE_BOX = 4,
};

// The emoji presentation selectors (U+FE0E, U+FE0F, as in GO's badge stars) shape nothing in RmlUi and draw as a gap.
// Ronin @bugfix 18/12/2026 DX9: and GO's span markers in text shown plain: Segoe UI Symbol (a fallback face) draws them as icons.
inline bool RmlGOHiddenChar(wchar_t c)
{
	return c == 0xFE0E || c == 0xFE0F || (c >= RMLGO_SPAN_COLOR && c <= RMLGO_SPAN_CHANNEL + 0xFF);
}

// Text for a page: the selectors dropped.
inline std::wstring RmlGOVisibleText(const std::wstring &text)
{
	std::wstring visible;
	visible.reserve(text.size());
	for (wchar_t c : text)
		if (!RmlGOHiddenChar(c))
			visible += c;
	return visible;
}

inline Rml::String RmlGOVisibleUtf8(const UnicodeString &text)
{
	return unicodeToUtf8(UnicodeString(RmlGOVisibleText(text.str()).c_str()));
}

// Text as RML: < > & as entities, and braces too - RmlUi reads {{ }} as a data binding before it decodes entities.
inline void RmlGOAppendEscaped(Rml::String &out, const std::wstring &text)
{
	std::wstring escaped;
	escaped.reserve(text.size());
	for (wchar_t c : text)
	{
		if (RmlGOHiddenChar(c))
			continue;
		switch (c)
		{
		case L'&': escaped += L"&amp;"; break;
		case L'<': escaped += L"&lt;"; break;
		case L'>': escaped += L"&gt;"; break;
		case L'{': escaped += L"&#123;"; break;
		case L'}': escaped += L"&#125;"; break;
		default: escaped += c; break;
		}
	}
	out += unicodeToUtf8(UnicodeString(escaped.c_str()));
}

// A line with GO's span markers as RML (classes go-span, s = small, b = bold); a stray marker part is dropped, as
// GenOnlineStripSpans() does. A line without markers comes back as its escaped text.
inline Rml::String RmlGOChatRml(const UnicodeString &line)
{
	Rml::String out;
	std::wstring run;
	Rml::String color;
	int style = 0;
	auto flush = [&]()
	{
		if (run.empty())
			return;
		// Ronin @bugfix 02/12/2026 DX9: GO's gap after the time and after the role tag is a run of spaces alone between two
		// spans; RmlUi drops a text of whitespace only, so those spaces go in as non-breaking ones.
		Rml::String body;
		if (run.find_first_not_of(L' ') == std::wstring::npos)
		{
			for (size_t i = 0; i < run.size(); ++i)
				body += "&nbsp;";
		}
		else
			RmlGOAppendEscaped(body, run);
		run.clear();
		if (color.empty() && style == 0)
		{
			out += body;
			return;
		}
		out += "<span class=\"go-span";
		if (style & RMLGO_STYLE_SMALL)
			out += " s";
		if (style & RMLGO_STYLE_BOLD)
			out += " b";
		out += "\"";
		if (!color.empty())
		{
			out += " style=\"color: " + color + ";";
			if (style & RMLGO_STYLE_BOX)
				out += " border: 1dp " + color + ";";
			out += "\"";
		}
		out += ">";
		out += body;
		out += "</span>";
	};

	const WideChar *text = line.str();
	const int length = line.getLength();
	for (int i = 0; i < length; ++i)
	{
		const int c = text[i];
		if (c == RMLGO_SPAN_COLOR && i + 3 < length)
		{
			flush();
			char value[8];
			_snprintf_s(value, sizeof(value), _TRUNCATE, "#%02X%02X%02X", (text[i + 1] - RMLGO_SPAN_CHANNEL) & 0xFF,
				(text[i + 2] - RMLGO_SPAN_CHANNEL) & 0xFF, (text[i + 3] - RMLGO_SPAN_CHANNEL) & 0xFF);
			color = value;
			i += 3;
		}
		else if (c == RMLGO_SPAN_STYLE && i + 1 < length)
		{
			flush();
			style = (text[i + 1] - RMLGO_SPAN_CHANNEL) & 0xFF;
			i += 1;
		}
		else if (c == RMLGO_SPAN_RESET)
		{
			flush();
			color.clear();
			style = 0;
		}
		else if (c < RMLGO_SPAN_COLOR || c > RMLGO_SPAN_CHANNEL + 0xFF)
		{
			run += (wchar_t)c;
		}
	}
	flush();
	return out;
}

// Ronin @feature 18/12/2026 DX9: a lobby or room chat line staff read in English ends with GO's mark
// (GenOnlineTranslatedLineMark(), 20/12); GO's translate icon follows the text, as GenOnlineDrawChatListTranslatedIcons() draws it.
inline Rml::String RmlGOChatLineRml(const UnicodeString &line)
{
	if (!GenOnlineHasTranslatedLineMark(line))
		return RmlGOChatRml(line);
	UnicodeString rest(line);
	rest.truncateBy(GenOnlineTranslatedLineMark().getLength());
	return RmlGOChatRml(rest) + Rml::String("<mappedimage class=\"go-translated\" name=\"GOChatTranslated\"/>");
}
