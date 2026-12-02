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

// Expected results are hand-derived from doBlockComment/doStreamComment/undoStreamComment
// in PowerEditor/src/Notepad_plus.cpp and the langs.model.xml comment symbols of this checkout.
namespace {
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Comments: %s", message);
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

void converted(QMainWindow &window, ScintillaEditBase &page, int id, const QByteArray &expected)
{
	const auto original = contents(page);
	command(window, id);
	expectText(page, expected, id);
	if (original != expected)
		undoRedo(page, original, expected);
	else
		check(!page.send(SCI_CANUNDO) && !page.send(SCI_GETMODIFY), "no-op comment command leaves a clean document");
}

void select(ScintillaEditBase &page, sptr_t anchor, sptr_t caret)
{
	page.send(SCI_SETSEL, anchor, caret);
}

void cppLineComments(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_CPP);

	// Toggle comments every line in the selection at its indentation, inserting "// ".
	reset(page, "int a;\n  int b;\n\nint c;");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "// int a;\n  // int b;\n\n// int c;");
	// Toggling twice returns to the original: comment once, then uncomment the markers.
	select(page, 0, page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_BLOCK_COMMENT);
	expectText(page, "// int a;\n  // int b;\n\n// int c;", IDM_EDIT_BLOCK_COMMENT);
	page.send(SCI_EMPTYUNDOBUFFER);
	select(page, 0, page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_BLOCK_COMMENT);
	expectText(page, "int a;\n  int b;\n\nint c;", IDM_EDIT_BLOCK_COMMENT);
	undoRedo(page, "// int a;\n  // int b;\n\n// int c;", "int a;\n  int b;\n\nint c;");

	// Single Line Comment / Uncomment are directional, not toggles.
	reset(page, "int a;");
	select(page, 0, 6);
	converted(window, page, IDM_EDIT_BLOCK_COMMENT_SET, "// int a;");
	// Commenting an already commented line nests a second marker; uncommenting peels one level.
	command(window, IDM_EDIT_BLOCK_COMMENT_SET);
	expectText(page, "// int a;", IDM_EDIT_BLOCK_COMMENT_SET);
	select(page, 0, page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_BLOCK_COMMENT_SET);
	expectText(page, "// // int a;", IDM_EDIT_BLOCK_COMMENT_SET);
	page.send(SCI_EMPTYUNDOBUFFER);
	select(page, 0, page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_BLOCK_UNCOMMENT);
	expectText(page, "// int a;", IDM_EDIT_BLOCK_UNCOMMENT); // one level per invocation
	undoRedo(page, "// // int a;", "// int a;");
	page.send(SCI_EMPTYUNDOBUFFER);

	// A comment without the trailing space loses only the marker.
	reset(page, "//x");
	select(page, 0, 3);
	converted(window, page, IDM_EDIT_BLOCK_UNCOMMENT, "x");

	// An empty selection comments just the caret line.
	reset(page, "int a;\nint b;");
	select(page, 2, 2);
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "// int a;\nint b;");

	// A selection ending exactly at a line start excludes that line ("caret return" rule).
	reset(page, "int a;\nint b;");
	select(page, 1, 7); // inside line 0 to the start of line 1
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "// int a;\nint b;");

	// Backwards selection keeps its range: two lines gain "// " each.
	reset(page, "aa\nbb");
	select(page, 0, 4); // reversed: anchor 0, caret 4? SETSEL keeps anchor/caret as given
	page.send(SCI_SETANCHOR, 4);
	page.send(SCI_SETCURRENTPOS, 0);
	command(window, IDM_EDIT_BLOCK_COMMENT);
	expectText(page, "// aa\n// bb", IDM_EDIT_BLOCK_COMMENT);
	check(page.send(SCI_GETSELECTIONSTART) == 3 && page.send(SCI_GETSELECTIONEND) == 10,
		"selection shifted by the two inserted markers");
	undoRedo(page, "aa\nbb", "// aa\n// bb");
}

void cppStreamComments(QMainWindow &window, ScintillaEditBase &page)
{
	// Block Comment without a selection wraps the current line's content.
	reset(page, "int a;\nint b;");
	select(page, 9, 9);
	converted(window, page, IDM_EDIT_STREAM_COMMENT, "int a;\n/* int b; */");

	// With a selection the stream comment wraps exactly the selection.
	reset(page, "call(x, y);");
	select(page, 5, 8);
	converted(window, page, IDM_EDIT_STREAM_COMMENT, "call(/* x,  */y);");

	// Block Uncomment removes the surrounding markers and one adjoining space each.
	reset(page, "int a;\n/* int b; */");
	select(page, 9, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "int a;\nint b;");

	// A caret inside a stream comment uncomments the enclosing pair.
	reset(page, "aa /* bb */ cc");
	select(page, 7, 7);
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "aa bb cc");

	// Single Line Uncomment falls back to stream uncommenting when no line comments match.
	reset(page, "/* aa */");
	select(page, 0, 8);
	converted(window, page, IDM_EDIT_BLOCK_UNCOMMENT, "aa");

	// A single shared interior space is eaten once: the outer spacing survives.
	reset(page, "a /* */ b");
	select(page, 2, 8);
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "a  b");
	reset(page, "a /* x */ b");
	select(page, 2, 9);
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "a x b");
	// Empty interior, adjacent foreign bytes, whole document at the file edges.
	// A comment glued to word characters is not matched at all (SCFIND_WORDSTART, as upstream).
	reset(page, "q/**/z");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "q/**/z");
	// Empty interior: the end delimiter can never satisfy SCFIND_WORDSTART right after the
	// start delimiter (same punctuation class), so upstream leaves it untouched.
	reset(page, "x /**/ y");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "x /**/ y");
	// Adjacent pairs sharing no bytes: both are peeled in one command.
	reset(page, "/* a */ /* b */");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "a b");

	// Crossed markers (an end before the start inside the selection) are not a pair:
	// the command leaves every byte, the dirty flag and the undo state untouched.
	reset(page, "AA */ DONE /* KEEP-TAIL");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "AA */ DONE /* KEEP-TAIL");
	// Lone markers and markers at the very document edges are not pairs either.
	reset(page, "xx /* unfinished");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "xx /* unfinished");
	reset(page, "finished */ xx");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "finished */ xx");
	reset(page, "*/ x /*");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "*/ x /*");
	reset(page, "int a = 1; /*");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "int a = 1; /*");
	// A stray end before a valid pair does not corrupt it: only the real pair is peeled.
	reset(page, "AA */ x /* ok */ y");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "AA */ x ok y");
	// A stray start after a valid pair does not stop it either.
	reset(page, "/* ok */ x /*");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "ok x /*");
	reset(page, "/* x */");
	select(page, 0, 7);
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "x");
	// CRLF and the neighbouring line bytes outside the markers stay intact.
	reset(page, "KEEP\r\n/* */\r\nTAIL", SC_EOL_CRLF);
	select(page, 6, 11);
	converted(window, page, IDM_EDIT_STREAM_UNCOMMENT, "KEEP\r\n\r\nTAIL");
}

void otherLanguages(QMainWindow &window, ScintillaEditBase &page)
{
	// Python: hash comments.
	command(window, IDM_LANG_PYTHON);
	reset(page, "print(1)\nprint(2)");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "# print(1)\n# print(2)");

	// Batch: REM is matched case-insensitively when uncommenting.
	command(window, IDM_LANG_BATCH);
	reset(page, "rem echo hi\necho off");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_UNCOMMENT, "echo hi\necho off");

	// XML has no line comment: the single-line commands use the stream pair per line.
	command(window, IDM_LANG_XML);
	reset(page, "<a>\n<b>");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_COMMENT_SET, "<!-- <a> -->\n<!-- <b> -->");
	// Toggling removes the per-line pairs, spaces included.
	select(page, 0, page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_BLOCK_COMMENT_SET);
	expectText(page, "<!-- <a> -->\n<!-- <b> -->", IDM_EDIT_BLOCK_COMMENT_SET);
	page.send(SCI_EMPTYUNDOBUFFER);
	select(page, 0, page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_BLOCK_COMMENT);
	expectText(page, "<a>\n<b>", IDM_EDIT_BLOCK_COMMENT);
	undoRedo(page, "<!-- <a> -->\n<!-- <b> -->", "<a>\n<b>");

	// Minimal and empty per-line comments: the single shared interior space is eaten once,
	// and the deletions never reach outside the delimiters.
	reset(page, "KEEP\r\n<!-- -->\r\nTAIL", SC_EOL_CRLF);
	select(page, 7, 7);
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "KEEP\r\n\r\nTAIL");
	reset(page, "KEEP\r\n<!---->\r\nTAIL", SC_EOL_CRLF);
	select(page, 7, 7);
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "KEEP\r\n\r\nTAIL");
	reset(page, "<!--  -->");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "");
	reset(page, "<!--x-->");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, "x");
	reset(page, "<!--  x  -->");
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, " x ");

	// XML stream comment uses the angle bracket pair.
	reset(page, "<a/>");
	select(page, 0, 4);
	converted(window, page, IDM_EDIT_STREAM_COMMENT, "<!-- <a/> -->");

	// Plain text has no comment symbols: every command is a no-op.
	command(window, IDM_LANG_TEXT);
	reset(page, "plain words");
	select(page, 0, page.send(SCI_GETLENGTH));
	for (int id : {IDM_EDIT_BLOCK_COMMENT, IDM_EDIT_BLOCK_COMMENT_SET, IDM_EDIT_BLOCK_UNCOMMENT,
			IDM_EDIT_STREAM_COMMENT, IDM_EDIT_STREAM_UNCOMMENT})
	{
		command(window, id);
		expectText(page, "plain words", id);
	}
	check(!page.send(SCI_CANUNDO), "text without comment symbols created undo entries");
}

void bytePreservation(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_CPP);
	// A NUL byte inside the line survives comment and uncomment in both directions.
	const auto input = QByteArray::fromHex("696e74200061203b0d0a"); // "int \0a ;" CRLF
	check(input.size() == 10 && input.indexOf('\x00') == 4, "the NUL fixture is complete");
	reset(page, input, SC_EOL_CRLF);
	select(page, 0, page.send(SCI_GETLENGTH));
	converted(window, page, IDM_EDIT_BLOCK_COMMENT, QByteArray::fromHex("2f2f20696e74200061203b0d0a"));
	converted(window, page, IDM_EDIT_BLOCK_UNCOMMENT, input);
}

void legacyEncoding(QMainWindow &window, QTabWidget &tabs)
{
	struct Case { int tab, encoding; const char *path; QByteArray original, commented; };
	const Case cases[]{
		{2, IDM_FORMAT_SHIFT_JIS, "cp932c.txt",
			QByteArray::fromHex("09eeef09fa400d0a"), QByteArray::fromHex("092f2f20eeef09fa400d0a")},
		{3, IDM_FORMAT_BIG5, "cp950c.txt",
			QByteArray::fromHex("09a2a409f9f90d0a"), QByteArray::fromHex("092f2f20a2a409f9f90d0a")},
	};
	for (const auto &test : cases)
	{
		tabs.setCurrentIndex(test.tab);
		auto *page = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
		check(page, "legacy encoding tab");
		command(window, test.encoding);
		command(window, IDM_LANG_CPP);
		select(*page, 0, page->send(SCI_GETLENGTH));
		command(window, IDM_EDIT_BLOCK_COMMENT_SET);
		check(page->send(SCI_CANUNDO), "comment insertion undoable");
		page->send(SCI_UNDO);
		check(page->send(SCI_CANREDO), "undo of the comment insertion offers redo");
		page->send(SCI_REDO);
		command(window, IDM_FILE_SAVE);
		QFile disk(test.path);
		check(disk.open(QIODevice::ReadOnly), "legacy fixture readable");
		const auto written = disk.readAll();
		disk.close();
		if (written != test.commented)
			qFatal("Commented legacy file is %s, expected %s",
				written.toHex().constData(), test.commented.toHex().constData());
		select(*page, 0, page->send(SCI_GETLENGTH));
		command(window, IDM_EDIT_BLOCK_UNCOMMENT);
		command(window, IDM_FILE_SAVE);
		check(disk.open(QIODevice::ReadOnly) && disk.readAll() == test.original,
			"uncomment round trip restores the exact original legacy bytes");
		disk.close();
		command(window, IDM_LANG_TEXT);
	}
	tabs.setCurrentIndex(0);
}

void cloneAndReadOnly(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_CPP);
	reset(page, "aa\nbb");
	select(page, 0, page.send(SCI_GETLENGTH));
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	auto *peer = sub ? qobject_cast<ScintillaEditBase *>(sub->currentWidget()) : nullptr;
	check(peer && page.send(SCI_GETDOCPOINTER) == peer->send(SCI_GETDOCPOINTER), "a shared document in both views");
	command(window, IDM_EDIT_BLOCK_COMMENT);
	expectText(page, "// aa\n// bb", IDM_EDIT_BLOCK_COMMENT);
	check(contents(*peer) == contents(page), "commenting is visible in both clones");
	command(window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
	command(window, IDM_EDIT_UNDO);
	check(contents(page) == QByteArray("aa\nbb") && !page.send(SCI_CANUNDO),
		"Undo from the other view reverts the comment once");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	for (int id : {IDM_EDIT_BLOCK_COMMENT, IDM_EDIT_BLOCK_COMMENT_SET, IDM_EDIT_BLOCK_UNCOMMENT,
			IDM_EDIT_STREAM_COMMENT, IDM_EDIT_STREAM_UNCOMMENT})
	{
		check(!action(window, id).isEnabled(), "comment menu entry disabled for a read-only clone");
		action(window, id).trigger();
	}
	check(contents(page) == QByteArray("aa\nbb") && !page.send(SCI_CANUNDO),
		"read-only document unchanged by all five commands");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	command(window, IDM_LANG_TEXT);
}

void autoitMixedCase(QMainWindow &window, QTabWidget &tabs)
{
	// AutoIt's #CS/#CE pair is the only letter-based stream pair; the search and the
	// validation both ignore ASCII case, so any mixed-case spelling is uncommented.
	// The a.au3 fixture is auto-detected as AutoIt and recreated by documents.sh each run.
	tabs.setCurrentIndex(4);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	check(page, "a.au3 tab");
	const QByteArray input("  #cS word #Ce\r\n");
	check(contents(*page) == input, "a.au3 fixture bytes auto-detected");
	check(page->send(SCI_GETEOLMODE) == SC_EOL_CRLF, "a.au3 CRLF mode");
	select(*page, 8, 8);
	converted(window, *page, IDM_EDIT_STREAM_UNCOMMENT, QByteArray("  word\r\n"));
	// After Undo/Redo the stripped text is exactly what reaches the disk on Save.
	select(*page, 8, 8);
	command(window, IDM_EDIT_STREAM_UNCOMMENT);
	check(contents(*page) == QByteArray("  word\r\n"), "mixed-case pair stripped before save");
	command(window, IDM_FILE_SAVE);
	QFile disk("a.au3");
	check(disk.open(QIODevice::ReadOnly), "a.au3 readable after save");
	const auto written = disk.readAll();
	disk.close();
	if (written != QByteArray("  word\r\n"))
		qFatal("Saved mixed-case uncomment is %s, expected %s",
			written.toHex().constData(), QByteArray("  word\r\n").toHex().constData());
	tabs.setCurrentIndex(0);
}

void diskIntact(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_CPP);
	QFile disk("second.txt");
	check(disk.open(QIODevice::ReadOnly), "the documents.sh fixture is readable");
	const auto original = disk.readAll();
	disk.close();
	reset(page, "int a;");
	select(page, 0, 6);
	command(window, IDM_EDIT_BLOCK_COMMENT);
	check(page.send(SCI_GETMODIFY), "the document is modified in memory");
	check(disk.open(QIODevice::ReadOnly) && disk.readAll() == original,
		"the file on disk is intact until an explicit save");
	disk.close();
	page.send(SCI_CLEARALL);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
	command(window, IDM_LANG_TEXT);
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() == 5, "documents.sh opened the isolated test documents");
	tabs->setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "real document page");
	page->setFocus();
	cppLineComments(*window, *page);
	cppStreamComments(*window, *page);
	otherLanguages(*window, *page);
	bytePreservation(*window, *page);
	autoitMixedCase(*window, *tabs);
	diskIntact(*window, *page);
	legacyEncoding(*window, *tabs);
	cloneAndReadOnly(*window, *page);
	std::puts("PASS 5 comment commands through the real menu: upstream-derived bytes for cpp/python/batch/xml/text, selections, stream pairs, NUL, CP932/CP950 spellings after Undo/Redo and Save, clone, read-only, disk intact");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
