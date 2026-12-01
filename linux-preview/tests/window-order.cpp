#include "../window-order.h"

#include <QStringList>
#include <cstdio>

namespace {
using NppWindowOrder::Entry;

Entry entry(QString name, QString path = {}, QString type = {})
{
	Entry item;
	item.name = name;
	item.path = path;
	item.type = type;
	return item;
}

void expect(QList<Entry> items, int column, bool descending, const QStringList &expected)
{
	NppWindowOrder::sort(items, column, descending);
	QStringList actual;
	for (const auto &item : items)
		actual << item.name;
	if (actual != expected)
		qFatal("Column %d (%s) returned [%s], expected [%s]", column, descending ? "descending" : "ascending",
			qPrintable(actual.join(", ")), qPrintable(expected.join(", ")));
}

void mixedDigits()
{
	expect({entry("A23"), entry("A٠٩"), entry("A２"), entry("A०२"), entry("A𑁦")}, 0, false,
		{"A०२", "A２", "A٠٩", "A23", "A𑁦"});
	const QList<Entry> cycle{entry("1b"), entry("a"), entry("١a")};
	expect(cycle, 0, false, {"١a", "1b", "a"});
	expect(cycle, 0, true, {"١a", "a", "1b"});

	// Measured in Notepad++ 8.9.9.1. This spans two 32-element blocks and a partial block.
	constexpr int expected[2][65] = {
		{31, 55, 14, 38, 62, 21, 45, 4, 28, 52, 11, 35, 59, 18, 42, 1,
		 25, 49, 8, 32, 56, 15, 39, 63, 22, 46, 5, 29, 53, 12, 36, 60,
		 19, 43, 2, 26, 50, 9, 33, 57, 16, 40, 64, 23, 47, 6, 30, 54,
		 13, 37, 61, 20, 44, 3, 27, 51, 10, 34, 58, 17, 41, 0, 24, 48, 7},
		{38, 31, 45, 59, 52, 25, 39, 18, 53, 32, 46, 19, 60, 33, 47, 26,
		 61, 40, 54, 27, 41, 20, 58, 34, 10, 7, 51, 48, 24, 3, 0, 44,
		 17, 64, 37, 16, 13, 57, 36, 30, 9, 6, 56, 50, 23, 8, 5, 2,
		 43, 22, 63, 42, 15, 12, 62, 35, 29, 14, 11, 55, 49, 28, 4, 1, 21}
	};
	auto name = [&](int id) { return cycle.at(id % 3).name + QString::number(id) + ".txt"; };
	QList<Entry> input;
	for (int i = 0; i < 65; ++i)
		input << entry(name((i * 17 + 7) % 65));
	for (int descending : {0, 1})
	{
		QStringList result;
		for (const int id : expected[descending])
			result << name(id);
		expect(input, 0, descending, result);
	}
}
}

int main()
{
	const QList<Entry> numbers{entry("x2"), entry("X010"), entry("x002"), entry("x10"), entry("X02")};
	expect(numbers, 0, false, {"x002", "X02", "x2", "X010", "x10"});
	expect(numbers, 0, true, {"x10", "X010", "x2", "X02", "x002"});
	expect(numbers, -1, true, {"x2", "X010", "x002", "x10", "X02"});
	expect({entry("-10"), entry("-2")}, 0, false, {"-2", "-10"});
	expect({entry("n9999999999"), entry("n2147483647"), entry("n2147483646"), entry("n10000000000")}, 0, false,
		{"n2147483646", "n10000000000", "n9999999999", "n2147483647"});
	expect({entry("ä"), entry("Z"), entry("Ä"), entry("z"), entry("\uE000"), entry("🌍")}, 0, false,
		{"Z", "z", "Ä", "ä", "🌍", "\uE000"});

	auto same = entry("file2", "/a/file2", "normal");
	same.dirty = same.readOnly = true;
	expect({entry("FILE2", "/z/FILE2"), same}, 0, false, {"file2", "FILE2"});
	expect({entry("draft10"), entry("zz", "/a/zz"), entry("draft2")}, 1, false, {"zz", "draft2", "draft10"});
	auto first = entry("b", "/x10/b", "cpp"), second = entry("a", "/x2/a", "cpp"), third = entry("c", "/x1/c", "rust");
	expect({first, second, third}, 2, false, {"a", "b", "c"});
	expect({first, second, third}, 2, true, {"c", "b", "a"});
	first.size = second.size = qint64{1} << 34;
	third.size = 1;
	expect({first, second, third}, 3, false, {"c", "a", "b"});

	first.modified = second.modified = QDateTime::fromMSecsSinceEpoch(1700000000123);
	second.subMillisecondTicks = 1;
	expect({third, second, first}, 4, false, {"c", "b", "a"});
	expect({third, second, first}, 4, true, {"a", "b", "c"});
	second.subMillisecondTicks = 0;
	expect({third, second, first}, 4, false, {"c", "a", "b"});
	third.modified = first.modified.addMSecs(1);
	expect({first, second, third}, 4, true, {"c", "b", "a"});
	mixedDigits();
	std::puts("PASS Windows list sorting in five columns, numeric ties, UTF-16, stable fallback and FILETIME precision");
}
