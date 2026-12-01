#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <iterator>
#include <numeric>
#include <random>
#include <vector>

#include <QMessageBox>

#include "edit-commands.h"
#include "ui-language.h"

namespace NppLineSort
{
using Sort = intptr_t (*)(const char *const *lines, const size_t *lengths, size_t count, unsigned kind,
	bool descending, size_t fromColumn, size_t toColumn, size_t *order);

// Each of the first six Rust sort kinds has an ascending and descending menu item.
inline constexpr int commandIds[] = {
	IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_DESCENDING,
	IDM_EDIT_SORTLINES_LEXICO_CASE_INSENS_ASCENDING, IDM_EDIT_SORTLINES_LEXICO_CASE_INSENS_DESCENDING,
	IDM_EDIT_SORTLINES_INTEGER_ASCENDING, IDM_EDIT_SORTLINES_INTEGER_DESCENDING,
	IDM_EDIT_SORTLINES_DECIMALCOMMA_ASCENDING, IDM_EDIT_SORTLINES_DECIMALCOMMA_DESCENDING,
	IDM_EDIT_SORTLINES_DECIMALDOT_ASCENDING, IDM_EDIT_SORTLINES_DECIMALDOT_DESCENDING,
	IDM_EDIT_SORTLINES_LENGTH_ASCENDING, IDM_EDIT_SORTLINES_LENGTH_DESCENDING,
	IDM_EDIT_SORTLINES_REVERSE_ORDER, IDM_EDIT_SORTLINES_RANDOMLY
};

inline void sortRange(ScintillaEditBase &editor, NppEdit::Range range, Sort sort, unsigned kind, bool descending,
	size_t fromColumn, size_t toColumn)
{
	const auto start = editor.send(SCI_POSITIONFROMLINE, range.start);
	const auto end = editor.send(SCI_POSITIONFROMLINE, range.end) + editor.send(SCI_LINELENGTH, range.end);
	const auto original = NppEdit::textRange(editor, start, end);
	// Notepad++ splits on the document EOL. A different newline sequence
	// within the selected bytes travels with its record.
	const auto mode = editor.send(SCI_GETEOLMODE);
	const QByteArrayView separator = mode == SC_EOL_CRLF ? "\r\n" : mode == SC_EOL_CR ? "\r" : "\n";
	const QByteArrayView bytes(original);
	qsizetype boundary = 0;
	if (range.end < editor.send(SCI_GETLINECOUNT) - 1)
	{
		// Leave the boundary of a partial selection intact, even when that
		// boundary uses a different EOL from the rest of the document.
		boundary = bytes.endsWith(separator) ? separator.size() : end - editor.send(SCI_GETLINEENDPOSITION, range.end);
	}
	const auto body = bytes.first(bytes.size() - boundary);
	std::vector<const char *> lines;
	std::vector<size_t> lengths;
	const auto expected = static_cast<size_t>(range.end - range.start + 1);
	lines.reserve(expected);
	lengths.reserve(expected);
	qsizetype offset = 0;
	for (;;)
	{
		const auto next = body.indexOf(separator, offset);
		lines.push_back(original.constData() + offset);
		lengths.push_back(static_cast<size_t>((next < 0 ? body.size() : next) - offset));
		if (next < 0)
			break;
		offset = next + separator.size();
	}
	const auto count = lines.size();
	std::vector<size_t> order(count);
	if (kind == 7)
	{
		std::iota(order.begin(), order.end(), size_t{0});
		std::default_random_engine engine(static_cast<unsigned>(std::time(nullptr)));
		std::shuffle(order.begin(), order.end(), engine);
	}
	else
	{
		const auto error = sort(lines.data(), lengths.data(), count, kind, descending, fromColumn, toColumn, order.data());
		if (error != -1)
		{
			QMessageBox::information(editor.window(), NppUiLanguage::message("SortingError", "title"),
				NppUiLanguage::message("SortingError", "message").replace("$INT_REPLACE$", QString::number(range.start + error + 1)));
			return;
		}
	}

	QByteArray result;
	result.reserve(original.size());
	for (size_t i = 0; i < count; ++i)
	{
		const auto source = order[i];
		if (source >= count)
			return;
		result.append(lines[source], lengths[source]);
		if (i + 1 < count)
			result.append(separator.data(), separator.size());
	}
	result.append(original.constData() + body.size(), boundary);
	if (result != original)
	{
		editor.send(SCI_BEGINUNDOACTION);
		editor.send(SCI_SETTARGETRANGE, start, end);
		editor.sends(SCI_REPLACETARGET, result.size(), result.constData());
		editor.send(SCI_ENDUNDOACTION);
	}
}

inline void execute(ScintillaEditBase &editor, int id, Sort sort)
{
	const auto *command = std::find(std::begin(commandIds), std::end(commandIds), id);
	if (!sort || command == std::end(commandIds) || editor.send(SCI_GETREADONLY))
		return;
	const auto index = static_cast<unsigned>(command - commandIds);
	const unsigned kind = index < 12 ? index / 2 : (id == IDM_EDIT_SORTLINES_REVERSE_ORDER ? 6 : 7);
	const bool descending = index < 12 && index % 2 != 0;
	NppEdit::Range range{0, editor.send(SCI_GETLINECOUNT) - 1};
	size_t fromColumn = 0, toColumn = 0;
	bool selectLines = false;
	if (editor.send(SCI_GETSELECTIONS) > 1)
	{
		if (!editor.send(SCI_SELECTIONISRECTANGLE) && editor.send(SCI_GETSELECTIONMODE) != SC_SEL_THIN)
			return;
		const auto anchor = editor.send(SCI_GETRECTANGULARSELECTIONANCHOR);
		const auto caret = editor.send(SCI_GETRECTANGULARSELECTIONCARET);
		const auto anchorLine = editor.send(SCI_LINEFROMPOSITION, anchor);
		const auto caretLine = editor.send(SCI_LINEFROMPOSITION, caret);
		range = {std::min(anchorLine, caretLine), std::max(anchorLine, caretLine)};
		// Notepad++ passes byte offsets plus virtual space, including for a zero-width rectangle.
		const auto anchorColumn = anchor - editor.send(SCI_POSITIONFROMLINE, anchorLine) + editor.send(SCI_GETRECTANGULARSELECTIONANCHORVIRTUALSPACE);
		const auto caretColumn = caret - editor.send(SCI_POSITIONFROMLINE, caretLine) + editor.send(SCI_GETRECTANGULARSELECTIONCARETVIRTUALSPACE);
		fromColumn = static_cast<size_t>(std::min(anchorColumn, caretColumn));
		toColumn = static_cast<size_t>(std::max(anchorColumn, caretColumn));
	}
	else if (editor.send(SCI_GETSELECTIONSTART) != editor.send(SCI_GETSELECTIONEND))
	{
		range = NppEdit::selectedLines(editor);
		selectLines = true;
	}
	if (range.start >= range.end)
		return;
	sortRange(editor, range, sort, kind, descending, fromColumn, toColumn);
	if (selectLines)
	{
		editor.send(SCI_SETSELECTIONSTART, editor.send(SCI_POSITIONFROMLINE, range.start));
		editor.send(SCI_SETSELECTIONEND, editor.send(SCI_GETLINEENDPOSITION, range.end));
	}
}
}
