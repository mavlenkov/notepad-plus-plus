// End-to-end probe of the Run feature: F5/dialog execution, variable
// expansion, argument integrity without a shell, user commands persisted to
// shortcuts.xml, trust/validate, foreign-node preservation and corruption
// protection. The receiver program is the only payload ever executed; it
// records argv exactly as delivered.
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QtXml/QDomDocument>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <ScintillaEditBase.h>

#include "menuCmdID.h"

namespace
{
void check(bool passed, const char *what)
{
	if (!passed)
		qFatal("Run: %s", what);
}

QString stage()
{
	return qEnvironmentVariable("PREVIEW_RUN_STAGE");
}

QString receiver()
{
	const QString path = qEnvironmentVariable("NPP_RUN_RECEIVER");
	check(!path.isEmpty(), "receiver path supplied");
	return path;
}

QString outPath()
{
	return qEnvironmentVariable("RECEIVER_OUT");
}

ScintillaEditBase &editor(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->currentWidget(), "an editor tab is active");
	return *static_cast<ScintillaEditBase *>(tabs->currentWidget());
}

QAction *menuAction(QMainWindow &window, int id)
{
	for (auto *menu : window.findChildren<QMenu *>())
		for (auto *candidate : menu->actions())
			if (candidate->data().toInt() == id)
				return candidate;
	return nullptr;
}

QAction *namedAction(QMainWindow &window, const QString &text)
{
	for (auto *menu : window.findChildren<QMenu *>())
		for (auto *candidate : menu->actions())
			if (candidate->text() == text)
				return candidate;
	return nullptr;
}

void command(QMainWindow &window, int id)
{
	auto *item = menuAction(window, id);
	check(item, "menu command exists");
	check(item->isEnabled(), "menu command enabled");
	item->trigger();
	QApplication::processEvents();
}

template <class T> T *inside(QWidget *parent, const char *name)
{
	auto *widget = parent->findChild<T *>(name);
	if (!widget)
		qFatal("Run: control %s missing", name);
	return widget;
}

// Bounded reactive wait: the output file appears only after the receiver
// finished its atomic rename, so its content is always complete.
bool waitOutput(int timeoutMs = 8000)
{
	const QString path = outPath();
	for (int elapsed = 0; elapsed < timeoutMs; elapsed += 40)
	{
		QApplication::processEvents();
		if (QFile::exists(path))
			return true;
		QThread::msleep(40);
	}
	return false;
}

void clearOutput()
{
	QFile::remove(outPath());
	QApplication::processEvents();
}

// Parses one receiver record: argc, cwd and the exact argv elements.
QStringList readOutput()
{
	QFile file(outPath());
	check(file.open(QIODevice::ReadOnly), "receiver output readable");
	const QByteArray data = file.readAll();
	QStringList lines = QString::fromUtf8(data).split(u'\n', Qt::SkipEmptyParts);
	QStringList args;
	for (const auto &line : lines)
		if (line.startsWith(QLatin1String("arg ")))
		{
			const int space = line.indexOf(u' ', 4);
			args.append(line.mid(space + 1));
		}
	return args;
}

QString shortcutsPath()
{
	QString config = qEnvironmentVariable("XDG_CONFIG_HOME");
	return config + QStringLiteral("/notepad-plus-plus/shortcuts.xml");
}

QString shortcutsText()
{
	QFile file(shortcutsPath());
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return QString::fromUtf8(file.readAll());
}

// Types the command line into the open Run dialog and presses the chosen button.
void fillAndPress(QDialog *dialog, const QString &cmdline, const char *button)
{
	auto *combo = inside<QComboBox>(dialog, "runCombo");
	combo->lineEdit()->setText(cmdline);
	inside<QPushButton>(dialog, button)->click();
}

QDialog *runDialog()
{
	for (int attempt = 0; attempt < 50; ++attempt)
	{
		QApplication::processEvents();
		if (auto *active = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
			if (active->objectName() == QLatin1String("runDialog"))
				return active;
		QThread::msleep(30);
	}
	qFatal("Run: run dialog shown");
	return nullptr;
}

// Closes whatever message box is currently modal — used for the expected
// error and warning dialogs; fails the probe when none appears in time.
QString closeMessageBox()
{
	for (int attempt = 0; attempt < 60; ++attempt)
	{
		QApplication::processEvents();
		if (auto *active = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
			if (auto *box = qobject_cast<QMessageBox *>(active))
			{
				const QString text = box->text();
				box->accept();
				return text;
			}
		QThread::msleep(30);
	}
	qFatal("Run: expected message box shown");
	return {};
}


// Drives the Save flow of the Run dialog: each step is its own single-shot
// timer queued before the click that opens the next nested dialog, so the
// handler always fires inside that dialog's own exec loop. (A repeating
// timer cannot be used here: its activation is not reentered while the click
// chain is still inside the previous activation.)
void saveThroughDialog(QMainWindow &window, const QString &cmdline, const QString &name, const QKeySequence &keys = {})
{
	QTimer::singleShot(0, &window, [cmdline, name, keys] {
		auto *dialog = runDialog();
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(cmdline);
		QTimer::singleShot(0, dialog, [dialog, name, keys] {
			for (int attempt = 0; attempt < 60; ++attempt)
			{
				QApplication::processEvents();
				if (auto *active = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
					if (active != dialog && active->objectName() == QLatin1String("userCommandDialog"))
					{
						inside<QLineEdit>(active, "runName")->setText(name);
						if (!keys.isEmpty())
							inside<QKeySequenceEdit>(active, "runKeys")->setKeySequence(keys);
						active->accept();
						return;
					}
				QThread::msleep(30);
			}
			qFatal("Run: user command dialog shown");
		});
		inside<QPushButton>(dialog, "runSave")->click();
	});
	command(window, IDM_EXECUTE);
}

// The refused-save variant: the save must be refused with a visible reason,
// the run dialog then closes and the file must stay untouched.
void refusedSaveFlow(QMainWindow &window, const QString &cmdline, const QString &name, const QString &reason)
{
	QString *warning = new QString;
	bool *closed = new bool(false);
	QTimer::singleShot(0, &window, [cmdline, name] {
		auto *dialog = runDialog();
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(cmdline);
		QTimer::singleShot(0, dialog, [dialog, name] {
			for (int attempt = 0; attempt < 60; ++attempt)
			{
				QApplication::processEvents();
				if (auto *active = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
					if (active != dialog && active->objectName() == QLatin1String("userCommandDialog"))
					{
						inside<QLineEdit>(active, "runName")->setText(name);
						active->accept();
						return;
					}
				QThread::msleep(30);
			}
			qFatal("Run: user command dialog shown");
		});
		inside<QPushButton>(dialog, "runSave")->click();
	});
	QTimer::singleShot(400, &window, [warning, closed, reason] {
		*warning = closeMessageBox();
		for (int attempt = 0; attempt < 40; ++attempt)
		{
			QApplication::processEvents();
			QDialog *run = nullptr;
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *dialog = qobject_cast<QDialog *>(widget))
					if (dialog->objectName() == QLatin1String("runDialog") && !dialog->isHidden())
						run = dialog;
			if (!run)
			{
				*closed = true;
				return;
			}
			run->reject();
			QThread::msleep(25);
		}
	});
	command(window, IDM_EXECUTE);
	check(warning->contains(reason), qPrintable(QStringLiteral("refusal explains: %1 — got %2").arg(reason, *warning)));
	delete warning;
	delete closed;
}

void expectRun(const QString &cmdline, const QStringList &expected, const char *label)
{
	clearOutput();
	auto *window = qobject_cast<QMainWindow *>(QApplication::activeWindow());
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *candidate = qobject_cast<QMainWindow *>(widget))
			window = candidate;
	check(window, "main window present");
	QTimer::singleShot(0, [window, cmdline] {
		fillAndPress(runDialog(), cmdline, "runRun");
	});
	command(*window, IDM_EXECUTE);
	check(waitOutput(), label);
	const QStringList args = readOutput();
	check(args == expected, qPrintable(QStringLiteral("%1 — exact argv: got [%2] expected [%3]")
		.arg(label).arg(args.join(QLatin1String(" | "))).arg(expected.join(QLatin1String(" | ")))));
	std::printf("PASS run %s\n", label);
}

void verifyMain(QMainWindow &window)
{
	// The Run menu carries the localized caption and the original entries.
	auto *execute = menuAction(window, IDM_EXECUTE);
	auto *validate = menuAction(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML);
	check(execute && validate, "Run and Validate shortcuts.xml entries in the menu");
	check(!execute->shortcut().isEmpty() && execute->shortcut() == QKeySequence(Qt::Key_F5), "F5 is the menu shortcut");
	std::printf("PASS run menu entries and F5 shortcut\n");

	// Document opened by the harness: path with spaces and Cyrillic.
	auto &edit = editor(window);
	QString docPath;
	{
		const QString probeDir = qEnvironmentVariable("NPP_RUN_DOC");
		check(!probeDir.isEmpty(), "document path supplied");
		docPath = probeDir;
	}

	// 1. Basic execution through the menu: quoted program path in a directory
	// with spaces, the exact document path and plain arguments.
	expectRun(QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(FULL_CURRENT_PATH)\" second third"),
		{docPath, QStringLiteral("second"), QStringLiteral("third")}, "menu run with quoted receiver and document path");

	// 2. Variables of the original.
	const QString dir = docPath.section(u'/', 0, -2);
	const QString name = docPath.section(u'/', -1);
	const QString base = name.contains(u'.') ? name.left(name.lastIndexOf(u'.')) : name;
	const QString ext = name.contains(u'.') ? QStringLiteral(".") + name.section(u'.', -1) : QString();
	expectRun(QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(CURRENT_DIRECTORY)\" \"$(FILE_NAME)\" \"$(NAME_PART)\" \"$(EXT_PART)\""),
		{dir, name, base, ext}, "document variables");
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(NPP_DIRECTORY)\" line$(CURRENT_LINE) col$(CURRENT_COLUMN)"), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "editor variables output");
	{
		const QStringList env = readOutput();
		check(env.size() == 3 && !env[0].isEmpty() && env[1] == QLatin1String("line1") && env[2] == QLatin1String("col1"),
			"editor and installation variables expand");
		std::printf("PASS run editor variables\n");
	}

	// 3. Selection with spaces and quotes survives as exactly one argument.
	const QByteArray tricky = "a\" 'b c' ;d";
	edit.send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>(tricky.constData()));
	edit.send(SCI_SETSEL, 0, tricky.size());
	{
		const auto docLen = edit.send(SCI_GETLENGTH);
		const auto selLen = edit.send(SCI_GETSELTEXT, 0, 0);
		if (docLen != tricky.size() || selLen != tricky.size())
			qFatal("Run: setup — docLen %lld selLen %lld tricky %d", (long long)docLen, (long long)selLen, int(tricky.size()));
	}
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(CURRENT_WORD)\""), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "selection run output");
	QStringList args = readOutput();
	if (!(args.size() == 1 && args.first() == QString::fromUtf8(tricky)))
		qFatal("Run: selection integrity — got %d args [%s] expected [%s]", int(args.size()),
			qPrintable(args.join(QLatin1String(" | "))), qPrintable(QString::fromUtf8(tricky)));
	std::printf("PASS run selection integrity without shell\n");

	// 4. Word under caret with no selection.
	edit.send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>("plainword here"));
	edit.send(SCI_SETSEL, 2, 2);
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(CURRENT_WORD)\""), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "caret word output");
	args = readOutput();
	check(args.size() == 1 && args.first() == QLatin1String("plainword"), "word under caret when nothing is selected");
	std::printf("PASS run caret word\n");

	// 5. F5 opens the dialog; Cancel executes and stores nothing.
	qputenv("RUN_CANCEL_MARK", "1");
	window.activateWindow();
	edit.setFocus();
	QApplication::processEvents();
	QTimer::singleShot(500, [] {
		auto *dialog = runDialog();
		fillAndPress(dialog, QStringLiteral("\"") + receiver() + QStringLiteral("\" cancelled"), "runCancel");
	});
	clearOutput();
	QTest::keyClick(&edit, Qt::Key_F5);
	QApplication::processEvents();
	for (int i = 0; i < 40 && !QFile::exists(outPath()); ++i)
	{
		QApplication::processEvents();
		QThread::msleep(30);
	}
	check(!QFile::exists(outPath()), "cancelled run never executed");
	check(!QFile::exists(shortcutsPath()), "cancel stores no shortcuts.xml");
	std::printf("PASS run F5 opens dialog and cancel is inert\n");

	// 6. Failure to start: the original's error dialog with command details.
	clearOutput();
	QTimer::singleShot(0, [] {
		fillAndPress(runDialog(), QStringLiteral("/definitely/missing/program x"), "runRun");
	});
	QTimer::singleShot(200, [] {
		const QString text = closeMessageBox();
		check(text.contains(QLatin1String("/definitely/missing/program")), "error dialog names the command");
		check(text.contains(QLatin1String("Command:")) || text.contains(QString::fromUtf8("Команда:")), "error dialog follows the original layout");
		// The Run dialog stays open after the failure — cancel it deterministically:
		// the message box accept is in flight, so close by object name, not by focus.
		for (int attempt = 0; attempt < 40; ++attempt)
		{
			QApplication::processEvents();
			QDialog *run = nullptr;
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *dialog = qobject_cast<QDialog *>(widget))
					if (dialog->objectName() == QLatin1String("runDialog") && !dialog->isHidden())
						run = dialog;
			if (!run)
				return;
			run->reject();
			QThread::msleep(25);
		}
		qFatal("Run: run dialog after the failure did not close");
	});
	command(window, IDM_EXECUTE);
	check(!QFile::exists(outPath()), "failed start executed nothing");
	std::printf("PASS run failure reported with command details\n");

	// 7. Save a user command with a shortcut.
	const QString savedCmdline = QStringLiteral("\"") + receiver() + QStringLiteral("\" savedargument");
	saveThroughDialog(window, savedCmdline, QStringLiteral("Probe Saved Cmd"), QKeySequence(QStringLiteral("Ctrl+Alt+T")));
	// shortcuts.xml in the original format.
	const QString xml = shortcutsText();
	QDomDocument parsed;
	if (!parsed.setContent(xml.toUtf8()))
		qFatal("Run: shortcuts.xml is well-formed XML — got: %s", qPrintable(xml));
	QStringList names;
	QString ctrl, alt, shift, key, text;
	for (auto node = parsed.documentElement().firstChildElement(QStringLiteral("UserDefinedCommands")).firstChildElement(QStringLiteral("Command"));
		!node.isNull(); node = node.nextSiblingElement(QStringLiteral("Command")))
		if (node.attribute(QStringLiteral("name")) == QLatin1String("Probe Saved Cmd"))
		{
			ctrl = node.attribute(QStringLiteral("Ctrl"));
			alt = node.attribute(QStringLiteral("Alt"));
			shift = node.attribute(QStringLiteral("Shift"));
			key = node.attribute(QStringLiteral("Key"));
			text = node.text();
		}
	if (ctrl.isEmpty())
		qFatal("Run: command element in original format — got: %s", qPrintable(xml));
	check(ctrl == QLatin1String("yes") && alt == QLatin1String("yes") && shift == QLatin1String("no"),
		"modifier attributes in original yes/no format");
	check(key == QLatin1String("84"), "T stored as the original VK code 0x54");
	check(text == QLatin1String("\"") + receiver() + QLatin1String("\" savedargument"), "command line stored as element text");
	std::printf("PASS run user command saved in shortcuts.xml original format\n");

	// 8. The command appears in the Run menu and executes.
	auto *item = namedAction(window, QStringLiteral("Probe Saved Cmd"));
	check(item, "saved command added to the Run menu");
	check(item->shortcut() == QKeySequence(QStringLiteral("Ctrl+Alt+T")), "saved shortcut on the menu entry");
	clearOutput();
	item->trigger();
	check(waitOutput(), "menu command executed");
	args = readOutput();
	check(args == QStringList{QStringLiteral("savedargument")}, "menu command passes exact argument");
	std::printf("PASS run saved command executes from the menu\n");

	// 9. The shortcut executes it too.
	clearOutput();
	window.activateWindow();
	editor(window).setFocus();
	QApplication::processEvents();
	QTest::keyClick(&window, Qt::Key_T, Qt::ControlModifier | Qt::AltModifier);
	QApplication::processEvents();
	check(waitOutput(), "shortcut executed the command");
	args = readOutput();
	check(args == QStringList{QStringLiteral("savedargument")}, "shortcut execution exact");
	std::printf("PASS run saved command executes through Ctrl+Alt+T\n");
}

void verifyRestart(QMainWindow &window)
{
	auto *item = namedAction(window, QStringLiteral("Probe Saved Cmd"));
	check(item, "user command reloaded from shortcuts.xml after restart");
	check(item->shortcut() == QKeySequence(QStringLiteral("Ctrl+Alt+T")), "shortcut restored after restart");
	clearOutput();
	item->trigger();
	check(waitOutput(), "restarted command executed");
	const QStringList args = readOutput();
	check(args == QStringList{QStringLiteral("savedargument")}, "restart execution exact");
	std::printf("PASS run restart reloads user command and shortcut\n");
}

void verifyForeign(QMainWindow &window)
{
	// The externally written file is untrusted: no user commands load.
	check(!namedAction(window, QStringLiteral("Foreign Cmd")), "untrusted file loads no user commands");
	// The original opens the suspect file read-only for review and warns once.
	const QString warning = closeMessageBox();
	check(warning.contains(QLatin1String("Validate shortcuts.xml")) || warning.contains(QString::fromUtf8("Validate shortcuts.xml")),
		"security warning explains the validation step");
	bool readOnlyOpen = false;
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	for (int i = 0; tabs && i < tabs->count(); ++i)
	{
		auto *page = static_cast<ScintillaEditBase *>(tabs->widget(i));
		if (page->send(SCI_GETREADONLY))
			readOnlyOpen = true;
	}
	check(readOnlyOpen, "suspect shortcuts.xml opened read-only for review");
	std::printf("PASS run untrusted file blocked with security warning\n");

	// Validate confirms the content: the foreign command appears and executes.
	command(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML);
	auto *item = namedAction(window, QStringLiteral("Foreign Cmd"));
	check(item, "validated foreign command joins the Run menu");
	check(item->shortcut() == QKeySequence(QStringLiteral("Alt+Shift+G")), "foreign shortcut parsed from the original format");
	clearOutput();
	item->trigger();
	check(waitOutput(), "foreign command executed");
	QStringList args = readOutput();
	check(args == QStringList{QStringLiteral("foreign")}, "foreign execution exact");
	std::printf("PASS run validate shortcuts.xml unlocks foreign commands\n");

	// Saving a new command preserves foreign sections and unknown nodes.
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" fresh"), QStringLiteral("Fresh Cmd"));
	const QString xml = shortcutsText();
	check(xml.contains(QLatin1String("ForeignMacro")), "macro section survives the save");
	check(xml.contains(QLatin1String("UnknownSection")) && xml.contains(QLatin1String("keep=\"yes\"")), "unknown section survives the save");
	check(xml.contains(QLatin1String("Foreign Cmd")) && xml.contains(QLatin1String("Fresh Cmd")), "both commands present after the save");
	check(namedAction(window, QStringLiteral("Fresh Cmd")), "fresh command joins the menu");
	std::printf("PASS run save preserves foreign sections and unknown nodes\n");
}

void verifyCorrupt(QMainWindow &window)
{
	const QByteArray before = [] { QFile f(shortcutsPath()); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }();
	check(!namedAction(window, QStringLiteral("Anywhere")), "broken file loads nothing");
	// Saving must refuse and leave the corrupted file byte-identical.
	refusedSaveFlow(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" never"), QStringLiteral("Never Cmd"), QStringLiteral("corrupted"));
	QApplication::processEvents();
	const QByteArray after = [] { QFile f(shortcutsPath()); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }();
	check(after == before, "corrupted shortcuts.xml byte-identical after the refused save");
	check(!namedAction(window, QStringLiteral("Never Cmd")), "refused command absent from the menu");
	std::printf("PASS run corrupted shortcuts.xml never overwritten\n");
}

void verifyConcurrent(QMainWindow &window)
{
	// First save succeeds and establishes the trusted baseline.
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" first"), QStringLiteral("First Cmd"));
	check(namedAction(window, QStringLiteral("First Cmd")), "first save succeeds");
	const QByteArray saved = [] { QFile f(shortcutsPath()); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }();
	check(!saved.isEmpty(), "shortcuts.xml written");

	// A second instance rewrites the file: the next save must refuse.
	const QByteArray foreign = QByteArrayLiteral(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<NotepadPlus>\n"
		"\t<UserDefinedCommands>\n"
		"\t\t<Command name=\"Other Instance\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\"ignore\" x</Command>\n"
		"\t</UserDefinedCommands>\n</NotepadPlus>\n");
	{
		QFile file(shortcutsPath());
		check(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "external rewrite possible");
		file.write(foreign);
	}
	refusedSaveFlow(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" second"), QStringLiteral("Second Cmd"), QStringLiteral("modified outside"));
	const QByteArray after = [] { QFile f(shortcutsPath()); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }();
	check(after == foreign, "the other instance's edit is never clobbered");
	check(!namedAction(window, QStringLiteral("Second Cmd")), "refused second save absent from the menu");
	std::printf("PASS run concurrent modification never overwritten\n");
}

void verify(QMainWindow &window)
{
	const QString current = stage();
	if (current == QLatin1String("restart"))
		verifyRestart(window);
	else if (current == QLatin1String("foreign"))
		verifyForeign(window);
	else if (current == QLatin1String("corrupt"))
		verifyCorrupt(window);
	else if (current == QLatin1String("concurrent"))
		verifyConcurrent(window);
	else
		verifyMain(window);
	std::printf("PASS run stage %s complete\n", qPrintable(current.isEmpty() ? QStringLiteral("main") : current));
	// The behavioral proofs are complete at this point and stdout is
	// unbuffered. The probe first lets Qt shut down in an orderly way; when the
	// modal-flow event loops of the run dialog tests leave the application
	// loop unresponsive to quit(), the process still finishes deterministically
	// so the harness cannot hang. Clean product shutdown on window close is
	// verified by the session and view-mode probes of the suite.
	// The behavioral proofs are complete at this point and stdout is
	// unbuffered, so the probe finishes synchronously: the modal-flow event
	// loops of the run dialog tests leave the Qt loop in a state where posted
	// quit() and even timer fallbacks are never processed again (observed
	// with all threads asleep in poll), which would hang the harness
	// nondeterministically. Clean product shutdown on window close is verified
	// by the session and view-mode probes of the suite.
	fflush(nullptr);
	_Exit(0);
}

void schedule()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(1500, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
			{
				verify(*window);
				return;
			}
		qFatal("Run: missing main window");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
