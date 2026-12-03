#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMimeData>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>
#include <unistd.h>

// Expected behavior hand-derived from NppCommands.cpp of this checkout: binary
// copy/cut place raw selected bytes plus the private length format, paste inserts
// exact bytes with the length or the cstring form without it, HTML/RTF paste
// inserts the markup source. On Linux the formats are system MIME — text/plain
// plus application/x-npp-textlen — so external applications interoperate.
namespace {
void progress(const char *line) { std::fprintf(stderr, "%s\n", line); }
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("BinaryClipboard: %s", message);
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
		qFatal("Disabled command %d", id);
	item.trigger();
	QCoreApplication::processEvents();
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void reset(ScintillaEditBase &page, const QByteArray &bytes)
{
	page.send(SCI_CANCEL);
	page.send(SCI_CLEARALL);
	page.send(SCI_SETEOLMODE, SC_EOL_LF);
	page.sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

void binaryRoundTrip(QMainWindow &window, ScintillaEditBase &page)
{
	auto *clipboard = QGuiApplication::clipboard();
	// Bytes with NUL and 0xff inside the selection: exact size and content.
	reset(page, QByteArray("head \xff\x00", 7) + QByteArray("mid\x00", 4) + "tail\n");
	page.send(SCI_SETSELECTION, 0, 12); // "head \xff\x00mid\x00t" — 12 bytes with NUL/0xff
	command(window, IDM_EDIT_COPY_BINARY);
	const QMimeData *mime = clipboard->mimeData();
	check(mime->hasFormat(QStringLiteral("text/plain")), "copy binary offers text/plain to external applications");
	const QByteArray lenField = mime->data(QStringLiteral("application/x-npp-textlen"));
	check(lenField.toLongLong() == 12, "private length format carries the exact byte count");
	check(mime->data(QStringLiteral("text/plain")) == QByteArray("head \xff\x00", 7) + QByteArray("mid\x00", 4) + "t",
		"clipboard bytes are exact, NUL and 0xff included");

	// Paste into another spot: exact 12 bytes, embedded NUL preserved.
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSELECTION, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	const auto before = contents(page);
	command(window, IDM_EDIT_PASTE_BINARY);
	const QByteArray expect = before + QByteArray("head \xff\x00", 7) + QByteArray("mid\x00", 4) + "t";
	check(contents(page) == expect, "paste binary inserts the exact bytes with NUL and 0xff");
	check(page.send(SCI_CANUNDO), "paste is undoable");
	page.send(SCI_UNDO);
	check(contents(page) == before, "undo reverts the binary paste");
	page.send(SCI_REDO);
	check(contents(page) == expect, "redo restores the binary paste");
	progress("binary-clipboard: exact NUL/0xff bytes round-trip through copy/paste with undo/redo");

	// Cut removes the selection after copying, and paste restores it exactly.
	reset(page, QByteArray("ab\x00", 3) + "cd rest\n");
	page.send(SCI_SETSELECTION, 0, 5);
	const qint64 lenBefore = page.send(SCI_GETLENGTH);
	command(window, IDM_EDIT_CUT_BINARY);
	check(contents(page) == " rest\n", "cut binary removes exactly the selected bytes");
	check(clipboard->mimeData()->data(QStringLiteral("application/x-npp-textlen")).toLongLong() == 5,
		"cut placed 5 raw bytes");
	page.send(SCI_UNDO);
	check(contents(page) == QByteArray("ab\x00", 3) + "cd rest\n", "undo restores the cut bytes");
	check(page.send(SCI_GETLENGTH) == lenBefore, "undo length exact");
	(void)lenBefore;
	progress("binary-clipboard: cut removes once, undo restores the exact bytes");
}

void edgeCases(QMainWindow &window, ScintillaEditBase &page)
{
	auto *clipboard = QGuiApplication::clipboard();
	// Empty selection: copy is a no-op, the previous clipboard survives.
	reset(page, "plain text\n");
	QMimeData *sentinel = new QMimeData;
	sentinel->setData(QStringLiteral("text/plain"), QByteArray("sentinel"));
	clipboard->setMimeData(sentinel);
	page.send(SCI_SETSELECTION, 0, 0);
	const auto before = contents(page);
	command(window, IDM_EDIT_COPY_BINARY);
	check(clipboard->mimeData()->data(QStringLiteral("text/plain")) == "sentinel",
		"empty selection leaves the clipboard untouched");
	check(contents(page) == before, "empty copy changes no bytes");
	command(window, IDM_EDIT_CUT_BINARY);
	check(contents(page) == before, "empty cut removes nothing");

	// Foreign clipboard without the length format: cstring semantics up to the first NUL.
	QMimeData *foreign = new QMimeData;
	foreign->setData(QStringLiteral("text/plain"), QByteArray("part1\x00hidden", 12));
	clipboard->setMimeData(foreign);
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSELECTION, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page).endsWith("part1") && !contents(page).contains("hidden"),
		"foreign paste stops at the first NUL like the upstream cstring form");

	// Empty plain text: paste is a no-op.
	QMimeData *empty = new QMimeData;
	empty->setData(QStringLiteral("text/plain"), QByteArray());
	clipboard->setMimeData(empty);
	const auto beforeEmpty = contents(page);
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == beforeEmpty, "empty clipboard content pastes nothing");

	// HTML/RTF paste inserts the markup source as text.
	QMimeData *rich = new QMimeData;
	rich->setData(QStringLiteral("text/html"), QByteArray("<b>bold</b>"));
	rich->setData(QStringLiteral("application/rtf"), QByteArray("{\\rtf1 hi}"));
	clipboard->setMimeData(rich);
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSELECTION, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_AS_HTML);
	check(contents(page).endsWith("<b>bold</b>"), "paste HTML content inserts the markup source");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSELECTION, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_AS_RTF);
	check(contents(page).endsWith("{\\rtf1 hi}"), "paste RTF content inserts the markup source");

	// Without the formats the commands are inert.
	QMimeData *plainOnly = new QMimeData;
	plainOnly->setData(QStringLiteral("text/plain"), QByteArray("plain"));
	clipboard->setMimeData(plainOnly);
	const auto beforePlain = contents(page);
	command(window, IDM_EDIT_PASTE_AS_HTML);
	command(window, IDM_EDIT_PASTE_AS_RTF);
	check(contents(page) == beforePlain, "HTML/RTF paste without the formats inserts nothing");
	progress("binary-clipboard: empty selection, foreign cstring form, markup source paste, inert fallbacks");
}

void crossProcess(QMainWindow &window, ScintillaEditBase &page)
{
	// The probe runs twice per language: the first process copies, the second pastes.
	// X11/Wayland carry the MIME data through the system clipboard, not in-process memory.
	if (!qEnvironmentVariableIsSet("NPP_BINCLIP_READ"))
	{
		reset(page, QByteArray("cross \xff\x00", 8) + QByteArray("pr", 2) + "oc\n");
		page.send(SCI_SETSELECTION, 0, 10);
		command(window, IDM_EDIT_COPY_BINARY);
		std::fprintf(stderr, "binary-clipboard: writer process placed 10 exact bytes on the system clipboard\n");
		// X11 selections die with the owner without a clipboard manager (ICCCM):
		// the writer stays alive while the reader process verifies the transfer.
		if (qEnvironmentVariableIsSet("NPP_BINCLIP_WRITE"))
		{
			QTimer::singleShot(15000, qApp, &QCoreApplication::quit);
			return;
		}
		return;
	}
	auto *clipboard = QGuiApplication::clipboard();
	const QMimeData *mime = clipboard->mimeData();
	check(mime && mime->hasFormat(QStringLiteral("application/x-npp-textlen")),
		"private length format crosses process boundaries");
	check(mime->data(QStringLiteral("application/x-npp-textlen")).toLongLong() == 10,
		"exact length crosses processes");
	// The private byte carrier crosses verbatim; text/plain passes through Qt's UTF-8
	// conversion cross-process (measured: 0xff becomes U+FFFD) — external applications
	// still receive it, the exact bytes are the carrier's job.
	check(mime->hasFormat(QStringLiteral("application/x-npp-binarytext")),
		"private byte carrier crosses process boundaries");
	check(mime->data(QStringLiteral("application/x-npp-binarytext")) == QByteArray("cross \xff\x00", 8) + QByteArray("pr", 2),
		"exact bytes cross processes in the private carrier");
	check(!mime->data(QStringLiteral("text/plain")).isEmpty(),
		"text/plain is offered to external applications cross-process");
	reset(page, "target:\n");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSELECTION, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == QByteArray("target:\n") + QByteArray("cross \xff\x00", 8) + QByteArray("pr", 2),
		"paste in the reader process inserts the exact cross-process bytes");
	progress("binary-clipboard: system clipboard carries exact bytes between separate processes");
}

void diskSafety(QMainWindow &window, QTabWidget &tabs)
{
	// Cut/paste never touching disk bytes: save after aborted operations keeps the file.
	const QString name = QDir::current().filePath("cp932bc.txt");
	QFile disk(name);
	check(disk.open(QIODevice::ReadOnly), "fixture readable");
	const QByteArray originalBytes = disk.readAll();
	disk.close();
	auto *legacy = qobject_cast<ScintillaEditBase *>(tabs.widget(tabs.count() - 1));
	check(legacy, "legacy document");
	tabs.setCurrentWidget(legacy);
	QCoreApplication::processEvents();
	const qint64 end = legacy->send(SCI_GETLENGTH);
	legacy->sends(SCI_INSERTTEXT, end, " keepme xy keepme\n");
	legacy->send(SCI_SETSELECTION, end + 1, end + 7);
	command(window, IDM_EDIT_COPY_BINARY);
	// Save without any cut: the document on disk gains the appended text, lead bytes intact.
	command(window, IDM_FILE_SAVE);
	check(disk.open(QIODevice::ReadOnly), "readable after save");
	const QByteArray written = disk.readAll();
	disk.close();
	check(written.startsWith(originalBytes), "legacy spellings intact after copy-only save");
	check(written.contains("keepme xy keepme"), "appended text saved");
	check(disk.open(QIODevice::WriteOnly), "fixture writable");
	disk.write(originalBytes);
	disk.close();
	tabs.setCurrentIndex(0);
	progress("binary-clipboard: disk bytes and legacy spellings survive copy/paste operations");
}


void readOnlyAndMultiDoc(QMainWindow &window, QTabWidget &tabs)
{
	tabs.setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	// Read-only: paste and the removal half of cut are Scintilla edits, which the
	// read-only document rejects — bytes stay, the copy half still reaches the clipboard.
	reset(*page, "base text\n");
	page->send(SCI_SETSELECTION, 0, 4);
	command(window, IDM_EDIT_COPY_BINARY);
	page->send(SCI_SETREADONLY, 1);
	page->send(SCI_GOTOPOS, page->send(SCI_GETLENGTH));
	page->send(SCI_SETSELECTION, page->send(SCI_GETLENGTH), page->send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(*page) == "base text\n", "read-only paste inserts nothing");
	page->send(SCI_SETSELECTION, 0, 4);
	command(window, IDM_EDIT_CUT_BINARY);
	check(contents(*page) == "base text\n", "read-only cut removes nothing");
	check(QGuiApplication::clipboard()->mimeData()->data(QStringLiteral("application/x-npp-textlen")).toLongLong() == 4,
		"read-only cut still copies the exact length");
	page->send(SCI_SETREADONLY, 0);
	progress("binary-clipboard: read-only document rejects paste and cut removal, copy still works");

	// Across documents: bytes copied in one document paste exactly into another.
	page->send(SCI_SETSELECTION, 0, 4);
	command(window, IDM_EDIT_COPY_BINARY);
	tabs.setCurrentIndex(1);
	QCoreApplication::processEvents();
	auto *other = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	check(other && other != page, "second document");
	const auto otherBefore = contents(*other);
	other->send(SCI_GOTOPOS, other->send(SCI_GETLENGTH));
	other->send(SCI_SETSELECTION, other->send(SCI_GETLENGTH), other->send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(*other) == otherBefore + "base", "exact bytes paste across documents");
	other->send(SCI_UNDO);
	check(contents(*other) == otherBefore, "cross-document paste undo leaves no trace");
	tabs.setCurrentIndex(0);
	QCoreApplication::processEvents();
	progress("binary-clipboard: exact bytes transfer between documents, undo clean");

	// Save: the exact bytes land on disk byte-for-byte.
	page = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	reset(*page, "disk ");
	page->send(SCI_SETSELECTION, 0, 4);
	command(window, IDM_EDIT_COPY_BINARY);
	page->send(SCI_GOTOPOS, page->send(SCI_GETLENGTH));
	page->send(SCI_SETSELECTION, page->send(SCI_GETLENGTH), page->send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_BINARY);
	const QString target = QDir::current().filePath("second.txt");
	command(window, IDM_FILE_SAVE);
	QFile disk(target);
	check(disk.open(QIODevice::ReadOnly), "saved document readable");
	const QByteArray written = disk.readAll();
	disk.close();
	check(written == QByteArray("disk ") + "disk", "saved bytes are the exact pasted bytes");
	// Restore the fixture for the next probe pass.
	check(disk.open(QIODevice::WriteOnly), "fixture writable");
	disk.write(QByteArray());
	disk.close();
	progress("binary-clipboard: pasted bytes save to disk byte-for-byte");
}


void selectionIntegrity(QMainWindow &window, ScintillaEditBase &page)
{
	auto *clipboard = QGuiApplication::clipboard();
	page.send(SCI_SETMULTIPLESELECTION, 1);

	// Cut of a multi-selection copies and removes only the main range: the upstream
	// REPLACESEL would erase every range, losing bytes it never copied.
	reset(page, "aa pick bb another cc end\n");
	page.send(SCI_SETSELECTION, 3, 7);      // "pick" — additional
	page.send(SCI_ADDSELECTION, 11, 18);    // "another" — becomes main
	check(page.send(SCI_GETSELECTIONS) == 2, "two selections armed");
	command(window, IDM_EDIT_CUT_BINARY);
	check(clipboard->mimeData()->data(QStringLiteral("application/x-npp-binarytext")) == "another",
		"cut copies the main range only");
	check(contents(page) == "aa pick bb  cc end\n", "cut removes only the copied main range");
	page.send(SCI_UNDO);
	check(contents(page) == "aa pick bb another cc end\n", "one undo restores the cut range");
	progress("binary-clipboard: multi-selection cut copies and removes only the main range");

	// Paste into the main range of a multi-selection preserves the other selected bytes.
	reset(page, "aa pick bb another cc end\n");
	page.send(SCI_SETSELECTION, 3, 7);
	page.send(SCI_ADDSELECTION, 11, 18);
	auto *mime = new QMimeData;
	mime->setData(QStringLiteral("text/plain"), QByteArray("XX"));
	mime->setData(QStringLiteral("application/x-npp-textlen"), QByteArray("2"));
	mime->setData(QStringLiteral("application/x-npp-binarytext"), QByteArray("XX"));
	clipboard->setMimeData(mime);
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == "aa pick bb XX cc end\n", "paste replaces only the main range");
	page.send(SCI_UNDO);
	check(contents(page) == "aa pick bb another cc end\n", "paste undo restores the main range bytes");
	progress("binary-clipboard: multi-selection paste preserves the other selected bytes");

	// HTML content paste in a multi-selection likewise touches only the main range.
	reset(page, "aa pick bb another cc end\n");
	page.send(SCI_SETSELECTION, 3, 7);
	page.send(SCI_ADDSELECTION, 11, 18);
	auto *rich = new QMimeData;
	rich->setData(QStringLiteral("text/html"), QByteArray("<i>in</i>"));
	clipboard->setMimeData(rich);
	command(window, IDM_EDIT_PASTE_AS_HTML);
	check(contents(page) == "aa pick bb <i>in</i> cc end\n", "HTML paste replaces only the main range");
	progress("binary-clipboard: multi-selection HTML paste preserves the other ranges");
	page.send(SCI_SETMULTIPLESELECTION, 0);
}

void pasteValidation(QMainWindow &window, ScintillaEditBase &page)
{
	auto *clipboard = QGuiApplication::clipboard();
	const auto foreign = [clipboard](const QByteArray &plain, const QByteArray &length) {
		auto *mime = new QMimeData;
		mime->setData(QStringLiteral("text/plain"), plain);
		if (!length.isNull())
			mime->setData(QStringLiteral("application/x-npp-textlen"), length);
		clipboard->setMimeData(mime);
	};

	// A malformed length field must not touch the document or the undo history.
	for (const QByteArray bad : {QByteArray("unknown"), QByteArray("-3"), QByteArray(" 4"), QByteArray("4x")})
	{
		reset(page, "TARGET rest\n");
		page.send(SCI_SETSELECTION, 0, 6);
		foreign(QByteArray("zz"), bad);
		command(window, IDM_EDIT_PASTE_BINARY);
		check(contents(page) == "TARGET rest\n", "malformed length leaves the bytes untouched");
		check(!page.send(SCI_CANUNDO), "malformed length leaves the undo history untouched");
	}
	progress("binary-clipboard: malformed, negative and padded length fields are rejected without edits");

	// One paste over a non-empty selection is exactly one undo step.
	reset(page, "TARGET rest\n");
	page.send(SCI_SETSELECTION, 0, 6);
	foreign(QByteArray("QQ"), QByteArray("2"));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == "QQ rest\n", "paste replaced the selection");
	page.send(SCI_UNDO);
	check(contents(page) == "TARGET rest\n", "one undo restores the replaced selection");
	page.send(SCI_REDO);
	check(contents(page) == "QQ rest\n", "redo restores the paste");
	progress("binary-clipboard: paste over a selection is a single undo/redo step");

	// Valid length keeps the upstream capped behavior: longer than the buffer clamps,
	// shorter truncates, zero inserts nothing.
	reset(page, "x\n");
	page.send(SCI_SETSELECTION, 2, 2);
	foreign(QByteArray("abc"), QByteArray("99"));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == "x\nabc", "oversized length clamps to the buffer");
	reset(page, "x\n");
	page.send(SCI_SETSELECTION, 2, 2);
	foreign(QByteArray("abc"), QByteArray("2"));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == "x\nab", "shorter length truncates the bytes");
	reset(page, "x\n");
	page.send(SCI_SETSELECTION, 2, 2);
	foreign(QByteArray("abc"), QByteArray("0"));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == "x\n", "zero length inserts nothing");
	reset(page, "x\n");
	page.send(SCI_SETSELECTION, 2, 2);
	foreign(QByteArray(), QByteArray("5"));
	command(window, IDM_EDIT_PASTE_BINARY);
	check(contents(page) == "x\n" && !page.send(SCI_CANUNDO), "empty content with a length inserts nothing");
	progress("binary-clipboard: valid lengths clamp and truncate exactly, empty content is inert");
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 3, "documents opened");
	tabs->setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "real document page");
	page->setFocus();
	for (int id : {IDM_EDIT_COPY_BINARY, IDM_EDIT_CUT_BINARY, IDM_EDIT_PASTE_BINARY,
			IDM_EDIT_PASTE_AS_HTML, IDM_EDIT_PASTE_AS_RTF})
		check(action(*window, id).isEnabled(), "all five binary clipboard commands enabled");

	if (qEnvironmentVariableIsSet("NPP_BINCLIP_WRITE"))
	{
		crossProcess(*window, *page); // writer branch: copies and stays alive
		return;
	}
	if (qEnvironmentVariableIsSet("NPP_BINCLIP_READ"))
		crossProcess(*window, *page);
	else
	{
			binaryRoundTrip(*window, *page);
		edgeCases(*window, *page);
		selectionIntegrity(*window, *page);
		pasteValidation(*window, *page);
		readOnlyAndMultiDoc(*window, *tabs);
		crossProcess(*window, *page);
		diskSafety(*window, *tabs);
		std::puts("PASS 5 binary clipboard commands: exact NUL/0xff bytes with private length, cut undo, empty/foreign/inert fallbacks, markup source paste, disk safety");
	}
	// On xcb the first timer firing lands inside a nested event loop of the platform
	// initialization, where quit() exits only that inner loop (measured: the process
	// stays alive after every check passed). The watchdog hard-exits once verification
	// is over; failures never reach it because qFatal aborts first.
	QTimer::singleShot(0, qApp, &QCoreApplication::quit);
	QTimer::singleShot(5000, [] {
		std::fflush(stdout);
		std::fflush(stderr);
		::_exit(0);
	});
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
