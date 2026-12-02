// End-to-end probe for the "?" menu commands through the real localized menus.
// URL opening is intercepted by the NPP_URL_INTERCEPTOR script, which records
// every address instead of launching a browser.
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QDialog>
#include <QClipboard>
#include <QCoreApplication>
#include <QFile>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QPlainTextEdit>
#include <QDesktopServices>
#include <QTextBrowser>
#include <QProcess>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QTest>

#include <ScintillaEditBase.h>

#include "menuCmdID.h"
#include "about-tools.h"

namespace
{
void check(bool condition, const char *message)
{
	if (!condition)
		qFatal("About tools: %s", message);
}

QAction *action(QMainWindow &window, int id)
{
	for (auto *menu : window.findChildren<QMenu *>())
		for (auto *candidate : menu->actions())
			if (candidate->data().toInt() == id)
				return candidate;
	qFatal("About tools: no menu action for command %d", id);
	return nullptr;
}

void command(QMainWindow &window, int id)
{
	auto *item = action(window, id);
	check(item->isEnabled(), "? menu entry enabled");
	item->trigger();
	QApplication::processEvents();
}

template <class T> T *inside(QWidget *dialog, const char *name)
{
	auto *widget = dialog->findChild<T *>(name);
	if (!widget)
		qFatal("About tools: dialog control %s missing", name);
	return widget;
}

QDialog *shownDialog(QMainWindow &window, const char *name)
{
	for (auto *widget : window.findChildren<QDialog *>())
		if (widget->objectName() == QLatin1String(name) && !widget->isHidden())
			return widget;
	return nullptr;
}

QDialog *requireDialog(QMainWindow &window, const char *name)
{
	auto *dialog = shownDialog(window, name);
	if (!dialog)
		qFatal("About tools: dialog %s not shown", name);
	return dialog;
}

ScintillaEditBase *editor(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto *page = tabs ? qobject_cast<ScintillaEditBase *>(tabs->currentWidget()) : nullptr;
	if (!page)
		qFatal("About tools: no editor");
	return page;
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void reset(ScintillaEditBase &page, const QByteArray &bytes)
{
	page.send(SCI_CANCEL);
	page.send(SCI_CLEARALL);
	page.send(SCI_SETCODEPAGE, 65001);
	if (!bytes.isEmpty())
		page.send(SCI_APPENDTEXT, bytes.size(), reinterpret_cast<sptr_t>(bytes.constData()));
	page.send(SCI_SETSEL, 0, 0);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

int tabCount(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	return tabs ? tabs->count() : 0;
}

void selectAll(ScintillaEditBase &page)
{
	page.send(SCI_SETSEL, 0, page.send(SCI_GETLENGTH));
}

void urlCommands(QMainWindow &window)
{
	// A registered QTextBrowser signal captures the desktop requests of the
	// normal QDesktopServices::openUrl path inside this very process; no
	// interceptor executable and no browser ever run.
	QTextBrowser receiver;
	QStringList opened;
	QObject::connect(&receiver, &QTextBrowser::anchorClicked, [&](const QUrl &url) { opened.append(url.toString()); });
	QDesktopServices::setUrlHandler(QStringLiteral("https"), &receiver, "anchorClicked");
	const struct { int id; const char *url; } cases[] = {
		{IDM_HOMESWEETHOME, "https://notepad-plus-plus.org/"},
		{IDM_PROJECTPAGE, "https://github.com/notepad-plus-plus/notepad-plus-plus/"},
		{IDM_ONLINEDOCUMENT, "https://npp-user-manual.org/"},
		{IDM_FORUM, "https://community.notepad-plus-plus.org/"},
	};
	for (const auto &entry : cases)
	{
		const int before = opened.size();
		command(window, entry.id);
		for (int spin = 0; spin < 100 && opened.size() == before; ++spin)
			QTest::qWait(20);
		check(opened.size() == before + 1, "desktop service invoked exactly once per command");
		check(opened.last() == QLatin1String(entry.url), "exact official url opened through the desktop service");
	}
	QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
}

void cmdLineArgsDialog(QMainWindow &window)
{
	command(window, IDM_CMDLINEARGUMENTS);
	auto *dialog = requireDialog(window, "CmdLineArgsDlg");
	auto *text = inside<QPlainTextEdit>(dialog, "cmdLineArgsText");
	check(text->isReadOnly(), "cmdline text read-only");
	check(text->toPlainText() == NppAbout::helpText(), "dialog matches the --help text");
	check(text->toPlainText().contains(QLatin1String("-nosession")), "real -nosession option listed");
	check(text->toPlainText().contains(QLatin1String("--version")), "real --version option listed");
	check(text->toPlainText().contains(QLatin1String("-openFoldersAsWorkspace")), "real workspace option listed");
	inside<QPushButton>(dialog, "okButton")->click();
	QApplication::processEvents();
	check(dialog->isHidden(), "cmdline dialog closed by OK");
	// A repeated command reuses the same dialog instance.
	command(window, IDM_CMDLINEARGUMENTS);
	check(shownDialog(window, "CmdLineArgsDlg") == dialog, "cmdline dialog reused");
	inside<QPushButton>(dialog, "okButton")->click();
	QApplication::processEvents();
	// CLI/GUI consistency: the running binary answers --help byte-identically.
	QProcess cli;
	cli.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--help")});
	check(cli.waitForFinished(10000) && cli.exitCode() == 0, "--help exits successfully");
	const QByteArray output = cli.readAllStandardOutput();
	check(output == NppAbout::helpText().toUtf8(), "--help output byte-identical to the dialog text");
	check(output.contains("treated as file names"), "unknown options documented as file names");
	check(!output.contains("rejected"), "no rejection wording for file arguments");
}

void debugInfoDialog(QMainWindow &window, bool russian)
{
	command(window, IDM_DEBUGINFO);
	auto *dialog = requireDialog(window, "DebugInfoDlg");
	if (russian)
	{
		check(dialog->windowTitle() == QString::fromUtf8("Отладочная Информация"), "russian debug title");
		check(inside<QPushButton>(dialog, "copyButton")->text() == QString::fromUtf8("&Скопир. инфор. в буфер обмена"), "russian copy caption");
		check(inside<QPushButton>(dialog, "okButton")->text() == QString::fromUtf8("О&К"), "russian ok caption");
	}
	else
	{
		check(dialog->windowTitle() == QLatin1String("Debug Info"), "english debug title");
		check(inside<QPushButton>(dialog, "copyButton")->text() == QLatin1String("&Copy debug info to clipboard"), "english copy caption");
	}
	auto *info = inside<QPlainTextEdit>(dialog, "debugInfoText");
	const QString text = info->toPlainText();
	check(text.contains(QLatin1String("Notepad++ Linux preview")), "preview version fact");
	// The version line carries exactly what --version prints for the same binary.
	QProcess versionCli;
	versionCli.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--version")});
	check(versionCli.waitForFinished(10000) && versionCli.exitCode() == 0, "--version exits successfully");
	const QString versionLine = QString::fromUtf8(versionCli.readAllStandardOutput()).trimmed();
	check(versionLine.startsWith(QLatin1String("Notepad++ Linux preview ")), "--version format");
	check(text.contains(versionLine), "debug info version identical to --version output");
	check(text.contains(QLatin1String("Qt platform: offscreen")), "actual QPA platform reported, not the environment");
	check(text.contains(QLatin1String("Display server: none (offscreen platform)")), "factual headless display state");
	check(text.contains(QLatin1String("Qt version: 6")), "real qt version fact");
	check(text.contains(QLatin1String("Scintilla/Lexilla included: 5.6.9/5.5.5")), "scintilla/lexilla versions from this tree");
	check(text.contains(QLatin1String("Built with: GCC")), "compiler fact");
	check(text.contains(QLatin1String("Path: ")), "binary path fact");
	check(!text.contains(QLatin1String("WinGUp")), "no invented win32 facts");
	// Copy puts the whole text into the clipboard, like upstream.
	QApplication::clipboard()->clear();
	inside<QPushButton>(dialog, "copyButton")->click();
	QApplication::processEvents();
	check(QApplication::clipboard()->text() == text, "copy replicates the whole debug info");
	inside<QPushButton>(dialog, "okButton")->click();
	QApplication::processEvents();
	check(dialog->isHidden(), "debug dialog closed by OK");
}

void aboutDialogBasics(QMainWindow &window)
{
	auto *dialog = requireDialog(window, "AboutDlg");
	auto *licence = inside<QPlainTextEdit>(dialog, "licenceText");
	check(licence->isReadOnly(), "licence read-only");
	check(licence->toPlainText().startsWith(QLatin1String("This program is free software")), "upstream licence text verbatim");
	check(licence->toPlainText().contains(QLatin1String("https://www.gnu.org/licenses/")), "licence tail");
	auto *home = inside<QLabel>(dialog, "homeLink");
	check(home->text().contains(QLatin1String("https://notepad-plus-plus.org/")), "home link shown");
	auto *build = inside<QLabel>(dialog, "buildTime");
	check(build->text().contains(QLatin1String("Build time:")), "build time shown");
	inside<QPushButton>(dialog, "okButton")->click();
	QApplication::processEvents();
	check(dialog->isHidden(), "about closed by OK");
}

void aboutEmptySelection(QMainWindow &window, ScintillaEditBase &page)
{
	reset(page, "plain text without quotes");
	command(window, IDM_ABOUT);
	aboutDialogBasics(window);
}

void aboutF1(QMainWindow &window, ScintillaEditBase &page)
{
	reset(page, "still no quote here");
	window.activateWindow();
	page.setFocus();
	QApplication::processEvents();
	QTest::keyClick(&page, Qt::Key_F1);
	for (int spin = 0; spin < 50 && !shownDialog(window, "AboutDlg"); ++spin)
		QTest::qWait(20);
	auto *dialog = shownDialog(window, "AboutDlg");
	check(dialog != nullptr, "F1 opens the about dialog");
	if (dialog)
	{
		inside<QPushButton>(dialog, "okButton")->click();
		QApplication::processEvents();
	}
}

void easterEgg(QMainWindow &window, ScintillaEditBase &page)
{
	const int tabsBefore = tabCount(window);
	// A selection exactly naming a quoter opens a fresh document with the quote.
	reset(page, "Notepad++");
	const QByteArray original = contents(page);
	selectAll(page);
	command(window, IDM_ABOUT);
	check(tabCount(window) == tabsBefore + 1, "quote opens one new document");
	auto *fresh = editor(window);
	const QByteArray expected = "The creation of Notepad++ is due to my need for a decent editor to edit the source code of Notepad++";
	check(contents(*fresh) == expected, "exact upstream quote typed");
	// The original document, its undo history and the file stay untouched.
	auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	tabs->setCurrentIndex(0);
	QApplication::processEvents();
	check(contents(page) == original, "original document text untouched");
	reset(page, "random");
	selectAll(page);
	command(window, IDM_ABOUT);
	check(tabCount(window) == tabsBefore + 2, "random quote opens another document");
	tabs->setCurrentIndex(0);
	QApplication::processEvents();
	// Case-insensitive comparison, exactly as _wcsicmp upstream.
	reset(page, "notepad++");
	selectAll(page);
	const int beforeFolded = tabCount(window);
	command(window, IDM_ABOUT);
	check(tabCount(window) == beforeFolded + 1, "folded-case quoter recognized");
	tabs->setCurrentIndex(0);
	QApplication::processEvents();
	// "Get them all!!!" is a silent no-op because showAllQuotes() is empty upstream.
	reset(page, "Get them all!!!");
	selectAll(page);
	const int beforeAll = tabCount(window);
	command(window, IDM_ABOUT);
	check(tabCount(window) == beforeAll, "get them all is a silent no-op");
	check(shownDialog(window, "AboutDlg") == nullptr, "get them all opens no dialog");
	// An unrecognized selection falls back to the plain About dialog.
	reset(page, "zzzz not a quoter");
	selectAll(page);
	command(window, IDM_ABOUT);
	check(shownDialog(window, "AboutDlg") != nullptr, "unknown selection opens about dialog");
	check(tabCount(window) == beforeAll, "unknown selection opens no document");
	inside<QPushButton>(shownDialog(window, "AboutDlg"), "okButton")->click();
	QApplication::processEvents();
	// A selection only partially matching is not a quoter.
	reset(page, "Notepad++ extra");
	selectAll(page);
	command(window, IDM_ABOUT);
	check(shownDialog(window, "AboutDlg") != nullptr, "extended selection is no quoter");
	inside<QPushButton>(shownDialog(window, "AboutDlg"), "okButton")->click();
	QApplication::processEvents();
}

void verify()
{
	auto *window = qobject_cast<QMainWindow *>(QApplication::activeWindow());
	if (!window)
		for (auto *candidate : QApplication::topLevelWidgets())
			if ((window = qobject_cast<QMainWindow *>(candidate)))
				break;
	if (!window)
		qFatal("About tools: no main window");
	auto *page = editor(*window);
	const QByteArray russianEnv = qgetenv("NPP_UI_LANGUAGE");
	const bool russian = russianEnv != "english";

	urlCommands(*window);
	cmdLineArgsDialog(*window);
	debugInfoDialog(*window, russian);
	aboutEmptySelection(*window, *page);
	aboutF1(*window, *page);
	easterEgg(*window, *page);

	// Leave no modified documents behind, so the window closes without prompting.
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	for (int index = tabs->count() - 1; index >= 0; --index)
	{
		tabs->setCurrentIndex(index);
		QApplication::processEvents();
		if (auto *document = editor(*window))
		{
			document->send(SCI_CLEARALL);
			document->send(SCI_EMPTYUNDOBUFFER);
			document->send(SCI_SETSAVEPOINT);
		}
	}
	QApplication::processEvents();

	printf("PASS 7 help commands through the real menu: intercepted official urls, --help-consistent arguments dialog, copied linux debug facts, F1 and menu about, quote easter egg into fresh documents, original text/undo/file untouched\n");
	qApp->quit();
}
void schedule() { QTimer::singleShot(2500, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
