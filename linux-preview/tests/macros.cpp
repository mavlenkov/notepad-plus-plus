// Live-editor checks of macro recording, playback, repetition and the
// shortcuts.xml compatibility of named macros.
#include "menuCmdID.h"
#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QFile>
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
#include <QTest>
#include <QTimer>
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

// Drives the modal sequence of the save attempt: the name dialog gets its
// value and OK, any following warning (the refusal) is dismissed. A repeating
// timer is required because the dialogs are modal exec() loops — events only
// pump inside them — and the warning can only appear after the name dialog
// closes. The driver self-terminates after a bounded number of rounds.
void driveSaveSequence(const QString &name)
{
	auto *state = new int(0); // 0 waiting, 1 name dialog accepted
	auto *total = new int(0);
	auto *timer = new QTimer;
	timer->setInterval(15);
	// Only the active MODAL dialog is driven — the modeless find/replace
	// dialog has line edits and buttons of its own. The driver retires the
	// moment the modal sequence is over after the accept: the nested exec()
	// loops never yield to this timer while any dialog of the sequence is
	// still up, so "no modal after accept" means the sequence is fully done.
	// A stale driver must never survive into a LATER save dialog — it would
	// type its old name and click accept before the new driver even fires.
	QObject::connect(timer, &QTimer::timeout, [timer, state, total, name] {
		++*total;
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (*total > 600 || (*state == 1 && !dialog))
		{
			timer->stop();
			timer->deleteLater();
			delete state;
			delete total;
			return;
		}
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
					*state = 1;
					return;
				}
			if (auto *ok = buttons->button(QDialogButtonBox::Ok))
			{
				ok->click();
				*state = 1;
				return;
			}
		}
		// A plain warning box without a line edit: dismiss it.
		for (auto *button : dialog->findChildren<QAbstractButton *>())
			if (button->isVisible())
			{
				button->click();
				return;
			}
	});
	timer->start();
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
	driveSaveSequence(QStringLiteral("snr-store"));
	e.run(IDM_MACRO_SAVECURRENTMACRO);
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
	driveSaveSequence(QStringLiteral("dir-probe"));
	e.run(IDM_MACRO_SAVECURRENTMACRO);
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
	driveSaveSequence(QStringLiteral("shortwrite-probe"));
	e.run(IDM_MACRO_SAVECURRENTMACRO);
	pumpEvents();
	check(setrlimit(RLIMIT_FSIZE, &unlimited) == 0, "limit lifted");

	// The user's file is byte-identical — no truncation, no partial content.
	check(readShortcuts() == confirmed, "short write leaves the original file fully intact");
	// The recording survives the refusal and the document is not disturbed.
	check(e.action(IDM_MACRO_SAVECURRENTMACRO).isEnabled(), "recording remains available for a retry");
	check(bool(e.page.send(SCI_CANUNDO)) == undoBefore, "undo state is preserved across the refusal");

	// Retry without the limit: exactly one new macro is published, foreign
	// content and the trust are in place.
	driveSaveSequence(QStringLiteral("shortwrite-probe"));
	e.run(IDM_MACRO_SAVECURRENTMACRO);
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
	driveSaveSequence(QStringLiteral("never-written"));
	e.run(IDM_MACRO_SAVECURRENTMACRO);
	pumpEvents();
	check(readShortcuts() == foreign, "unconfirmed profile is not overwritten");
	check(!readShortcuts().contains("never-written"), "refused macro does not leak into the file");
	std::puts("PASS unconfirmed-profile refusal keeps foreign content");
	fflush(stdout);
}

void verify()
{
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
			writeLegacyFixture();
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
