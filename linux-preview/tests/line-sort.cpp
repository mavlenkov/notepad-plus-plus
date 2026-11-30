#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QLocale>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Line sorting: %s", message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Missing menu command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	if (!item.isEnabled())
		qFatal("Disabled command %d (%s)", id, qPrintable(item.text()));
	item.trigger();
	QCoreApplication::processEvents();
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void reset(ScintillaEditBase &page, const QByteArray &bytes, int eol = SC_EOL_LF)
{
	page.send(SCI_SETSELECTIONMODE, SC_SEL_STREAM);
	page.send(SCI_CANCEL);
	page.send(SCI_CLEARALL);
	page.send(SCI_SETEOLMODE, eol);
	page.sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
	page.send(SCI_SETSEL, 0, 0);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
	check(contents(page) == bytes, "exact fixture bytes in Scintilla");
}

void expectText(ScintillaEditBase &page, const QByteArray &expected, int id)
{
	const auto bytes = contents(page);
	if (bytes != expected)
		qFatal("Command %d produced %s, expected %s (UTF-8 bytes in hex)",
			id, bytes.toHex(' ').constData(), expected.toHex(' ').constData());
}

void undoOnce(ScintillaEditBase &page, const QByteArray &original)
{
	check(page.send(SCI_GETMODIFY) && page.send(SCI_CANUNDO), "a change created an undo action");
	page.send(SCI_UNDO);
	check(contents(page) == original && !page.send(SCI_GETMODIFY) && !page.send(SCI_CANUNDO),
		"one Undo restored exact input bytes and the save point");
}

void sorted(QMainWindow &window, ScintillaEditBase &page, int id, const QByteArray &expected)
{
	const auto original = contents(page);
	command(window, id);
	expectText(page, expected, id);
	if (original != expected)
		undoOnce(page, original);
	else
		check(!page.send(SCI_CANUNDO) && !page.send(SCI_GETMODIFY), "unchanged order leaves a clean document");
}

void pairs(QMainWindow &window, ScintillaEditBase &page)
{
	struct Case { int up, down; QByteArray input, ascending, descending; };
	const Case cases[]{
		{IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_DESCENDING,
			"b\nZ\na", "Z\na\nb", "b\na\nZ"},
		{IDM_EDIT_SORTLINES_LEXICO_CASE_INSENS_ASCENDING, IDM_EDIT_SORTLINES_LEXICO_CASE_INSENS_DESCENDING,
			"b\nZ\na", "a\nb\nZ", "Z\nb\na"},
		{IDM_EDIT_SORTLINES_INTEGER_ASCENDING, IDM_EDIT_SORTLINES_INTEGER_DESCENDING,
			"x2\nx-11\nx10\nx002\nx-2\nx123456789012345678901234567890\nx22",
			"x-11\nx-2\nx002\nx2\nx10\nx22\nx123456789012345678901234567890",
			"x123456789012345678901234567890\nx22\nx10\nx2\nx002\nx-2\nx-11"},
		{IDM_EDIT_SORTLINES_DECIMALCOMMA_ASCENDING, IDM_EDIT_SORTLINES_DECIMALCOMMA_DESCENDING,
			"2,50 kg\nword\n1,20 A\n-3,5\n1,2 B",
			"word\n-3,5\n1,20 A\n1,2 B\n2,50 kg", "2,50 kg\n1,20 A\n1,2 B\n-3,5\nword"},
		{IDM_EDIT_SORTLINES_DECIMALDOT_ASCENDING, IDM_EDIT_SORTLINES_DECIMALDOT_DESCENDING,
			"2.5 kg\n+4\n-2.3\n1.20 A\n1.2.7", "+4\n-2.3\n1.20 A\n1.2.7\n2.5 kg",
			"2.5 kg\n1.20 A\n1.2.7\n-2.3\n+4"},
		// These four lines have UTF-16 lengths 3, 2, 1 and 4.
		{IDM_EDIT_SORTLINES_LENGTH_ASCENDING, IDM_EDIT_SORTLINES_LENGTH_DESCENDING,
			"xxx\n🌍\nЖ\nx🌍x", "Ж\n🌍\nxxx\nx🌍x", "x🌍x\nxxx\n🌍\nЖ"}
	};
	for (const auto &item : cases)
	{
		reset(page, item.input);
		sorted(window, page, item.up, item.ascending);
		reset(page, item.input);
		sorted(window, page, item.down, item.descending);
	}
	reset(page, u8"\uE000\n\U00010000");
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, u8"\U00010000\n\uE000");
	reset(page, QByteArrayLiteral("b\0tail\na\0head"));
	sorted(window, page, IDM_EDIT_SORTLINES_REVERSE_ORDER, QByteArrayLiteral("a\0head\nb\0tail"));
	for (const auto &entry : {std::pair{SC_EOL_LF, QByteArray("\n")}, {SC_EOL_CRLF, QByteArray("\r\n")}, {SC_EOL_CR, QByteArray("\r")}})
	{
		const auto &eol = entry.second;
		reset(page, "b" + eol + "a" + eol, entry.first);
		sorted(window, page, IDM_EDIT_SORTLINES_REVERSE_ORDER, eol + "a" + eol + "b");
	}
	reset(page, "c\r\na\rb\nx");
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, "a\rb\nc\r\nx");
	reset(page, "z\r\nc\na\r\n", SC_EOL_CRLF);
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, "\r\nc\na\r\nz");
	reset(page, "z\r\na\nuntouched", SC_EOL_CRLF);
	page.send(SCI_SETSEL, 0, page.send(SCI_POSITIONFROMLINE, 2));
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, "a\r\nz\nuntouched");
	reset(page, "a\nb\nc");
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, "a\nb\nc");
}

void selections(QMainWindow &window, ScintillaEditBase &page)
{
	const QByteArray original("HEAD\nzeta\nalpha\nmiddle\nTAIL");
	reset(page, original);
	page.send(SCI_SETSEL, page.send(SCI_POSITIONFROMLINE, 4), page.send(SCI_POSITIONFROMLINE, 1) + 2);
	command(window, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING);
	expectText(page, "HEAD\nalpha\nmiddle\nzeta\nTAIL", IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING);
	check(page.send(SCI_GETSELECTIONSTART) == page.send(SCI_POSITIONFROMLINE, 1)
		&& page.send(SCI_GETSELECTIONEND) == page.send(SCI_GETLINEENDPOSITION, 3),
		"a stream selection expands to full sorted lines, excluding an endpoint at the next line's start");
	undoOnce(page, original);

	reset(page, original);
	page.send(SCI_SETSEL, 2, 4);
	sorted(window, page, IDM_EDIT_SORTLINES_REVERSE_ORDER, original);
	page.send(SCI_SETMULTIPLESELECTION, 1);
	page.send(SCI_ADDSELECTION, 15, 11);
	check(page.send(SCI_GETSELECTIONS) == 2, "two disjoint selected ranges");
	sorted(window, page, IDM_EDIT_SORTLINES_REVERSE_ORDER, original);
}

void rectangle(ScintillaEditBase &page, int mode, int anchorLine, int caretLine, int firstColumn, int lastColumn,
	int firstVirtual = 0, int lastVirtual = 0)
{
	page.send(SCI_SETVIRTUALSPACEOPTIONS, SCVS_RECTANGULARSELECTION);
	page.send(SCI_SETSELECTIONMODE, mode);
	page.send(SCI_SETRECTANGULARSELECTIONANCHOR, page.send(SCI_POSITIONFROMLINE, anchorLine) + firstColumn);
	page.send(SCI_SETRECTANGULARSELECTIONCARET, page.send(SCI_POSITIONFROMLINE, caretLine) + lastColumn);
	page.send(SCI_SETRECTANGULARSELECTIONANCHORVIRTUALSPACE, firstVirtual);
	page.send(SCI_SETRECTANGULARSELECTIONCARETVIRTUALSPACE, lastVirtual);
	if (mode == SC_SEL_THIN)
		page.send(SCI_SETSELECTIONMODE, SC_SEL_THIN); // Each rectangular endpoint setter selects SC_SEL_RECTANGLE.
	check(page.send(SCI_GETSELECTIONS) == std::abs(caretLine - anchorLine) + 1 && page.send(SCI_GETSELECTIONMODE) == mode
		&& page.send(SCI_GETRECTANGULARSELECTIONANCHORVIRTUALSPACE) == firstVirtual
		&& page.send(SCI_GETRECTANGULARSELECTIONCARETVIRTUALSPACE) == lastVirtual, "rectangular fixture endpoints");
}

void columns(QMainWindow &window, ScintillaEditBase &page)
{
	reset(page, "before\nc3X\nb1Z\na2Y\nafter");
	rectangle(page, SC_SEL_RECTANGLE, 1, 3, 1, 2);
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, "before\nb1Z\na2Y\nc3X\nafter");
	reset(page, "a2x\nz1c\nm1a");
	rectangle(page, SC_SEL_THIN, 0, 2, 1, 1);
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, "m1a\nz1c\na2x");
	reset(page, "P\nBz1\nAa4\nQ");
	rectangle(page, SC_SEL_RECTANGLE, 0, 3, 1, 1, 1, 2);
	sorted(window, page, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING, "P\nQ\nBz1\nAa4");
}

void warning(QMainWindow &window, int id, const QString &title, const QString &message)
{
	bool shown = false;
	QTimer timer;
	timer.setSingleShot(true);
	QObject::connect(&timer, &QTimer::timeout, [&] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		check(dialog && dialog->windowTitle() == title && dialog->text() == message, "localized sorting warning and line number");
		shown = true;
		dialog->accept();
	});
	timer.start(0);
	command(window, id);
	check(shown, "sorting reported the invalid input");
}

void decimalErrors(QMainWindow &window, ScintillaEditBase &page)
{
	for (const auto &entry : {std::pair{IDM_EDIT_SORTLINES_DECIMALDOT_DESCENDING, QByteArray("-")},
		{IDM_EDIT_SORTLINES_DECIMALCOMMA_ASCENDING, QByteArray(450, '9')}})
	{
		const auto before = "outside\n3\n" + entry.second + "\n1\nend";
		reset(page, before);
		page.send(SCI_SETSEL, page.send(SCI_POSITIONFROMLINE, 1), page.send(SCI_POSITIONFROMLINE, 4));
		warning(window, entry.first, QStringLiteral("Ошибка сортировки"),
			QStringLiteral("Невозможно выполнить числовую сортировку из-за строки 3."));
		check(contents(page) == before && !page.send(SCI_GETMODIFY) && !page.send(SCI_CANUNDO), "invalid numeric sort leaves the original intact");
	}
}

void localeOrder(QMainWindow &window, ScintillaEditBase &page)
{
	const QLocale previous;
	const QByteArray umlaut("z\nä\na");
	QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
	reset(page, umlaut);
	sorted(window, page, IDM_EDIT_SORTLINES_LOCALE_ASCENDING, "a\nä\nz");
	QLocale::setDefault(QLocale(QLocale::Swedish, QLocale::Sweden));
	reset(page, umlaut);
	sorted(window, page, IDM_EDIT_SORTLINES_LOCALE_ASCENDING, "a\nz\nä");
	QLocale::setDefault(previous);
	const QByteArray before("FiLe2\nfile10\nfile1\nfiLE2\n");
	reset(page, before);
	page.send(SCI_GOTOPOS, page.send(SCI_POSITIONFROMLINE, 1) + 2);
	command(window, IDM_EDIT_SORTLINES_LOCALE_ASCENDING);
	expectText(page, "file1\nFiLe2\nfiLE2\nfile10\n", IDM_EDIT_SORTLINES_LOCALE_ASCENDING);
	check(page.send(SCI_GETCURRENTPOS) == page.send(SCI_POSITIONFROMLINE, 3) + 2,
		"locale sort follows the original line and byte column of the caret");
	undoOnce(page, before);
	reset(page, before);
	sorted(window, page, IDM_EDIT_SORTLINES_LOCALE_DESCENDING, "file10\nFiLe2\nfiLE2\nfile1\n");
	reset(page, "c\r\na\rb\n");
	sorted(window, page, IDM_EDIT_SORTLINES_LOCALE_ASCENDING, "a\rb\nc\r\n");
	reset(page, "xb\nza\nyc\ntail");
	rectangle(page, SC_SEL_RECTANGLE, 0, 2, 1, 2);
	sorted(window, page, IDM_EDIT_SORTLINES_LOCALE_ASCENDING, "za\nxb\nyc\ntail");
	const QByteArray reversed("outside\nxb\nza\nyc\nafter");
	reset(page, reversed);
	rectangle(page, SC_SEL_RECTANGLE, 3, 1, 2, 1);
	command(window, IDM_EDIT_SORTLINES_LOCALE_ASCENDING);
	expectText(page, "outside\nza\nxb\nyc\nafter", IDM_EDIT_SORTLINES_LOCALE_ASCENDING);
	check(page.send(SCI_GETRECTANGULARSELECTIONANCHOR) == page.send(SCI_POSITIONFROMLINE, 3) + 2
		&& page.send(SCI_GETRECTANGULARSELECTIONCARET) == page.send(SCI_POSITIONFROMLINE, 1) + 1
		&& page.send(SCI_GETSELECTIONS) == 3, "locale sort restores a bottom-to-top and right-to-left rectangle");
	undoOnce(page, reversed);
	reset(page, before);
	page.send(SCI_SETSEL, 1, 3);
	page.send(SCI_ADDSELECTION, 10, 8);
	warning(window, IDM_EDIT_SORTLINES_LOCALE_ASCENDING, QStringLiteral("Сортировка не выполнена"),
		QStringLiteral("Сортировка при мультивыборе не поддерживается."));
	check(contents(page) == before && !page.send(SCI_CANUNDO), "locale multi-selection warning leaves document untouched");
}

void randomOrder(QMainWindow &window, ScintillaEditBase &page)
{
	for (int count : {36, 52})
	{
		QList<QByteArray> rows;
		for (int i = 0; i < count; ++i)
			rows.append(QByteArray::number(i / 2));
		const auto before = rows.join('\n');
		reset(page, before);
		command(window, IDM_EDIT_SORTLINES_RANDOMLY);
		const auto after = contents(page);
		auto shuffled = after.split('\n');
		std::sort(rows.begin(), rows.end());
		std::sort(shuffled.begin(), shuffled.end());
		check(rows == shuffled, "shuffle retains every line and all duplicates");
		if (after != before)
		{
			undoOnce(page, before);
			return;
		}
	}
	qFatal("Both large shuffles left every line in its original position");
}

void cloneAndReadOnly(QMainWindow &window, ScintillaEditBase &page)
{
	const QByteArray before("third\nfirst\nsecond");
	reset(page, before);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	auto *peer = sub ? qobject_cast<ScintillaEditBase *>(sub->currentWidget()) : nullptr;
	check(peer && page.send(SCI_GETDOCPOINTER) == peer->send(SCI_GETDOCPOINTER), "a shared document in both views");
	command(window, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING);
	expectText(page, "first\nsecond\nthird", IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING);
	check(contents(*peer) == contents(page), "sorting is visible in both clones");
	command(window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
	command(window, IDM_EDIT_UNDO);
	check(contents(page) == before && contents(*peer) == before && !page.send(SCI_CANUNDO) && !page.send(SCI_GETMODIFY),
		"Undo from the other view reverts all sorted rows once");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	auto &sort = action(window, IDM_EDIT_SORTLINES_LEXICOGRAPHIC_ASCENDING);
	auto *menu = qobject_cast<QMenu *>(sort.parent());
	check(menu && page.send(SCI_GETREADONLY) && peer->send(SCI_GETREADONLY), "shared read-only mode");
	int sorts = 0;
	for (auto *item : menu->actions())
		if (item->text().startsWith(QStringLiteral("Сорт")) || item->data().toInt() == IDM_EDIT_SORTLINES_REVERSE_ORDER)
		{
			check(!item->isEnabled(), "sort menu entry disabled for a read-only clone");
			++sorts;
		}
	check(sorts == 16 && contents(page) == before, "all sixteen original sort menu entries are present");
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() == 2, "documents.sh opened both isolated test documents");
	tabs->setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "real document page");
	page->setFocus();
	pairs(*window, *page);
	selections(*window, *page);
	columns(*window, *page);
	decimalErrors(*window, *page);
	randomOrder(*window, *page);
	localeOrder(*window, *page);
	cloneAndReadOnly(*window, *page);
	std::puts("PASS 16 menu sorts, German and Swedish locale order, natural numbers and UTF-16, reversed rectangles and virtual columns, NUL and mixed EOL, warnings and shared undo");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
