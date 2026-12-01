#pragma once

// Based on PowerEditor/src/ScintillaComponent/FindReplaceDlg.cpp,
// ScintillaEditView.cpp and PowerEditor/src/Notepad_plus.cpp
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QClipboard>
#include <QPalette>
#include <QStringList>

#include "bookmarks.h"
#include "SciLexer.h"

namespace NppMark
{
inline constexpr int indicator = SCE_UNIVERSAL_FOUND_STYLE;

inline void goTo(ScintillaEditBase &editor, bool forward)
{
	// Follow the native commands across runs of marked and unmarked text, including their wrap at EOF.
	const auto length = editor.send(SCI_GETLENGTH);
	if (!length)
		return;
	const auto startAt = [&](sptr_t pos) { return editor.send(SCI_INDICATORSTART, indicator, pos); };
	const auto endAt = [&](sptr_t pos) { return editor.send(SCI_INDICATOREND, indicator, pos); };
	const auto marked = [&](sptr_t pos) { return editor.send(SCI_INDICATORVALUEAT, indicator, pos) != 0; };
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

inline void configure(ScintillaEditBase &editor)
{
	const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
	editor.send(SCI_INDICSETSTYLE, indicator, INDIC_ROUNDBOX);
	editor.send(SCI_INDICSETALPHA, indicator, 100);
	editor.send(SCI_INDICSETUNDER, indicator, true);
	// "Find Mark Style" in stylers.model.xml and DarkModeDefault.xml, in Scintilla's BGR order.
	editor.send(SCI_INDICSETFORE, indicator, dark ? 0x8000ff : 0x0000ff);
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

inline void add(ScintillaEditBase &editor, sptr_t start, sptr_t end, bool bookmarkLines)
{
	if (end > start)
	{
		editor.send(SCI_SETINDICATORCURRENT, indicator);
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

inline void clear(ScintillaEditBase &editor, bool inSelection, bool bookmarkLines)
{
	const auto start = inSelection ? editor.send(SCI_GETSELECTIONSTART) : 0;
	const auto end = inSelection ? editor.send(SCI_GETSELECTIONEND) : editor.send(SCI_GETLENGTH);
	editor.send(SCI_SETINDICATORCURRENT, indicator);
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

inline void copy(const ScintillaEditBase &editor)
{
	QStringList parts;
	bool multiline = false;
	const auto length = editor.send(SCI_GETLENGTH);
	for (sptr_t start = 0; start < length;)
	{
		const auto end = editor.send(SCI_INDICATOREND, indicator, start);
		if (end <= start)
			break;
		if (editor.send(SCI_INDICATORVALUEAT, indicator, start))
		{
			const auto *bytes = reinterpret_cast<const char *>(editor.send(SCI_GETRANGEPOINTER, start, end - start));
			if (!bytes)
				return;
			const QString &part = parts.emplaceBack(QString::fromUtf8(bytes, end - start));
			multiline = multiline || part.contains('\r') || part.contains('\n');
		}
		start = end;
	}
	if (parts.isEmpty())
		return;
	QString text = parts.join(multiline ? QStringLiteral("\r\n----\r\n") : QStringLiteral("\r\n"));
	if (parts.size() > 1)
		text += QStringLiteral("\r\n");
	QApplication::clipboard()->setText(text);
}
}
