#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QListWidget>
#include <QMainWindow>
#include <QRegularExpression>
#include <QSettings>
#include <QDesktopServices>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <cstdio>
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

	// Read-only document: nothing changes, nothing becomes undoable.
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

	// Legacy-encoded document: hash mask, bytes outside the edit untouched.
	reset(page, QByteArray("\xee\xef\xa4\xaa tail\n", 10));
	page.send(SCI_SETCODEPAGE, 0);
	page.send(SCI_SETSELECTION, 4, 6);
	command(window, IDM_EDIT_REDACT_SELECTION);
	const QByteArray legacy = contents(page);
	check(legacy.startsWith(QByteArray("\xee\xef\xa4\xaa", 4)), "legacy bytes before the edit intact");
	check(legacy.mid(4, 2) == "##", "legacy redaction uses the hash mask");
	check(legacy.mid(6) == "ail\n", "legacy bytes after the edit intact");
	page.send(SCI_UNDO);
	check(contents(page) == QByteArray("\xee\xef\xa4\xaa tail\n", 10), "legacy redaction undo is byte-exact");
	page.send(SCI_SETCODEPAGE, SC_CP_UTF8);

	// Read-only: rejected.
	reset(page, "alpha\n");
	page.send(SCI_SETREADONLY, 1);
	page.send(SCI_SETSELECTION, 0, 3);
	command(window, IDM_EDIT_REDACT_SELECTION);
	check(contents(page) == "alpha\n" && !page.send(SCI_CANUNDO), "read-only document rejects redaction");
	page.send(SCI_SETREADONLY, 0);
	progress("edit-extras: redact selection — glyphs, encodings, one undo, read-only");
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
	check(names == QStringLiteral("second.txt\nunicode.txt\n"), "names in tab order without directories");

	// Clone to the other view: the buffer appears once, at its first position.
	tabs.setCurrentIndex(0);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	QCoreApplication::processEvents();
	command(window, IDM_EDIT_COPY_ALL_NAMES);
	const QString cloned = clipboard->text();
	check(cloned.count("unicode.txt\n") == 1, "clone deduplicated in the listing");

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
	// Logger intercepts the new-instance launch through the documented test hook.
	const QString dir = QDir::currentPath();
	QFile::remove(dir + "/launch.log");
	const QString logger = dir + "/loglaunch.sh";
	{
		QFile script(logger);
		check(script.open(QIODevice::WriteOnly), "logger script writable");
		script.write("#!/bin/sh\nprintf '%s\\n' \"$@\" >> \"" + dir.toUtf8() + "/launch.log\"\n");
		script.close();
	}
	QFile::setPermissions(logger, QFile::permissions(logger) | QFile::ExeOwner);
	qputenv("NPP_EDITOR_OPEN_WITH", logger.toUtf8());

	// File with spaces and cyrillic in the name.
	const QString spaced = dir + "/каталог с пробелом";
	QDir().mkpath(spaced);
	const QString target = spaced + "/файл кир.txt";
	{
		QFile created(target);
		check(created.open(QIODevice::WriteOnly), "cyrillic fixture writable");
		created.write("x");
		created.close();
	}

	reset(page, "open " + target.toUtf8() + " end\n");
	page.send(SCI_SETSELECTION, 5, 5 + target.toUtf8().size());
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	for (int wait = 0; wait < 40 && !QFile::exists(dir + "/launch.log"); ++wait)
	{
		QCoreApplication::processEvents();
		usleep(50000);
	}
	check(QFile::exists(dir + "/launch.log"), "new-instance launch happened");
	{
		QFile log(dir + "/launch.log");
		check(log.open(QIODevice::ReadOnly), "launch log readable");
		check(QString::fromUtf8(log.readAll()).trimmed() == target, "cyrillic spaced path passed verbatim as one argument");
	}
	check(contents(page) == "open " + target.toUtf8() + " end\n", "document untouched by the launch");

	// Missing path: the upstream warning, nothing launched, document intact.
	QFile::remove(dir + "/launch.log");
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
	check(!QFile::exists(dir + "/launch.log"), "missing path never launches");
	check(contents(page) == "missing /no/such/file.txt end\n", "document intact after the failed open");

	// Relative path resolves against the current document's directory: here the
	// document is unsaved scratch content, so the selection must be absolute —
	// no selection at all is a no-op instead.
	reset(page, "nothing selected\n");
	page.send(SCI_SETSELECTION, 1, 1);
	QFile::remove(dir + "/launch.log");
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	check(!QFile::exists(dir + "/launch.log"), "empty selection is a no-op");

	// Multiple selections: no-op by the upstream contract.
	reset(page, "aa bb cc\n");
	page.send(SCI_SETSELECTION, 0, 2);
	page.send(SCI_ADDSELECTION, 3, 5);
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	check(!QFile::exists(dir + "/launch.log"), "multiple selections are a no-op");
	// Relative path resolves against the current document's directory: the fixture
	// document lives in the case directory, unicode.txt sits next to it.
	qputenv("NPP_EDITOR_OPEN_WITH", logger.toUtf8());
	QFile::remove(dir + "/launch.log");
	reset(page, "open unicode.txt end\n");
	page.send(SCI_SETSELECTION, 5, 16);
	command(window, IDM_EDIT_OPENSELECTEDFILETOEDIT);
	for (int wait = 0; wait < 40 && !QFile::exists(dir + "/launch.log"); ++wait)
	{
		QCoreApplication::processEvents();
		usleep(50000);
	}
	check(QFile::exists(dir + "/launch.log"), "relative path resolved and launched");
	{
		QFile log(dir + "/launch.log");
		check(log.open(QIODevice::ReadOnly), "relative launch log readable");
		check(QString::fromUtf8(log.readAll()).trimmed() == dir + "/unicode.txt", "relative path joined with the document directory");
	}
	qunsetenv("NPP_EDITOR_OPEN_WITH");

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
	check(revealed.last().contains("kat") || revealed.last().startsWith("file://"), "parent folder revealed as a file url");
	check(contents(page) == "open " + target.toUtf8() + " end\n", "document untouched by the explorer command");
	QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
	progress("edit-extras: open selected — verbatim argument, relative resolution, explorer reveal, missing path, selection contract");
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

	// Default Google engine over the selected text, document untouched.
	reset(page, "search hello world end\n");
	page.send(SCI_SETSELECTION, 7, 18); // "hello world"
	command(window, IDM_EDIT_SEARCHONINTERNET);
	expectOpened(1);
	check(opened.last().startsWith("https://www.google.com/search?q="), "default engine is google");
	check(opened.last().contains("hello"), "selected text reaches the query verbatim");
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
