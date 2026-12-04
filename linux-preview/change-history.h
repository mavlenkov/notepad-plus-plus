#pragma once

// Change history navigation and clearing, based on Notepad_plus.cpp
// (clearChangesHistory, changedHistoryGoTo) and ScintillaEditView.cpp margin setup.
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QPalette>

#include "SciLexer.h"

namespace NppChangeHistory
{
// Margin 0 is the line numbers, 1 the bookmarks, 3 the fold margin.
inline constexpr int margin = 2;
inline constexpr int mask = (1 << SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN) | (1 << SC_MARKNUM_HISTORY_SAVED)
	| (1 << SC_MARKNUM_HISTORY_MODIFIED) | (1 << SC_MARKNUM_HISTORY_REVERTED_TO_MODIFIED);

inline int rgb(int red, int green, int blue) { return red | (green << 8) | (blue << 16); }

inline void configure(ScintillaEditBase &editor)
{
	// The original default shows the change margin only (no text indicators).
	editor.send(SCI_SETCHANGEHISTORY, SC_CHANGE_HISTORY_ENABLED | SC_CHANGE_HISTORY_MARKERS);
	editor.send(SCI_SETMARGINTYPEN, margin, SC_MARGIN_COLOUR);
	editor.send(SCI_SETMARGINMASKN, margin, mask);
	const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
	editor.send(SCI_SETMARGINBACKN, margin, dark ? rgb(0x40, 0x40, 0x40) : rgb(0xe0, 0xe0, 0xe0));
	editor.send(SCI_SETMARGINWIDTHN, margin, 9);
	editor.send(SCI_MARKERSETFORE, SC_MARKNUM_HISTORY_MODIFIED, rgb(0xff, 0x80, 0x00));
	editor.send(SCI_MARKERSETBACK, SC_MARKNUM_HISTORY_MODIFIED, rgb(0xff, 0x80, 0x00));
	editor.send(SCI_MARKERSETFORE, SC_MARKNUM_HISTORY_SAVED, rgb(0x00, 0x80, 0x00));
	editor.send(SCI_MARKERSETBACK, SC_MARKNUM_HISTORY_SAVED, rgb(0x00, 0x80, 0x00));
	editor.send(SCI_MARKERSETFORE, SC_MARKNUM_HISTORY_REVERTED_TO_MODIFIED, rgb(0xa0, 0xa0, 0x00));
	editor.send(SCI_MARKERSETBACK, SC_MARKNUM_HISTORY_REVERTED_TO_MODIFIED, rgb(0xa0, 0xa0, 0x00));
	editor.send(SCI_MARKERSETFORE, SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN, rgb(0x00, 0x00, 0xff));
	editor.send(SCI_MARKERSETBACK, SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN, rgb(0x00, 0x00, 0xff));
}

// changedHistoryGoTo of the original: jumps skip the whole contiguous block of
// changed lines containing the caret and wrap around the document boundary.
inline bool goTo(ScintillaEditBase &editor, bool next)
{
	sptr_t line = -1;
	sptr_t blockIndicator = editor.send(SCI_LINEFROMPOSITION, editor.send(SCI_GETCURRENTPOS));
	const sptr_t lastLine = editor.send(SCI_GETLINECOUNT);
	if (next)
	{
		const sptr_t currentLine = blockIndicator;
		for (sptr_t i = currentLine; i < lastLine; ++i)
		{
			if (editor.send(SCI_MARKERGET, i) & mask)
			{
				if (i != blockIndicator)
				{
					line = i;
					break;
				}
				++blockIndicator;
			}
		}
		if (line == -1)
			for (sptr_t i = 0; i < currentLine + 1; ++i)
				if (editor.send(SCI_MARKERGET, i) & mask)
				{
					line = i;
					break;
				}
	}
	else
	{
		while (true)
		{
			line = editor.send(SCI_MARKERPREVIOUS, blockIndicator, mask);
			if (line == -1 || line != blockIndicator)
				break;
			--blockIndicator;
		}
		if (line == -1)
			line = editor.send(SCI_MARKERPREVIOUS, lastLine - 1, mask);
	}
	if (line == -1)
		return false;
	editor.send(SCI_ENSUREVISIBLEENFORCEPOLICY, line);
	editor.send(SCI_GOTOLINE, line);
	return true;
}
}
