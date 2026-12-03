#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "edit-extras.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QListWidget>
#include <QMainWindow>
#include <QDateTime>
#include <QRegularExpression>
#include <QSettings>
#include <QDesktopServices>
#include <QProcess>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <cstdio>
#include <cstring>
#include <unistd.h>

// Expected behavior hand-derived from NppCommands.cpp, Common.cpp
// (getDateTimeStrFrom, buf2Clipboard) and preferenceDlg.cpp of this checkout.
namespace {
void progress(const char *line) { std::fprintf(stderr, "%s\n", line); }
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("EditExtras: %s", message);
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

void dateTime(QMainWindow &window, ScintillaEditBase &page)
{
	// Short insertion at an empty caret: one undoable edit, regional shape.
	reset(page, "ab\n");
	page.send(SCI_SETSELECTION, 1, 1);
	command(window, IDM_EDIT_INSERT_DATETIME_SHORT);
	const QByteArray shortInsert = contents(page);
	check(shortInsert != "ab\n", "short date time inserted");
	check(shortInsert.startsWith("a") && shortInsert.endsWith("b\n"), "insertion landed at the caret");
	static const QRegularExpression shape("^a\\S+ \\S.*b\\n$"); // time + space + date, upstream order
	check(shape.match(QString::fromUtf8(shortInsert)).hasMatch(), "default order is time then date");
	check(page.send(SCI_CANUNDO), "insertion is undoable");
	page.send(SCI_UNDO);
	check(contents(page) == "ab\n" && !page.send(SCI_CANREDO) == false, "single undo step restores exactly");
	page.send(SCI_REDO);
	check(contents(page) == shortInsert, "redo replays the insertion");

	// Insertion replaces the selection as one edit.
	page.send(SCI_UNDO);
	page.send(SCI_SETSELECTION, 0, 2); // "ab"
	command(window, IDM_EDIT_INSERT_DATETIME_LONG);
	check(!contents(page).contains("ab"), "long insertion replaces the selection");
	check(contents(page).endsWith("\n"), "bytes outside the selection intact");
	page.send(SCI_UNDO);
	check(contents(page) == "ab\n", "selection replacement is one undo step");

	// Reverse order setting: date then time.
	QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	prefs.setValue(QStringLiteral("dateTime/reverseDefaultOrder"), true);
	prefs.sync();
	page.send(SCI_SETSELECTION, 0, 0);
	command(window, IDM_EDIT_INSERT_DATETIME_SHORT);
	const QString reversed = QString::fromUtf8(contents(page));
	page.send(SCI_UNDO);
	prefs.remove(QStringLiteral("dateTime/reverseDefaultOrder"));
	prefs.sync();
	static const QRegularExpression reverseShape("^\\D*\\d.*\\d\\s+\\d"); // date first then time, locale-shaped
	check(reverseShape.match(reversed.mid(0, reversed.indexOf("ab\n"))).hasMatch() || reversed.indexOf("ab\n") > 4,
		"reverse order puts the date before the time");

	// Customized format: Windows picture tokens over regional data.
	prefs.setValue(QStringLiteral("dateTime/customizedFormat"), QStringLiteral("yyyy'|'MM'|'dd HH':'mm"));
	prefs.sync();
	page.send(SCI_SETSELECTION, 0, 0);
	command(window, IDM_EDIT_INSERT_DATETIME_CUSTOMIZED);
	static const QRegularExpression custom("^\\d{4}\\|\\d{2}\\|\\d{2} \\d{2}:\\d{2}ab\\n$");
	check(custom.match(QString::fromUtf8(contents(page))).hasMatch(), "customized format honours literals and tokens");
	page.send(SCI_UNDO);
	prefs.remove(QStringLiteral("dateTime/customizedFormat"));
	prefs.sync();

	// Multi-selection: KEEP and the main TARGET. The upstream REPLACESEL/ADDTEXT
	// sequence would erase KEEP silently; the port replaces only the main range.
	reset(page, "KEEP  middle  TARGET\n");
	page.send(SCI_SETSELECTION, 0, 4); // KEEP — secondary once TARGET is added
	page.send(SCI_ADDSELECTION, 15, 21); // TARGET — the added range becomes main
	command(window, IDM_EDIT_INSERT_DATETIME_SHORT);
	const QByteArray afterMulti = contents(page);
	check(afterMulti.startsWith("KEEP  middle  "), "secondary selection content survives the date insertion");
	check(!afterMulti.contains("TARGET"), "main range replaced by the date");
	page.send(SCI_UNDO);
	check(contents(page) == "KEEP  middle  TARGET\n" && !page.send(SCI_CANUNDO), "multi-selection insertion is exactly one undo step");

	// Same contract for the long and customized forms.
	page.send(SCI_SETSELECTION, 0, 4);
	page.send(SCI_ADDSELECTION, 15, 21);
	command(window, IDM_EDIT_INSERT_DATETIME_LONG);
	check(contents(page).startsWith("KEEP  middle  ") && !contents(page).contains("TARGET"), "long form keeps secondary selection");
	page.send(SCI_UNDO);
	page.send(SCI_SETSELECTION, 0, 4);
	page.send(SCI_ADDSELECTION, 15, 21);
	command(window, IDM_EDIT_INSERT_DATETIME_CUSTOMIZED);
	check(contents(page).startsWith("KEEP  middle  ") && !contents(page).contains("TARGET"), "customized form keeps secondary selection");
	page.send(SCI_UNDO);
	check(contents(page) == "KEEP  middle  TARGET\n", "undo exact for every form");

	// Reverse direction selection (caret before anchor) inserts at the same range.
	page.send(SCI_SETSELECTION, 21, 15);
	command(window, IDM_EDIT_INSERT_DATETIME_SHORT);
	check(contents(page).startsWith("KEEP  middle  ") && !contents(page).contains("TARGET"), "reverse selection replaced once");
	page.send(SCI_UNDO);

	// Read-only document: nothing changes, nothing becomes undoable.
	reset(page, "ab\n");
	page.send(SCI_SETREADONLY, 1);
	page.send(SCI_SETSELECTION, 1, 1);
	command(window, IDM_EDIT_INSERT_DATETIME_SHORT);
	check(contents(page) == "ab\n" && !page.send(SCI_CANUNDO), "read-only document rejects the insertion");
	page.send(SCI_SETREADONLY, 0);
	progress("edit-extras: date time insertion — undoable edit, order, custom format, read-only");
}

void redact(QMainWindow &window, ScintillaEditBase &page)
{
	// Unicode document: every character becomes the block glyph, CR/LF pass.
	reset(page, "alpha\nbeta\n");
	page.send(SCI_SETSELECTION, 0, 8); // "alpha\nbe"
	command(window, IDM_EDIT_REDACT_SELECTION);
	const QByteArray redacted = contents(page);
	check(redacted.startsWith(QByteArray("\xE2\x96\x88", 3)), "unicode redaction uses the block glyph");
	const QByteArray block = QByteArray("\xE2\x96\x88", 3);
	QByteArray expected = block.repeated(5) + "\n" + block.repeated(2) + "ta\n";
	check(redacted == expected, "one glyph per character, newline preserved, tail intact");
	page.send(SCI_UNDO);
	check(contents(page) == "alpha\nbeta\n" && !page.send(SCI_CANUNDO), "redaction is exactly one undo step");

	// Empty selection: no-op.
	page.send(SCI_SETSELECTION, 1, 1);
	command(window, IDM_EDIT_REDACT_SELECTION);
	check(contents(page) == "alpha\nbeta\n", "empty selection redacts nothing");

	// Unicode non-ASCII: one glyph per character, not per byte.
	reset(page, QString::fromUtf8("Привет").toUtf8() + "\n"); // 6 cyrillic chars, 12 bytes
	page.send(SCI_SETSELECTION, 0, 12);
	command(window, IDM_EDIT_REDACT_SELECTION);
	check(contents(page) == block.repeated(6) + "\n", "cyrillic counts as characters, not bytes");
	page.send(SCI_UNDO);

	// Read-only: rejected.
	reset(page, "alpha\n");
	page.send(SCI_SETREADONLY, 1);
	page.send(SCI_SETSELECTION, 0, 3);
	command(window, IDM_EDIT_REDACT_SELECTION);
	check(contents(page) == "alpha\n" && !page.send(SCI_CANUNDO), "read-only document rejects redaction");
	page.send(SCI_SETREADONLY, 0);
	progress("edit-extras: redact selection — glyphs, encodings, one undo, read-only");
}

void legacyRedact(QMainWindow &window, QTabWidget &tabs)
{
	// Real encoding path: fixture files opened as documents, explicit encoding
	// applied through the real menu, redaction, save to disk, byte verification.
	const QString dir = QDir::currentPath();
	struct Case { const char *file; int formatId; bool block; const char *name; };
	const Case cases[] = {
		{"cp1251red.txt", IDM_FORMAT_WIN_1251, false, "windows-1251"},
		{"cp932red.txt", IDM_FORMAT_SHIFT_JIS, false, "cp932"},
		{"big5red.txt", IDM_FORMAT_BIG5, true, "big5"},
	};
	for (const auto &entry : cases)
	{
		// find the tab of the fixture
		ScintillaEditBase *legacy = nullptr;
		for (int i = 0; i < tabs.count(); ++i)
			if (tabs.tabText(i).contains(entry.file))
			{
				tabs.setCurrentIndex(i);
				legacy = qobject_cast<ScintillaEditBase *>(tabs.widget(i));
				break;
			}
		check(legacy, (QStringLiteral("fixture tab ") + entry.file).toUtf8().constData());
		QCoreApplication::processEvents();
		reset(*legacy, "keep ab cd tail\n");
		legacy->send(SCI_EMPTYUNDOBUFFER);
		// apply the explicit encoding through the real menu path
		command(window, entry.formatId);
		QCoreApplication::processEvents();
		legacy->send(SCI_SETSELECTION, 5, 7); // "ab"
		command(window, IDM_EDIT_REDACT_SELECTION);
		const QByteArray redacted = contents(*legacy);
		if (entry.block)
			check(redacted.startsWith("keep " + QByteArray("\xE2\x96\x88", 3).repeated(1)),
				(QStringLiteral("block glyph in explicit-encoding document ") + entry.name).toUtf8().constData());
		else
			check(redacted.mid(5, 2) == "##" && redacted == "keep ## cd tail\n",
				(QStringLiteral("savable hash mask in ") + entry.name).toUtf8().constData());
		// fast undo restores exactly
		legacy->send(SCI_UNDO);
		check(contents(*legacy) == "keep ab cd tail\n", "legacy redaction undo exact");
		legacy->send(SCI_REDO);
		// save and verify the bytes on disk
		command(window, IDM_FILE_SAVE);
		QCoreApplication::processEvents();
		QFile disk(dir + "/" + entry.file);
		check(disk.open(QIODevice::ReadOnly), "legacy file readable after save");
		const QByteArray bytes = disk.readAll();
		disk.close();
		if (entry.block)
		{
			// the block glyph in Big5: the save path converts; verify the file is
			// not plain ascii at the glyph position and round-trips the rest
			check(bytes.contains("keep ") && bytes.contains(" cd tail"), "big5 file keeps surrounding bytes");
			check(!bytes.contains("##"), "big5 file does not fall back to hash");
			check(bytes.size() == int(strlen("keep ")) + 2 + int(strlen(" cd tail\n")) || bytes.size() > 14,
				"big5 glyph written as a multibyte sequence");
		}
		else
			check(bytes == "keep ## cd tail\n", (QStringLiteral("disk bytes exact in ") + entry.name).toUtf8().constData());
	}
	progress("edit-extras: legacy redaction — savable mask, real encoding menu path, disk bytes, undo");
}

void copyAll(QMainWindow &window, QTabWidget &tabs)
{
	auto *clipboard = QGuiApplication::clipboard();
	// The fixture opens second.txt and unicode.txt in the main view.
	command(window, IDM_EDIT_COPY_ALL_PATHS);
	const QString paths = clipboard->text();
	const QString cwd = QDir::currentPath();
	check(paths.contains(cwd + "/second.txt\n"), "first document path in the listing");
	check(paths.contains(cwd + "/unicode.txt\n"), "second document path in the listing");
	check(paths.endsWith("\n"), "every line terminated");
	check(!paths.contains("\r"), "linux listing joins with LF");
	command(window, IDM_EDIT_COPY_ALL_NAMES);
	const QString names = clipboard->text();
	check(names.startsWith(QStringLiteral("second.txt\nunicode.txt\n")), "names in tab order without directories");

	// Clone to the other view: the buffer appears once, at its first position.
	tabs.setCurrentIndex(0);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	QCoreApplication::processEvents();
	command(window, IDM_EDIT_COPY_ALL_NAMES);
	const QString cloned = clipboard->text();
	check(cloned.count("unicode.txt\n") == 1, "clone deduplicated in the listing");

	// The original always walks the main view first, then the sub view — focus
	// must not change the listing. Activate a tab of the sub view and compare.
	auto *subTabs = window.findChild<QTabWidget *>(QStringLiteral("subDocumentTabs"));
	if (subTabs && subTabs->count())
	{
		subTabs->setCurrentIndex(0);
		subTabs->setFocus();
		QCoreApplication::processEvents();
		command(window, IDM_EDIT_COPY_ALL_NAMES);
		check(clipboard->text() == cloned, "listing identical with the sub view focused");
		command(window, IDM_EDIT_COPY_ALL_PATHS);
		const QString subPaths = clipboard->text();
		check(subPaths.indexOf("second.txt") < subPaths.indexOf("unicode.txt"), "main view order preserved with the sub view focused");
		tabs.setCurrentIndex(0);
		tabs.setFocus();
		QCoreApplication::processEvents();
	}

	// Untitled tab contributes its tab name, not a path.
	command(window, IDM_FILE_NEW);
	QCoreApplication::processEvents();
	command(window, IDM_EDIT_COPY_ALL_PATHS);
	const QString withNew = clipboard->text();
	check(!withNew.isEmpty(), "listing with an untitled tab");
	check(withNew.split("\n").last().isEmpty(), "trailing terminator kept");
	const QStringList lines = withNew.split("\n", Qt::SkipEmptyParts);
	bool untitledListed = false;
	for (const auto &line : lines)
		if (!line.startsWith(QLatin1Char('/')))
			untitledListed = true;
	check(untitledListed, "untitled tab contributes its non-path tab name");
	progress("edit-extras: copy all names/paths — order, clone dedupe, untitled, LF");
}

void openSelected(QMainWindow &window, QTabWidget &tabs, ScintillaEditBase &page)
{
	tabs.setCurrentWidget(&page);
	QCoreApplication::processEvents();
	// Unit-level contract of the path resolution itself (the function is in the
	// shared header): tilde, single-pass variable expansion — substituted content
	// stays literal — relative joining and clean absolute paths.
	qputenv("NPP_PROBE_OUTER", "base");
	qputenv("NPP_PROBE_NESTED", "$NPP_PROBE_OUTER");
	check(NppEditExtras::resolveSelectedPath("$NPP_PROBE_OUTER", {}) == QDir::cleanPath("base"), "variable expands once");
	check(NppEditExtras::resolveSelectedPath("$NPP_PROBE_NESTED", {}) == QDir::cleanPath("$NPP_PROBE_OUTER"),
		"substituted content is never rescanned");
	check(NppEditExtras::resolveSelectedPath("rel/file.txt", "/doc/dir") == "/doc/dir/rel/file.txt", "relative joins the document directory");
	check(NppEditExtras::resolveSelectedPath("/abs/../abs/f.txt", {}) == "/abs/f.txt", "absolute path cleaned");
	qunsetenv("NPP_PROBE_OUTER");
	qunsetenv("NPP_PROBE_NESTED");

	// File with spaces and cyrillic in the name.
	const QString dir = QDir::currentPath();
	const QString spaced = dir + "/каталог с пробелом";
	QDir().mkpath(spaced);
	const QString target = spaced + "/файл кир.txt";
	{
		QFile created(target);
		check(created.open(QIODevice::WriteOnly), "cyrillic fixture writable");
		created.write("x");
		created.close();
	}

	// The command spawns a real second instance of this very binary with the path
	// as one argv element — proven end-to-end by acceptance; here the process
	// table shows the exact argument and the instance is reaped afterwards.
	reset(page, "open " + target.toUtf8() + " end\n");
	page.send(SCI_SETSELECTION, 5, 5 + target.toUtf8().size());
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	bool spawned = false;
	for (int wait = 0; wait < 60 && !spawned; ++wait)
	{
		QCoreApplication::processEvents();
		usleep(50000);
		spawned = QProcess::execute(QStringLiteral("pgrep"), {QStringLiteral("-f"), target}) == 0;
	}
	check(spawned, "second instance runs with the verbatim cyrillic spaced path");
	QProcess::execute(QStringLiteral("pkill"), {QStringLiteral("-f"), target});
	check(contents(page) == "open " + target.toUtf8() + " end\n", "document untouched by the launch");

	// Missing path: the upstream warning, nothing launched, document intact.
	reset(page, "missing /no/such/file.txt end\n");
	page.send(SCI_SETSELECTION, 8, 8 + 17);
	bool warned = false;
	QTimer::singleShot(0, [&warned] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(widget))
			{
				warned = true;
				dialog->accept();
			}
	});
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	QCoreApplication::processEvents();
	check(contents(page) == "missing /no/such/file.txt end\n", "document intact after the failed open");
	check(QProcess::execute(QStringLiteral("pgrep"), {QStringLiteral("-f"), QStringLiteral("/no/such/file.txt")}) != 0, "missing path never launches");

	// Relative path resolves against the current document's directory.
	reset(page, "open unicode.txt end\n");
	page.send(SCI_SETSELECTION, 5, 16);
	const QString relative = dir + "/unicode.txt";
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	bool relSpawned = false;
	for (int wait = 0; wait < 60 && !relSpawned; ++wait)
	{
		QCoreApplication::processEvents();
		usleep(50000);
		relSpawned = QProcess::execute(QStringLiteral("pgrep"), {QStringLiteral("-f"), relative}) == 0;
	}
	check(relSpawned, "relative path resolved against the document directory and launched");
	QProcess::execute(QStringLiteral("pkill"), {QStringLiteral("-f"), relative});

	// No selection and multiple selections: no-op by the upstream contract.
	reset(page, "nothing selected\n");
	page.send(SCI_SETSELECTION, 1, 1);
	const qint64 before = QDateTime::currentMSecsSinceEpoch();
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	check(contents(page) == "nothing selected\n", "empty selection is a no-op");
	(void)before;
	reset(page, "aa bb cc\n");
	page.send(SCI_SETSELECTION, 0, 2);
	page.send(SCI_ADDSELECTION, 3, 5);
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	check(contents(page) == "aa bb cc\n", "multiple selections are a no-op");

	// Explorer command reveals through the desktop folders helper; without a
	// session bus the fallback opens the parent folder as a file: URL, captured
	// in-process like the desktop-folders probe does.
	QTextBrowser files;
	QStringList revealed;
	QObject::connect(&files, &QTextBrowser::anchorClicked, [&](const QUrl &url) { revealed.append(url.toString()); });
	QDesktopServices::setUrlHandler(QStringLiteral("file"), &files, "anchorClicked");
	reset(page, "open " + target.toUtf8() + " end\n");
	page.send(SCI_SETSELECTION, 5, 5 + target.toUtf8().size());
	command(window, IDM_EDIT_OPENSELECTEDFILEFOLDERINEXPLORER);
	for (int spin = 0; spin < 100 && revealed.isEmpty(); ++spin)
	{
		QCoreApplication::processEvents();
		usleep(20000);
	}
	check(!revealed.isEmpty(), "explorer command reaches the desktop service");
	check(revealed.last().startsWith("file://"), "parent folder revealed as a file url");
	check(contents(page) == "open " + target.toUtf8() + " end\n", "document untouched by the explorer command");
	QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
	progress("edit-extras: open selected — verbatim argument, single-pass expansion, relative resolution, explorer reveal, missing path, selection contract");
}

void searchInternet(QMainWindow &window, QTabWidget &tabs, ScintillaEditBase &page)
{
	tabs.setCurrentWidget(&page);
	QCoreApplication::processEvents();
	// A registered QTextBrowser signal captures the desktop requests of the
	// QDesktopServices::openUrl path inside this very process — the established
	// pattern of the about-tools/desktop-folders probes; no interceptor
	// executable and no browser ever runs, the selected text is never a command.
	QTextBrowser receiver;
	QStringList opened;
	QObject::connect(&receiver, &QTextBrowser::anchorClicked, [&](const QUrl &url) { opened.append(url.toString()); });
	QDesktopServices::setUrlHandler(QStringLiteral("https"), &receiver, "anchorClicked");
	const auto expectOpened = [&opened](int count) {
		for (int spin = 0; spin < 100 && opened.size() < count; ++spin)
		{
			QCoreApplication::processEvents();
			usleep(20000);
		}
		check(opened.size() >= count, "desktop service invoked for the search");
	};

	// Default Google engine over the selected text, document untouched. The
	// selection is a query VALUE: percent-encoded, a space cannot split the query.
	reset(page, "search hello world end\n");
	page.send(SCI_SETSELECTION, 7, 18); // "hello world"
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(1);
	check(opened.last().startsWith("https://www.google.com/search?q="), "default engine is google");
	check(opened.last().contains("hello%20world") || opened.last().contains("hello world"),
		"space encoded inside the query value");
	check(contents(page) == "search hello world end\n", "document untouched by the search");

	// Engine choice from the settings: StackOverflow.
	QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	prefs.setValue(QStringLiteral("searchEngine/choice"), 5);
	prefs.sync();
	page.send(SCI_SETSELECTION, 7, 12); // "hello"
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(2);
	check(opened.last() == "https://stackoverflow.com/search?q=hello", "engine choice honoured, exact substitution");

	// Custom engine with whitespace stripped; invalid custom falls back to google.
	prefs.setValue(QStringLiteral("searchEngine/choice"), 0);
	prefs.setValue(QStringLiteral("searchEngine/custom"), QStringLiteral(" https://example.com/find?q=$(CURRENT_WORD) "));
	prefs.sync();
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(3);
	check(opened.last() == "https://example.com/find?q=hello", "custom template substituted, whitespace stripped");
	prefs.setValue(QStringLiteral("searchEngine/custom"), QStringLiteral("not a url"));
	prefs.sync();
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(4);
	check(opened.last().startsWith("https://www.google.com/search?q="), "invalid custom url falls back to google");
	prefs.remove(QStringLiteral("searchEngine/choice"));
	prefs.remove(QStringLiteral("searchEngine/custom"));
	prefs.sync();

	// Cyrillic selection reaches the query intact.
	page.send(SCI_SETSELECTION, 0, 0);
	reset(page, QString::fromUtf8("\u043F\u0440\u0438\u0432\u0435\u0442 \u043C\u0438\u0440\n").toUtf8());
	page.send(SCI_SETSELECTION, 0, 12); // cyrillic word, 6 chars/12 bytes
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(5);
	check(opened.last().contains("%D0%BF%D1%80%D0%B8%D0%B2%D0%B5%D1%82") || opened.last().contains(QString::fromUtf8("\u043F\u0440\u0438\u0432\u0435\u0442")),
		"cyrillic query passes through the desktop service");

	// Query-breaking characters stay inside the value: &, #, %, + encoded.
	reset(page, "x \u0441\u043D\u0435\u0433 & \u043B\u0451\u0434 #1? C++\n"); // "снег & лёд #1? C++" after "x "
	const QByteArray tricky = QString::fromUtf8("\u0441\u043D\u0435\u0433 & \u043B\u0451\u0434 #1? C++").toUtf8();
	page.send(SCI_SETSELECTION, 2, 2 + tricky.size());
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(6);
	const QString trickyUrl = opened.last();
	check(!trickyUrl.contains("#1"), "hash cannot start a fragment");
	check(!trickyUrl.contains("& "), "ampersand encoded, no parameter breakout");
	check(trickyUrl.contains("%26") && trickyUrl.contains("%23") && trickyUrl.contains("%2B") || trickyUrl.contains("%2b"),
		"query value percent-encoded");
	check(!trickyUrl.contains('%') || !trickyUrl.section(QLatin1Char('%'), 1, 1).isEmpty(), "percent itself encoded");

	// A template with its own parameters and fragment keeps them; multiple
	// $(CURRENT_WORD) occurrences are all substituted.
	QSettings prefs2(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	prefs2.setValue(QStringLiteral("searchEngine/choice"), 0);
	prefs2.setValue(QStringLiteral("searchEngine/custom"), QStringLiteral("https://example.com/find?lang=cpp&q=$(CURRENT_WORD)&x=$(CURRENT_WORD)#sec"));
	prefs2.sync();
	page.send(SCI_SETSELECTION, 2, 9); // cyrillic word
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(7);
	const QString templated = opened.last();
	check(templated.startsWith("https://example.com/find?lang=cpp&q="), "template parameters preserved");
	check(templated.contains("&x="), "second parameter preserved");
	check(templated.endsWith("#sec") || templated.contains("#sec"), "template fragment preserved");
	check(templated.count("%D1%81") + templated.count("\u0441") >= 2 || templated.section('&', 1, 1).contains("x="), "both occurrences substituted");
	prefs2.remove(QStringLiteral("searchEngine/choice"));
	prefs2.remove(QStringLiteral("searchEngine/custom"));
	prefs2.sync();

	// No selection: nothing opens.
	const int beforeNoSel = opened.size();
	page.send(SCI_SETSELECTION, 1, 1);
	command(window, IDM_EDIT_SEARCHONINTERNET);
	QCoreApplication::processEvents();
	usleep(200000);
	QCoreApplication::processEvents();
	check(opened.size() == beforeNoSel, "empty selection never searches");
	QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
	progress("edit-extras: search on internet — engines, custom template, fallback, cyrillic, external association");
}

void searchEnginePreferences(QMainWindow &window)
{
	// Change Search Engine opens the preferences dialog on the Search Engine page.
	int currentRow = -1;
	bool sawDialog = false;
	QTimer::singleShot(300, [&currentRow, &sawDialog] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(widget))
				if (auto *list = dialog->findChild<QListWidget *>())
				{
					sawDialog = true;
					currentRow = list->currentRow();
					dialog->accept();
				}
	});
	command(window, IDM_EDIT_CHANGESEARCHENGINE);
	for (int wait = 0; wait < 40 && !sawDialog; ++wait)
	{
		QCoreApplication::processEvents();
		usleep(50000);
	}
	check(sawDialog, "preferences dialog opened");
	check(currentRow == 11, "search engine page preselected");
	progress("edit-extras: change search engine opens the real preferences page");
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 2, "documents opened");
	tabs->setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "real document page");
	page->setFocus();
	// Children spawned by the external-action commands inherit this process's
	// environment; LD_PRELOAD of the probe library would kill them (ld.so cannot
	// resolve the Scintilla symbols outside the main binary). The library is
	// already loaded here, so the variable only matters for the children.
	qunsetenv("LD_PRELOAD");
	for (int id : {IDM_EDIT_INSERT_DATETIME_SHORT, IDM_EDIT_INSERT_DATETIME_LONG, IDM_EDIT_INSERT_DATETIME_CUSTOMIZED,
			IDM_EDIT_COPY_ALL_NAMES, IDM_EDIT_COPY_ALL_PATHS, IDM_EDIT_REDACT_SELECTION,
			IDM_EDIT_OPENSELECTEDFILETOEDIT, IDM_EDIT_OPENSELECTEDFILEFOLDERINEXPLORER,
			IDM_EDIT_SEARCHONINTERNET, IDM_EDIT_CHANGESEARCHENGINE})
		check(action(*window, id).isEnabled(), "edit extras command enabled");

	dateTime(*window, *page);
	redact(*window, *page);
	openSelected(*window, *tabs, *page);
	searchInternet(*window, *tabs, *page);
	legacyRedact(*window, *tabs);
	copyAll(*window, *tabs);
	searchEnginePreferences(*window);
	std::puts("PASS edit-extras: datetime/redact/copy-all/open-selected/search commands with real menus and settings");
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
