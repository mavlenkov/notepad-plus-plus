#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QMainWindow>
#include <QMenu>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

// Expected results below are hand-derived from the upstream handlers doTrim, eol2ws and
// wsTabConvert in PowerEditor/src/Notepad_plus.cpp, not from the port implementation.
namespace {
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Blank operations: %s", message);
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

void reset(ScintillaEditBase &page, const QByteArray &bytes, int eol = SC_EOL_LF, int tabWidth = 4)
{
	page.send(SCI_SETSELECTIONMODE, SC_SEL_STREAM);
	page.send(SCI_CANCEL);
	page.send(SCI_CLEARALL);
	page.send(SCI_SETEOLMODE, eol);
	page.send(SCI_SETTABWIDTH, tabWidth);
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

void undoRedo(ScintillaEditBase &page, const QByteArray &original, const QByteArray &changed)
{
	check(page.send(SCI_GETMODIFY) && page.send(SCI_CANUNDO), "a change created an undo action");
	page.send(SCI_UNDO);
	check(contents(page) == original && !page.send(SCI_CANUNDO), "one Undo restored exact input bytes");
	check(page.send(SCI_CANREDO), "Redo available after Undo");
	page.send(SCI_REDO);
	check(contents(page) == changed, "one Redo restored exact output bytes");
	page.send(SCI_UNDO);
	check(contents(page) == original, "final Undo restored exact input bytes");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

// Run a command, verify exact bytes, verify single-step Undo/Redo round trip.
void converted(QMainWindow &window, ScintillaEditBase &page, int id, const QByteArray &expected)
{
	const auto original = contents(page);
	command(window, id);
	expectText(page, expected, id);
	if (original != expected)
		undoRedo(page, original, expected);
	else
		check(!page.send(SCI_CANUNDO) && !page.send(SCI_GETMODIFY), "no-op conversion leaves a clean document");
}

void trimming(QMainWindow &window, ScintillaEditBase &page)
{
	// Whole-document trimming: whitespace-only line, last line without EOL, mixed tabs/spaces.
	reset(page, "  abc  \n\tdef\t\n  ghi  jkl  \n\t \t\nlast  ");
	converted(window, page, IDM_EDIT_TRIMTRAILING, "  abc\n\tdef\n  ghi  jkl\n\nlast");
	reset(page, "  abc  \n\tdef\t\n  ghi  jkl  \n\t \t\nlast  ");
	converted(window, page, IDM_EDIT_TRIMLINEHEAD, "abc  \ndef\t\nghi  jkl  \n\nlast  ");
	reset(page, "  abc  \n\tdef\t\n  ghi  jkl  \n\t \t\nlast  ");
	converted(window, page, IDM_EDIT_TRIM_BOTH, "abc\ndef\nghi  jkl\n\nlast");

	// CRLF line endings are not part of the trimmed text.
	reset(page, "ab  \r\n  cd\r\nef  ", SC_EOL_CRLF);
	converted(window, page, IDM_EDIT_TRIM_BOTH, "ab\r\ncd\r\nef");

	// Auto-expansion of a partially selected line range.
	reset(page, "aa\n  bb  \n  cc  \ndd");
	page.send(SCI_SETSEL, 5, 12); // inside line 1 to inside line 2
	converted(window, page, IDM_EDIT_TRIMTRAILING, "aa\n  bb\n  cc\ndd");

	// A selection ending exactly at a line start excludes that line.
	reset(page, "aa\n  bb  \n  cc  \ndd");
	page.send(SCI_SETSEL, 5, 10); // inside line 1 to the start of line 2
	converted(window, page, IDM_EDIT_TRIMTRAILING, "aa\n  bb\n  cc  \ndd");

	// Nothing to trim inside the selection: the original anchor/caret are restored.
	reset(page, "aa bb cc\ndd");
	page.send(SCI_SETSEL, 2, 7);
	command(window, IDM_EDIT_TRIM_BOTH);
	expectText(page, "aa bb cc\ndd", IDM_EDIT_TRIM_BOTH);
	check(page.send(SCI_GETSELECTIONSTART) == 2 && page.send(SCI_GETSELECTIONEND) == 7,
		"unchanged trim restores the original selection");
	check(!page.send(SCI_CANUNDO), "no-op selection trim created undo entries");

	// A rectangular selection is left untouched, per the upstream guard.
	reset(page, "ab  \ncd  ");
	page.send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE);
	page.send(SCI_SETRECTANGULARSELECTIONANCHOR, 0);
	page.send(SCI_SETRECTANGULARSELECTIONCARET, 6);
	command(window, IDM_EDIT_TRIMTRAILING);
	expectText(page, "ab  \ncd  ", IDM_EDIT_TRIMTRAILING);
	check(!page.send(SCI_CANUNDO), "rectangular trim must be a no-op");
}

void eolJoin(QMainWindow &window, ScintillaEditBase &page)
{
	// Scintilla LinesJoin inserts a separating space unless the line already ends in one;
	// the empty line contributes no extra space because the previously inserted space precedes it.
	reset(page, "ab\ncd \nef\n\ngh");
	converted(window, page, IDM_EDIT_EOL2WS, "ab cd ef gh");

	reset(page, "a\r\nb\rc\nd", SC_EOL_CRLF);
	converted(window, page, IDM_EDIT_EOL2WS, "a b c d");

	// Inside a selection the join stops at the selection end.
	reset(page, "ab\ncd\nef");
	page.send(SCI_SETSEL, 0, 5); // covers the first line ending only
	converted(window, page, IDM_EDIT_EOL2WS, "ab cd\nef");

	// Trim both and EOL to space is one undo action for trim plus join.
	reset(page, "  ab  \n  cd  ");
	converted(window, page, IDM_EDIT_TRIMALL, "ab cd");
	reset(page, "  ab  \n  cd  ");
	command(window, IDM_EDIT_TRIMALL);
	expectText(page, "ab cd", IDM_EDIT_TRIMALL);
	check(page.send(SCI_CANUNDO), "trim-all undoable");
	page.send(SCI_UNDO);
	check(contents(page) == QByteArray("  ab  \n  cd  ") && !page.send(SCI_CANUNDO),
		"trim plus join undo in a single step");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

void tabsSpaces(QMainWindow &window, ScintillaEditBase &page)
{
	// TAB to Space, tab width 4: columns 0->4, 5->8, 10->12.
	reset(page, "\ta\tbb\tc");
	converted(window, page, IDM_EDIT_TAB2SW, "    a   bb  c");

	// A multibyte UTF-8 character counts as one column.
	reset(page, "\xce\xbb\tb");
	converted(window, page, IDM_EDIT_TAB2SW, "\xce\xbb   b");

	// The editor tab width is honored: width 8 aligns the first tab to column 8.
	reset(page, "\ta", SC_EOL_LF, 8);
	converted(window, page, IDM_EDIT_TAB2SW, "        a");
	reset(page, "\ta", SC_EOL_LF, 3);
	converted(window, page, IDM_EDIT_TAB2SW, "   a");

	// Space to TAB (All): three spaces spanning the tab stop become one tab after 'a'.
	reset(page, "a   b");
	converted(window, page, IDM_EDIT_SW2TAB_ALL, "a\tb");
	// Spaces are absorbed by a TAB on the right.
	reset(page, "a  \tb");
	converted(window, page, IDM_EDIT_SW2TAB_ALL, "a\tb");
	// A single space not reaching a tab stop is preserved.
	reset(page, "a b");
	converted(window, page, IDM_EDIT_SW2TAB_ALL, "a b");
	// Leading run of eight spaces at width 4 becomes two tabs.
	reset(page, "        x");
	converted(window, page, IDM_EDIT_SW2TAB_ALL, "\t\tx");

	// Space to TAB (Leading): only the indentation is converted.
	reset(page, "    a    b");
	converted(window, page, IDM_EDIT_SW2TAB_LEADING, "\ta    b");
	reset(page, "    abc");
	converted(window, page, IDM_EDIT_SW2TAB_LEADING, "\tabc");
	// Two spaces at width 4 never reach the first tab stop: nothing is converted.
	reset(page, "  a");
	converted(window, page, IDM_EDIT_SW2TAB_LEADING, "  a");

	// Round trip: the original upstream samples convert back to the exact initial bytes.
	reset(page, "\ta\tbb\tc");
	command(window, IDM_EDIT_TAB2SW);
	expectText(page, "    a   bb  c", IDM_EDIT_TAB2SW);
	page.send(SCI_EMPTYUNDOBUFFER);
	// Width-4 alignment of "    a   bb  c": columns 0-3,5-7,10-11 are spaces reaching tab stops.
	converted(window, page, IDM_EDIT_SW2TAB_ALL, "\ta\tbb\tc");

	// Rectangular selection is a no-op for conversions as upstream.
	reset(page, "\ta\n\tb");
	page.send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE);
	page.send(SCI_SETRECTANGULARSELECTIONANCHOR, 0);
	page.send(SCI_SETRECTANGULARSELECTIONCARET, 4);
	command(window, IDM_EDIT_TAB2SW);
	expectText(page, "\ta\n\tb", IDM_EDIT_TAB2SW);
	check(!page.send(SCI_CANUNDO), "rectangular tab conversion must be a no-op");

	// NUL bytes and the payload after them survive in both directions: only whitespace spans change.
	const auto nulInput = QByteArray::fromHex("410942005041594c4f41442df09f98800d0ad0b6095a");
	check(nulInput.size() == 22 && nulInput.indexOf('\x00') == 3 && nulInput.mid(12, 4) == QByteArray::fromHex("f09f9880"),
		"the NUL fixture is complete: the emoji marker follows the NUL byte");
	reset(page, nulInput, SC_EOL_CRLF);
	converted(window, page, IDM_EDIT_TAB2SW, QByteArray::fromHex("4120202042005041594c4f41442df09f98800d0ad0b62020205a"));
	converted(window, page, IDM_EDIT_SW2TAB_ALL, nulInput);

	// A selection over part of the lines converts only the expanded line range.
	reset(page, "\tone\n\ttwo\n\tthree");
	page.send(SCI_SETSEL, 2, 8); // inside line 0 to inside line 1
	converted(window, page, IDM_EDIT_TAB2SW, "    one\n    two\n\tthree");
}

void legacyEncodings(QMainWindow &window, QTabWidget &tabs)
{
	struct Case { int tab, encoding; const char *path; QByteArray original, converted; };
	const Case cases[]{
		// Shift-JIS: eeef and fa40 are two spellings of one character, with tabs on both sides.
		// Width 4: tab at column 0 -> 4 spaces, at column 5 -> 3 spaces, at column 9 -> 3 spaces.
		{2, IDM_FORMAT_SHIFT_JIS, "cp932.txt",
			QByteArray::fromHex("09eeef09fa40090d0a"), QByteArray::fromHex("20202020eeef202020fa402020200d0a")},
		// Big5: a2a4 and f9f9 are the alternative and canonical spellings of the same character.
		{3, IDM_FORMAT_BIG5, "cp950.txt",
			QByteArray::fromHex("09a2a409f9f9090d0a"), QByteArray::fromHex("20202020a2a4202020f9f92020200d0a")},
	};
	for (const auto &test : cases)
	{
		tabs.setCurrentIndex(test.tab);
		auto *page = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
		check(page, "legacy encoding tab");
		command(window, test.encoding); // rereads the file as the chosen encoding
		page->send(SCI_SETTABWIDTH, 4);
		command(window, IDM_EDIT_TAB2SW);
		check(page->send(SCI_CANUNDO), "tab conversion undoable");
		page->send(SCI_UNDO);
		check(page->send(SCI_CANREDO), "undo of the conversion offers redo");
		page->send(SCI_REDO);
		command(window, IDM_FILE_SAVE);
		QFile disk(test.path);
		check(disk.open(QIODevice::ReadOnly), "legacy fixture readable");
		const auto written = disk.readAll();
		disk.close();
		if (written != test.converted)
			qFatal("Legacy encoding %d wrote %s, expected %s", test.encoding,
				written.toHex().constData(), test.converted.toHex().constData());
		// Both directions on the same file: spaces back to tabs, byte-exact again.
		command(window, IDM_EDIT_SW2TAB_ALL);
		page->send(SCI_UNDO);
		page->send(SCI_REDO);
		command(window, IDM_FILE_SAVE);
		check(disk.open(QIODevice::ReadOnly) && disk.readAll() == test.original,
			"spaces-to-tabs round trip restores the exact original legacy bytes");
		disk.close();
	}
	tabs.setCurrentIndex(0);
}

void cloneAndReadOnly(QMainWindow &window, ScintillaEditBase &page)
{
	reset(page, "  ab  \n  cd  ");
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	auto *peer = sub ? qobject_cast<ScintillaEditBase *>(sub->currentWidget()) : nullptr;
	check(peer && page.send(SCI_GETDOCPOINTER) == peer->send(SCI_GETDOCPOINTER), "a shared document in both views");
	command(window, IDM_EDIT_TRIMTRAILING);
	expectText(page, "  ab\n  cd", IDM_EDIT_TRIMTRAILING);
	check(contents(*peer) == contents(page), "trimming is visible in both clones");
	command(window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
	command(window, IDM_EDIT_UNDO);
	check(contents(page) == QByteArray("  ab  \n  cd  ") && contents(*peer) == contents(page) && !page.send(SCI_CANUNDO),
		"Undo from the other view reverts the trim once");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	check(page.send(SCI_GETREADONLY) && peer->send(SCI_GETREADONLY), "shared read-only mode");
	for (int id : {IDM_EDIT_TRIMTRAILING, IDM_EDIT_TRIMLINEHEAD, IDM_EDIT_TRIM_BOTH, IDM_EDIT_EOL2WS,
			IDM_EDIT_TRIMALL, IDM_EDIT_TAB2SW, IDM_EDIT_SW2TAB_ALL, IDM_EDIT_SW2TAB_LEADING})
	{
		check(!action(window, id).isEnabled(), "blank operation menu entry disabled for a read-only clone");
		action(window, id).trigger();
	}
	check(contents(page) == QByteArray("  ab  \n  cd  ") && !page.send(SCI_CANUNDO),
		"read-only document unchanged by all eight commands");
	command(window, IDM_EDIT_TOGGLEREADONLY);
}

void diskIntact(QMainWindow &window, ScintillaEditBase &page)
{
	QFile disk("second.txt");
	check(disk.open(QIODevice::ReadOnly), "the documents.sh fixture is readable");
	const auto original = disk.readAll();
	disk.close();
	reset(page, "  abc  \n\tdef\t");
	for (int id : {IDM_EDIT_TRIM_BOTH, IDM_EDIT_EOL2WS, IDM_EDIT_TAB2SW})
		command(window, id);
	check(page.send(SCI_GETMODIFY), "the document is modified in memory");
	check(disk.open(QIODevice::ReadOnly) && disk.readAll() == original,
		"the file on disk is intact until an explicit save");
	disk.close();
	page.send(SCI_CLEARALL);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() == 4, "documents.sh opened the isolated test documents");
	tabs->setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "real document page");
	page->setFocus();
	trimming(*window, *page);
	eolJoin(*window, *page);
	tabsSpaces(*window, *page);
	diskIntact(*window, *page);
	legacyEncodings(*window, *tabs);
	cloneAndReadOnly(*window, *page);
	std::puts("PASS 8 blank operations through the real menu: exact upstream-derived bytes, NUL payload, CP932/CP950 spellings byte-exact after Undo/Redo and Save, selections, CRLF, tab widths, UTF-8 columns, Undo/Redo, clone, read-only, disk intact");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
