#pragma once

// Based on PowerEditor/src/MISC/Common/SortLocale.cpp
// Copyright (C) 2025 Randall Joseph Fellmy <software@coises.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <vector>

#include <QCollator>
#include <QMessageBox>

#include "edit-commands.h"
#include "ui-language.h"

namespace NppLocaleSort
{
struct Row
{
	QCollatorSortKey key;
	sptr_t line, start, bodyLength, length;
	sptr_t anchorOffset, caretOffset, anchorSpace, caretSpace;
};

inline void execute(ScintillaEditBase &editor, bool descending)
{
	if (editor.send(SCI_GETREADONLY))
		return;
	const auto selections = editor.send(SCI_GETSELECTIONS);
	const auto mode = editor.send(SCI_GETSELECTIONMODE);
	const bool rectangular = mode == SC_SEL_RECTANGLE || mode == SC_SEL_THIN;
	if (!rectangular && selections != 1)
	{
		QMessageBox::warning(editor.window(), NppUiLanguage::message("SortLocaleMultiple", "title"),
			NppUiLanguage::message("SortLocaleMultiple", "message"));
		return;
	}
	const auto anchor = editor.send(rectangular ? SCI_GETRECTANGULARSELECTIONANCHOR : SCI_GETANCHOR);
	const auto caret = editor.send(rectangular ? SCI_GETRECTANGULARSELECTIONCARET : SCI_GETCURRENTPOS);
	const bool forward = anchor <= caret;
	const bool whole = !rectangular && anchor == caret;
	const auto lastLine = editor.send(SCI_GETLINECOUNT) - 1;
	const auto length = editor.send(SCI_GETLENGTH);
	const auto lineAt = [&](sptr_t pos) { return editor.send(SCI_LINEFROMPOSITION, pos); };
	const auto startOf = [&](sptr_t line) { return editor.send(SCI_POSITIONFROMLINE, line); };
	const auto terminal = std::max(anchor, caret);
	const auto first = whole ? 0 : lineAt(std::min(anchor, caret));
	auto last = whole ? lastLine : lineAt(terminal);
	if (!rectangular && startOf(last) == (whole ? length : terminal))
		--last;
	if (last <= first)
		return;

	const auto start = startOf(first);
	const auto end = last == lastLine ? length : startOf(last + 1);
	const bool thin = rectangular && editor.send(SCI_GETSELECTIONEMPTY);
	const auto oldCaretLine = lineAt(caret);
	const auto oldCaretOffset = caret - startOf(oldCaretLine);
	try
	{
		auto locale = QLocale().collation();
		// The POSIX locale has no linguistic collation. Use the English
		// defaults there so numeric ordering and case-insensitivity still apply.
		if (locale.language() == QLocale::C)
			locale = QLocale(QLocale::English, QLocale::UnitedStates);
		QCollator collator(locale);
		collator.setCaseSensitivity(Qt::CaseInsensitive);
		collator.setNumericMode(true);
		collator.setIgnorePunctuation(false);

		const auto original = NppEdit::textRange(editor, start, end);
		std::vector<Row> rows;
		rows.reserve(static_cast<size_t>(last - first + 1));
		for (auto line = first; line <= last; ++line)
		{
			const auto lineStart = startOf(line);
			const auto bodyEnd = editor.send(SCI_GETLINEENDPOSITION, line);
			const auto lineEnd = line == last ? end : startOf(line + 1);
			const auto index = forward ? line - first : last - line;
			const auto keyStart = rectangular ? editor.send(SCI_GETSELECTIONNSTART, index) : lineStart;
			const auto keyEnd = rectangular && !thin ? editor.send(SCI_GETSELECTIONNEND, index) : bodyEnd;
			const auto key = QString::fromUtf8(original.constData() + (keyStart - start), keyEnd - keyStart);
			Row row{collator.sortKey(key), line, lineStart - start, bodyEnd - lineStart, lineEnd - lineStart, 0, 0, 0, 0};
			if (rectangular)
			{
				row.anchorOffset = editor.send(SCI_GETSELECTIONNANCHOR, index) - lineStart;
				row.caretOffset = editor.send(SCI_GETSELECTIONNCARET, index) - lineStart;
				row.anchorSpace = editor.send(SCI_GETSELECTIONNANCHORVIRTUALSPACE, index);
				row.caretSpace = editor.send(SCI_GETSELECTIONNCARETVIRTUALSPACE, index);
			}
			rows.push_back(std::move(row));
		}
		std::stable_sort(rows.begin(), rows.end(), [descending](const Row &a, const Row &b) {
			const int order = a.key.compare(b.key);
			return descending ? order > 0 : order < 0;
		});

		const bool unterminated = last == lastLine;
		const auto eolMode = editor.send(SCI_GETEOLMODE);
		const char *eol = eolMode == SC_EOL_CR ? "\r" : eolMode == SC_EOL_LF ? "\n" : "\r\n";
		QByteArray sorted;
		sorted.reserve(original.size());
		auto newCaretLine = oldCaretLine;
		for (size_t i = 0; i < rows.size(); ++i)
		{
			const auto &row = rows[i];
			// Each line carries its EOL. When the last line has no terminator,
			// transfer that property to the last output line.
			const bool omitEol = unterminated && i + 1 == rows.size();
			sorted.append(original.constData() + row.start, omitEol ? row.bodyLength : row.length);
			if (unterminated && !omitEol && row.line == last)
				sorted += eol;
			if (whole && row.line == oldCaretLine)
				newCaretLine = first + static_cast<sptr_t>(i);
		}
		editor.send(SCI_SETTARGETRANGE, start, end);
		editor.send(SCI_SETSTATUS, SC_STATUS_OK);
		editor.sends(SCI_REPLACETARGET, sorted.size(), sorted.constData());
		const auto status = editor.send(SCI_GETSTATUS);
		editor.send(SCI_SETSTATUS, SC_STATUS_OK);
		if (status != SC_STATUS_OK && status < SC_STATUS_WARN_START)
		{
			QMessageBox::critical(editor.window(), NppUiLanguage::message("SortLocaleExcept", "title"),
				NppUiLanguage::message("SortLocaleExcept", "message").replace("$STR_REPLACE$", NppUiLanguage::port("sorting.update-error")));
			return;
		}
		if (rectangular)
		{
			const auto &a = forward ? rows.front() : rows.back();
			const auto &c = forward ? rows.back() : rows.front();
			editor.send(SCI_SETRECTANGULARSELECTIONANCHOR, startOf(forward ? first : last) + a.anchorOffset);
			editor.send(SCI_SETRECTANGULARSELECTIONCARET, startOf(forward ? last : first) + c.caretOffset);
			editor.send(SCI_SETRECTANGULARSELECTIONANCHORVIRTUALSPACE, a.anchorSpace);
			editor.send(SCI_SETRECTANGULARSELECTIONCARETVIRTUALSPACE, c.caretSpace);
		}
		else if (whole)
			editor.send(SCI_GOTOPOS, startOf(newCaretLine) + oldCaretOffset);
		else
		{
			const auto newEnd = start + sorted.size();
			editor.send(SCI_SETSEL, forward ? start : newEnd, forward ? newEnd : start);
		}
	}
	catch (const std::bad_alloc &)
	{
		QMessageBox::critical(editor.window(), NppUiLanguage::message("SortLocaleExcept", "title"),
			NppUiLanguage::message("SortLocaleExcept", "message").replace("$STR_REPLACE$", NppUiLanguage::port("sorting.out-of-memory")));
	}
}
}
