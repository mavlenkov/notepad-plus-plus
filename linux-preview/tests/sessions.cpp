#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QLabel>
#include <QThread>
#include <QFile>
#include <QFileDialog>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>
#include <initializer_list>

namespace {
const QString cleanName = QStringLiteral("внешний.txt");
const QString editedName = QStringLiteral("правки.txt");
const QString draftName = QStringLiteral("новый 1");
const QByteArray draft = u8"draft 🌍\r\nещё строка\r\n";
const QByteArray original = "alpha\r\nbeta\r\n";
const QByteArray edit = u8"изменено\r\n";
const QByteArray latest = u8"последняя правка";

void require(bool ok, const char *message)
{
	if (!ok)
		qFatal("Session stage %s: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), message);
}

QByteArray bytes(const QString &name)
{
	QFile file(name);
	require(file.open(QIODevice::ReadOnly), "open test document");
	return file.readAll();
}

QByteArray text(const ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void append(ScintillaEditBase &page, const QByteArray &extra)
{
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.sends(SCI_ADDTEXT, extra.size(), extra.constData());
}

void command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id && action->isEnabled())
		{
			action->trigger();
			return;
		}
	qFatal("Missing enabled menu command %d", id);
}

void closeWindow(QMainWindow &window)
{
	QTimer::singleShot(0, &window, [] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (dialog)
			qFatal("Unexpected exit dialog: %s", qPrintable(dialog->text()));
	});
	require(window.close(), "normal window close accepted");
}

void answerCommand(QMainWindow &window, int id, std::initializer_list<QMessageBox::ButtonRole> roles)
{
	bool answered = false;
	QTimer guard;
	guard.setSingleShot(true);
	QObject::connect(&guard, &QTimer::timeout, [&] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		require(dialog, "expected a confirmation dialog");
		for (const auto role : roles)
			for (auto *button : dialog->buttons())
				if (dialog->buttonRole(button) == role)
				{
					answered = true;
					button->click();
					return;
				}
		qFatal("Missing requested response in dialog: %s", qPrintable(dialog->text()));
	});
	guard.start(0);
	command(window, id);
	require(answered, "command asked before changing or closing a document");
}

ScintillaEditBase &pageAt(QTabWidget &tabs, int index)
{
	auto *page = qobject_cast<ScintillaEditBase *>(tabs.widget(index));
	require(page, "Scintilla editor at requested tab index");
	return *page;
}

void makeChanges(QMainWindow &window, QTabWidget &tabs)
{
	require(tabs.count() == 2 && tabs.tabText(0) == cleanName && tabs.tabText(1) == editedName,
		"command line opened the two original files in order");
	tabs.setCurrentIndex(0);
	pageAt(tabs, 0).send(SCI_SETSEL, 1, 5);
	tabs.setCurrentIndex(1);
	auto &edited = pageAt(tabs, 1);
	require(text(edited) == original, "original named document loaded");
	append(edited, edit);
	command(window, IDM_FILE_NEW);
	require(tabs.count() == 3 && tabs.tabText(2) == draftName, "new untitled document");
	auto &untitled = pageAt(tabs, 2);
	append(untitled, draft);
	untitled.send(SCI_SETSEL, 5, 1);
	tabs.setCurrentIndex(1);
	// Finish pending tab-switch snapshots before making the last in-place edit.
	QCoreApplication::processEvents();
	append(edited, latest);
	edited.send(SCI_SETSEL, 9, 2);
	require(window.isWindowModified(), "last active file has pending edits");
}

void verifyRestored(QMainWindow &window, QTabWidget &tabs)
{
	require(tabs.count() == 3 && tabs.currentIndex() == 1, "restored tab count and active middle tab");
	require(window.windowFilePath() == QDir::current().absoluteFilePath(editedName) && window.isWindowModified(),
		"active tab still points to the original path and is marked modified");
	require(tabs.tabText(0) == cleanName && tabs.tabText(1) == editedName + '*' && tabs.tabText(2) == draftName + '*',
		"tab order, draft number and modified indicators");
	const auto &clean = pageAt(tabs, 0);
	const auto &edited = pageAt(tabs, 1);
	const auto &untitled = pageAt(tabs, 2);
	require(text(clean) == bytes(cleanName), "clean file is reopened from its current bytes on disk");
	require(text(edited) == original + edit + latest && text(untitled) == draft, "both unsaved documents recovered exactly");
	require(clean.send(SCI_GETANCHOR) == 1 && clean.send(SCI_GETCURRENTPOS) == 5, "selection on clean file");
	require(edited.send(SCI_GETANCHOR) == 9 && edited.send(SCI_GETCURRENTPOS) == 2, "backward selection on active file");
	require(untitled.send(SCI_GETANCHOR) == 5 && untitled.send(SCI_GETCURRENTPOS) == 1, "backward selection on draft");
}

void divergenceStage(QMainWindow &window, QTabWidget &tabs, bool restart)
{
	auto &page = pageAt(tabs, 0);
	const QByteArray replacement = "replacement on disk\n";
	bool answered = false;
	QTimer observer;
	QObject::connect(&observer, &QTimer::timeout, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box)
			return;
		require(!restart && !answered && box->text().contains(editedName), "ask only for a new disk revision");
		answered = true;
		box->button(QMessageBox::No)->click();
	});
	if (!restart)
	{
		QFile file(editedName);
		require(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(replacement) == replacement.size(),
			"replace clean file");
	}
	observer.start(1);
	qApp->applicationStateChanged(Qt::ApplicationActive);
	QCoreApplication::processEvents();
	observer.stop();
	require(answered != restart && window.isWindowModified() && text(page) == original && bytes(editedName) == replacement,
		"retained buffer with no text edits stays dirty and keeps its bytes");
	if (restart)
	{
		append(page, edit);
		page.send(SCI_UNDO);
		require(window.isWindowModified() && text(page) == original, "Undo preserves recovered divergence");
		answerCommand(window, IDM_FILE_SAVE, {QMessageBox::NoRole});
		require(bytes(editedName) == replacement, "save still checks the original disk revision");
		answerCommand(window, IDM_FILE_SAVE, {QMessageBox::YesRole});
		require(!window.isWindowModified() && bytes(editedName) == original, "approved save resynchronizes the recovered file");
	}
}

void monitoringSession(QMainWindow &window, QTabWidget &main, const QByteArray &stage)
{
	if (stage == "monitor-literal")
	{
		require(main.count() == 1 && main.tabText(0) == "-monitor" && !pageAt(main, 0).send(SCI_GETREADONLY),
			"-- opens a file literally named -monitor for editing");
		return;
	}
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	require(main.count() == 2 && sub, "both command-line files are present");
	if (stage != "monitor-save")
	{
		require(sub->count() == 1 && pageAt(main, 0).send(SCI_GETREADONLY) &&
			!pageAt(main, 1).send(SCI_GETREADONLY) && !pageAt(*sub, 0).send(SCI_GETREADONLY),
			"restart restores the manual lock and both writable copies of the former monitor");
		return;
	}
	require(pageAt(main, 0).send(SCI_GETREADONLY) && pageAt(main, 1).send(SCI_GETREADONLY),
		"-monitor started watching every named file");
	main.setCurrentIndex(0);
	command(window, IDM_VIEW_MONITORING);
	require(!pageAt(main, 0).send(SCI_GETREADONLY), "stopping a command-line monitor unlocks its buffer");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	main.setCurrentIndex(1);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	require(sub->count() == 1 && pageAt(*sub, 0).send(SCI_GETREADONLY), "the cloned log is also protected");
	QTimer::singleShot(0, [] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		require(dialog, "Save Session opens the file chooser");
		dialog->selectFile(QDir::current().absoluteFilePath("logs.xml"));
		QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
	});
	command(window, IDM_FILE_SAVESESSION);
}

void encodingSession(QMainWindow &window, QTabWidget &tabs, const QByteArray &stage)
{
	const auto displayed = QByteArray(u8"Ã©");
	auto *charset = window.findChild<QLabel *>("statusCharset");
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	require(tabs.count() == 1 && sub && sub->count() == 1 && charset, "shared encoded file in both views");
	auto &page = pageAt(tabs, 0);
	require(page.send(SCI_GETDOCPOINTER) == pageAt(*sub, 0).send(SCI_GETDOCPOINTER), "one decoded document for both views");
	if (stage == "encoding-recovered")
	{
		require(charset->text() == "UTF-8" && window.isWindowModified() && !page.send(SCI_GETMODIFY),
			"a pending conversion survives restart with a clean text save point");
		require(text(page) == displayed + u8"€", "backup contains the visible characters");
		command(window, IDM_FILE_SAVE);
		require(bytes("ambiguous.txt") == text(page) && !window.isWindowModified(), "recovered conversion writes actual UTF-8");
		return;
	}
	require(charset->text() == "Windows-1252" && text(page) == displayed && !window.isWindowModified(),
		"explicit Windows code page overrides valid UTF-8 in both session formats");
	if (stage == "encoding-import")
	{
		QTimer::singleShot(0, [] {
			auto *chooser = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
			require(chooser, "Save Session As file chooser");
			chooser->selectFile(QDir::current().absoluteFilePath("exported.xml"));
			QMetaObject::invokeMethod(chooser, "accept", Qt::DirectConnection);
		});
		command(window, IDM_FILE_SAVESESSION);
		return;
	}
	command(window, IDM_VIEW_MONITORING);
	QFile file("ambiguous.txt");
	require(file.open(QIODevice::Append) && file.write("\x80", 1) == 1, "append a single Windows-1252 euro sign");
	file.close();
	QElapsedTimer clock;
	clock.start();
	while (text(page) != displayed + u8"€" && clock.elapsed() < 5000)
	{
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
		QThread::msleep(5);
	}
	require(text(page) == displayed + u8"€" && charset->text() == "Windows-1252", "monitor retains the selected decoder");
	command(window, IDM_VIEW_MONITORING);
	command(window, IDM_FORMAT_CONV2_AS_UTF_8);
	require(window.isWindowModified() && !page.send(SCI_GETMODIFY), "only the save encoding changed");
}

void ambiguousBytesSession(QMainWindow &window, QTabWidget &tabs, bool restart)
{
	require(tabs.count() == 1, "one Windows-932 file");
	auto &page = pageAt(tabs, 0);
	if (!restart)
	{
		command(window, IDM_FORMAT_SHIFT_JIS);
		require(text(page) == u8"ⅰ" && !window.isWindowModified(), "display the noncanonical CP932 input");
		append(page, "!");
		return;
	}
	require(text(page) == u8"ⅰ!" && window.isWindowModified(), "recover the edit and its source encoding");
	answerCommand(window, IDM_FILE_SAVE, {QMessageBox::AcceptRole});
	require(bytes("alias.txt") == QByteArray::fromHex("eeef") && window.isWindowModified(),
		"the restored byte-roundtrip guard protects the original after restart");
	command(window, IDM_FORMAT_CONV2_AS_UTF_8);
	command(window, IDM_FILE_SAVE);
	require(bytes("alias.txt") == u8"ⅰ!" && !window.isWindowModified(), "explicit conversion saves the recovered text");
}

void paint(ScintillaEditBase &page)
{
	require(page.isVisible(), "can paint the active editor");
	QEventLoop loop;
	QTimer timeout;
	QObject::connect(&timeout, &QTimer::timeout, &loop, [] { qFatal("No Scintilla paint on private display"); });
	QObject::connect(&page, &ScintillaEditBase::painted, &loop, &QEventLoop::quit);
	timeout.start(3000);
	page.viewport()->update();
	loop.exec();
}

void viewIs(ScintillaEditBase &page, sptr_t docLine, sptr_t subLine, sptr_t horizontal)
{
	paint(page);
	paint(page);
	const auto display = page.send(SCI_GETFIRSTVISIBLELINE);
	const auto line = page.send(SCI_DOCLINEFROMVISIBLE, display);
	const auto offset = display - page.send(SCI_VISIBLEFROMDOCLINE, line);
	const auto x = page.send(SCI_GETXOFFSET);
	if (line != docLine || offset != subLine || x != horizontal)
		qFatal("Session stage %s: viewport line/subline/x %lld/%lld/%lld, expected %lld/%lld/%lld",
			qgetenv("NPP_SESSION_TEST_STAGE").constData(), qlonglong(line), qlonglong(offset), qlonglong(x),
			qlonglong(docLine), qlonglong(subLine), qlonglong(horizontal));
}

void viewportStage(QMainWindow &window, QTabWidget &tabs, const QByteArray &stage)
{
	constexpr int wideLine = 1123, wrappedLine = 493, horizontal = 407, subLine = 2;
	require(tabs.count() == 2, "large plain file and wrapped Rust file");
	auto &wide = pageAt(tabs, 0);
	auto &wrapped = pageAt(tabs, 1);
	if (stage == "viewport-quick-close")
	{
		require(tabs.currentIndex() == 0 && !wrapped.isVisible(), "wrapped file stays in the background");
		return;
	}
	if (stage == "viewport-user-scroll")
	{
		require(tabs.currentIndex() == 0 && !wrapped.isVisible(), "second file has not been shown");
		tabs.setCurrentIndex(1);
		constexpr int newTop = 689;
		const auto position = wrapped.send(SCI_POSITIONFROMLINE, newTop + 2);
		wrapped.send(SCI_GOTOPOS, position);
		wrapped.sends(SCI_ADDTEXT, 1, "x");
		wrapped.send(SCI_SETFIRSTVISIBLELINE, wrapped.send(SCI_VISIBLEFROMDOCLINE, newTop));
		viewIs(wrapped, newTop, 0, 0);
		require(wrapped.send(SCI_GETCURRENTPOS) == position + 1 && window.isWindowModified(),
			"edits before paint retain the new caret and viewport");
		return;
	}
	if (stage == "viewport-save")
	{
		tabs.setCurrentIndex(0);
		paint(wide);
		wide.send(SCI_GOTOPOS, wide.send(SCI_POSITIONFROMLINE, wideLine + 3) + 63);
		wide.send(SCI_SETSCROLLWIDTH, 5000);
		wide.send(SCI_SETFIRSTVISIBLELINE, wideLine);
		wide.send(SCI_SETXOFFSET, horizontal);
		viewIs(wide, wideLine, 0, horizontal);
		tabs.setCurrentIndex(1);
		command(window, IDM_VIEW_WRAP);
		wrapped.send(SCI_COLOURISE, 0, -1);
		for (const int header : {8, 84, 436})
			wrapped.send(SCI_FOLDLINE, header, SC_FOLDACTION_CONTRACT);
		wrapped.send(SCI_GOTOPOS, wrapped.send(SCI_POSITIONFROMLINE, wrappedLine + 1));
		wrapped.send(SCI_SETFIRSTVISIBLELINE, wrapped.send(SCI_VISIBLEFROMDOCLINE, wrappedLine));
		paint(wrapped);
		require(wrapped.send(SCI_WRAPCOUNT, wrappedLine) > subLine, "long Rust source line wraps at least three times");
		wrapped.send(SCI_SETFIRSTVISIBLELINE, wrapped.send(SCI_VISIBLEFROMDOCLINE, wrappedLine) + subLine);
	}
	else if (stage == "viewport-active-plain")
	{
		require(tabs.currentIndex() == 0, "plain tab active after restart");
		viewIs(wide, wideLine, 0, horizontal);
		tabs.setCurrentIndex(1);
	}
	else
		require(stage == "viewport-active-wrapped" && tabs.currentIndex() == 1, "wrapped tab active after restart");
	require(wrapped.send(SCI_GETWRAPMODE) == SC_WRAP_WORD, "word wrap restored on this file");
	for (const int header : {8, 84, 436})
		require(!wrapped.send(SCI_GETFOLDEXPANDED, header) && !wrapped.send(SCI_GETLINEVISIBLE, header + 1),
			"folds before the visible region are collapsed");
	viewIs(wrapped, wrappedLine, subLine, 0);
	if (stage != "viewport-save")
	{
		tabs.setCurrentIndex(0);
		viewIs(wide, wideLine, 0, horizontal);
		tabs.setCurrentIndex(1);
		viewIs(wrapped, wrappedLine, subLine, 0);
		tabs.setCurrentIndex(0);
	}
}

void selectionStage(QTabWidget &tabs, bool prepare)
{
	const int modes[] = {SC_SEL_STREAM, SC_SEL_RECTANGLE, SC_SEL_LINES, SC_SEL_THIN};
	require(tabs.count() == 4, "one document for each native selection mode");
	for (int i = 0; i < tabs.count(); ++i)
	{
		tabs.setCurrentIndex(i);
		auto &page = pageAt(tabs, i);
		const auto mode = modes[i];
		const auto anchor = mode == SC_SEL_LINES ? page.send(SCI_GETLINEENDPOSITION, 3) : page.send(SCI_POSITIONFROMLINE, 3) + 4;
		const int column = mode == SC_SEL_LINES ? 0 : (mode == SC_SEL_THIN ? 4 : 1);
		const auto caret = page.send(SCI_POSITIONFROMLINE, 1) + column;
		auto select = [&] {
			page.send(SCI_CLEARSELECTIONS);
			page.send(SCI_CHANGESELECTIONMODE, mode);
			page.send(SCI_SETANCHOR, anchor);
			page.send(SCI_SETCURRENTPOS, caret);
		};
		if (prepare)
			select();
		if (page.send(SCI_GETSELECTIONMODE) != mode || page.send(SCI_GETMOVEEXTENDSSELECTION)
			|| page.send(SCI_GETANCHOR) != anchor || page.send(SCI_GETCURRENTPOS) != caret)
			qFatal("Session stage %s: selection mode %d restored as %lld, extend=%lld, anchor/caret=%lld/%lld, expected %lld/%lld",
				qgetenv("NPP_SESSION_TEST_STAGE").constData(), mode, qlonglong(page.send(SCI_GETSELECTIONMODE)),
				qlonglong(page.send(SCI_GETMOVEEXTENDSSELECTION)), qlonglong(page.send(SCI_GETANCHOR)),
				qlonglong(page.send(SCI_GETCURRENTPOS)), qlonglong(anchor), qlonglong(caret));
		auto state = [&] {
			return QByteArray::number(page.send(SCI_GETSELECTIONMODE)) + ' ' + QByteArray::number(page.send(SCI_GETANCHOR)) + ' '
				+ QByteArray::number(page.send(SCI_GETCURRENTPOS)) + ' ' + QByteArray::number(page.send(SCI_GETMOVEEXTENDSSELECTION));
		};
		QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
		QApplication::sendEvent(&page, &right);
		const auto after = state();
		if (mode == SC_SEL_STREAM)
			require(page.send(SCI_GETSELECTIONEMPTY), "ordinary Right key collapses a stream selection");
		const auto name = QStringLiteral("right-%1.txt").arg(mode);
		if (prepare)
		{
			QFile expected(name);
			require(expected.open(QIODevice::WriteOnly) && expected.write(after) == after.size(),
				"record ordinary Right-key behaviour for each selection mode");
			select();
		}
		else if (bytes(name) != after)
			qFatal("Right key after restore, mode %d: resulting state %s, expected %s", mode, after.constData(), bytes(name).constData());
	}
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	require(window, "main window exists");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	require(tabs, "document tabs exist");
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (stage.startsWith("alias-"))
		ambiguousBytesSession(*window, *tabs, stage == "alias-recovered");
	else if (stage.startsWith("encoding-"))
		encodingSession(*window, *tabs, stage);
	else if (stage.startsWith("monitor-"))
		monitoringSession(*window, *tabs, stage);
	else if (stage == "retain-external-change" || stage == "recover-external-change")
		divergenceStage(*window, *tabs, stage == "recover-external-change");
	else if (stage.startsWith("viewport-"))
		viewportStage(*window, *tabs, stage);
	else if (stage == "selections-save" || stage == "selections-open")
		selectionStage(*tabs, stage == "selections-save");
	else if (stage == "edit-close" || stage == "edit-crash")
	{
		makeChanges(*window, *tabs);
		if (stage == "edit-crash")
		{
			// The parent waits for the backup referenced by session.xml before sending SIGKILL.
			return;
		}
	}
	else if (stage == "no-session" || stage == "demo" || stage == "empty")
	{
		const bool demo = stage == "demo";
		require(tabs->count() == 1 && tabs->tabText(0) == (demo ? QStringLiteral("пример.rs") : draftName),
			"isolated or empty startup has the expected tab");
		require(text(pageAt(*tabs, 0)).isEmpty() == !demo && !window->isWindowModified(), "initial document content");
	}
	else if (stage == "only-clean")
	{
		require(tabs->count() == 1 && tabs->tabText(0) == cleanName && text(pageAt(*tabs, 0)) == bytes(cleanName),
			"manually discarded documents stay closed");
		command(*window, IDM_FILE_CLOSE);
	}
	else if (stage == "ask-on-exit")
	{
		require(tabs->count() == 2 && tabs->currentIndex() == 1, "opened files for preferences test");
		append(pageAt(*tabs, 1), edit);
		answerCommand(*window, IDM_FILE_EXIT, {QMessageBox::RejectRole});
		require(window->isVisible() && window->isWindowModified() && text(pageAt(*tabs, 1)) == original + edit,
			"cancelled exit leaves the editor and edits intact");
		answerCommand(*window, IDM_FILE_EXIT, {QMessageBox::DestructiveRole, QMessageBox::NoRole});
		require(!window->isVisible(), "exit accepted after explicit discard");
		return;
	}
	else if (stage == "remember-paths")
	{
		require(tabs->count() == 2 && tabs->tabText(0) == cleanName && tabs->tabText(1) == editedName,
			"session remembers named files with periodic backups disabled");
		require(!window->isWindowModified() && text(pageAt(*tabs, 1)) == original, "discarded text was not recovered");
	}
	else
	{
		verifyRestored(*window, *tabs);
		if (stage == "cancel")
		{
			tabs->setCurrentIndex(2);
			answerCommand(*window, IDM_FILE_CLOSE, {QMessageBox::RejectRole});
			require(tabs->count() == 3 && tabs->currentIndex() == 2 && text(pageAt(*tabs, 2)) == draft,
				"cancel keeps the active draft and every byte");
			tabs->setCurrentIndex(1);
		}
		else if (stage == "discard")
		{
			for (const int i : {2, 1})
			{
				tabs->setCurrentIndex(i);
				answerCommand(*window, IDM_FILE_CLOSE, {QMessageBox::DestructiveRole, QMessageBox::NoRole});
				require(tabs->count() == i, "confirmed discard closed exactly one document");
			}
		}
		else if (stage == "conflict")
		{
			const auto external = bytes(editedName);
			answerCommand(*window, IDM_FILE_SAVE, {QMessageBox::NoRole, QMessageBox::RejectRole});
			require(window->isWindowModified() && bytes(editedName) == external,
				"declining overwrite preserves the external file and unsaved edits");
			answerCommand(*window, IDM_FILE_SAVE, {QMessageBox::YesRole, QMessageBox::AcceptRole});
			require(!window->isWindowModified() && bytes(editedName) == original + edit + latest,
				"explicit approval saves recovered bytes to the named file");
		}
		else
			require(stage == "restored", "known fixture stage");
	}
	closeWindow(*window);
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
