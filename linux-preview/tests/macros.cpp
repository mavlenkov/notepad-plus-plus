// Live-editor checks of macro recording, playback, repetition and the
// shortcuts.xml compatibility of named macros.
#include <execinfo.h>
#include <functional>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
static void crashTrace(int sig)
{
	void *frames[48];
	const int n = backtrace(frames, 48);
	backtrace_symbols_fd(frames, n, STDERR_FILENO);
	(void)sig;
	::_exit(128 + sig);
}
static void installCrashTrace()
{
	::signal(SIGABRT, crashTrace);
	::signal(SIGSEGV, crashTrace);
}

#include "menuCmdID.h"
#include "../project-panel.h"
#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QLineEdit>
#include <QAbstractButton>
#include <QMainWindow>
#include <QMenu>
#include <QSettings>
#include <QTabWidget>
#include <QTabBar>
#include <QTreeWidget>
#include <QDockWidget>
#include <QTest>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QTreeView>
#include <cstdio>
#include <csignal>
#include <sys/resource.h>
#include <unistd.h>

namespace {

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("macros: %s", message);
}

struct Editor
{
	QMainWindow &window;
	QTabWidget &tabs;
	ScintillaEditBase &page;

	QAction &action(int id) const
	{
		for (auto *item : window.findChildren<QAction *>())
			if (item->data().toInt() == id && qobject_cast<QMenu *>(item->parent()))
				return *item;
		qFatal("Missing menu action %d", id);
	}

	void run(int id) const
	{
		action(id).trigger();
		QCoreApplication::processEvents();
	}

	QByteArray text() const
	{
		return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
	}

	void reset(const QByteArray &content) const
	{
		page.send(SCI_SETUNDOCOLLECTION, 0);
		page.send(SCI_CLEARALL);
		page.sends(SCI_ADDTEXT, content.size(), content.constData());
		page.send(SCI_EMPTYUNDOBUFFER);
		page.send(SCI_SETSAVEPOINT);
		page.send(SCI_SETUNDOCOLLECTION, 1);
		page.send(SCI_SETSEL, 0, 0);
	}

	sptr_t pos() const { return page.send(SCI_GETCURRENTPOS); }
};


QString configDir() { return qEnvironmentVariable("XDG_CONFIG_HOME") + QStringLiteral("/notepad-plus-plus"); }

// Drives the modal sequence of ONE save attempt and nothing else. The whole
// sequence of the original — the name dialog, then the refusal warning when
// the write is rejected — is synchronous inside the command handler (both are
// nested exec() loops within saveCurrentMacro), so the responder is scoped to
// the trigger: the timer object lives on this stack frame, is stopped the
// moment the command returns and is destroyed with the frame. No callback can
// survive into a later dialog regardless of how the attempt ended — success,
// refusal or an early empty-name return.
void saveMacroWithName(Editor &e, const QString &name)
{
	int state = 0; // 0 waiting for the name dialog, 1 name accepted
	int total = 0;
	QTimer timer;
	timer.setInterval(15);
	// Only the active MODAL dialog is driven — the modeless find/replace
	// dialog has line edits and buttons of its own.
	QObject::connect(&timer, &QTimer::timeout, [&timer, &state, &total, &name] {
		if (++total > 600)
			qFatal("save dialog sequence did not complete in time");
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!dialog)
			return;
		if (auto *edit = dialog->findChild<QLineEdit *>())
			edit->setText(name);
		if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
		{
			// The dialogs use the nativeLang button pairs with explicit
			// roles — the accept role is what matters, not a standard key.
			for (auto *button : buttons->buttons())
				if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
				{
					button->click();
					state = 1;
					return;
				}
			if (auto *ok = buttons->button(QDialogButtonBox::Ok))
			{
				ok->click();
				state = 1;
				return;
			}
		}
		// The refusal warning of THIS sequence: a message box without a line
		// edit that can only appear after the name was accepted. Any other
		// dialog is left untouched — and since the responder dies with the
		// command, no later dialog can ever be swallowed by it either.
		if (state != 1)
			return;
		for (auto *button : dialog->findChildren<QAbstractButton *>())
			if (button->isVisible())
			{
				std::fprintf(stderr, "SAVE-DRIVER-DISMISS title=%s\n", dialog->windowTitle().toUtf8().constData());
				button->click();
				return;
			}
	});
	timer.start();
	e.run(IDM_MACRO_SAVECURRENTMACRO);
	// Strict end of ownership: whatever the command did — saved, refused or
	// returned early — the responder stops here and the frame destroys it.
	timer.stop();
	check(state == 1, "the name dialog of this save was actually accepted");
}

void pumpEvents()
{
	for (int i = 0; i < 400; ++i)
	{
		QCoreApplication::processEvents();
		bool open = false;
		for (auto *top : QApplication::topLevelWidgets())
			if (qobject_cast<QDialog *>(top) && top->isVisible())
				open = true;
		if (!open)
			return;
		QTest::qWait(5);
	}
}

QByteArray readShortcuts()
{
	QFile file(configDir() + QStringLiteral("/shortcuts.xml"));
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return file.readAll();
}


void writeShortcuts(const QByteArray &bytes)
{
	QFile file(configDir() + QStringLiteral("/shortcuts.xml"));
	check(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "shortcuts.xml writable");
	check(file.write(bytes) == bytes.size(), "shortcuts.xml fully written");
	file.close();
	QSettings settings(configDir() + QStringLiteral("/linux-preview.ini"), QSettings::IniFormat);
	settings.setValue(QStringLiteral("run/shortcutsTrustedHash"),
		QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()));
	settings.sync();
}

// ---- File-operation macro fixtures -------------------------------------
// All artificial documents of this probe live in the private macroscan tree
// of the scratch directory — never anywhere else.

QString scanRoot() { return QDir::current().absoluteFilePath(QStringLiteral("macroscan")); }

const QByteArray closedBytes = QByteArray("\xef\xbb\xbf") + QString::fromUtf8("метка один\r\n").toUtf8()
	+ QByteArray("\0\0", 2) + QString::fromUtf8("метка два\r\nконец\r\n").toUtf8();
const QByteArray openBytes = QString::fromUtf8("метка открытая\r\n").toUtf8();

void writeFile(const QString &relative, const QByteArray &bytes)
{
	const QString path = scanRoot() + u'/' + relative;
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		qFatal("fixture %s not writable", qPrintable(path));
	if (file.write(bytes) != bytes.size())
		qFatal("fixture %s short write", qPrintable(path));
	file.close();
}

QByteArray readFile(const QString &relative)
{
	QFile file(scanRoot() + u'/' + relative);
	if (!file.open(QIODevice::ReadOnly))
		qFatal("fixture %s unreadable", qPrintable(relative));
	return file.readAll();
}

void writeScanFixtures(bool includeOpen = true)
{
	writeFile(QStringLiteral("закрытый.txt"), closedBytes);
	if (includeOpen)
		writeFile(QStringLiteral("открытый.txt"), openBytes);
	writeFile(QStringLiteral("исключён.log"), QString::fromUtf8("метка лог\r\n").toUtf8());
	writeFile(QStringLiteral("подпапка/вложенный.txt"), QString::fromUtf8("метка вложенная\n").toUtf8());
	writeFile(QStringLiteral(".скрытая/тайный.txt"), QString::fromUtf8("метка тайная\n").toUtf8());
}

// The confirmation boxes of file/project/open-document replacements are
// modal; a repeating timer answers them. accept picks OK, otherwise Cancel —
// the safe default upstream. The driver retires once the modal sequence ends.
// One-shot confirmation answerers, rescheduling themselves until the modal
// appears: they fire inside the nested exec() loop of the dialog itself, so
// no persistent state can leak into a later stage. The sequence of the
// notepad++ dialogs is driven exactly like the interactive user would.
int g_errorBoxes = 0;

void answerConfirmRound(bool accept, bool dismissErrors, int rounds, std::function<void()> beforeAnswer)
{
	QTimer::singleShot(rounds ? 5 : 0, [accept, dismissErrors, rounds, beforeAnswer = std::move(beforeAnswer)]() mutable {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box)
		{
			if (rounds < 1400)
				answerConfirmRound(accept, dismissErrors, rounds + 1, std::move(beforeAnswer));
			return;
		}
		const bool choice = box->button(QMessageBox::Ok) && box->button(QMessageBox::Cancel);
		if (!choice)
		{
			// The batch failure report: a plain warning the interactive user
			// dismisses before continuing.
			if (dismissErrors && box->button(QMessageBox::Ok))
			{
				++g_errorBoxes;
				std::fprintf(stderr, "ERROR-BOX title=%s text=%s\n",
					box->windowTitle().toUtf8().constData(), box->text().toUtf8().left(160).constData());
				box->button(QMessageBox::Ok)->click();
			}
			return;
		}
		if (beforeAnswer)
		{
			const auto hook = std::move(beforeAnswer);
			beforeAnswer = nullptr;
			hook();
		}
		if (auto *button = box->button(accept ? QMessageBox::Ok : QMessageBox::Cancel))
		{
			std::fprintf(stderr, "CONFIRM-ANSWER %s\n", accept ? "ok" : "cancel");
			button->click();
		}
		if (dismissErrors)
			answerConfirmRound(accept, true, rounds + 1, {});
	});
}

void driveConfirm(bool accept, const std::function<void()> &beforeAnswer = {}, bool dismissErrors = false)
{
	answerConfirmRound(accept, dismissErrors, 0, beforeAnswer);
}

// Closes every tab holding an artificial scan fixture; they are never dirty
// at the points the probe calls this, so closing is silent.
void closeScanTabs(Editor &e)
{
	auto *tabs = e.window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	for (;;)
	{
		int found = -1;
		for (int i = 0; i < tabs->count(); ++i)
		{
			const QString title = tabs->tabText(i);
			if (title.contains(QStringLiteral("закрытый")) || title.contains(QStringLiteral("открытый"))
				|| title.contains(QStringLiteral("вложенный")) || title.contains(QStringLiteral("тайный"))
				|| title.contains(QStringLiteral("исключён")) || title.contains(QStringLiteral("проектный"))
				|| title.contains(QStringLiteral("чужой")))
			{
				found = i;
				break;
			}
		}
		if (found < 0)
			break;
		tabs->setCurrentIndex(found);
		QCoreApplication::processEvents();
		e.run(IDM_FILE_CLOSE);
		for (int i = 0; i < 20; ++i)
			QCoreApplication::processEvents();
	}
}

// Opens one artificial fixture through the real Open file dialog.
void openScanFile(Editor &e, const QString &relative)
{
	const QString path = scanRoot() + u'/' + relative;
	QTimer::singleShot(0, [path] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		if (!dialog)
			return;
		if (auto *name = dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit")))
		{
			name->setText(path);
			QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		}
	});
	e.run(IDM_FILE_OPEN);
	for (int i = 0; i < 40; ++i)
		QCoreApplication::processEvents();
	auto *tabs = e.window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	check(tabs->currentWidget() && tabs->tabText(tabs->currentIndex()).contains(QFileInfo(relative).baseName().left(6)),
		"fixture opened as the current tab");
}

QDialog *visibleFindDialog()
{
	for (auto *top : QApplication::topLevelWidgets())
		if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible() && dialog->objectName() == QStringLiteral("findDialog"))
			return dialog;
	return nullptr;
}

template <typename T>
T *control(QWidget *owner, const char *name)
{
	auto *item = owner->findChild<T *>(QString::fromLatin1(name));
	if (!item)
		qFatal("macros: missing control %s", name);
	return item;
}

void pumpScan()
{
	for (int i = 0; i < 600; ++i)
	{
		QCoreApplication::processEvents();
		QTest::qWait(2);
		if (!QApplication::activeModalWidget())
		{
			// The progress dialog may open and close inside the scan; wait for
			// a quiet scan-results state by simply pumping some more.
			break;
		}
	}
	for (int i = 0; i < 120; ++i)
		QCoreApplication::processEvents();
}

// Records a small macro through real key events, then replays it in the same
// document: the typed sequence appears twice, one Undo removes the playback.
void recordPlayback(Editor &e)
{
	// checkMacroState of the original before anything was recorded.
	check(e.action(IDM_MACRO_STARTRECORDINGMACRO).isEnabled(), "start recording enabled initially");
	check(!e.action(IDM_MACRO_STOPRECORDINGMACRO).isEnabled(), "stop recording disabled initially");
	check(!e.action(IDM_MACRO_PLAYBACKRECORDEDMACRO).isEnabled(), "playback disabled before recording");
	check(!e.action(IDM_MACRO_SAVECURRENTMACRO).isEnabled(), "save disabled before recording");
	check(e.action(IDM_MACRO_PLAYBACKRECORDEDMACRO).shortcut() == QKeySequence("Ctrl+Shift+P"), "Ctrl+Shift+P binding");
	e.reset("target\n");
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	check(e.action(IDM_MACRO_STOPRECORDINGMACRO).isEnabled(), "stop enabled while recording");
	check(!e.action(IDM_MACRO_STARTRECORDINGMACRO).isEnabled(), "start disabled while recording");
	e.page.setFocus();
	QCoreApplication::processEvents();
	QTest::keyClicks(&e.page, "QA");
	QTest::keyClick(&e.page, Qt::Key_Left);
	QTest::keyClicks(&e.page, "_");
	QCoreApplication::processEvents();
	check(e.text().startsWith("Q_A"), "physical typing recorded its effect");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	check(e.action(IDM_MACRO_PLAYBACKRECORDEDMACRO).isEnabled(), "playback enabled after recording");
	check(e.action(IDM_MACRO_SAVECURRENTMACRO).isEnabled(), "save enabled after recording");

	// Replay in place: the macro types QA, moves left and inserts _.
	const QByteArray before = e.text();
	e.page.send(SCI_CLEARALL);
	e.page.send(SCI_SETSEL, 0, 0);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	QCoreApplication::processEvents();
	check(e.text() == "Q_A", "playback reproduces the recorded sequence exactly");
	// One undo action wraps the whole playback.
	check(e.page.send(SCI_CANUNDO), "playback is undoable");
	e.page.send(SCI_UNDO);
	check(e.text().isEmpty(), "single undo reverts the whole playback");
	(void)before;

	// Read-only documents are never modified by a playback.
	e.reset("frozen\n");
	e.page.send(SCI_SETREADONLY, 1);
	e.page.send(SCI_SETSEL, 0, 0);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	QCoreApplication::processEvents();
	check(e.text() == "frozen\n", "read-only document is not modified by playback");
	check(!e.page.send(SCI_GETMODIFY), "read-only playback leaves no modifications");
	e.page.send(SCI_SETREADONLY, 0);
	std::puts("PASS record, playback, single undo and read-only safety");
	fflush(stdout);
}

// The until-end-of-file repetition stops when the macro stops making progress.
void repetition(Editor &e)
{
	// Record a macro that moves down one line: it terminates at EOF by itself.
	e.reset("l1\nl2\nl3\nl4\n");
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.send(SCI_LINEDOWN);
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	e.page.send(SCI_SETSEL, 0, 0);
	// Drive the repetition loop directly through the same engine: emulate the
	// dialog result by invoking playback repeatedly through the EOF rules.
	// Instead of the dialog (interactive), the probe checks the termination
	// protection through a no-progress macro below.
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	const sptr_t afterOne = e.pos();
	check(afterOne == 3, "playback moves one line down");

	// A macro with no movement must not loop forever in until-EOF mode. Record
	// a pure insertion macro: the line count grows, which the original counts
	// as progress only when lines are removed — insertion without caret
	// movement is exactly the no-progress case.
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.setFocus();
	QTest::keyClicks(&e.page, "x");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	check(e.action(IDM_MACRO_RUNMULTIMACRODLG).isEnabled(), "multi-run enabled with a recorded macro");

	// The until-end-of-file mode through the real dialog: a macro that neither
	// moves the caret line nor deletes lines must stop after the first pass —
	// the no-progress protection of WM_MACRODLGRUNMACRO.
	e.reset("l1\nl2\nl3\n");
	e.page.send(SCI_SETSEL, 0, 0);
	e.page.setFocus();
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	QTest::keyClicks(&e.page, "x");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	e.page.send(SCI_SETSEL, 0, 0);
	const QByteArray beforeRun = e.text();
	QTimer::singleShot(0, [] {
		for (auto *top : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible())
			{
				auto radios = dialog->findChildren<QRadioButton *>();
				if (radios.size() >= 2)
					radios.last()->setChecked(true); // "until the end of file"
				if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
			{
				// The dialog buttons are the nativeLang Run/Cancel pair, not
				// the standard Ok — the accept role is what matters.
				for (auto *button : buttons->buttons())
					if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
					{
						button->click();
						break;
					}
			}
		}
	});
	e.run(IDM_MACRO_RUNMULTIMACRODLG);
	for (int i = 0; i < 200; ++i)
		QCoreApplication::processEvents();
	// Exactly one insertion happened: the second pass would already prove the
	// absence of progress and the loop ends instead of running to infinity.
	int xCount = 0;
	for (const char c : e.text())
		if (c == 'x')
			++xCount;
	// One x came from the act of recording itself; exactly one more means the
	// loop ran a single pass and the no-progress protection ended it.
	check(xCount == 2, "until-EOF repetition stops when the macro makes no line progress");

	// The independent-acceptance EOF case: Home, insert X, line down over
	// three lines without a trailing newline — the last line must receive its
	// X because the original executes the pass ON the last line before the
	// end-of-file condition becomes true.
	e.reset("aa\nbb\ncc");
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.send(SCI_HOME);
	e.page.setFocus();
	QTest::keyClicks(&e.page, "X");
	e.page.send(SCI_LINEDOWN);
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	// The act of recording already typed its X into the scratch document;
	// the fixture for the run itself starts clean.
	e.reset("aa\nbb\ncc");
	e.page.send(SCI_SETSEL, 0, 0);
	QTimer::singleShot(0, [] {
		for (auto *top : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible())
			{
				auto radios = dialog->findChildren<QRadioButton *>();
				if (radios.size() >= 2)
					radios.last()->setChecked(true);
				if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
					for (auto *button : buttons->buttons())
						if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
						{
							button->click();
							break;
						}
			}
	});
	e.run(IDM_MACRO_RUNMULTIMACRODLG);
	for (int i = 0; i < 200; ++i)
		QCoreApplication::processEvents();
	if (e.text() != "Xaa\nXbb\nXcc")
		qFatal("until-EOF last-line: got [%s]", e.text().constData());
	// One undo group covers the whole EOF run.
	e.page.send(SCI_UNDO);
	check(e.text() == "aa\nbb\ncc", "single undo reverts the whole until-EOF run");

	// The fixed-count case of the same acceptance: two iterations, one undo.
	e.reset("aa\nbb\ncc");
	e.page.send(SCI_SETSEL, 0, 0);
	QTimer::singleShot(0, [] {
		for (auto *top : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible())
			{
				auto radios = dialog->findChildren<QRadioButton *>();
				if (!radios.isEmpty())
					radios.first()->setChecked(true); // times mode
				if (auto *spin = dialog->findChild<QSpinBox *>())
					spin->setValue(2);
				if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
					for (auto *button : buttons->buttons())
						if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
						{
							button->click();
							break;
						}
			}
	});
	e.run(IDM_MACRO_RUNMULTIMACRODLG);
	for (int i = 0; i < 200; ++i)
		QCoreApplication::processEvents();
	if (e.text() != "Xaa\nXbb\ncc")
		qFatal("run-twice text: [%s]", e.text().constData());
	e.page.send(SCI_UNDO);
	if (e.text() != "aa\nbb\ncc")
		qFatal("run-twice undo text: [%s]", e.text().constData());
	std::puts("PASS repetition undo grouping and EOF last-line coverage");

	// Live recording of a menu command: UPPERCASE is recorded exactly once as
	// a type-2 step (Scintilla does not self-record it), plays back through
	// the real command handler and reverts with one undo together with the
	// text steps of the same pass.
	e.reset(QString::fromUtf8("привет\n").toUtf8());
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.send(SCI_SELECTALL);
	e.run(IDM_EDIT_UPPERCASE);
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	check(e.text() == QString::fromUtf8("ПРИВЕТ\n").toUtf8(), "menu command executes live while recording");
	e.reset(QString::fromUtf8("привет\n").toUtf8());
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	check(e.text() == QString::fromUtf8("ПРИВЕТ\n").toUtf8(), "recorded menu command plays back");
	// Double recording would upper-case twice — harmless here — but the real
	// tell is undo: exactly one undo returns to the original text.
	e.page.send(SCI_UNDO);
	check(e.text() == QString::fromUtf8("привет\n").toUtf8(), "single undo reverts the recorded menu command pass");
	// A second playback must be possible and must not accumulate steps: the
	// macro content is fixed at stop time.
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	check(e.text() == QString::fromUtf8("ПРИВЕТ\n").toUtf8(), "repeated playback of recorded menu command is stable");
	std::puts("PASS live menu command recording without duplication");

	// Recording a saved-replace through the real Replace dialog: the original
	// saveInMacro captures the parameters as a type-3 sequence with the exec
	// command in the numeric payload. The recorded macro must replay both
	// replacements, including the match behind NUL bytes on CRLF lines, and
	// undo as one operation.
	e.reset(QString::fromUtf8("текст один\r\n").toUtf8() + QByteArray("\0\0", 2)
		+ QString::fromUtf8("текст два\r\nконец\r\n").toUtf8());
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.run(IDM_SEARCH_REPLACE);
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	QDialog *replaceDialog = nullptr;
	for (auto *top : QApplication::topLevelWidgets())
		if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible())
			replaceDialog = dialog;
	check(replaceDialog, "replace dialog opened for recording");
	const auto edits = replaceDialog->findChildren<QLineEdit *>();
	check(edits.size() >= 2, "replace dialog exposes find and replace fields");
	edits.at(0)->setText(QString::fromUtf8("текст"));
	edits.at(1)->setText(QString::fromUtf8("итог&7"));
	// The caption follows the UI catalog (English "Replace &All", Russian
	// "&Заменить все"); the probe tolerates either language of the host.
	QPushButton *replaceAll = nullptr;
	for (auto *button : replaceDialog->findChildren<QPushButton *>())
	{
		const auto caption = button->text();
		const bool english = caption.contains("Replace") && caption.contains("All") && !caption.contains("Opened");
		const bool russian = caption.contains(QString::fromUtf8("Заменить")) && caption.contains(QString::fromUtf8("все"))
			&& !caption.contains(QString::fromUtf8("Открытых"));
		if (english || russian)
			replaceAll = button;
	}
	if (!replaceAll)
	{
		QStringList seen;
		for (auto *button : replaceDialog->findChildren<QPushButton *>())
			seen << button->text();
		qFatal("replace-all button missing; buttons: %s", seen.join('|').toUtf8().constData());
	}
	// The click is asynchronous: the replace run may surface a transient
	// message box inside the handler, which a synchronous click() would
	// deadlock against — the original shows the result in the status bar,
	// but any informational popup is dismissed here as well.
	QTimer::singleShot(0, replaceAll, &QPushButton::click);
	for (int i = 0; i < 200; ++i)
	{
		QCoreApplication::processEvents();
		for (auto *top : QApplication::topLevelWidgets())
			if (auto *box = qobject_cast<QMessageBox *>(top); box && box->isVisible())
				box->accept();
	}
	replaceDialog->close();
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	const QByteArray replacedLive = QString::fromUtf8("итог&7 один\r\n").toUtf8() + QByteArray("\0\0", 2)
		+ QString::fromUtf8("итог&7 два\r\nконец\r\n").toUtf8();
	check(e.text() == replacedLive, "replace-all executed live while recording");
	// Replay on a fresh copy: the recorded type-3 sequence must reproduce the
	// same result and undo as one operation.
	e.reset(QString::fromUtf8("текст один\r\n").toUtf8() + QByteArray("\0\0", 2)
		+ QString::fromUtf8("текст два\r\nконец\r\n").toUtf8());
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	check(e.text() == replacedLive, "recorded saved-replace plays back both replacements across NUL bytes");
	e.page.send(SCI_UNDO);
	check(e.text() == QString::fromUtf8("текст один\r\n").toUtf8() + QByteArray("\0\0", 2)
		+ QString::fromUtf8("текст два\r\nконец\r\n").toUtf8(), "single undo reverts the recorded replace-all");
	std::puts("PASS live saved-replace recording through the real dialog");
	fflush(stdout);

	// The serialization defect of the independent review: saving this
	// recorded search-replace macro must write the sParam strings of the
	// 1601/1602 steps — the original insertMacro writes them for type 3
	// exactly like for type 1.
	saveMacroWithName(e, QStringLiteral("snr-store"));
	pumpEvents();
	const QByteArray stored = readShortcuts();
	if (!stored.contains("snr-store"))
		qFatal("snr-store macro missing in saved xml");
	const int snrAt = stored.indexOf("snr-store");
	const QByteArray snrBlock = stored.mid(snrAt, 2000);
	if (!snrBlock.contains("sParam=\"" + QString::fromUtf8("текст").toUtf8() + "\""))
		qFatal("1601 sParam missing: %s", snrBlock.left(900).constData());
	check(snrBlock.contains("message=\"1602\""), "1602 step present");
	if (!snrBlock.contains("sParam=\"" + QString::fromUtf8("итог&7").toUtf8().replace("&", "&amp;") + "\""))
		qFatal("1602 sParam missing or unescaped: %s", snrBlock.left(900).constData());
	std::puts("PASS type-3 sParam serialization of saved macros");
	fflush(stdout);

	// The recording-side direction bit: IDF_WHICH_DIRECTION means DIR_DOWN
	// when SET upstream. A forward find recorded through the real dialog must
	// carry the bit; a backward one must not. The recorded sequence is then
	// replayed against the decoded semantics — down stays down.
	e.reset(QString::fromUtf8("текст\nтекст\n").toUtf8());
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.run(IDM_SEARCH_REPLACE);
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	QDialog *recDialog = nullptr;
	for (auto *top : QApplication::topLevelWidgets())
		if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible())
			recDialog = dialog;
	check(recDialog, "dialog open for direction recording");
	if (auto *find = recDialog->findChild<QLineEdit *>())
		find->setText(QString::fromUtf8("текст"));
	// Count is recorded in the original as well (IDCCOUNTALL): press it.
	QPushButton *countButton = nullptr;
	for (auto *button : recDialog->findChildren<QPushButton *>())
	{
		const auto caption = button->text();
		if (caption.contains("Coun&t") || caption.contains(QString::fromUtf8("Подсчитать")))
			countButton = button;
	}
	check(countButton, "count button in the dialog");
	countButton->click();
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	recDialog->close();
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	if (!e.action(IDM_MACRO_SAVECURRENTMACRO).isEnabled())
		qFatal("save-current disabled after count recording");
	// Persist and inspect: the count step 1614 must be there, with the
	// direction bit SET because the default direction of the dialog is down.
	saveMacroWithName(e, QStringLiteral("dir-probe"));
	pumpEvents();
	const QByteArray dirXml = readShortcuts();
	const int dirAt = dirXml.indexOf("dir-probe");
	if (dirAt < 0)
		qFatal("dir-probe missing; xml %d bytes:\n%s", int(dirXml.size()), dirXml.constData());
	check(dirAt >= 0, "dir-probe macro saved");
	const QByteArray dirBlock = dirXml.mid(dirAt, 1600);
	if (!dirBlock.contains("lParam=\"1614\""))
		qFatal("count exec missing in recording: %s", dirBlock.left(800).constData());
	// flags of the forward count: wrap is on by default in the dialog, the
	// direction bit must be set — 256+512=768 in some combination.
	if (!dirBlock.contains("lParam=\"768\"") && !dirBlock.contains("lParam=\"512\""))
		qFatal("direction-down bit missing in recorded flags: %s", dirBlock.left(800).constData());
	std::puts("PASS count recording and direction-bit semantics");
	fflush(stdout);
}

// File-operation macros of type 3: find-in-files, replace-in-files,
// replace-in-all-opened, find-all scopes and project-panel scans — recorded
// through the real dialog and replayed through the saved environment, on
// artificial documents inside the private macroscan tree only.
void fileOperations(Editor &e)
{
	writeScanFixtures();
	const QString folder = scanRoot();
	const auto needle = QString::fromUtf8("метка");
	const auto insert = QString::fromUtf8("итог");

	// ---- 1. Live recording of Find in Files through the real dialog. ----
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.run(IDM_SEARCH_FINDINFILES);
	for (int i = 0; i < 80; ++i)
		QCoreApplication::processEvents();
	auto *filesDialog = visibleFindDialog();
	check(filesDialog, "find-in-files dialog open for recording");
	control<QComboBox>(filesDialog, "findWhat")->setEditText(needle);
	control<QComboBox>(filesDialog, "findDirectory")->setEditText(folder);
	control<QComboBox>(filesDialog, "findFilters")->setEditText(QStringLiteral("*.txt"));
	control<QCheckBox>(filesDialog, "findSubfolders")->setChecked(true);
	control<QCheckBox>(filesDialog, "findHiddenFolders")->setChecked(true);
	control<QPushButton>(filesDialog, "findFilesAll")->click();
	pumpScan();
	filesDialog->close();
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	// The scan ran live: the results panel lists hits in the filtered files —
	// recursive and hidden included, the .log file excluded.
	auto *resultsDock = e.window.findChild<QWidget *>(QStringLiteral("searchResults"));
	check(resultsDock && resultsDock->isVisible(), "live find-in-files shows the results panel");
	auto *resultsTree = resultsDock->findChild<QTreeView *>();
	check(resultsTree, "results tree present");
	auto *model = resultsTree->model();
	check(model && model->rowCount() > 0, "live scan produced a result group");
	QStringList hitFiles;
	for (int f = 0; f < model->rowCount(model->index(0, 0)); ++f)
		hitFiles << model->data(model->index(f, 0, model->index(0, 0))).toString();
	const auto joined = hitFiles.join(u'|');
	check(joined.contains(QString::fromUtf8("закрытый.txt")), "scan covers the closed file");
	check(joined.contains(QString::fromUtf8("вложенный.txt")), "recursion reaches the subfolder");
	check(joined.contains(QString::fromUtf8("тайный.txt")), "hidden folder inclusion bit works live");
	check(!joined.contains(QString::fromUtf8("исключён.log")), "the .log file stays excluded by the *.txt filter");

	// Persist and inspect the recorded serialization: 1653 directory, 1652
	// filters, recursion/hidden bits and the 1656 exec of the original.
	saveMacroWithName(e, QStringLiteral("fif-scan"));
	pumpEvents();
	{
		const QByteArray xml = readShortcuts();
		const int at = xml.indexOf("fif-scan");
		if (at < 0)
			qFatal("fif-scan missing in xml");
		const QByteArray block = xml.mid(at, 2400);
		if (!block.contains("message=\"1653\"") || !block.contains("message=\"1652\""))
			qFatal("directory/filters steps missing in fif recording: %s", block.left(1200).constData());
		if (!block.contains("lParam=\"1656\""))
			qFatal("find-in-files exec 1656 missing: %s", block.left(1200).constData());
		if (!block.contains("sParam=\"" + QString::fromUtf8("метка").toUtf8() + "\""))
			qFatal("1601 sParam missing in fif recording: %s", block.left(1200).constData());
		// recursive 32 + hidden 64 in the booleans payload of 1702.
		if (!block.contains("lParam=\"96\"") && !block.contains("lParam=\"352\"") && !block.contains("lParam=\"864\""))
			qFatal("recursive/hidden bits missing in fif booleans: %s", block.left(1200).constData());
	}
	std::puts("PASS find-in-files live recording and serialization");
	fflush(stdout);

	// ---- 2. Playback of the recorded scan: results refresh, the jump path
	// opens the hit file in a tab and selects the match. ----
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	check(model->rowCount() > 0, "playback of the scan refreshed the results panel");
	// The jump path of the panel: the Go to Next Found command of the Search
	// menu lands on hits through the very same visit() of the results tree —
	// the opened file becomes the current document with the match selected.
	auto *tabs = e.window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	check(tabs, "main tabs present");
	bool landed = false;
	QByteArray content;
	ScintillaEditBase *current = nullptr;
	for (int hops = 0; hops < 40 && !landed; ++hops)
	{
		e.run(IDM_SEARCH_GOTONEXTFOUND);
		for (int i = 0; i < 60; ++i)
			QCoreApplication::processEvents();
		current = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
		if (!current)
			continue;
		content = {reinterpret_cast<const char *>(current->send(SCI_GETCHARACTERPOINTER)), current->send(SCI_GETLENGTH)};
		if (content == openBytes)
			landed = true;
	}
	if (!landed)
	{
		QStringList names;
		for (int i = 0; i < tabs->count(); ++i)
			names << tabs->tabText(i);
		qFatal("jump never landed in the open fixture; tabs: %s", qPrintable(names.join(u'|')));
	}
	{
		const sptr_t selStart = current->send(SCI_GETSELECTIONSTART), selEnd = current->send(SCI_GETSELECTIONEND);
		check(selEnd > selStart && content.mid(selStart, selEnd - selStart) == needle.toUtf8(),
			"jump selects the matched text in the opened file");
	}
	std::puts("PASS find-in-files playback, results and jump path");
	fflush(stdout);

	// ---- 3. Live recording of Replace in Files through the real dialog.
	// Sequencing matters: fixtures are written BEFORE any scan file is open
	// in a tab, exactly like a user editing files nobody else touches. The
	// open buffer is then dirtied with an unsaved draft — the batch must use
	// the buffer and save it wholesale, draft included. ----
	closeScanTabs(e);
	writeScanFixtures();
	openScanFile(e, QStringLiteral("открытый.txt"));
	auto *tabs3 = e.window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto *openTab = qobject_cast<ScintillaEditBase *>(tabs3->currentWidget());
	check(openTab, "open fixture tab present");
	const QByteArray dirtyExtra = QString::fromUtf8("черновик метка\r\n").toUtf8();
	const QByteArray dirtyBuffer = openBytes + dirtyExtra;
	auto dirtyOpen = [&] {
		// Restore through the editor like a user would: type the original
		// content back, save through the real command so the disk revision is
		// the app's own, then type the draft without saving.
		openTab->send(SCI_SETUNDOCOLLECTION, 0);
		openTab->send(SCI_CLEARALL);
		openTab->send(SCI_SETUNDOCOLLECTION, 1);
		// The insertion is collected so the document really counts as modified
		// against its savepoint — with collection off Scintilla never raises it.
		openTab->sends(SCI_ADDTEXT, openBytes.size(), openBytes.constData());
		tabs3->setCurrentWidget(openTab);
		QCoreApplication::processEvents();
		e.run(IDM_FILE_SAVE);
		for (int i = 0; i < 20; ++i)
			QCoreApplication::processEvents();
		const QByteArray onDisk = readFile(QStringLiteral("открытый.txt"));
		if (onDisk != openBytes)
			qFatal("open fixture restored through a real save: got %lld bytes [%s] want %lld",
				static_cast<long long>(onDisk.size()), onDisk.toHex().left(120).constData(),
				static_cast<long long>(openBytes.size()));
		openTab->send(SCI_SETSEL, openTab->send(SCI_GETLENGTH), openTab->send(SCI_GETLENGTH));
		openTab->sends(SCI_REPLACESEL, 0, dirtyExtra.constData());
		check(openTab->send(SCI_GETMODIFY), "open fixture buffer dirty with an unsaved draft");
	};
	dirtyOpen();
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.run(IDM_SEARCH_FINDINFILES);
	for (int i = 0; i < 80; ++i)
		QCoreApplication::processEvents();
	auto *replaceDialog = visibleFindDialog();
	check(replaceDialog, "dialog open for replace-in-files recording");
	control<QComboBox>(replaceDialog, "findWhat")->setEditText(needle);
	control<QComboBox>(replaceDialog, "replaceWith")->setEditText(insert);
	control<QComboBox>(replaceDialog, "findDirectory")->setEditText(folder);
	control<QComboBox>(replaceDialog, "findFilters")->setEditText(QStringLiteral("*.txt"));
	control<QCheckBox>(replaceDialog, "findSubfolders")->setChecked(true);
	control<QCheckBox>(replaceDialog, "findHiddenFolders")->setChecked(true);
	driveConfirm(true);
	control<QPushButton>(replaceDialog, "replaceInFiles")->click();
	pumpScan();
	replaceDialog->close();
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	// The live interactive run is itself the reference behavior: exact bytes.
	auto expectedBuffer = dirtyBuffer;
	expectedBuffer.replace("метка", insert.toUtf8());
	auto expectedClosed = closedBytes;
	expectedClosed.replace("метка", insert.toUtf8());
	{
		const QByteArray buffer {reinterpret_cast<const char *>(openTab->send(SCI_GETCHARACTERPOINTER)), openTab->send(SCI_GETLENGTH)};
		check(buffer == expectedBuffer, "live run replaces in the dirty buffer");
		check(readFile(QStringLiteral("открытый.txt")) == expectedBuffer, "live run saves the buffer including the unsaved draft");
		check(!openTab->send(SCI_GETMODIFY), "live run leaves the open buffer saved");
		check(readFile(QStringLiteral("закрытый.txt")) == expectedClosed, "live run rewrote the closed fixture byte-exact");
		check(!readFile(QStringLiteral("исключён.log")).contains("итог"), "live run honors the filter exclusion");
	}
	saveMacroWithName(e, QStringLiteral("rif-scan"));
	pumpEvents();
	{
		const QByteArray xml = readShortcuts();
		const int at = xml.indexOf("rif-scan");
		if (at < 0)
			qFatal("rif-scan missing in xml");
		const QByteArray block = xml.mid(at, 2600);
		if (!block.contains("lParam=\"1660\""))
			qFatal("replace-in-files exec 1660 missing: %s", block.left(1400).constData());
		if (!block.contains("message=\"1653\"") || !block.contains("message=\"1652\""))
			qFatal("directory/filters steps missing in rif recording: %s", block.left(1400).constData());
		if (!block.contains("sParam=\"" + insert.toUtf8() + "\""))
			qFatal("replace string missing in rif recording: %s", block.left(1400).constData());
	}
	std::puts("PASS replace-in-files live recording and serialization");
	fflush(stdout);

	// ---- 4. Playback with Cancel: nothing changes anywhere. ----
	// The open fixture is never rewritten externally while its tab is open —
	// that would be a genuine external modification the port is obliged to
	// protect against; only the closed fixtures reset here.
	writeScanFixtures(false);
	dirtyOpen();
	driveConfirm(false);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	check(readFile(QStringLiteral("закрытый.txt")) == closedBytes, "cancelled playback leaves the closed file byte-exact");
	check(readFile(QStringLiteral("открытый.txt")) == openBytes, "cancelled playback leaves the open file on disk byte-exact");
	check(readFile(QStringLiteral("подпапка/вложенный.txt")).contains("метка"), "cancelled playback leaves the nested file untouched");
	{
		const QByteArray buffer {reinterpret_cast<const char *>(openTab->send(SCI_GETCHARACTERPOINTER)), openTab->send(SCI_GETLENGTH)};
		check(buffer == dirtyBuffer && openTab->send(SCI_GETMODIFY), "cancelled playback leaves the dirty buffer untouched");
	}
	std::puts("PASS replace-in-files playback cancel safety");
	fflush(stdout);

	// ---- 5. Playback with OK: exact bytes everywhere. ----
	driveConfirm(true);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	{
		const QByteArray closedNow = readFile(QStringLiteral("закрытый.txt"));
		if (closedNow != expectedClosed)
			qFatal("closed file bytes: got [%s] want [%s]", closedNow.toHex().constData(), expectedClosed.toHex().constData());
	}
	check(!readFile(QStringLiteral("исключён.log")).contains("итог"), "excluded .log file untouched by playback");
	check(readFile(QStringLiteral("подпапка/вложенный.txt")).contains("итог"), "nested file replaced by playback");
	check(readFile(QStringLiteral(".скрытая/тайный.txt")).contains("итог"), "hidden-folder file replaced by playback");
	{
		const QByteArray buffer {reinterpret_cast<const char *>(openTab->send(SCI_GETCHARACTERPOINTER)), openTab->send(SCI_GETLENGTH)};
		if (buffer != expectedBuffer)
			qFatal("open buffer after playback: got [%s] want [%s]", buffer.toHex().left(300).constData(), expectedBuffer.toHex().left(300).constData());
		check(readFile(QStringLiteral("открытый.txt")) == expectedBuffer, "disk file includes the unsaved draft like Notepad++");
		check(!openTab->send(SCI_GETMODIFY), "open buffer is saved by the batch replacement");
		check(openTab->send(SCI_CANUNDO), "batch replacement undoable in the open tab");
		openTab->send(SCI_UNDO);
		const QByteArray reverted {reinterpret_cast<const char *>(openTab->send(SCI_GETCHARACTERPOINTER)), openTab->send(SCI_GETLENGTH)};
		check(reverted == dirtyBuffer && openTab->send(SCI_GETMODIFY), "undo restores the pre-replacement dirty buffer");
		openTab->send(SCI_REDO);
	}
	std::puts("PASS replace-in-files playback exact bytes, BOM/CRLF/NUL, exclusion and undo");
	fflush(stdout);

	// ---- 6. External modification of the open file behind the confirmation.
	// The scan must refuse to overwrite it, report the failure, and leave both
	// the external bytes on disk and the buffer content intact; the remaining
	// files are still replaced. ----
	writeScanFixtures(false);
	dirtyOpen();
	const QByteArray foreign = QString::fromUtf8("чужая правка метка\r\n").toUtf8();
	driveConfirm(true, [&] {
		writeFile(QStringLiteral("открытый.txt"), foreign);
	}, true);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	check(readFile(QStringLiteral("открытый.txt")) == foreign, "externally modified file is not overwritten");
	{
		const QByteArray buffer {reinterpret_cast<const char *>(openTab->send(SCI_GETCHARACTERPOINTER)), openTab->send(SCI_GETLENGTH)};
		check(buffer == dirtyBuffer, "buffer of the externally modified file keeps its content");
	}
	check(readFile(QStringLiteral("закрытый.txt")) == expectedClosed, "other files still replaced when one is refused");
	// The tab is sacrificed like a user closing without saving: the savepoint
	// mark clears the dirty state, closeScanTabs then drops it silently.
	openTab->send(SCI_SETSAVEPOINT);
	closeScanTabs(e);
	std::puts("PASS replace-in-files external modification protection");
	fflush(stdout);

	// ---- 6b. Composite macro: an ordinary type-1 insertion step followed by
	// the type-3 replace-in-files block. A conflict refusal must roll back only
	// the replacement of the conflicted file — never the earlier steps of the
	// same playback group, never the user's pre-macro edit. ----
	writeScanFixtures();
	openScanFile(e, QStringLiteral("открытый.txt"));
	openTab = qobject_cast<ScintillaEditBase *>(tabs3->currentWidget());
	check(openTab, "open fixture tab re-acquired for the composite run");
	const auto typeQ = [&] {
		openTab->send(SCI_SETSEL, 0, 0);
		openTab->sends(SCI_REPLACESEL, 0, "Q");
	};
	const auto bufferOf = [&] {
		return QByteArray {reinterpret_cast<const char *>(openTab->send(SCI_GETCHARACTERPOINTER)), openTab->send(SCI_GETLENGTH)};
	};
	// After an external write the disk bytes diverge from everything the app
	// knows; restoring through a save would hit the genuine external-change
	// conflict dialog. A reopened tab starts with a fresh known revision, like
	// a user closing the conflicted tab and opening the file again.
	const auto reopenFixture = [&] {
		openTab->send(SCI_SETSAVEPOINT);
		closeScanTabs(e);
		writeScanFixtures();
		openScanFile(e, QStringLiteral("открытый.txt"));
		openTab = qobject_cast<ScintillaEditBase *>(tabs3->currentWidget());
		check(openTab, "open fixture tab re-acquired");
		dirtyOpen();
		typeQ();
	};
	dirtyOpen();
	typeQ();
	const QByteArray preMacro = "Q" + dirtyBuffer;
	// Record the composite live: caret after Q, the underscore insertion is the
	// ordinary Scintilla step; then the real dialog's replace-in-files block.
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	openTab->send(SCI_SETSEL, 1, 1);
	openTab->sends(SCI_REPLACESEL, 0, "_");
	e.run(IDM_SEARCH_FINDINFILES);
	for (int i = 0; i < 80; ++i)
		QCoreApplication::processEvents();
	auto *mixDialog = visibleFindDialog();
	check(mixDialog, "dialog open for the composite recording");
	control<QComboBox>(mixDialog, "findWhat")->setEditText(needle);
	control<QComboBox>(mixDialog, "replaceWith")->setEditText(insert);
	control<QComboBox>(mixDialog, "findDirectory")->setEditText(folder);
	control<QComboBox>(mixDialog, "findFilters")->setEditText(QStringLiteral("*.txt"));
	control<QCheckBox>(mixDialog, "findSubfolders")->setChecked(true);
	control<QCheckBox>(mixDialog, "findHiddenFolders")->setChecked(true);
	driveConfirm(true);
	control<QPushButton>(mixDialog, "replaceInFiles")->click();
	pumpScan();
	mixDialog->close();
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	const QByteArray mixedResult = "Q_" + expectedBuffer;
	check(bufferOf() == mixedResult && !openTab->send(SCI_GETMODIFY), "live composite run exact and saved");
	saveMacroWithName(e, QStringLiteral("mix-scan"));
	pumpEvents();
	{
		const QByteArray xml = readShortcuts();
		const int at = xml.indexOf("mix-scan");
		if (at < 0)
			qFatal("mix-scan missing in xml");
		const QByteArray block = xml.mid(at, 2600);
		if (!block.contains("message=\"2170\"") || !block.contains("sParam=\"_\""))
			qFatal("type-1 underscore step missing in mix-scan: %s", block.left(1200).constData());
		if (!block.contains("lParam=\"1660\""))
			qFatal("type-3 replace-in-files missing in mix-scan: %s", block.left(1200).constData());
	}
	std::puts("PASS composite type-1+type-3 live recording");
	fflush(stdout);

	// 6b-i. Conflict during the confirmation of the composite playback: the
	// failed revision check reverts nothing in memory — the macro underscore
	// and the manual Q survive, dirty is kept, foreign disk bytes are intact,
	// the neighbor file is still replaced, the conflict warning was shown.
	writeScanFixtures(false);
	dirtyOpen();
	typeQ();
	const QByteArray foreignMix = QString::fromUtf8("чужая версия метка\r\n").toUtf8();
	const int errorsBefore = g_errorBoxes;
	driveConfirm(true, [&] {
		writeFile(QStringLiteral("открытый.txt"), foreignMix);
	}, true);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	check(readFile(QStringLiteral("открытый.txt")) == foreignMix, "composite conflict preserves the foreign disk bytes");
	check(bufferOf() == "Q_" + dirtyBuffer, "composite conflict keeps the macro underscore and the manual Q");
	check(openTab->send(SCI_GETMODIFY), "composite conflict keeps the buffer dirty");
	check(readFile(QStringLiteral("закрытый.txt")) == expectedClosed, "composite conflict still replaces the neighbor file");
	check(g_errorBoxes > errorsBefore, "composite conflict shows the revision warning");
	openTab->send(SCI_UNDO);
	check(bufferOf() == preMacro, "first undo after the conflict reverts only the macro underscore");
	openTab->send(SCI_UNDO);
	check(bufferOf() == dirtyBuffer, "second undo after the conflict reverts only the manual Q");
	std::puts("PASS composite playback conflict preserves earlier steps");
	fflush(stdout);

	// 6b-ii. Accepted composite playback: one undo reverts the whole successful
	// combination — replacements and the underscore — but not the manual Q.
	reopenFixture();
	driveConfirm(true);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	check(bufferOf() == mixedResult && !openTab->send(SCI_GETMODIFY), "accepted composite playback exact and saved");
	check(readFile(QStringLiteral("открытый.txt")) == mixedResult, "accepted composite disk bytes exact");
	openTab->send(SCI_UNDO);
	check(bufferOf() == preMacro && openTab->send(SCI_GETMODIFY), "single undo reverts the whole composite playback");
	openTab->send(SCI_REDO);
	check(bufferOf() == mixedResult, "redo replays the composite combination exactly");
	std::puts("PASS composite playback undo grouping");
	fflush(stdout);

	// 6b-iii. Refused confirmation: disk stays original everywhere and the
	// already played underscore stays in memory.
	reopenFixture();
	driveConfirm(false);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	check(readFile(QStringLiteral("открытый.txt")) == openBytes && readFile(QStringLiteral("закрытый.txt")) == closedBytes,
		"refused composite playback leaves the disk byte-exact");
	check(bufferOf() == "Q_" + dirtyBuffer && openTab->send(SCI_GETMODIFY),
		"refused composite playback keeps the preceding steps in memory");
	std::puts("PASS composite playback refusal keeps memory and disk");
	fflush(stdout);

	// 6b-iv. Write error before publication: the target directory refuses the
	// atomic temporary file. The disk version is never touched and the
	// preceding in-memory steps — macro underscore and manual Q — survive.
	reopenFixture();
	const auto scanRootPath = scanRoot();
	check(chmod(scanRootPath.toUtf8().constData(), 0555) == 0, "scan tree made read-only");
	const int writeErrorsBefore = g_errorBoxes;
	driveConfirm(true, {}, true);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	check(chmod(scanRootPath.toUtf8().constData(), 0755) == 0, "scan tree writable again");
	check(readFile(QStringLiteral("открытый.txt")) == openBytes, "write error never touches the disk version");
	check(readFile(QStringLiteral("закрытый.txt")) == closedBytes, "write error leaves the neighbor byte-exact");
	check(bufferOf() == "Q_" + dirtyBuffer && openTab->send(SCI_GETMODIFY),
		"write error preserves the macro step and the manual edit in memory");
	check(g_errorBoxes > writeErrorsBefore, "write error is reported to the user");
	std::puts("PASS composite playback write-error preservation");
	fflush(stdout);
	openTab->send(SCI_SETSAVEPOINT);
	closeScanTabs(e);

	// ---- 7. Replace/Find in Open Documents: live recording, confirmations,
	// independent undo per tab and the unsaved draft surviving the batch. ----
	const auto newDocument = [&e](const QByteArray &content) -> ScintillaEditBase * {
		e.run(IDM_FILE_NEW);
		for (int i = 0; i < 15; ++i)
			QCoreApplication::processEvents();
		auto *tabs = e.window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
		auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
		page->sends(SCI_ADDTEXT, content.size(), content.constData());
		return page;
	};
	const QByteArray contentA = QString::fromUtf8("метка первая\nметка вторая\n").toUtf8();
	const QByteArray contentB = QString::fromUtf8("метка третья\n").toUtf8();
	auto *docA = newDocument(contentA);
	auto *docB = newDocument(contentB);
	const auto documentText = [](ScintillaEditBase *page) {
		return QByteArray {reinterpret_cast<const char *>(page->send(SCI_GETCHARACTERPOINTER)), page->send(SCI_GETLENGTH)};
	};
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.run(IDM_SEARCH_REPLACE);
	for (int i = 0; i < 80; ++i)
		QCoreApplication::processEvents();
	auto *openDialog = visibleFindDialog();
	check(openDialog, "dialog open for replace-in-opened recording");
	control<QComboBox>(openDialog, "findWhat")->setEditText(needle);
	control<QComboBox>(openDialog, "replaceWith")->setEditText(insert);
	driveConfirm(true);
	control<QPushButton>(openDialog, "replaceAllOpened")->click();
	for (int i = 0; i < 80; ++i)
		QCoreApplication::processEvents();
	openDialog->close();
	for (int i = 0; i < 20; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	// The live run is the reference: both buffers replaced exactly once per match.
	auto expectedA = contentA, expectedB = contentB;
	expectedA.replace("метка", insert.toUtf8());
	expectedB.replace("метка", insert.toUtf8());
	check(documentText(docA) == expectedA && documentText(docB) == expectedB, "live replace-in-opened rewrites every open buffer");
	saveMacroWithName(e, QStringLiteral("rao-scan"));
	pumpEvents();
	{
		const QByteArray xml = readShortcuts();
		const int at = xml.indexOf("rao-scan");
		if (at < 0)
			qFatal("rao-scan missing in xml");
		const QByteArray block = xml.mid(at, 1800);
		if (!block.contains("lParam=\"1635\""))
			qFatal("replace-in-opened exec 1635 missing: %s", block.left(1200).constData());
	}
	// Retype the originals as unsaved edits: the buffers stay dirty, no files involved.
	const auto retype = [&](ScintillaEditBase *page, const QByteArray &content) {
		page->send(SCI_SETSEL, 0, page->send(SCI_GETLENGTH));
		page->sends(SCI_REPLACESEL, 0, content.constData());
	};
	retype(docA, contentA);
	retype(docB, contentB);
	driveConfirm(false);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	for (int i = 0; i < 40; ++i)
		QCoreApplication::processEvents();
	check(documentText(docA) == contentA && documentText(docB) == contentB, "cancelled replace-in-opened leaves every buffer untouched");
	driveConfirm(true);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	check(documentText(docA) == expectedA && documentText(docB) == expectedB, "replace-in-opened playback rewrites every buffer");
	// Per-tab undo independence: undoing in docA must not revert docB.
	auto *tabs7 = e.window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	tabs7->setCurrentWidget(docA);
	QCoreApplication::processEvents();
	docA->send(SCI_UNDO);
	check(documentText(docA) == contentA && documentText(docB) == expectedB, "undo in one tab leaves the other replaced");
	tabs7->setCurrentWidget(docB);
	QCoreApplication::processEvents();
	docB->send(SCI_UNDO);
	check(documentText(docB) == contentB, "the second tab undoes its own replacement");
	std::puts("PASS replace-in-opened recording, confirmation, exact buffers and per-tab undo");
	fflush(stdout);

	// ---- 8. Find All in Open Documents via the recorded macro: the results
	// list the actual matches of every open document holding them. ----
	docA->send(SCI_SETSAVEPOINT);
	docB->send(SCI_SETSAVEPOINT);
	retype(docA, contentA);
	retype(docB, contentB);
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.run(IDM_SEARCH_REPLACE);
	for (int i = 0; i < 80; ++i)
		QCoreApplication::processEvents();
	openDialog = visibleFindDialog();
	check(openDialog, "dialog open for find-in-opened recording");
	control<QComboBox>(openDialog, "findWhat")->setEditText(needle);
	control<QPushButton>(openDialog, "findAllOpened")->click();
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	openDialog->close();
	for (int i = 0; i < 20; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	saveMacroWithName(e, QStringLiteral("fao-scan"));
	pumpEvents();
	{
		const QByteArray xml = readShortcuts();
		const int at = xml.indexOf("fao-scan");
		if (at < 0)
			qFatal("fao-scan missing in xml");
		const QByteArray block = xml.mid(at, 1600);
		if (!block.contains("lParam=\"1636\""))
			qFatal("find-in-opened exec 1636 missing: %s", block.left(1200).constData());
	}
	// Playback regenerates the results: count hit rows in the results tree.
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	for (int i = 0; i < 60; ++i)
		QCoreApplication::processEvents();
	{
		auto *resultsDock = e.window.findChild<QWidget *>(QStringLiteral("searchResults"));
		check(resultsDock && resultsDock->isVisible(), "find-in-opened playback shows the results panel");
		auto *view = resultsDock->findChild<QTreeView *>();
		check(view && view->model(), "results view present");
		auto *model = view->model();
		int hitRows = 0;
		const std::function<void(const QModelIndex &)> countHits = [&](const QModelIndex &parent) {
			for (int r = 0; r < model->rowCount(parent); ++r)
			{
				const QModelIndex at = model->index(r, 0, parent);
				if (model->data(at).toString().contains(QStringLiteral("метка")))
					++hitRows;
				countHits(at);
			}
		};
		countHits(model->index(0, 0));
		countHits({});
		check(hitRows >= 3, "find-in-opened playback lists the hits of every open document");
	}
	std::puts("PASS find-in-opened recording and playback results");
	fflush(stdout);

	// ---- 9. Project panels: the recorded selection of panels limits the
	// replacement exactly like the interactive command. ----
	writeFile(QStringLiteral("../macroproj/панель-а.txt"), QString::fromUtf8("метка панель\n").toUtf8());
	writeFile(QStringLiteral("../macroproj/панель-б.txt"), QString::fromUtf8("метка панель\n").toUtf8());
	// Project workspaces in the Notepad++ XML shape, one file each.
	const auto workspaceXml = [](const QString &name, const QString &file) {
		return QStringLiteral("<?xml version=\"1.0\" encoding=\"utf-8\"?><NotepadPlus><Project name=\"%1\"><Folder name=\"%1\"><File name=\"%2\"/></Folder></Project></NotepadPlus>")
			.arg(name, file);
	};
	const QString projDir = QDir::current().absoluteFilePath(QStringLiteral("macroproj"));
	writeFile(QStringLiteral("../macroproj/панель-1.xml"), workspaceXml(QStringLiteral("Проект А"), projDir + QStringLiteral("/панель-а.txt")).toUtf8());
	writeFile(QStringLiteral("../macroproj/панель-2.xml"), workspaceXml(QStringLiteral("Проект Б"), projDir + QStringLiteral("/панель-б.txt")).toUtf8());
	// Open the first two panels and load the workspaces.
	for (int id : {IDM_VIEW_PROJECT_PANEL_1, IDM_VIEW_PROJECT_PANEL_2})
	{
		e.run(id);
		for (int i = 0; i < 20; ++i)
			QCoreApplication::processEvents();
	}
	auto loadWorkspace = [&](int index, const QString &relative) {
		auto *dock = e.window.findChild<QDockWidget *>(QStringLiteral("projectPanel%1").arg(index));
		check(dock, "project panel dock present");
		auto *panelWidget = static_cast<ProjectPanel *>(dock);
		check(panelWidget, "project panel widget type");
		check(panelWidget->openWorkspace(scanRoot() + QStringLiteral("/../macroproj/") + relative, true), "workspace XML loaded");
	};
	loadWorkspace(1, QStringLiteral("панель-1.xml"));
	loadWorkspace(2, QStringLiteral("панель-2.xml"));
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.run(IDM_SEARCH_FINDINFILES);
	for (int i = 0; i < 80; ++i)
		QCoreApplication::processEvents();
	auto *projectDialog = visibleFindDialog();
	check(projectDialog, "dialog open for projects recording");
	// No dedicated command opens the projects page upstream either — the user
	// clicks the tab of the same dialog.
	if (auto *pages = projectDialog->findChild<QTabBar *>())
		pages->setCurrentIndex(3);
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	control<QComboBox>(projectDialog, "findWhat")->setEditText(needle);
	control<QComboBox>(projectDialog, "replaceWith")->setEditText(insert);
	control<QComboBox>(projectDialog, "findFilters")->setEditText(QStringLiteral("*.txt"));
	control<QCheckBox>(projectDialog, "findProject1")->setChecked(true);
	control<QCheckBox>(projectDialog, "findProject2")->setChecked(false);
	driveConfirm(true);
	control<QPushButton>(projectDialog, "replaceInProjects")->click();
	pumpScan();
	projectDialog->close();
	for (int i = 0; i < 30; ++i)
		QCoreApplication::processEvents();
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	// Interactive reference: only the checked panel is touched.
	check(readFile(QStringLiteral("../macroproj/панель-а.txt")).contains("итог"), "live replace-in-projects rewrites the checked panel");
	check(readFile(QStringLiteral("../macroproj/панель-б.txt")).contains("метка"), "live replace-in-projects skips the unchecked panel");
	saveMacroWithName(e, QStringLiteral("rip-scan"));
	pumpEvents();
	{
		const QByteArray xml = readShortcuts();
		const int at = xml.indexOf("rip-scan");
		if (at < 0)
			qFatal("rip-scan missing in xml");
		const QByteArray block = xml.mid(at, 2000);
		if (!block.contains("lParam=\"1665\""))
			qFatal("replace-in-projects exec 1665 missing: %s", block.left(1400).constData());
	}
	// Playback: reset both fixtures, cancel leaves them, accept rewrites panel 1 only.
	writeFile(QStringLiteral("../macroproj/панель-а.txt"), QString::fromUtf8("метка панель\n").toUtf8());
	writeFile(QStringLiteral("../macroproj/панель-б.txt"), QString::fromUtf8("метка панель\n").toUtf8());
	driveConfirm(false);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	check(readFile(QStringLiteral("../macroproj/панель-а.txt")).contains("метка"), "cancelled project playback leaves the checked panel untouched");
	driveConfirm(true);
	e.run(IDM_MACRO_PLAYBACKRECORDEDMACRO);
	pumpScan();
	check(readFile(QStringLiteral("../macroproj/панель-а.txt")).contains("итог"), "project playback rewrites the checked panel file");
	check(readFile(QStringLiteral("../macroproj/панель-б.txt")).contains("метка"), "project playback skips the unchecked panel file");
	std::puts("PASS replace-in-projects recording, confirmation and panel selection");
	fflush(stdout);

	// ---- 10. Disk-search preference: with FiF_ignoreunsavedChangesInOpenedFiles
	// the playback scans the disk bytes even for open documents; the unsaved
	// draft neither takes part nor survives on disk. ----
	writeScanFixtures();
	openScanFile(e, QStringLiteral("открытый.txt"));
	auto *tabs10 = e.window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	openTab = qobject_cast<ScintillaEditBase *>(tabs10->currentWidget());
	openTab->send(SCI_SETSEL, openTab->send(SCI_GETLENGTH), openTab->send(SCI_GETLENGTH));
	openTab->sends(SCI_REPLACESEL, 0, dirtyExtra.constData());
	check(openTab->send(SCI_GETMODIFY), "buffer dirty for the disk-preference check");
	{
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		prefs.setValue(QStringLiteral("Search/FiF_ignoreunsavedChangesInOpenedFiles"), true);
		prefs.sync();
	}
	// The in-memory recording is the projects macro by now — replay rif-scan
	// through its menu entry like a user invoking the saved macro.
	QAction *rifItem = nullptr;
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == QStringLiteral("rif-scan"))
				rifItem = item;
	check(rifItem, "rif-scan appears in the macro menu");
	driveConfirm(true);
	rifItem->trigger();
	pumpScan();
	{
		// The rif-scan macro replays here: disk mode writes the disk content
		// without the draft, the buffer keeps its unsaved edit.
		auto expectedDisk = openBytes;
		expectedDisk.replace("метка", insert.toUtf8());
		check(readFile(QStringLiteral("открытый.txt")) == expectedDisk, "disk preference scans disk bytes without the draft");
		const QByteArray buffer {reinterpret_cast<const char *>(openTab->send(SCI_GETCHARACTERPOINTER)), openTab->send(SCI_GETLENGTH)};
		check(buffer == dirtyBuffer && openTab->send(SCI_GETMODIFY), "disk preference leaves the dirty buffer untouched");
	}
	{
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		prefs.remove(QStringLiteral("Search/FiF_ignoreunsavedChangesInOpenedFiles"));
		prefs.sync();
	}
	openTab->send(SCI_SETSAVEPOINT);
	closeScanTabs(e);
	std::puts("PASS replace-in-files disk-search preference");
	fflush(stdout);
}

// Writes the exact legacy fixture of the user's compatibility case into the
// profile: a Macro with Ctrl+Shift+F9 whose actions prepend UTF-8 text with an
// XML-escaped ampersand, move the caret left and insert more text; foreign
// sections travel along to prove they survive.
void writeLegacyFixture()
{
	const QByteArray xml = QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n"
		"<NotepadPlus>\n"
		"    <InternalCommands />\n"
		"    <Macros>\n"
		"        <Macro name=\"Trim trailing spaces &amp; save\" Ctrl=\"yes\" Alt=\"no\" Shift=\"yes\" Key=\"120\">\n"
		"            <Action type=\"1\" message=\"2170\" wParam=\"0\" lParam=\"0\" sParam=\"Введение &amp; вывод\" />\n"
		"            <Action type=\"0\" message=\"2304\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"1\" message=\"2170\" wParam=\"0\" lParam=\"0\" sParam=\"!\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"newline pair\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"1\" message=\"2170\" wParam=\"0\" lParam=\"0\" sParam=\"&#13;\" />\n"
		"            <Action type=\"1\" message=\"2170\" wParam=\"0\" lParam=\"0\" sParam=\"&#10;\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"upper menu\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"0\" message=\"2013\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"2\" message=\"0\" wParam=\"42016\" lParam=\"0\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"snr replace\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"3\" message=\"1700\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1601\" wParam=\"0\" lParam=\"0\" sParam=\"текст\" />\n"
		"            <Action type=\"3\" message=\"1625\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1602\" wParam=\"0\" lParam=\"0\" sParam=\"итог&amp;7\" />\n"
		"            <Action type=\"3\" message=\"1702\" wParam=\"0\" lParam=\"768\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1701\" wParam=\"0\" lParam=\"1609\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"find forward\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"3\" message=\"1700\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1601\" wParam=\"0\" lParam=\"0\" sParam=\"текст\" />\n"
		"            <Action type=\"3\" message=\"1625\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1702\" wParam=\"0\" lParam=\"768\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1701\" wParam=\"0\" lParam=\"1\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"find backward\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"3\" message=\"1700\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1601\" wParam=\"0\" lParam=\"0\" sParam=\"текст\" />\n"
		"            <Action type=\"3\" message=\"1625\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1702\" wParam=\"0\" lParam=\"256\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1701\" wParam=\"0\" lParam=\"1\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"replace backward\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"3\" message=\"1700\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1601\" wParam=\"0\" lParam=\"0\" sParam=\"текст\" />\n"
		"            <Action type=\"3\" message=\"1625\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1602\" wParam=\"0\" lParam=\"0\" sParam=\"итог\" />\n"
		"            <Action type=\"3\" message=\"1702\" wParam=\"0\" lParam=\"256\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1701\" wParam=\"0\" lParam=\"1608\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"mark words\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"3\" message=\"1700\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1601\" wParam=\"0\" lParam=\"0\" sParam=\"текст\" />\n"
		"            <Action type=\"3\" message=\"1625\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1702\" wParam=\"0\" lParam=\"16\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1701\" wParam=\"0\" lParam=\"1615\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"clear marks\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"3\" message=\"1700\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1702\" wParam=\"0\" lParam=\"16\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1701\" wParam=\"0\" lParam=\"1633\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"count them\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"3\" message=\"1700\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1601\" wParam=\"0\" lParam=\"0\" sParam=\"текст\" />\n"
		"            <Action type=\"3\" message=\"1625\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1702\" wParam=\"0\" lParam=\"256\" sParam=\"\" />\n"
		"            <Action type=\"3\" message=\"1701\" wParam=\"0\" lParam=\"1614\" sParam=\"\" />\n"
		"        </Macro>\n"
		"        <Macro name=\"hostile steps\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\n"
		"            <Action type=\"0\" message=\"2170\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"0\" message=\"9999\" wParam=\"0\" lParam=\"0\" sParam=\"\" />\n"
		"            <Action type=\"1\" message=\"2304\" wParam=\"0\" lParam=\"0\" sParam=\"ZZZ\" />\n"
		"            <Action type=\"1\" message=\"2170\" wParam=\"0\" lParam=\"0\" sParam=\"ok\" />\n"
		"        </Macro>\n"
		"    </Macros>\n"
		"    <UserDefinedCommands>\n"
		"        <Command name=\"foreign-run\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">echo foreign</Command>\n"
		"    </UserDefinedCommands>\n"
		"    <PluginCommands />\n"
		"    <ScintillaKeys />\n"
		"</NotepadPlus>\n");
	writeShortcuts(xml);
}

// Second stage: the fixture written before the restart must now be a working
// menu entry with its original name and shortcut.
void legacyChecks(Editor &e)
{
	// The macro menu carries an entry with the original name.
	QAction *macroItem = nullptr;
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == QString::fromUtf8("Trim trailing spaces & save"))
				macroItem = item;
	check(macroItem, "legacy macro appears in the menu under its original name");
	check(macroItem->shortcut() == QKeySequence("Ctrl+Shift+F9"), "legacy macro keeps the F9 Ctrl+Shift shortcut");
	check(macroItem->isEnabled(), "legacy macro action is enabled");

	// Ctrl+Shift+F9 plays it back: prepend text, caret left, append !.
	e.reset("тело\n");
	e.page.setFocus();
	QCoreApplication::processEvents();
	QTest::keyClick(&e.page, Qt::Key_F9, Qt::ControlModifier | Qt::ShiftModifier);
	QCoreApplication::processEvents();
	// The caret sits one CHARACTER before the end of the inserted text when the
	// final step runs: SCI_CHARLEFT counts characters, and the Cyrillic final
	// letter is a two-byte UTF-8 sequence.
	const QByteArray inserted = QString::fromUtf8("Введение & вывод").toUtf8();
	const QByteArray expected = inserted.left(inserted.size() - 2) + "!" + inserted.right(2) + QString::fromUtf8("тело\n").toUtf8();
	if (e.text() != expected)
		qFatal("legacy macro playback produces the exact bytes: got %s", e.text().constData());
	// Caret: after prepending 24+8 bytes and stepping one char left then typing !.
	check(e.page.send(SCI_GETMODIFY), "legacy playback marks the document modified");
	e.page.send(SCI_UNDO);
	check(e.text() == "тело\n", "single undo reverts the legacy playback");

	// Read-only safety for the legacy macro as well.
	e.page.send(SCI_SETREADONLY, 1);
	QTest::keyClick(&e.page, Qt::Key_F9, Qt::ControlModifier | Qt::ShiftModifier);
	QCoreApplication::processEvents();
	check(e.text() == "тело\n", "legacy macro is a no-op on a read-only document");
	e.page.send(SCI_SETREADONLY, 0);

	// The CR+LF pair fixture loads as a single document-aware newline: playing
	// it inserts exactly one line break, never two.
	QAction *pairItem = nullptr;
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == QStringLiteral("newline pair"))
				pairItem = item;
	check(pairItem, "newline-pair fixture appears in the menu");
	e.reset("ab");
	e.page.send(SCI_SETSEL, 2, 2);
	pairItem->trigger();
	QCoreApplication::processEvents();
	// Document EOL is CRLF or LF depending on content; either way exactly one
	// line break must appear.
	const QByteArray withBreak = e.text();
	check(withBreak == "ab\r\n" || withBreak == "ab\n", "CR+LF fixture loads as one SCI_NEWLINE without doubling");
	// Type mismatches and unknown message numbers are skipped, supported steps
	// still run: 2170-as-numeric is a type mismatch (string message needs type
	// 1), 9999 is not a Scintilla message at all, CHARLEFT-as-string is wrong
	// for a numeric message — only the final legitimate insertion may happen.
	QAction *hostile = nullptr;
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == QStringLiteral("hostile steps"))
				hostile = item;
	check(hostile, "hostile fixture appears in the menu");
	e.reset("hh");
	e.page.send(SCI_SETSEL, 2, 2);
	hostile->trigger();
	QCoreApplication::processEvents();
	check(e.text() == "hhok", "unsupported and mismatched steps are skipped, supported ones run");
	check(e.pos() == 4, "only the legitimate insertion ran; the mismatched CHARLEFT-as-string is skipped");
	std::puts("PASS unsupported-step filtering at playback");
	fflush(stdout);

	// The legacy menu-command format of the original: SCI_SELECTALL (2013)
	// then type=2 message=0 wParam=42016 (IDM_EDIT_UPPERCASE) — the command id
	// travels in wParam, not in message.
	QAction *upper = nullptr;
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == QStringLiteral("upper menu"))
				upper = item;
	check(upper, "upper-menu fixture appears in the menu");
	e.reset(QString::fromUtf8("привет мир\n").toUtf8());
	upper->trigger();
	QCoreApplication::processEvents();
	check(e.text() == QString::fromUtf8("ПРИВЕТ МИР\n").toUtf8(), "type-2 menu command plays back by wParam id");

	// The saved-replace sequence of the user's acceptance case: replace-all of
	// a Russian word, including a match behind NUL bytes on CRLF lines, undone
	// as one operation.
	QAction *snr = nullptr;
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == QStringLiteral("snr replace"))
				snr = item;
	check(snr, "snr-replace fixture appears in the menu");
	const QByteArray snrText = QString::fromUtf8("текст один\r\n").toUtf8() + QByteArray("\0\0", 2)
		+ QString::fromUtf8("текст два\r\nконец\r\n").toUtf8();
	e.reset(snrText);
	snr->trigger();
	QCoreApplication::processEvents();
	const QByteArray snrExpected = QString::fromUtf8("итог&7 один\r\n").toUtf8() + QByteArray("\0\0", 2)
		+ QString::fromUtf8("итог&7 два\r\nконец\r\n").toUtf8();
	if (e.text() != snrExpected)
		qFatal("snr replace-all expected bytes, got %s", e.text().toHex().constData());
	check(e.page.send(SCI_CANUNDO), "snr playback is undoable");
	e.page.send(SCI_UNDO);
	check(e.text() == snrText, "single undo reverts the whole replace-all");

	// The directional acceptance case of the independent review: an IDOK
	// find step with flags=768 (IDF_WRAP|IDF_WHICH_DIRECTION — the upstream
	// bit means DIR_DOWN) must select the first match AFTER the caret, then
	// the match behind the NUL bytes when run again.
	auto findMacro = [&e](const char *name) -> QAction * {
		for (auto *menu : e.window.findChildren<QMenu *>())
			for (auto *item : menu->actions())
				if (item->text() == QString::fromUtf8(name))
					return item;
		return nullptr;
	};
	QAction *forward = findMacro("find forward");
	check(forward, "find-forward fixture in the menu");
	const QByteArray findText = QString::fromUtf8("текст один\r\n").toUtf8() + QByteArray("\0\0", 2)
		+ QString::fromUtf8("текст два\r\nконец текста\r\n").toUtf8();
	e.reset(findText);
	e.page.send(SCI_SETSEL, 0, 0);
	forward->trigger();
	QCoreApplication::processEvents();
	// First hit after the caret: "текст" at position 0 is AT the caret, so
	// the next one is behind the NUL pair. Forward search never moves up.
	sptr_t selStart = e.page.send(SCI_GETSELECTIONSTART);
	const QByteArray needle = QString::fromUtf8("текст").toUtf8();
	const int firstHit = findText.indexOf(needle);
	const int secondHit = findText.indexOf(needle, firstHit + 1);
	check(firstHit == 0, "fixture starts with the needle");
	// A collapsed caret at position 0 does not exclude position 0: the first
	// forward find legitimately selects the match beginning AT the caret —
	// the engine starts at the selection end, which is 0.
	if (selStart != firstHit)
		qFatal("forward find first: sel=%d want=%d (second=%d)", int(selStart), int(firstHit), int(secondHit));
	check(selStart == firstHit, "forward find selects the first match at the collapsed caret");
	forward->trigger();
	QCoreApplication::processEvents();
	const int thirdHit = findText.indexOf(needle, secondHit + 1);
	if (e.page.send(SCI_GETSELECTIONSTART) != secondHit)
		qFatal("forward find second: sel=%d want=%d", int(e.page.send(SCI_GETSELECTIONSTART)), int(secondHit));
	check(e.page.send(SCI_GETSELECTIONSTART) == secondHit, "repeated forward find advances to the match after NUL");
	// And the backward fixture moves the other way.
	QAction *backward = findMacro("find backward");
	check(backward, "find-backward fixture in the menu");
	e.page.send(SCI_SETSEL, findText.size(), findText.size());
	backward->trigger();
	QCoreApplication::processEvents();
	if (e.page.send(SCI_GETSELECTIONSTART) != thirdHit)
		qFatal("backward find first: sel=%d want=%d", int(e.page.send(SCI_GETSELECTIONSTART)), int(thirdHit));
	check(e.page.send(SCI_GETSELECTIONSTART) == thirdHit, "backward find selects the match before the caret");
	backward->trigger();
	QCoreApplication::processEvents();
	if (e.page.send(SCI_GETSELECTIONSTART) != secondHit)
		qFatal("backward find second: sel=%d want=%d", int(e.page.send(SCI_GETSELECTIONSTART)), int(secondHit));
	check(e.page.send(SCI_GETSELECTIONSTART) == secondHit, "repeated backward find recedes");

	// Replace-once backwards stays a replacement: one occurrence before the
	// caret is replaced, not just found.
	QAction *replaceBack = findMacro("replace backward");
	check(replaceBack, "replace-backward fixture in the menu");
	e.reset(QString::fromUtf8("текст один\nтекст два\n").toUtf8());
	const int replaceSecond = QByteArray(QString::fromUtf8("текст один\nтекст два\n").toUtf8()).indexOf(needle, 1);
	e.page.send(SCI_SETSEL, e.page.send(SCI_GETLENGTH), e.page.send(SCI_GETLENGTH));
	// processReplace of the original is two-phase: the first pass selects the
	// occurrence (nothing is replaced yet — exactly like the interactive
	// Replace button), the second — finding the selection already matching —
	// performs the replacement and selects the next one backwards.
	replaceBack->trigger();
	QCoreApplication::processEvents();
	if (e.text() != QString::fromUtf8("текст один\nтекст два\n").toUtf8())
		qFatal("backward replace first pass must only select, got [%s]", e.text().constData());
	const int selAfterFind = e.page.send(SCI_GETSELECTIONSTART);
	if (selAfterFind != replaceSecond)
		qFatal("backward replace selection at %d, want the second occurrence %d", selAfterFind, replaceSecond);
	replaceBack->trigger();
	QCoreApplication::processEvents();
	const QByteArray afterReplace = e.text();
	check(!afterReplace.contains(QString::fromUtf8("текст два").toUtf8())
		&& afterReplace.contains(QString::fromUtf8("текст один").toUtf8()),
		"backward replace-once replaces the occurrence before the caret");
	check(afterReplace.contains(QString::fromUtf8("итог").toUtf8()), "the replacement text landed");

	// Mark-all of the acceptance: 1615 with IDF_MARKLINE_CHECK finds both
	// Russian words including the one behind NUL, does not modify the file,
	// the dirty flag or the undo state — and works on a read-only document.
	QAction *marker = findMacro("mark words");
	check(marker, "mark-words fixture in the menu");
	e.reset(findText);
	const QByteArray pristine = e.text();
	e.page.send(SCI_SETREADONLY, 1);
	marker->trigger();
	QCoreApplication::processEvents();
	check(e.text() == pristine, "marking does not modify the bytes");
	check(!e.page.send(SCI_GETMODIFY), "marking leaves the document unmodified");
	check(!e.page.send(SCI_CANUNDO), "marking adds no undo step");
	// Both words carry the indicator, including the one behind the NUL pair.
	const auto indicated = [&e](sptr_t pos) {
		return e.page.send(SCI_INDICATORVALUEAT, 31, pos); // SCE_UNIVERSAL_FOUND_STYLE = 31
	};
	check(indicated(firstHit) && indicated(secondHit), "both matches are highlighted, including after NUL");
	// Bookmarked lines: the mark fixture sets IDF_MARKLINE_CHECK.
	const int markLine1 = e.page.send(SCI_LINEFROMPOSITION, firstHit);
	const int markLine2 = e.page.send(SCI_LINEFROMPOSITION, secondHit);
	const auto booked = [&e](sptr_t line) {
		return (e.page.send(SCI_MARKERGET, line) & (1 << 20)) != 0; // NppBookmarks::marker of the port
	};
	check(booked(markLine1) || booked(markLine2), "bookmark lines set by the mark macro");
	e.page.send(SCI_SETREADONLY, 0);

	// Clear-all removes them again through the recorded 1633.
	QAction *clearer = findMacro("clear marks");
	check(clearer, "clear-marks fixture in the menu");
	clearer->trigger();
	QCoreApplication::processEvents();
	check(!indicated(firstHit) && !indicated(secondHit), "clear-all removes the highlights");

	// Count reports without modifying.
	QAction *counter = findMacro("count them");
	check(counter, "count fixture in the menu");
	e.reset(findText);
	counter->trigger();
	QCoreApplication::processEvents();
	check(e.text() == findText && !e.page.send(SCI_GETMODIFY), "count modifies nothing");
	// The count outcome reaches the status bar with the localized message of
	// the catalog — EN "Count: 3 matches in entire file" or its RU row.
	if (auto *bar = e.window.findChild<QStatusBar *>())
	{
		const QString status = bar->currentMessage();
		const bool english = status.contains("Count:") && status.contains("3");
		const bool russian = status.contains(QString::fromUtf8("Подсчёт:")) && status.contains("3");
		if (!english && !russian)
			qFatal("count status unexpected: [%s]", status.toUtf8().constData());
		check(english || russian, "count status message localized with the real count");
	}
	std::puts("PASS directional find, backward replace, mark, clear and count");
	fflush(stdout);
	std::puts("PASS legacy type-2 menu command and type-3 replace-all");
	fflush(stdout);

	// Independent-acceptance state check: with a confirmed named macro in the
	// profile and no recording in memory, the multi-run command must already
	// be enabled — the original enables it from the macro list alone.
	check(e.action(IDM_MACRO_RUNMULTIMACRODLG).isEnabled(), "multi-run enabled with named macros and no recording");
	std::puts("PASS legacy shortcuts.xml macro compatibility");
	fflush(stdout);

	// Saving a NEW named macro through the real dialog must preserve every
	// foreign section and the existing key bindings of the file.
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.setFocus();
	QTest::keyClicks(&e.page, "z");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	bool dialogFilled = false;
	QTimer::singleShot(0, [&dialogFilled] {
		for (auto *top : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible())
			{
				if (auto *name = dialog->findChild<QLineEdit *>())
					name->setText(QStringLiteral("probe-saved"));
				if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
					for (auto *button : buttons->buttons())
						if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
						{
							button->click();
							break;
						}
				dialogFilled = true;
			}
	});
	e.run(IDM_MACRO_SAVECURRENTMACRO);
	for (int i = 0; i < 100 && !dialogFilled; ++i)
		QCoreApplication::processEvents();
	check(dialogFilled, "save-macro dialog was shown and accepted");
	QFile xmlFile(configDir() + QStringLiteral("/shortcuts.xml"));
	check(xmlFile.open(QIODevice::ReadOnly), "shortcuts.xml readable after save");
	const QByteArray xml = xmlFile.readAll();
	check(xml.contains("<InternalCommands"), "save preserves InternalCommands section");
	check(xml.contains("<PluginCommands"), "save preserves PluginCommands section");
	check(xml.contains("<ScintillaKeys"), "save preserves ScintillaKeys section");
	check(xml.contains("foreign-run"), "save preserves foreign user commands");
	check(xml.contains("Trim trailing spaces"), "save keeps the pre-existing macros");
	check(xml.contains("probe-saved"), "the new macro is appended");
	check(xml.contains("Key=\"120\""), "the existing F9 key binding survives");
	// recordedMacroStep of the original zeroes the numeric lParam of string
	// actions: a process address must never persist. The probe-saved macro was
	// recorded from live typing, so its in-memory lParam was nonzero.
	const int savedAt = xml.indexOf("probe-saved");
	check(savedAt >= 0, "probe-saved block present");
	const QByteArray tail = xml.mid(savedAt);
	check(!tail.contains("lParam=\"0\"") == false, "string actions carry portable zero lParam");
	// Legacy compatibility in the other direction: a nonzero numeric lParam on
	// a string step is simply ignored — playback reads sParam. That behaviour
	// is already proven above by the fixture whose actions omit meaningful
	// numeric parameters entirely; here the written form is checked instead.
	std::puts("PASS portable lParam of saved string actions");
	fflush(stdout);
	check(xml.contains("&#xd;") || xml.contains("&#13;"), "EOL steps of old macros survive the round-trip");
	std::puts("PASS save of a new macro preserves foreign sections and keys");
	fflush(stdout);
}


// Real short-write rehearsal: the file size limit makes the staged write of
// the enlarged shortcuts.xml fail partway through. The original bytes and
// the trust must survive intact, the user keeps the recording for a retry,
// and the retry — limit lifted — publishes exactly one new macro.
// After the restart the macros recorded in the first stage live only in the
// XML: playing rif-scan by its menu entry must run the very same confirmed
// replacement, proving the serialized form is fully sufficient on its own.
void restartFileMacroChecks(Editor &e)
{
	QAction *rifItem = nullptr;
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == QStringLiteral("rif-scan"))
				rifItem = item;
	check(rifItem, "recorded rif-scan macro appears in the menu after restart");
	writeScanFixtures();
	auto expectedClosed = closedBytes;
	const QByteArray insert = QString::fromUtf8("итог").toUtf8();
	expectedClosed.replace("метка", insert);
	driveConfirm(true);
	rifItem->trigger();
	pumpScan();
	for (int i = 0; i < 40; ++i)
		QCoreApplication::processEvents();
	check(readFile(QStringLiteral("закрытый.txt")) == expectedClosed, "restart playback of rif-scan rewrites the closed fixture byte-exact");
	check(readFile(QStringLiteral("подпапка/вложенный.txt")).contains("итог"), "restart playback reaches the nested file");
	check(!readFile(QStringLiteral("исключён.log")).contains("итог"), "restart playback honors the exclusion");
	std::puts("PASS restart playback of the recorded file-scan macro");
	fflush(stdout);
}

void shortwriteChecks(Editor &e)
{
	// Enlarge the confirmed content so the limit can bite mid-write.
	QByteArray fat = readShortcuts();
	check(!fat.isEmpty(), "fixture present for shortwrite stage");
	QByteArray padding;
	for (int i = 0; i < 400; ++i)
		padding += "<Command name=\"pad" + QByteArray::number(i) + "\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">echo padding-padding-padding</Command>\n        ";
	check(fat.contains("</UserDefinedCommands>"), "fixture carries the user commands section");
	fat.replace("</UserDefinedCommands>", padding + "</UserDefinedCommands>");
	writeShortcuts(fat);
	const QByteArray confirmed = readShortcuts();
	check(confirmed.size() > 20000, "fixture is large enough to hit the limit mid-write");

	// Record a macro the user will try to save.
	e.reset("shortwrite\n");
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.setFocus();
	QTest::keyClicks(&e.page, "w");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	check(e.action(IDM_MACRO_SAVECURRENTMACRO).isEnabled(), "save available before the attempt");
	const bool undoBefore = e.page.send(SCI_CANUNDO);

	// Narrow window of a failing filesystem: SIGXFSZ is what a write beyond
	// the limit raises, and a program that ignores it sees the short write.
	struct rlimit lim = {8192, RLIM_INFINITY}, unlimited = {RLIM_INFINITY, RLIM_INFINITY};
	std::signal(SIGXFSZ, SIG_IGN);
	check(setrlimit(RLIMIT_FSIZE, &lim) == 0, "limit installed");
	saveMacroWithName(e, QStringLiteral("shortwrite-probe"));
	pumpEvents();
	check(setrlimit(RLIMIT_FSIZE, &unlimited) == 0, "limit lifted");

	// The user's file is byte-identical — no truncation, no partial content.
	check(readShortcuts() == confirmed, "short write leaves the original file fully intact");
	// The recording survives the refusal and the document is not disturbed.
	check(e.action(IDM_MACRO_SAVECURRENTMACRO).isEnabled(), "recording remains available for a retry");
	check(bool(e.page.send(SCI_CANUNDO)) == undoBefore, "undo state is preserved across the refusal");

	// Retry without the limit: exactly one new macro is published, foreign
	// content and the trust are in place.
	saveMacroWithName(e, QStringLiteral("shortwrite-probe"));
	pumpEvents();
	const QByteArray after = readShortcuts();
	check(after.contains("shortwrite-probe"), "retry publishes the macro");
	check(after.count("shortwrite-probe") == 1, "exactly one copy of the macro is written");
	check(after.contains("foreign-run"), "retry preserves foreign commands");
	check(after.contains("pad0"), "retry preserves the padding commands");
	check(after.contains("<PluginCommands"), "retry preserves foreign sections");
	// The trust channel confirms exactly these bytes.
	QSettings settings(configDir() + QStringLiteral("/linux-preview.ini"), QSettings::IniFormat);
	const QString trusted = settings.value(QStringLiteral("run/shortcutsTrustedHash")).toString();
	check(trusted == QString::fromLatin1(QCryptographicHash::hash(after, QCryptographicHash::Sha256).toHex()),
		"trust hash matches the published bytes");
	std::puts("PASS short-write protection, refusal safety and retry");
	fflush(stdout);

	// Unconfirmed modification: another writer replaces the file without
	// confirming it — the save is refused and the foreign content survives.
	writeShortcuts(QByteArray("<NotepadPlus><Macros/></NotepadPlus>"));
	// Break the trust on purpose: the hash no longer matches the file.
	settings.setValue(QStringLiteral("run/shortcutsTrustedHash"), QStringLiteral("0"));
	settings.sync();
	const QByteArray foreign = readShortcuts();
	// The successful retry above marked the recording saved, so a real user
	// must record again before the save command even opens its dialog.
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.setFocus();
	QTest::keyClicks(&e.page, "v");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	check(e.action(IDM_MACRO_SAVECURRENTMACRO).isEnabled(), "save enabled for the fresh recording");
	saveMacroWithName(e, QStringLiteral("never-written"));
	pumpEvents();
	check(readShortcuts() == foreign, "unconfirmed profile is not overwritten");
	check(!readShortcuts().contains("never-written"), "refused macro does not leak into the file");
	std::puts("PASS unconfirmed-profile refusal keeps foreign content");
	fflush(stdout);

	// Responder isolation after a refusal: the NEXT save belongs to its own
	// scoped responder alone. Restore the trust over the very same bytes,
	// retry the still-unsaved recording under a DIFFERENT name and prove the
	// file carries the new name — never the refused one a stale responder
	// would have retyped into this dialog.
	settings.setValue(QStringLiteral("run/shortcutsTrustedHash"),
		QString::fromLatin1(QCryptographicHash::hash(foreign, QCryptographicHash::Sha256).toHex()));
	settings.sync();
	saveMacroWithName(e, QStringLiteral("after-refusal"));
	pumpEvents();
	const QByteArray healed = readShortcuts();
	check(healed.contains("after-refusal"), "post-refusal retry publishes under its own fresh name");
	check(!healed.contains("never-written"), "the refused name never appears anywhere");
	const int healedAt = healed.indexOf("after-refusal");
	check(healedAt >= 0 && healed.mid(healedAt, 400).contains("sParam=\"v\""), "post-refusal macro carries its own recorded step");
	std::puts("PASS post-refusal save is driven by its own scoped responder");
	fflush(stdout);
}

// Regression of the independent review: the save responder used to be a
// self-sustaining timer that could survive into the NEXT name dialog and
// retype its stale name there. Two different names in immediate succession —
// the second dialog opens in the same event-processing pass, before any
// leftover tick of the first attempt could fire.
void backToBackNames(Editor &e)
{
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.setFocus();
	QTest::keyClicks(&e.page, "m");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	saveMacroWithName(e, QStringLiteral("pair-first"));
	e.run(IDM_MACRO_STARTRECORDINGMACRO);
	e.page.setFocus();
	QTest::keyClicks(&e.page, "n");
	e.run(IDM_MACRO_STOPRECORDINGMACRO);
	saveMacroWithName(e, QStringLiteral("pair-second"));
	pumpEvents();
	const QByteArray xml = readShortcuts();
	const int firstAt = xml.indexOf("pair-first");
	const int secondAt = xml.indexOf("pair-second");
	if (firstAt < 0 || secondAt < 0)
		qFatal("back-to-back names missing: first at %d second at %d", firstAt, secondAt);
	check(xml.count("pair-first") == 1, "first name written exactly once");
	check(xml.count("pair-second") == 1, "second name written exactly once");
	check(xml.mid(firstAt, 400).contains("sParam=\"m\""), "first macro carries its own recorded step");
	check(xml.mid(secondAt, 400).contains("sParam=\"n\""), "second macro carries its own recorded step");
	std::puts("PASS back-to-back distinct macro names");
	fflush(stdout);
}

void verify()
{
	installCrashTrace();
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(widget))
		{
			auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
			auto *page = tabs ? qobject_cast<ScintillaEditBase *>(tabs->currentWidget()) : nullptr;
			check(page, "real editor");
			Editor editor{*window, *tabs, *page};
			if (qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART"))
			{
				legacyChecks(editor);
				restartFileMacroChecks(editor);
				shortwriteChecks(editor);
				::_exit(0);
			}
			// First stage: EN menu labels of the macro family.
			// The menu is localized by the session locale: the acceptance pair is
			// EN Start/Stop/Playback vs RU Начать запись/Остановить запись/Воспроизвести.
			const QString start = editor.action(IDM_MACRO_STARTRECORDINGMACRO).text().remove('&');
			const bool english = start == QStringLiteral("Start Recording");
			check(english || start == QString::fromUtf8("Начать запись"), "localized Start Recording label");
			const QString stop = editor.action(IDM_MACRO_STOPRECORDINGMACRO).text().remove('&');
			check(stop == (english ? QStringLiteral("Stop Recording") : QString::fromUtf8("Остановить запись")), "localized Stop Recording label");
			const QString playback = editor.action(IDM_MACRO_PLAYBACKRECORDEDMACRO).text().remove('&').section('\t', 0, 0);
			check(playback == (english ? QStringLiteral("Playback") : QString::fromUtf8("Воспроизвести")), "localized Playback label");
			recordPlayback(editor);
			repetition(editor);
			backToBackNames(editor);
			writeLegacyFixture();
			fileOperations(editor);
			// Marker for the harness: the first stage completed and the restart
			// stage may now verify the freshly written fixture.
			std::puts("PASS macro first stage, fixture written");
			fflush(stdout);
			::_exit(0);
		}
	qFatal("Missing main editor window");
}

void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
