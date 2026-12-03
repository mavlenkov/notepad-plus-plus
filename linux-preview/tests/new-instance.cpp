// Two-instance handoff (Move/Open in New Instance) and View-in-browser probes.
// The probe library rides inside the REAL editor binary through LD_PRELOAD —
// including the second instance it launches, which inherits the preload and
// reports its own received state: the child is told apart by -multiInst in
// its arguments. No test double replaces the editor anywhere.
#include <QApplication>
#include <QMainWindow>
#include <QAction>
#include <QTabWidget>
#include <QTimer>
#include <QFile>
#include <QDir>
#include <QTextStream>
#include <QMessageBox>
#include <QProcess>
#include <QTest>
#include <QRegularExpression>
#include <cstdio>
#include <cstring>
#include "Scintilla.h"
#include "ScintillaEditBase.h"
#include "menuCmdID.h"

namespace {
int failures = 0;
void check(bool ok, const char *message)
{
	if (!ok)
	{
		++failures;
		std::fprintf(stderr, "FAIL new-instance: %s\n", message);
	}
	else
		std::printf("PASS %s\n", message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("new-instance: missing command %d", id);
}

void trigger(QMainWindow &window, int id)
{
	action(window, id).trigger();
	QCoreApplication::processEvents();
}

ScintillaEditBase *editor(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	if (!tabs)
		qFatal("new-instance: no document tabs");
	return static_cast<ScintillaEditBase *>(tabs->currentWidget());
}

QMainWindow *mainWindow()
{
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			return main;
	return nullptr;
}

void pump(int ms)
{
	QEventLoop loop;
	QTimer::singleShot(ms, &loop, &QEventLoop::quit);
	loop.exec();
}

// Scan /proc for a child process whose cmdline carries the exact handoff.
QStringList findInstance(const QString &path)
{
	for (const auto &pid : QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot))
	{
		bool digits = true;
		for (const auto ch : pid)
			if (!ch.isDigit())
				digits = false;
		if (!digits)
			continue;
		QFile f("/proc/" + pid + "/cmdline");
		if (!f.open(QIODevice::ReadOnly))
			continue;
		auto parts = QString::fromUtf8(f.readAll()).split(QLatin1Char('\0'), Qt::SkipEmptyParts);
		if (parts.size() >= 4 && parts.contains(path) && parts.contains("-multiInst") && parts.contains("-nosession"))
			return parts;
	}
	return {};
}

void childReport()
{
	// Only the instance carrying the main fixture reports; the interference
	// fixtures spawn their own children which must not clobber its file.
	if (!QCoreApplication::arguments().contains(QString::fromUtf8(qgetenv("NPP_TEST_DOC"))))
	{
		QTimer::singleShot(2500, qApp, [] { std::fflush(stdout); ::exit(0); });
		return;
	}
	// The second instance: verify what the handoff actually delivered and
	// write it down for the parent probe — language, caret line/column, and
	// the document path itself.
	QTimer::singleShot(2500, qApp, [] {
		auto *window = mainWindow();
		if (!window)
			return;
		auto *page = editor(*window);
		const auto caret = page->send(SCI_GETCURRENTPOS);
		const int line = static_cast<int>(page->send(SCI_LINEFROMPOSITION, caret)) + 1;
		const int col = static_cast<int>(page->send(SCI_GETCOLUMN, caret)) + 1;
		const QString out = QString::fromUtf8(qgetenv("NPP_TEST_CHILD_REPORT"));
		QFile f(out);
		if (f.open(QIODevice::WriteOnly))
		{
			f.write(QString("line=%1 col=%2 len=%3\n").arg(line).arg(col).arg(page->send(SCI_GETLENGTH)).toUtf8());
			f.close();
		}
		std::printf("PASS child instance: opened document, caret at line %d col %d\n", line, col);
		std::fflush(stdout);
		// Caret stability: the user's own input (Ctrl+Home then a character)
		// must never be repositioned by anything the startup sequence still
		// has pending — the independent acceptance caught exactly that jump.
		page->send(SCI_SETSEL, 0, 0);
		page->sends(SCI_INSERTTEXT, 0, "X");
		page->send(SCI_SETSEL, 1, 1);
		const auto afterInput = page->send(SCI_GETCURRENTPOS);
		auto *samples = new int(0);
		auto *moved = new bool(false);
		auto *timer = new QTimer(qApp);
		timer->setInterval(300);
		QObject::connect(timer, &QTimer::timeout, qApp, [page, afterInput, samples, moved, timer] {
			++*samples;
			if (page->send(SCI_GETCURRENTPOS) != afterInput)
				*moved = true;
			if (*samples >= 4)
			{
				timer->stop();
				const QString out = QString::fromUtf8(qgetenv("NPP_TEST_CHILD_REPORT"));
				QFile f(out);
				if (f.open(QIODevice::WriteOnly | QIODevice::Append))
				{
					f.write(*moved ? "caret=unstable\n" : "caret=stable\n");
					f.close();
				}
				delete samples;
				delete moved;
				timer->deleteLater();
				// A modal error dialog (the interference fixtures provoke one)
				// would pin this process inside its nested loop forever; the
				// report is already on disk and -nosession owns nothing, so
				// the probe child ends itself decisively.
				std::fflush(stdout);
				::exit(0);
			}
		});
		timer->start();
	});
}

bool dialogSeen = false;

void run()
{
	const auto args = QCoreApplication::arguments();
	if (args.contains("-multiInst"))
	{
		childReport();
		return;
	}
	if (qgetenv("NPP_TEST_MOVEONLY") == "1")
	{
		// The last document of the window moves out: the window itself must
		// close exactly like the original — the process simply ends.
		QTimer::singleShot(1200, qApp, [] {
			auto &win = *mainWindow();
			trigger(win, IDM_VIEW_GOTO_NEW_INSTANCE);
		});
		return;
	}
	QTimer::singleShot(1200, qApp, [] {
		auto &win = *mainWindow();
		// The driver passes two files; the fixture is the FIRST tab — make it
		// unambiguously current (startup activates the last one).
		win.findChild<QTabWidget *>("mainDocumentTabs")->setCurrentIndex(0);
		QCoreApplication::processEvents();
		if (!win.isVisible() && qgetenv("QT_QPA_PLATFORM") != "offscreen")
			std::fprintf(stderr, "WARN new-instance: window not visible\n");
		auto *page = editor(win);
		const QString dir = QString::fromUtf8(qgetenv("NPP_TEST_DIR"));
		// The driver started the editor with the fixture file as its argument:
		// a clean, named document — both commands must be enabled.
		const bool gotoOk = action(win, IDM_VIEW_GOTO_NEW_INSTANCE).isEnabled();
		const bool loadOk = action(win, IDM_VIEW_LOAD_IN_NEW_INSTANCE).isEnabled();
		check(gotoOk && loadOk, "clean named document: both instance commands enabled");
		// Dirty it: both commands must go off (Notepad_plus.cpp:2826-2827).
		page->sends(SCI_INSERTTEXT, 0, "x");
		QCoreApplication::processEvents();
		check(!action(win, IDM_VIEW_GOTO_NEW_INSTANCE).isEnabled() && !action(win, IDM_VIEW_LOAD_IN_NEW_INSTANCE).isEnabled(),
			"dirty document: both instance commands disabled");
		page->send(SCI_UNDO);
		QCoreApplication::processEvents();
		check(action(win, IDM_VIEW_GOTO_NEW_INSTANCE).isEnabled(), "undirtied document: commands enabled again");
		// Untitled tab: disabled.
		trigger(win, IDM_FILE_NEW);
		check(!action(win, IDM_VIEW_GOTO_NEW_INSTANCE).isEnabled() && !action(win, IDM_VIEW_LOAD_IN_NEW_INSTANCE).isEnabled(),
			"untitled document: both instance commands disabled");
		trigger(win, IDM_FILE_CLOSE);
		QCoreApplication::processEvents();
		win.findChild<QTabWidget *>("mainDocumentTabs")->setCurrentIndex(0);
		QCoreApplication::processEvents();
		page = editor(win);
		check(action(win, IDM_VIEW_GOTO_NEW_INSTANCE).isEnabled(), "back on the named document: enabled");

		// Explicitly chosen language + caret position to travel with the file.
		// Python is chosen by hand through the real menu command.
		trigger(win, IDM_LANG_PYTHON);
		// caret to line 3 ("gamma"), column 4: byte position of line start +3
		const auto lineStart = page->send(SCI_POSITIONFROMLINE, 2);
		page->send(SCI_SETSEL, lineStart + 3, lineStart + 3);
		const int tabsBefore = win.findChild<QTabWidget *>("mainDocumentTabs")->count();

		// LOAD: opens in a second instance, the source tab stays.
		trigger(win, IDM_VIEW_LOAD_IN_NEW_INSTANCE);
		QString docPath;
		{
			// recover the exact path the editor holds for this document: it is the fixture argument.
			docPath = QString::fromUtf8(qgetenv("NPP_TEST_DOC"));
		}
		QStringList childArgs;
		for (int i = 0; i < 30 && childArgs.isEmpty(); ++i)
		{
			pump(200);
			childArgs = findInstance(docPath);
		}
		check(!childArgs.isEmpty(), "LOAD: second instance process started with -multiInst -nosession");
		if (!childArgs.isEmpty())
		{
			const auto langArg = childArgs.filter(QRegularExpression("^-l[a-z]"));
			const auto lineArg = childArgs.filter(QRegularExpression("^-n[0-9]"));
			const auto colArg = childArgs.filter(QRegularExpression("^-c[0-9]"));
			check(langArg.size() == 1 && langArg.first() == "-lpython", "LOAD handoff: explicitly chosen language -lpython");
			check(lineArg.size() == 1 && lineArg.first() == "-n3", "LOAD handoff: 1-based line -n3");
			check(colArg.size() == 1 && colArg.first() == "-c4", "LOAD handoff: 1-based column -c4");
			check(childArgs.first().endsWith("npp-linux-preview") || childArgs.first().contains("npp"),
				"LOAD handoff: real editor binary is the launcher");
		}
		pump(600);
		check(win.findChild<QTabWidget *>("mainDocumentTabs")->count() == tabsBefore,
			"LOAD: source document stays open in the first instance");

		// The child's own report: caret line/column as delivered by -n/-c.
		const QString report = QString::fromUtf8(qgetenv("NPP_TEST_CHILD_REPORT"));
		QString received;
		for (int i = 0; i < 60 && !received.contains("caret="); ++i)
		{
			pump(200);
			QFile f(report);
			if (f.open(QIODevice::ReadOnly))
				received = QString::fromUtf8(f.readAll());
		}
		check(received.contains("line=3") && received.contains("col=4"), "child instance: caret delivered at the exact line/column");
		check(received.contains("len=17"), "child instance: document bytes complete");
		check(received.contains("caret=stable"), "child instance: user input never repositioned by pending startup events");

		// --- View in browser ---
		// The fixture document is still named and clean; the disk file is what opens.
		const QString logDir = QString::fromUtf8(qgetenv("NPP_TEST_BROWSERLOG"));
		const auto readLog = [&logDir](const char *name) {
			QFile f(logDir + "/" + name);
			if (!f.open(QIODevice::ReadOnly))
				return QString();
			return QString::fromUtf8(f.readAll());
		};
		for (int id : {IDM_VIEW_IN_FIREFOX, IDM_VIEW_IN_CHROME, IDM_VIEW_IN_EDGE, IDM_VIEW_IN_IE})
			check(action(win, id).isEnabled(), "browser commands enabled for existing file");

		trigger(win, IDM_VIEW_IN_FIREFOX);
		pump(900);
		const QString ff = readLog("firefox.log");
		// The forwarding-style registration Exec="<prog>" @@u %u @@ must receive
		// the file exactly at the field code's own position — the same sequence
		// gio launch produces.
		check(ff == "argc=3\n@@u\n" + docPath + "\n@@\n", "firefox desktop forwarding: document at the exact field-code position");

		trigger(win, IDM_VIEW_IN_CHROME);
		pump(700);
		check(readLog("chrome.log") == "argc=1\n" + docPath + "\n", "chrome PATH fallback: exactly one argument, the document path verbatim");

		// Edge/IE are not registered in the test PATH: the original's honest
		// localized box must appear. A closer timer answers it inside the
		// nested dialog loop.
		QTimer::singleShot(500, qApp, [] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *box = qobject_cast<QMessageBox *>(widget))
					if (box->isVisible() && !box->text().isEmpty())
					{
						dialogSeen = true;
						box->done(0);
					}
		});
		trigger(win, IDM_VIEW_IN_IE);
		pump(900);
		check(dialogSeen, "IE unavailable: the original localized cannot-be-found dialog appears");
		check(readLog("firefox.log") == "argc=3\n@@u\n" + docPath + "\n@@\n" && readLog("edge.log").isEmpty(),
			"missing programs are never substituted by another browser");

		// Unsaved edits: the command still opens the DISK file — enabled.
		page->sends(SCI_INSERTTEXT, 0, "z");
		QCoreApplication::processEvents();
		check(action(win, IDM_VIEW_IN_FIREFOX).isEnabled(), "browser command enabled with unsaved edits (disk file opens)");
		page->send(SCI_UNDO);
		QCoreApplication::processEvents();

		// Untitled document: browser commands disabled.
		trigger(win, IDM_FILE_NEW);
		check(!action(win, IDM_VIEW_IN_FIREFOX).isEnabled() && !action(win, IDM_VIEW_IN_IE).isEnabled(),
			"untitled document: browser commands disabled");
		trigger(win, IDM_FILE_CLOSE);

		// External interference during a move: the receiver can only ever load
		// what is on disk NOW, so when the file was moved away or replaced
		// underneath us, the acknowledgement can never match the document in
		// memory and this window MUST keep its original — the exact regression
		// the independent acceptance reproduced on both servers.
		{
			auto *tabs = win.findChild<QTabWidget *>("mainDocumentTabs");
			// The second fixture is still a clean named document here.
			const QString doc2 = QString::fromUtf8(qgetenv("NPP_TEST_DOC2"));
			const QString stash = doc2 + ".moved-away";
			for (int i = 0; i < tabs->count(); ++i)
				tabs->setCurrentIndex(i); // settle on the last tab — doc2
			QCoreApplication::processEvents();
			const int beforeMove = tabs->count();
			// The file watcher is expected to notice the interference and ask
			// inside its own nested dialog loop — only a timer can answer there.
			// The answer preserving the in-memory original is always "No".
			auto *watcher = new QTimer(qApp);
			watcher->setInterval(120);
			QObject::connect(watcher, &QTimer::timeout, qApp, [] {
				for (auto *widget : QApplication::topLevelWidgets())
					if (auto *box = qobject_cast<QMessageBox *>(widget))
						if (box->isVisible() && box->button(QMessageBox::No))
							box->done(QMessageBox::No);
			});
			watcher->start();
			// The transfer targets the page by identity, not focus — so the
			// probe steps away to another tab: the file watcher's default
			// scope is the current document only, and the interference stays
			// a pure transfer-mechanism test exactly like the acceptance
			// scenario, where the watcher cache had not yet updated.
			// Case 1: the file disappears right before the command.
			QFile::rename(doc2, stash);
			trigger(win, IDM_VIEW_GOTO_NEW_INSTANCE);
			tabs->setCurrentIndex(0);
			for (int i = 0; i < 12; ++i) pump(200);
			check(tabs->count() == beforeMove, "move with the file externally missing: source document preserved");
			// Case 2: the file is replaced by different bytes.
			QFile::rename(stash, doc2);
			{
				QFile f(doc2);
				if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
				{
					f.write("replaced-by-another-revision\n");
					f.close();
				}
			}
			tabs->setCurrentIndex(tabs->count() - 1);
			QCoreApplication::processEvents();
			trigger(win, IDM_VIEW_GOTO_NEW_INSTANCE);
			tabs->setCurrentIndex(0);
			for (int i = 0; i < 12; ++i) pump(200);
			check(tabs->count() == beforeMove, "move with the file externally replaced: source document preserved");

			// The in-memory original is intact and still editable — read the
			// page directly: re-activating the tab would itself wake the file
			// watcher, which is not what this transfer check is about.
			auto *victim = static_cast<ScintillaEditBase *>(tabs->widget(tabs->count() - 1));
			check(victim && victim->send(SCI_GETLENGTH) == 5, "interference cases: in-memory bytes of the original intact");
		}

		// Edit-and-save DURING a transfer: the user types and saves while the
		// receiver is still starting — the version the transfer captured is
		// gone, so the tab must stay even though the buffer is clean again.
		{
			auto *tabs = win.findChild<QTabWidget *>("mainDocumentTabs");
			tabs->setCurrentIndex(0);
			QCoreApplication::processEvents();
			const int beforeCount = tabs->count();
			trigger(win, IDM_VIEW_GOTO_NEW_INSTANCE);
			auto *edited = editor(win);
			edited->sends(SCI_INSERTTEXT, 0, "u");
			trigger(win, IDM_FILE_SAVE);
			QCoreApplication::processEvents();
			for (int i = 0; i < 40; ++i)
			{
				pump(200);
				if (tabs->count() != beforeCount)
					break;
			}
			check(tabs->count() == beforeCount, "edit-and-save during the transfer: newer saved version is never closed");
			// restore the fixture bytes for the final successful move
			edited->send(SCI_SETSAVEPOINT); // content already saved with the extra char
		}

				// GOTO (move): the source tab closes in this window. An untitled tab
		// keeps the window alive so the rest of the probe can run; the genuine
		// last-document window close is verified by the driver's MOVEONLY pass.
		trigger(win, IDM_FILE_NEW);
		win.findChild<QTabWidget *>("mainDocumentTabs")->setCurrentIndex(0);
		QCoreApplication::processEvents();
		const int tabsAtMove = win.findChild<QTabWidget *>("mainDocumentTabs")->count();
		trigger(win, IDM_VIEW_GOTO_NEW_INSTANCE);
		// The close is confirmed by the receiver actually loading the same
		// revision — that handshake takes a process start, not milliseconds.
		int tabsAfter = win.findChild<QTabWidget *>("mainDocumentTabs")->count();
		for (int i = 0; i < 50 && tabsAfter != tabsAtMove - 1; ++i)
		{
			pump(200);
			tabsAfter = win.findChild<QTabWidget *>("mainDocumentTabs")->count();
		}
		check(tabsAfter == tabsAtMove - 1, "GOTO move: source document closed in the first instance once the receiver confirmed the same revision");

		std::printf(failures ? "FAILURES %d\n" : "ALL PASS\n", failures);
		std::fflush(stdout);
		// A stray modal dialog (the file watcher can still be inside its own
		// nested loop) must never turn the probe into a timeout: the report
		// is printed, the exit code carries the verdict.
		::exit(failures ? 1 : 0);
	});
}

void schedule() { QTimer::singleShot(600, run); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
