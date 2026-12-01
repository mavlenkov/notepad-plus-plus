#pragma once

// Based on PowerEditor/src/ScintillaComponent/FindReplaceDlg.cpp,
// ScintillaEditView.cpp and PowerEditor/src/Notepad_plus.cpp
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QClipboard>
#include <QPalette>
#include <QList>
#include <algorithm>
#include <initializer_list>
#include <utility>

#include "bookmarks.h"
#include "SciLexer.h"

namespace NppMark
{
inline constexpr int indicator = SCE_UNIVERSAL_FOUND_STYLE;

inline void goTo(ScintillaEditBase &editor, bool forward, int style = indicator)
{
	// Follow the native commands across runs of marked and unmarked text, including their wrap at EOF.
	const auto length = editor.send(SCI_GETLENGTH);
	if (!length)
		return;
	const auto startAt = [&](sptr_t pos) { return editor.send(SCI_INDICATORSTART, style, pos); };
	const auto endAt = [&](sptr_t pos) { return editor.send(SCI_INDICATOREND, style, pos); };
	const auto marked = [&](sptr_t pos) { return editor.send(SCI_INDICATORVALUEAT, style, pos) != 0; };
	const auto caret = editor.send(SCI_GETCURRENTPOS);
	auto start = startAt(caret);
	auto end = endAt(caret);
	if (start == 0 && end == length - 1)
		return;
	bool inside = marked(caret);
	if (forward)
	{
		if (end >= length)
		{
			inside = marked(0);
			end = endAt(0);
		}
		if (inside)
		{
			end = endAt(end);
			if (end >= length)
				end = endAt(0);
		}
		start = startAt(end);
		end = endAt(end);
	}
	else
	{
		if (start <= 0)
		{
			inside = marked(length - 1);
			start = startAt(length - 1);
		}
		if (inside)
		{
			start = startAt(start - 1);
			if (start <= 0)
				start = startAt(length - 1);
		}
		end = endAt(start - 1);
		start = startAt(start - 1);
	}
	if (marked(start))
	{
		editor.send(SCI_ENSUREVISIBLE, editor.send(SCI_LINEFROMPOSITION, end));
		editor.send(SCI_SETSEL, forward ? start : end, forward ? end : start);
		editor.send(SCI_SCROLLCARET);
	}
}

inline void configureStyle(ScintillaEditBase &editor, int style, QColor colour)
{
	editor.send(SCI_INDICSETSTYLE, style, INDIC_ROUNDBOX);
	editor.send(SCI_INDICSETALPHA, style, 100);
	editor.send(SCI_INDICSETUNDER, style, true);
	editor.send(SCI_INDICSETFORE, style, colour.red() | (colour.green() << 8) | (colour.blue() << 16));
}

inline QColor colour(const QPalette &palette, unsigned number = 0)
{
	static constexpr QRgb colours[][6] = {
#include "mark-colours.inc"
	};
	return QColor::fromRgb(colours[palette.color(QPalette::Base).lightness() < 128][number]);
}

inline void configure(ScintillaEditBase &editor)
{
	configureStyle(editor, indicator, colour(editor.palette()));
}

// An empty search range skips the purge step as well as the search itself.
inline bool hasSearchRange(const ScintillaEditBase &editor, bool inSelection, bool wrap, bool backwards)
{
	if (inSelection)
		return editor.send(SCI_GETSELECTIONSTART) < editor.send(SCI_GETSELECTIONEND);
	if (wrap)
		return editor.send(SCI_GETLENGTH) > 0;
	if (backwards)
		return editor.send(SCI_GETSELECTIONEND) > 0;
	return editor.send(SCI_GETSELECTIONSTART) < editor.send(SCI_GETLENGTH);
}

inline void add(ScintillaEditBase &editor, sptr_t start, sptr_t end, bool bookmarkLines, int style = indicator)
{
	if (end > start)
	{
		editor.send(SCI_SETINDICATORCURRENT, style);
		editor.send(SCI_INDICATORFILLRANGE, start, end - start);
	}
	if (bookmarkLines)
	{
		const auto first = editor.send(SCI_LINEFROMPOSITION, start);
		const auto last = end > start ? editor.send(SCI_LINEFROMPOSITION, end - 1) : first;
		for (auto line = first; line <= last; ++line)
			NppBookmarks::set(editor, line);
	}
}

inline void clear(ScintillaEditBase &editor, bool inSelection, bool bookmarkLines, int style = indicator)
{
	const auto start = inSelection ? editor.send(SCI_GETSELECTIONSTART) : 0;
	const auto end = inSelection ? editor.send(SCI_GETSELECTIONEND) : editor.send(SCI_GETLENGTH);
	editor.send(SCI_SETINDICATORCURRENT, style);
	editor.send(SCI_INDICATORCLEARRANGE, start, end - start);
	if (!bookmarkLines)
		return;
	if (!inSelection)
	{
		editor.send(SCI_MARKERDELETEALL, NppBookmarks::marker);
		return;
	}
	const auto first = editor.send(SCI_LINEFROMPOSITION, start);
	const auto last = editor.send(SCI_LINEFROMPOSITION, end - 1);
	for (auto line = editor.send(SCI_MARKERNEXT, first, NppBookmarks::mask); line >= 0 && line <= last;
		line = editor.send(SCI_MARKERNEXT, line + 1, NppBookmarks::mask))
		NppBookmarks::set(editor, line, false);
}

inline void copy(const ScintillaEditBase &editor, std::initializer_list<int> styles = {indicator})
{
	QList<std::pair<sptr_t, QString>> parts;
	bool multiline = false;
	const auto length = editor.send(SCI_GETLENGTH);
	for (int style : styles)
	{
		for (sptr_t start = 0; start < length;)
		{
			const auto end = editor.send(SCI_INDICATOREND, style, start);
			if (end <= start)
				break;
			if (editor.send(SCI_INDICATORVALUEAT, style, start))
			{
				const auto *bytes = reinterpret_cast<const char *>(editor.send(SCI_GETRANGEPOINTER, start, end - start));
				if (!bytes)
					return;
				const auto &part = parts.emplaceBack(start, QString::fromUtf8(bytes, end - start)).second;
				multiline = multiline || part.contains('\r') || part.contains('\n');
			}
			start = end;
		}
	}
	if (parts.isEmpty())
		return;
	if (styles.size() > 1)
		std::sort(parts.begin(), parts.end()); // Same offset: order by UTF-16 text, as in markedTextToClipboard.
	const QString separator = multiline ? QStringLiteral("\r\n----\r\n") : QStringLiteral("\r\n");
	QString text = parts.first().second;
	for (qsizetype i = 1; i < parts.size(); ++i)
	{
		text += separator;
		text += parts[i].second;
	}
	if (parts.size() > 1)
		text += QStringLiteral("\r\n");
	QApplication::clipboard()->setText(text);
}
}
