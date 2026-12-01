#pragma once

// Based on PowerEditor/src/WinControls/WindowsDlg/WindowsDlg.cpp.
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <limits>
#include <utility>

#include <QDateTime>
#include <QList>
#include <QStringView>

class QWidget;

namespace NppWindowOrder
{
struct Entry
{
	QWidget *page = nullptr;
	QString name, path, type;
	qint64 size = 0;
	QDateTime modified;
	bool dirty = false, readOnly = false;
	int subMillisecondTicks = 0;
};

namespace Detail
{
inline qint32 number(QStringView &text)
{
	// wcstol on Windows saturates at LONG_MAX, including on 64-bit Windows.
	constexpr auto maximum = std::numeric_limits<qint32>::max();
	qint64 value = 0;
	while (!text.isEmpty() && text.front().isDigit())
	{
		value = std::min<qint64>(maximum, value * 10 + text.front().digitValue());
		text = text.sliced(1);
	}
	return static_cast<qint32>(value);
}

inline int asciiLower(char16_t c)
{
	return c >= u'A' && c <= u'Z' ? c + (u'a' - u'A') : c;
}

inline int compare(QStringView left, QStringView right)
{
	for (;;)
	{
		const auto a = left.isEmpty() ? u'\0' : left.front().unicode();
		const auto b = right.isEmpty() ? u'\0' : right.front().unicode();
		if (!a || !b)
			return a - b;
		if (left.front().isDigit() && right.front().isDigit())
		{
			const auto leftStart = left.size(), rightStart = right.size();
			const auto x = number(left), y = number(right);
			if (x != y)
				return x < y ? -1 : 1;
			const auto leftRun = leftStart - left.size(), rightRun = rightStart - right.size();
			if (leftRun != rightRun)
				return leftRun > rightRun ? -1 : 1;
		}
		else
		{
			if (const int difference = asciiLower(a) - asciiLower(b))
				return difference;
			left = left.sliced(1);
			right = right.sliced(1);
		}
	}
}

inline bool less(const Entry &left, const Entry &right, int column)
{
	if (column == 0 || column == 2)
	{
		const int order = column == 0 ? compare(left.name, right.name) : compare(left.type, right.type);
		if (order)
			return order < 0;
	}
	else if (column == 3 && left.size != right.size)
		return left.size < right.size;
	else if (column == 4)
	{
		if (left.modified != right.modified)
			return left.modified < right.modified;
		if (left.modified.isValid() && left.subMillisecondTicks != right.subMillisecondTicks)
			return left.subMillisecondTicks < right.subMillisecondTicks;
	}
	return compare(left.path.isEmpty() ? left.name : left.path, right.path.isEmpty() ? right.name : right.path) < 0;
}

// Windows sorts up to 32 items by insertion. Its first comparison matters:
// "1b" < "a" < "١a" < "1b" because only two digits are compared numerically.
constexpr qsizetype blockSize = 32;

template<class Before>
inline void insertion(QList<Entry> &rows, qsizetype first, qsizetype last, Before before)
{
	for (auto i = first + 1; i < last; ++i)
	{
		auto pos = first;
		if (!before(rows.at(i), rows.at(first)))
		{
			pos = i;
			while (pos > first && before(rows.at(i), rows.at(pos - 1)))
				--pos;
		}
		if (pos != i)
			std::rotate(rows.begin() + pos, rows.begin() + i, rows.begin() + i + 1);
	}
}

template<class Before>
inline void merge(QList<Entry> &rows, QList<Entry> &buffer, qsizetype first, qsizetype mid, qsizetype last,
	bool finalMerge, Before before)
{
	if (finalMerge)
	{
		while (first < mid && !before(rows.at(mid), rows.at(first)))
			++first;
		if (first == mid)
			return;
		while (last > mid + 1 && !before(rows.at(last - 1), rows.at(mid - 1)))
			--last;
	}
	auto left = first, leftEnd = mid, right = mid, rightEnd = last, out = first, outEnd = last;
	const bool backwards = finalMerge && mid - first > last - mid;
	if (finalMerge)
	{
		// The Windows merge fixes these two endpoints and works from the shorter half.
		buffer[out++] = std::move(rows[right++]);
		buffer[--outEnd] = std::move(rows[--leftEnd]);
	}
	if (backwards)
		while (out < outEnd)
		{
			const bool takeLeft = right == rightEnd || (left < leftEnd && before(rows.at(rightEnd - 1), rows.at(leftEnd - 1)));
			buffer[--outEnd] = std::move(rows[takeLeft ? --leftEnd : --rightEnd]);
		}
	else
		while (out < outEnd)
		{
			const bool takeRight = left == leftEnd || (right < rightEnd && before(rows.at(right), rows.at(left)));
			buffer[out++] = std::move(rows[takeRight ? right++ : left++]);
		}
	std::move(buffer.begin() + first, buffer.begin() + last, rows.begin() + first);
}
}

inline void sort(QList<Entry> &entries, int column, bool descending)
{
	const auto count = entries.size();
	if (column < 0 || column > 4 || count < 2)
		return;
	const auto before = [=](const Entry &left, const Entry &right) {
		return descending ? Detail::less(right, left, column) : Detail::less(left, right, column);
	};
	if (count <= Detail::blockSize)
	{
		Detail::insertion(entries, 0, count, before);
		return;
	}

	// Reproduce the Windows comparison order with bounded runs. std::stable_sort
	// requires a strict weak ordering, which the numeric comparison cannot provide.
	QList<Entry> buffer(count);
	const auto mid = count - count / 2;
	auto sortHalf = [&](qsizetype first, qsizetype last) {
		for (auto pos = first; pos < last; pos += Detail::blockSize)
			Detail::insertion(entries, pos, std::min(pos + Detail::blockSize, last), before);
		for (auto width = Detail::blockSize; width < last - first; width *= 2)
			for (auto pos = first; pos + width < last; pos += 2 * width)
				Detail::merge(entries, buffer, pos, pos + width, std::min(pos + 2 * width, last), false, before);
	};
	sortHalf(0, mid);
	sortHalf(mid, count);
	Detail::merge(entries, buffer, 0, mid, count, true, before);
}
}
