#pragma once

// Based on PowerEditor/src/ScintillaComponent/columnEditor.cpp and ScintillaEditView.cpp
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <vector>

#include <QByteArray>
#include <QString>

#include "edit-commands.h"

namespace NppColumn
{
enum class Leading { None, Zero, Space };

struct Values
{
	bool numeric = false;
	QString text;
	int initial = 0, increment = 0, repeat = 1, base = 10;
	bool uppercase = true;
	Leading leading = Leading::None;
};

namespace Detail
{
class Insertions
{
public:
	Insertions(const Values &values, sptr_t count) : _values(values), _text(values.text.toUtf8())
	{
		if (values.numeric)
			_width = std::max(digits(0).size(), digits(count - 1).size());
	}

	QByteArray at(sptr_t row) const
	{
		if (!_values.numeric)
			return _text;
		auto text = digits(row);
		if (_values.base == 16 && _values.uppercase)
			text = text.toUpper();
		if (_values.leading == Leading::None)
			return text.leftJustified(_width, ' '); // Notepad++ pads the right-hand side.
		return text.rightJustified(_width, _values.leading == Leading::Zero ? '0' : ' ');
	}

private:
	const Values &_values;
	QByteArray _text;
	qsizetype _width = 0;

	QByteArray digits(sptr_t row) const
	{
		const auto step = static_cast<qulonglong>(row) / std::max(1, _values.repeat);
		const auto number = static_cast<qulonglong>(_values.initial)
			+ step * static_cast<qulonglong>(_values.increment);
		return QByteArray::number(number, _values.base);
	}
};

inline void replace(ScintillaEditBase &editor, sptr_t start, sptr_t end, const QByteArray &bytes)
{
	editor.send(SCI_SETTARGETRANGE, start, end);
	editor.sends(SCI_REPLACETARGET, bytes.size(), bytes.constData());
}

inline void insertDown(ScintillaEditBase &editor, sptr_t first, sptr_t count, sptr_t column, const Insertions &cells)
{
	// Work upwards so each line number still refers to the original document.
	for (sptr_t row = count; row-- > 0;)
	{
		const auto line = first + row;
		const auto start = editor.send(SCI_POSITIONFROMLINE, line);
		const auto end = editor.send(SCI_GETLINEENDPOSITION, line);
		const auto endColumn = editor.send(SCI_GETCOLUMN, end);
		auto body = NppEdit::textRange(editor, start, end);
		if (endColumn < column)
			body.append(column - endColumn, ' ').append(cells.at(row));
		else
			body.insert(editor.send(SCI_FINDCOLUMN, line, column) - start, cells.at(row));
		replace(editor, start, end, body);
	}
}

struct Range
{
	sptr_t index, start, end, virtualAnchor, virtualCaret;
	bool forward;

	sptr_t virtualStart() const
	{
		return start == end ? std::min(virtualAnchor, virtualCaret) : (forward ? virtualAnchor : virtualCaret);
	}

	sptr_t virtualEnd() const
	{
		return start == end ? std::max(virtualAnchor, virtualCaret) : (forward ? virtualCaret : virtualAnchor);
	}
};

inline void replaceSelections(ScintillaEditBase &editor, sptr_t count, bool rectangle, bool numeric, const Insertions &cells)
{
	std::vector<Range> ranges;
	ranges.reserve(count);
	for (sptr_t i = 0; i < count; ++i)
	{
		const auto anchor = editor.send(SCI_GETSELECTIONNANCHOR, i);
		const auto caret = editor.send(SCI_GETSELECTIONNCARET, i);
		const auto av = editor.send(SCI_GETSELECTIONNANCHORVIRTUALSPACE, i);
		const auto cv = editor.send(SCI_GETSELECTIONNCARETVIRTUALSPACE, i);
		const bool forward = anchor == caret && rectangle ? av < cv : anchor <= caret;
		ranges.push_back({i, std::min(anchor, caret), std::max(anchor, caret), av, cv, forward});
	}
	std::stable_sort(ranges.begin(), ranges.end(), [](const Range &a, const Range &b) {
		return a.start == b.start ? a.virtualStart() < b.virtualStart() : a.start < b.start;
	});

	sptr_t offset = 0, lastEnd = -1, lastVirtual = 0;
	for (sptr_t row = 0; row < count; ++row)
	{
		auto &range = ranges[row];
		const auto cell = cells.at(row);
		const auto consumed = range.start == lastEnd ? lastVirtual : 0;
		const auto gap = std::max<sptr_t>(0, range.virtualStart() - consumed);
		const auto left = range.start + offset;
		const auto right = range.end + offset;
		const auto virtualEnd = range.virtualEnd();
		sptr_t selectedExtra = 0;
		if (range.virtualAnchor && range.virtualCaret)
		{
			// SCI_INSERTTEXT also collapses the selections into a single stream caret.
			// Realize both virtual edges on the same line, ordered in either direction.
			const auto spaces = range.start == range.end ? std::max<sptr_t>(0, virtualEnd - consumed) : gap;
			editor.sends(SCI_INSERTTEXT, left, QByteArray(spaces, ' ').constData());
			replace(editor, left + gap, right + spaces, cell);
			selectedExtra = spaces - gap;
		}
		else
			replace(editor, left, right, gap ? QByteArray(gap, ' ') + cell : cell);
		offset += gap + cell.size() - (right - left);
		lastEnd = range.end;
		lastVirtual = virtualEnd;
		if (range.virtualAnchor && (!numeric || range.virtualCaret))
			range.virtualAnchor = range.virtualCaret = 0;
		range.start = left + gap;
		range.end = range.start + cell.size() + selectedExtra;
	}
	// setMultiSelections uses ordered bounds and collapses reversed ranges at
	// the new start. Virtual extents can reach beyond the inserted text.
	const auto length = editor.send(SCI_GETLENGTH);
	const auto remaining = editor.send(SCI_GETSELECTIONS);
	for (const auto &range : ranges)
	{
		if (range.index >= remaining)
			continue;
		const auto end = range.end >= length ? length : editor.send(SCI_POSITIONBEFORE, range.end + 1);
		editor.send(SCI_SETSELECTIONNSTART, range.index, range.forward ? range.start : end);
		editor.send(SCI_SETSELECTIONNEND, range.index, range.forward ? end : range.start);
		if (range.virtualAnchor)
			editor.send(SCI_SETSELECTIONNANCHORVIRTUALSPACE, range.index, range.virtualAnchor);
		if (range.virtualCaret)
			editor.send(SCI_SETSELECTIONNCARETVIRTUALSPACE, range.index, range.virtualCaret);
	}
}
}

inline void apply(ScintillaEditBase &editor, const Values &values)
{
	if (editor.send(SCI_GETREADONLY) || (!values.numeric && values.text.isEmpty()))
		return;
	if (values.numeric && (values.repeat < 0 || values.initial == -1 || values.increment == -1
		|| (values.base != 2 && values.base != 8 && values.base != 10 && values.base != 16)))
		return;
	const auto selections = editor.send(SCI_GETSELECTIONS);
	const bool rectangle = editor.send(SCI_SELECTIONISRECTANGLE);
	if (rectangle && selections == 1)
		return; // getColumnModeSelectInfo requires at least two ranges.
	const auto caret = editor.send(SCI_GETCURRENTPOS);
	const auto firstLine = editor.send(SCI_LINEFROMPOSITION, caret);
	const auto count = selections > 1 ? selections : editor.send(SCI_GETLINECOUNT) - firstLine;
	const Detail::Insertions cells(values, count);
	editor.send(SCI_BEGINUNDOACTION);
	if (selections > 1)
		Detail::replaceSelections(editor, selections, rectangle, values.numeric, cells);
	else
		Detail::insertDown(editor, firstLine, count, editor.send(SCI_GETCOLUMN, caret), cells);
	editor.send(SCI_ENDUNDOACTION);
}
}
