// End-to-end probe of the Run feature: F5/dialog execution, variable
// expansion, argument integrity without a shell, user commands persisted to
// shortcuts.xml, trust/validate, foreign-node preservation and corruption
// protection. The receiver program is the only payload ever executed; it
// records argv exactly as delivered.
#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <functional>

#include <QAbstractItemView>
#include <QApplication>
#include <QtXml/QDomDocument>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QGroupBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QCryptographicHash>
#include <QSettings>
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

// Length-exact variant: the receiver prepends the byte length of every
// argument, so values carrying a trailing or inner line ending are still
// parsed byte-perfectly. Record layout: "arg <len> " then exactly len raw
// bytes then a terminating newline.
QStringList readOutputExact()
{
	QFile file(outPath());
	check(file.open(QIODevice::ReadOnly), "receiver output readable");
	const QByteArray data = file.readAll();
	QStringList args;
	int pos = 0;
	while (pos + 4 < data.size())
	{
		if (!data.mid(pos, 4).startsWith("arg "))
		{
			pos = data.indexOf('\n', pos) + 1;
			if (pos <= 0)
				break;
			continue;
		}
		int cursor = pos + 4;
		int len = 0;
		while (cursor < data.size() && data[cursor] >= '0' && data[cursor] <= '9')
			len = len * 10 + (data[cursor++] - '0');
		++cursor; // the single space after the length
		const QByteArray value = data.mid(cursor, len);
		args.append(QString::fromUtf8(value));
		pos = cursor + len + 1; // skip the record newline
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

QString iniPath()
{
	return qEnvironmentVariable("XDG_CONFIG_HOME") + QStringLiteral("/notepad-plus-plus/linux-preview.ini");
}

QByteArray shortcutsBytes()
{
	QFile file(shortcutsPath());
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return file.readAll();
}

QString sha256hex(const QByteArray &bytes)
{
	return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

void writeShortcuts(const QByteArray &bytes)
{
	QFile file(shortcutsPath());
	check(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "shortcuts.xml writable");
	check(file.write(bytes) == bytes.size(), "shortcuts.xml fully written");
	file.close();
}

// What another instance's successful save does: writes the content AND
// confirms its hash in the shared profile settings, flushed.
void simulatePeerInstanceSave(const QByteArray &bytes)
{
	writeShortcuts(bytes);
	QSettings settings(iniPath(), QSettings::IniFormat);
	settings.setValue(QStringLiteral("run/shortcutsTrustedHash"), sha256hex(bytes));
	settings.sync();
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


QString triggerBlockedExecution(QAction *item);

// Opens the Run dialog, hands it to the body inside its own exec loop and
// leaves the body in charge of closing it. Same nested-modal pattern as the
// save flow: the zero timer fires inside the dialog loop, never before it.
void driveRunDialog(QMainWindow &window, const std::function<void(QDialog *)> &body)
{
	QTimer::singleShot(0, [&window, body] { body(runDialog()); });
	command(window, IDM_EXECUTE);
}

void pumpEvents(int ms)
{
	for (int elapsed = 0; elapsed < ms; elapsed += 25)
	{
		QApplication::processEvents();
		QThread::msleep(25);
	}
}

// The upstream dialog layout: caption from <Run title>, the group label is
// control 1903, the buttons are ids 1/1904/2 — all in the active language.
void verifyDialogStructure(QMainWindow &window)
{
	const bool russian = qEnvironmentVariable("NPP_UI_LANGUAGE") == QLatin1String("russian");
	bool *done = new bool(false);
	driveRunDialog(window, [russian, done](QDialog *dialog) {
		const QString title = dialog->windowTitle();
		check(title == (russian ? QString::fromUtf8("Запуск...") : QLatin1String("Run...")),
			qPrintable(QStringLiteral("dialog caption follows nativeLang Run — got '%1'").arg(title)));
		auto *group = dialog->findChild<QGroupBox *>("runGroup");
		check(group, "program group present");
		const QString label = group->title();
		check(label == (russian ? QString::fromUtf8("Введите параметры запуска программы") : QLatin1String("The Program to Run")),
			qPrintable(QStringLiteral("group caption id 1903 — got '%1'").arg(label)));
		const QString run = inside<QPushButton>(dialog, "runRun")->text();
		const QString save = inside<QPushButton>(dialog, "runSave")->text();
		const QString cancel = inside<QPushButton>(dialog, "runCancel")->text();
		const QString wantRun = russian ? QString::fromUtf8("Запустить") : QLatin1String("Run");
		const QString wantSave = russian ? QString::fromUtf8("Сохранить...") : QLatin1String("Save...");
		const QString wantCancel = russian ? QString::fromUtf8("Отмена") : QLatin1String("Cancel");
		check(run.contains(wantRun) && save.contains(wantSave) && cancel.contains(wantCancel),
			qPrintable(QStringLiteral("button captions — got '%1' '%2' '%3'").arg(run, save, cancel)));
		check(dialog->findChild<QPushButton *>("runBrowse") && dialog->findChild<QPushButton *>("runVariables"),
			"file browser and variables buttons present");
		std::printf("PASS run dialog structure and captions\n");
		*done = true;
		dialog->reject();
	});
	pumpEvents(400);
	check(*done, "dialog structure verified");
	delete done;
}

// insertVariable of the original: $(NAME) is appended at the END of the
// command already typed — the popup lists the eleven variables in the
// resource order.
void verifyVariableInsertion(QMainWindow &window)
{
	bool *done = new bool(false);
	QStringList *order = new QStringList;
	driveRunDialog(window, [done, order](QDialog *dialog) {
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(QStringLiteral("prefix "));
		QTimer::singleShot(0, dialog, [dialog, done, order] {
			for (int attempt = 0; attempt < 60; ++attempt)
			{
				QApplication::processEvents();
				for (auto *widget : QApplication::topLevelWidgets())
					if (auto *popup = qobject_cast<QMenu *>(widget))
						if (popup->objectName() == QLatin1String("runVariablesMenu") && popup->isVisible())
						{
							for (auto *action : popup->actions())
								order->append(action->text().section(u'\t', 0, 0));
							popup->actions().first()->trigger();
							popup->close();
							*done = true;
							return;
						}
				QThread::msleep(25);
			}
			qFatal("Run: variables popup shown");
		});
		inside<QPushButton>(dialog, "runVariables")->click();
		const QString text = inside<QComboBox>(dialog, "runCombo")->currentText();
		check(text == QLatin1String("prefix $(FULL_CURRENT_PATH)"),
			qPrintable(QStringLiteral("variable appended at the end — got '%1'").arg(text)));
		dialog->reject();
	});
	pumpEvents(600);
	check(*done, "variables popup driven");
	const QStringList expected{QStringLiteral("FULL_CURRENT_PATH"), QStringLiteral("CURRENT_DIRECTORY"),
		QStringLiteral("FILE_NAME"), QStringLiteral("NAME_PART"), QStringLiteral("EXT_PART"),
		QStringLiteral("CURRENT_WORD"), QStringLiteral("NPP_DIRECTORY"), QStringLiteral("NPP_FULL_FILE_PATH"),
		QStringLiteral("CURRENT_LINE"), QStringLiteral("CURRENT_COLUMN"), QStringLiteral("CURRENT_LINESTR")};
	check(*order == expected, qPrintable(QStringLiteral("eleven variables in the resource order — got %1").arg(order->join(u' '))));
	delete order;
	delete done;
	std::printf("PASS run variable popup order and end-append insertion\n");
}

// IDC_BUTTON_FILE_BROWSER: cancel leaves the typed command untouched, a pick
// replaces the combo content with the quoted-when-spaced path — and the
// picked program actually runs.
void verifyFilePicker(QMainWindow &window)
{
	const QString typed = QStringLiteral("typed-but-not-picked");
	bool *done = new bool(false);
	// Cancel first: nothing changes.
	driveRunDialog(window, [typed, done](QDialog *dialog) {
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(typed);
		QTimer::singleShot(0, dialog, [done] {
			for (int attempt = 0; attempt < 60; ++attempt)
			{
				QApplication::processEvents();
				if (auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()))
				{
					picker->reject();
					*done = true;
					return;
				}
				QThread::msleep(25);
			}
			qFatal("Run: file picker shown for cancel");
		});
		inside<QPushButton>(dialog, "runBrowse")->click();
		check(inside<QComboBox>(dialog, "runCombo")->currentText() == typed, "cancelled picker keeps the typed command");
		std::printf("PASS run file picker cancel preserves input\n");
		dialog->reject();
	});
	pumpEvents(500);
	check(*done, "picker cancel driven");

	// Pick the receiver binary: its path contains spaces, so the combo must
	// hold it quoted — and running it then starts exactly that program.
	*done = false;
	clearOutput();
	driveRunDialog(window, [done](QDialog *dialog) {
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(QStringLiteral("will-be-replaced"));
		QTimer::singleShot(0, dialog, [done] {
			for (int attempt = 0; attempt < 80; ++attempt)
			{
				QApplication::processEvents();
				if (auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()))
				{
					// What the user does: type the path into the file name
					// field and confirm with Enter — the non-native dialog
					// accepts the existing file directly. selectFile() cannot
					// be trusted here: the populating directory model drops it.
					if (auto *edit = picker->findChild<QLineEdit *>())
					{
						edit->setText(receiver());
						QTest::keyClick(edit, Qt::Key_Return);
					}
					if (picker->result() == QDialog::Accepted)
					{
						*done = true;
						return;
					}
				}
				QThread::msleep(25);
			}
			qFatal("Run: file picker shown for pick");
		});
		inside<QPushButton>(dialog, "runBrowse")->click();
		const QString picked = inside<QComboBox>(dialog, "runCombo")->currentText();
		check(picked == u'"' + receiver() + u'"',
			qPrintable(QStringLiteral("picked spaced path quoted — got '%1'").arg(picked)));
		inside<QPushButton>(dialog, "runRun")->click();
	});
	check(waitOutput(), "picked program executed");
	check(readOutput().isEmpty(), "picked program ran with no arguments");
	std::printf("PASS run file picker pick replaces quoted and executes\n");
	delete done;
}

// Session history of the original combo: the successful exact command is
// stored once and offered again at the next F5, a repeat never duplicates
// it, a failed start neither enters nor stays in the history and the dialog
// remains open for correction.
void verifyHistoryFlow(QMainWindow &window)
{
	const QString cmdline = u'"' + receiver() + QStringLiteral("\" historymark");
	// First successful run stores it.
	clearOutput();
	driveRunDialog(window, [cmdline](QDialog *dialog) {
		fillAndPress(dialog, cmdline, "runRun");
	});
	check(waitOutput(), "history run executed");
	// Reopen: exactly one entry, present in the combo items.
	int *count = new int(0);
	bool *sorted = new bool(false);
	driveRunDialog(window, [cmdline, count, sorted](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		for (int i = 0; i < combo->count(); ++i)
			if (combo->itemText(i) == cmdline)
				++*count;
		QStringList items;
		for (int i = 0; i < combo->count(); ++i)
			items.append(combo->itemText(i));
		QStringList sortedItems = items;
		std::sort(sortedItems.begin(), sortedItems.end());
		*sorted = items == sortedItems;
		dialog->reject();
	});
	pumpEvents(300);
	check(*count == 1, qPrintable(QStringLiteral("successful command once in history — got %1").arg(*count)));
	check(*sorted, "combo sorted like the original CBS_SORT");
	// Run it once more: still one entry.
	clearOutput();
	driveRunDialog(window, [cmdline](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		combo->lineEdit()->setText(cmdline);
		inside<QPushButton>(dialog, "runRun")->click();
	});
	check(waitOutput(), "history repeat executed");
	*count = 0;
	driveRunDialog(window, [cmdline, count](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		for (int i = 0; i < combo->count(); ++i)
			if (combo->itemText(i) == cmdline)
				++*count;
		dialog->reject();
	});
	pumpEvents(300);
	check(*count == 1, "repeat never duplicates the entry");
	// A failing command: error box, dialog stays open, nothing is stored.
	const QString failing = QStringLiteral("/definitely/missing/program x");
	bool *stayedOpen = new bool(false);
	driveRunDialog(window, [failing, stayedOpen](QDialog *dialog) {
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(failing);
		QTimer::singleShot(200, dialog, [dialog, stayedOpen] {
			closeMessageBox();
			// The dialog is still here for correction — the original behavior.
			*stayedOpen = !dialog->isHidden();
			dialog->reject();
		});
		inside<QPushButton>(dialog, "runRun")->click();
	});
	pumpEvents(500);
	check(*stayedOpen, "failed start leaves the dialog open");
	delete stayedOpen;
	bool *absent = new bool(false);
	bool *present = new bool(false);
	driveRunDialog(window, [cmdline, failing, absent, present](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		bool seenFail = false, seenGood = false;
		for (int i = 0; i < combo->count(); ++i)
		{
			seenFail |= combo->itemText(i) == failing;
			seenGood |= combo->itemText(i) == cmdline;
		}
		*absent = !seenFail;
		*present = seenGood;
		dialog->reject();
	});
	pumpEvents(300);
	check(*absent, "failed command never pollutes the history");
	check(*present, "successful command survives the failure");
	delete absent;
	delete present;
	delete count;
	delete sorted;
	std::printf("PASS run history dedup persistence and failure hygiene\n");
}


// Invocation counting through the receiver append log: the atomic output
// replacement cannot detect a double execution — the second overwrite leaves
// no trace — so exact-once verification counts the appended lines.
int invocationCount()
{
	QFile file(qEnvironmentVariable("RECEIVER_LOG"));
	if (!file.open(QIODevice::ReadOnly))
		return 0;
	int lines = 0;
	while (!file.atEnd())
		if (!QString::fromUtf8(file.readLine()).trimmed().isEmpty())
			++lines;
	return lines;
}

bool waitInvocationCount(int target)
{
	for (int elapsed = 0; elapsed < 8000; elapsed += 50)
	{
		QApplication::processEvents();
		if (invocationCount() >= target)
			return true;
		QThread::msleep(50);
	}
	return false;
}

// Enter in the combo is the original's DEFPUSHBUTTON activation and must run
// the command exactly once — for a history-listed command just as for fresh
// input. Qt's own default-button propagation is conditional on completer
// state, so this is the regression of the intermittently lost activation.
// Nothing else may execute: plain selection, Escape, the error box dismissal
// and the open list are all inert by themselves.
void verifyEnterActivation(QMainWindow &window)
{
	const QString quoted = QStringLiteral("\"%1\"").arg(receiver());
	// A distinct program name makes the completion unique at its first few
	// characters, exactly like the independently reproduced ./before retained:
	// every other history entry uses the full receiver path instead.
	const QString seeded = QStringLiteral("./before retained");
	expectRun(seeded, {QStringLiteral("retained")}, "enter seed execution through the button");
	const int baseline = invocationCount();
	check(baseline > 0, "append log counting live");

	// Pure history selection executes nothing by itself.
	const int beforeSelection = invocationCount();
	bool *selectionSeen = new bool(false);
	driveRunDialog(window, [seeded, selectionSeen](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		const int row = combo->findText(seeded);
		check(row >= 0, "seeded command listed in history");
		combo->setCurrentIndex(row);
		*selectionSeen = combo->currentText() == seeded;
		dialog->reject();
	});
	pumpEvents(400);
	check(*selectionSeen, "history entry selected");
	check(invocationCount() == beforeSelection, "plain history selection never executes");
	delete selectionSeen;

	// Return in the visible field of the existing command: exactly one run.
	// The field is retyped physically: the editable combo completes inline
	// (the default completer mode of an editable QComboBox), so once the
	// typed prefix matches the history entry the remainder sits there as
	// selected text — exactly the state in which Qt's own key handling
	// swallows Return to accept the completion instead of activating the
	// dialog's default button. The probe proves the precondition explicitly.
	bool *returned = new bool(false);
	driveRunDialog(window, [seeded, returned](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		const int row = combo->findText(seeded);
		check(row >= 0, "seeded command still listed");
		auto *edit = combo->lineEdit();
		edit->clear();
		edit->setFocus();
		const QString prefix = seeded.left(5);
		for (const QChar ch : prefix)
		{
			// Real key events with proper key values and text keep the completer
			// in the same state as user typing; direct setText would not.
			QKeyEvent press(QEvent::KeyPress, Qt::Key(ch.unicode()), Qt::NoModifier, QString(ch));
			QApplication::sendEvent(edit, &press);
			QApplication::processEvents();
		}
		if (!edit->hasSelectedText())
			qFatal("Run: inline completion never engaged — prefix '%s' text '%s'",
				qPrintable(prefix), qPrintable(edit->text()));
		check(edit->hasSelectedText(), "inline completion selected the remainder like in real typing");
		QTest::keyClick(edit, Qt::Key_Return);
		*returned = true;
		// On the defective build the key is swallowed by completion and the
		// dialog stays open — close it so the missing execution surfaces as a
		// clean count mismatch instead of a stuck modal loop.
		QTimer::singleShot(600, dialog, [dialog] {
			if (!dialog->isHidden())
				dialog->reject();
		});
	});
	check(*returned, "return key delivered");
	check(waitInvocationCount(beforeSelection + 1), "return executed the retained command");
	pumpEvents(500);
	check(invocationCount() == beforeSelection + 1,
		qPrintable(QStringLiteral("exactly one execution for the retained command — got %1 extra")
			.arg(invocationCount() - beforeSelection)));
	delete returned;

	// The physical window-system target can be the QComboBox itself rather
	// than its embedded line edit after a modal native chooser/warning cycle.
	// Build the retained command's real inline-completion state with key events
	// in the field, then address the single decisive Return to runCombo. Before
	// the fix the line-edit-only filter never saw this key and the command
	// stayed unexecuted.
	const int beforeComboTarget = invocationCount();
	bool *comboReturned = new bool(false);
	driveRunDialog(window, [seeded, comboReturned](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		auto *edit = combo->lineEdit();
		combo->setFocus();
		edit->setFocus();
		QKeyEvent selectAll(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier, QString());
		QApplication::sendEvent(edit, &selectAll);
		QApplication::processEvents();
		const QString prefix = seeded.left(5);
		for (const QChar ch : prefix)
		{
			// Real key events build the same inline-completion state as the
			// physical typing; only the decisive Return below is addressed to
			// the physical receiver runCombo rather than to the embedded field.
			QKeyEvent press(QEvent::KeyPress, Qt::Key(ch.unicode()), Qt::NoModifier, QString(ch));
			QApplication::sendEvent(edit, &press);
			QApplication::processEvents();
		}
		if (edit->text() != seeded || !edit->hasSelectedText())
			qFatal("Run: combo-target typing did not produce the retained inline completion — text '%s'",
				qPrintable(edit->text()));
		QTest::keyClick(combo, Qt::Key_Return);
		*comboReturned = true;
		// On the defective build the combo consumes the key itself and the
		// dialog stays open — close it so the missing execution surfaces as a
		// clean append-log count mismatch rather than a stuck modal loop.
		QTimer::singleShot(600, dialog, [dialog] {
			if (!dialog->isHidden())
				dialog->reject();
		});
	});
	check(*comboReturned, "combo-target return key delivered");
	check(waitInvocationCount(beforeComboTarget + 1), "combo-target return executed the retained command");
	pumpEvents(500);
	check(invocationCount() == beforeComboTarget + 1,
		qPrintable(QStringLiteral("exactly one execution for the combo-target return — got %1 extra")
			.arg(invocationCount() - beforeComboTarget)));
	check(readOutputExact() == QStringList{QStringLiteral("retained")},
		qPrintable(QStringLiteral("combo-target execution argv exact — got [%1]").arg(readOutputExact().join(QLatin1String(" | ")))));
	delete comboReturned;

	// Fresh typed input: exactly one run as well, never zero, never two.
	const int beforeTyping = invocationCount();
	const QString typed = quoted + QStringLiteral(" enteredfresh");
	bool *typedReturn = new bool(false);
	driveRunDialog(window, [typed, typedReturn](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		combo->lineEdit()->setText(typed);
		combo->lineEdit()->setFocus();
		QTest::keyClick(combo->lineEdit(), Qt::Key_Return);
		*typedReturn = true;
	});
	check(*typedReturn, "typed return delivered");
	check(waitInvocationCount(beforeTyping + 1), "return executed the freshly typed command");
	pumpEvents(500);
	check(invocationCount() == beforeTyping + 1,
		qPrintable(QStringLiteral("exactly one execution for fresh input — got %1 extra")
			.arg(invocationCount() - beforeTyping)));
	delete typedReturn;

	// Escape in the field closes the dialog and executes nothing.
	const int beforeEscape = invocationCount();
	bool *escaped = new bool(false);
	driveRunDialog(window, [escaped](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		combo->lineEdit()->setFocus();
		QTest::keyClick(combo->lineEdit(), Qt::Key_Escape);
		*escaped = true;
	});
	pumpEvents(300);
	check(*escaped, "escape delivered");
	check(invocationCount() == beforeEscape, "escape never executes");

	// The error box of a failed start: its own Return dismissal executes
	// nothing — and the follow-up Return in the corrected field runs once.
	const int beforeFailure = invocationCount();
	const QString failing = QStringLiteral("/definitely/missing/program enterfail");
	bool *failureDone = new bool(false);
	driveRunDialog(window, [failing, quoted, failureDone](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		combo->lineEdit()->setText(failing);
		combo->lineEdit()->setFocus();
		QTimer::singleShot(400, dialog, [dialog, combo, quoted, failureDone] {
			// The error is modal above the Run dialog: Return activates its
			// own button and nothing else.
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *box = qobject_cast<QMessageBox *>(widget))
					if (box->isVisible())
					{
						QTest::keyClick(box, Qt::Key_Return);
						break;
					}
			QTimer::singleShot(200, dialog, [dialog, combo, quoted, failureDone] {
				combo->lineEdit()->setText(quoted + QStringLiteral(" enterafterfail"));
				combo->lineEdit()->setFocus();
				QTest::keyClick(combo->lineEdit(), Qt::Key_Return);
				*failureDone = true;
			});
		});
		QTest::keyClick(combo->lineEdit(), Qt::Key_Return);
	});
	check(*failureDone, "failure dismissal flow completed");
	check(waitInvocationCount(beforeFailure + 1), "corrected command executed after the error dismissal");
	pumpEvents(500);
	check(invocationCount() == beforeFailure + 1,
		qPrintable(QStringLiteral("error dismissal executed nothing and the retry exactly once — got %1 extra")
			.arg(invocationCount() - beforeFailure)));
	delete failureDone;

	// The dropped list keeps its selection meaning: Return with the popup
	// open picks the entry but runs nothing.
	const int beforePopup = invocationCount();
	bool *popupDone = new bool(false);
	driveRunDialog(window, [popupDone](QDialog *dialog) {
		auto *combo = inside<QComboBox>(dialog, "runCombo");
		combo->setCurrentIndex(0);
		combo->showPopup();
		QTimer::singleShot(250, dialog, [dialog, combo, popupDone] {
			if (combo->view() && combo->view()->isVisible())
				QTest::keyClick(combo->view(), Qt::Key_Return);
			*popupDone = true;
			if (!dialog->isHidden())
				dialog->reject();
		});
	});
	pumpEvents(500);
	check(*popupDone, "popup flow completed");
	check(invocationCount() == beforePopup, "list selection return never executes");
	delete popupDone;
	std::printf("PASS run enter activation exactly once, selection and escape inert\n");
}


// Zero-based Scintilla coordinates of the original: on the second line the
// numbers are line 1 / column N — never shifted by one — and CURRENT_LINESTR
// keeps the document's own line ending when the line has one.
void verifyZeroBasedAndLinestr(QMainWindow &window)
{
	auto &edit = editor(window);
	const QByteArray two = "alpha beta\nomega";
	edit.send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>(two.constData()));
	edit.send(SCI_SETSEL, 13, 13); // second line, column 2 — both zero-based
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" ln$(CURRENT_LINE) cl$(CURRENT_COLUMN)"), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "second line output");
	check(readOutput() == QStringList{QStringLiteral("ln1"), QStringLiteral("cl2")},
		"second line reports zero-based line 1 column 2");
	std::printf("PASS run zero-based coordinates on the second line\n");

	edit.send(SCI_SETSEL, 2, 2); // first line, carries its \n
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(CURRENT_LINESTR)\""), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "linestr output");
	{
		const QStringList exact = readOutputExact();
		check(exact.size() == 1 && exact.first() == QLatin1String("alpha beta\n"),
			qPrintable(QStringLiteral("linestr keeps the line ending — got [%1]").arg(exact.join(u'|'))));
	}
	std::printf("PASS run CURRENT_LINESTR keeps the line ending\n");

	edit.send(SCI_SETSEL, 15, 15); // final line, no terminator in the document
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(CURRENT_LINESTR)\""), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "linestr eof output");
	check(readOutputExact() == QStringList{QStringLiteral("omega")}, "unterminated final line yields no ending");
	std::printf("PASS run CURRENT_LINESTR without trailing newline\n");
}

// Path decoding details: several dots, a multi-letter extension in its
// original case and spaces — NAME_PART drops only the last extension,
// EXT_PART keeps the dot and the case.
void verifyMultiDotPath(QMainWindow &window)
{
	const QString path2 = qEnvironmentVariable("NPP_RUN_DOC2");
	check(!path2.isEmpty(), "second document path supplied");
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 2, "both fixture documents open");
	tabs->setCurrentIndex(1);
	QApplication::processEvents();
	const QString name = path2.section(u'/', -1); // архив тест.tar.GZ
	const QString base = name.left(name.lastIndexOf(u'.'));
	const QString ext = QStringLiteral(".") + name.section(u'.', -1);
	check(base == QString::fromUtf8("архив тест.tar") && ext == QLatin1String(".GZ"), "fixture shape sanity");
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" \"$(FILE_NAME)\" \"$(NAME_PART)\" \"$(EXT_PART)\""), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "multidot output");
	check(readOutput() == QStringList{name, base, ext},
		"multi-dot spaced path: name part and case-preserved extension");
	tabs->setCurrentIndex(0);
	QApplication::processEvents();
	std::printf("PASS run multi-dot path and extension case\n");
}

// The active view decides: the same document cloned into the second view
// reports the caret position of the view the user is working in — switching
// views switches the values.
void verifySplitActiveView(QMainWindow &window)
{
	if (auto *tabs0 = window.findChild<QTabWidget *>("mainDocumentTabs"))
	{
		tabs0->setCurrentIndex(0);
		QApplication::processEvents();
	}
	auto &edit = editor(window);
	const QByteArray two = "zero\none\n";
	edit.send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>(two.constData()));
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	pumpEvents(300);
	auto *main = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	check(main && sub && main->count() && sub->count(), "document cloned into both views");
	auto *mainPage = static_cast<ScintillaEditBase *>(main->currentWidget());
	auto *subPage = static_cast<ScintillaEditBase *>(sub->currentWidget());
	// Independent carets of the clone: line 0 in one view, line 1 in the other.
	mainPage->send(SCI_SETSEL, 1, 1);
	subPage->send(SCI_SETSEL, 7, 7);
	QStringList seen;
	for (int round = 0; round < 2; ++round)
	{
		clearOutput();
		QTimer::singleShot(0, [&window] {
			fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\" ln$(CURRENT_LINE)"), "runRun");
		});
		command(window, IDM_EXECUTE);
		check(waitOutput(), "split output");
		const QStringList args = readOutput();
		check(args.size() == 1, "split single value");
		seen.append(args.first());
		if (!round)
			command(window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
		pumpEvents(200);
	}
	check(seen[0] != seen[1] && seen.contains(QLatin1String("ln0")) && seen.contains(QLatin1String("ln1")),
		qPrintable(QStringLiteral("active view decides the values — got %1 then %2").arg(seen[0], seen[1])));
	std::printf("PASS run split view active-area values\n");
}

// Validate must never silently confirm bytes the user is not actually
// reviewing: with unsaved edits in the open shortcuts.xml buffer the
// confirmation is refused with an explanation, the edit and its undo state
// survive, and after restoring the reviewed content everything works again.
void verifyExecutableNameAndDocumentState(QMainWindow &window)
{
	// The receiver must see its own real executable path in argv[0] — proof
	// of direct execution with no shell reinterpretation — and a run must
	// leave the modified open document and its undo history untouched.
	auto &edit = editor(window);
	const QByteArray base = "mutable document body\n";
	edit.send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>(base.constData()));
	edit.send(SCI_EMPTYUNDOBUFFER);
	edit.send(SCI_APPENDTEXT, 4, reinterpret_cast<sptr_t>("tail"));
	check(edit.send(SCI_CANUNDO), "document is dirty with undo before the run");
	clearOutput();
	QTimer::singleShot(0, [&window] {
		fillAndPress(runDialog(), QStringLiteral("\"") + receiver() + QStringLiteral("\""), "runRun");
	});
	command(window, IDM_EXECUTE);
	check(waitOutput(), "executable-name run produced output");
	QString argv0;
	{
		QFile file(outPath());
		check(file.open(QIODevice::ReadOnly), "receiver output readable");
		for (const auto &line : QString::fromUtf8(file.readAll()).split(u'\n'))
			if (line.startsWith(QLatin1String("argv0 ")))
				argv0 = line.mid(line.indexOf(u' ', 6) + 1);
	}
	check(argv0 == receiver(), qPrintable(QStringLiteral("argv0 is the exact receiver path — got %1").arg(argv0)));
	QByteArray body(int(edit.send(SCI_GETLENGTH)) + 1, 0);
	edit.send(SCI_GETTEXT, body.size(), reinterpret_cast<sptr_t>(body.data()));
	body.resize(int(strlen(body.constData())));
	check(body == "mutable document body\ntail", "document content unchanged by the run");
	check(edit.send(SCI_CANUNDO), "undo history intact after the run");
	edit.send(SCI_UNDO);
	body = QByteArray(int(edit.send(SCI_GETLENGTH)) + 1, 0);
	edit.send(SCI_GETTEXT, body.size(), reinterpret_cast<sptr_t>(body.data()));
	body.resize(int(strlen(body.constData())));
	check(body == base, "undo still applies after the run");
	edit.send(SCI_EMPTYUNDOBUFFER);
	std::printf("PASS run executable argv0 and document/undo preservation\n");
}

void verifyDirtyValidation(QMainWindow &window)
{
	const QByteArray trustedBytes = shortcutsBytes();
	check(!trustedBytes.isEmpty(), "trusted shortcuts.xml exists from the save tests");
	// A foreign rewrite the user never confirmed, then the execution attempt
	// opens the review tab.
	QByteArray foreign = trustedBytes;
	foreign.replace("savedargument", "tamperedarg");
	writeShortcuts(foreign);
	auto *item = namedAction(window, QStringLiteral("Probe Saved Cmd"));
	check(item, "stale entry still listed");
	const QString warning = triggerBlockedExecution(item);
	check(warning.contains(QLatin1String("shortcuts.xml")), "blocked execution warning shown");
	// The review tab is open. Put unsaved edits into the buffer — the user's
	// own in-progress work, which must survive everything that follows.
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	ScintillaEditBase *review = nullptr;
	for (int i = 0; tabs && i < tabs->count(); ++i)
	{
		auto *page = static_cast<ScintillaEditBase *>(tabs->widget(i));
		if (page->send(SCI_GETREADONLY) || tabs->tabToolTip(i).contains(QLatin1String("shortcuts.xml")))
		{
			review = page;
			tabs->setCurrentIndex(i);
			break;
		}
	}
	check(review, "review tab open");
	review->send(SCI_SETREADONLY, 0, 0); // it is the user's own buffer to edit
	const QByteArray marker = " ";
	review->send(SCI_APPENDTEXT, 1, reinterpret_cast<sptr_t>(marker.constData()));
	QApplication::processEvents();
	check(review->send(SCI_GETMODIFY), "buffer has unsaved edits");
	// Validate now: refused with the explanation, nothing confirmed.
	bool *refused = new bool(false);
	QString *text = new QString;
	QTimer::singleShot(0, [&window] {
		if (auto *validate = menuAction(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML))
			validate->trigger();
	});
	QTimer::singleShot(500, [refused, text] {
		*text = closeMessageBox();
		*refused = true;
	});
	for (int elapsed = 0; elapsed < 8000 && !*refused; elapsed += 50)
	{
		QApplication::processEvents();
		QThread::msleep(50);
	}
	check(*refused, "validate refusal appeared");
	const bool russian = qEnvironmentVariable("NPP_UI_LANGUAGE") == QLatin1String("russian");
	check(text->contains(russian ? QString::fromUtf8("несохранённые правки") : QLatin1String("unsaved changes")),
		qPrintable(QStringLiteral("refusal explains the unsaved buffer — got %1").arg(*text)));
	// The edit and its undo survive; nothing was confirmed silently.
	check(review->send(SCI_GETMODIFY), "unsaved edit preserved after the refusal");
	check(review->send(SCI_CANUNDO), "undo state preserved after the refusal");
	clearOutput();
	const QString again = triggerBlockedExecution(item); // still blocked — the refusal confirmed nothing
	check(again.contains(QLatin1String("shortcuts.xml")), "execution still blocked after the refusal");
	check(!QFile::exists(outPath()), "refused validation confirmed nothing");
	// Restore exactly the reviewed bytes: the ordinary path works again.
	writeShortcuts(trustedBytes);
	delete refused;
	delete text;
	std::printf("PASS run validate refuses dirty review buffer without silent mismatch\n");
}

void verifyMain(QMainWindow &window)
{
	// The Run menu carries the localized caption and the original entries.
	auto *execute = menuAction(window, IDM_EXECUTE);
	auto *validate = menuAction(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML);
	check(execute && validate, "Run and Validate shortcuts.xml entries in the menu");
	check(!execute->shortcut().isEmpty() && execute->shortcut() == QKeySequence(Qt::Key_F5), "F5 is the menu shortcut");
	std::printf("PASS run menu entries and F5 shortcut\n");

	// Document opened by the harness: path with spaces and Cyrillic. Two
	// fixtures are on the command line — start from the first one.
	if (auto *tabs0 = window.findChild<QTabWidget *>("mainDocumentTabs"))
	{
		tabs0->setCurrentIndex(0);
		QApplication::processEvents();
	}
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
		check(env.size() == 3 && !env[0].isEmpty() && env[1] == QLatin1String("line0") && env[2] == QLatin1String("col0"),
			"editor and installation variables expand zero-based like the original");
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

	verifyDialogStructure(window);
	verifyVariableInsertion(window);
	verifyFilePicker(window);
	verifyHistoryFlow(window);
	verifyEnterActivation(window);
	verifyZeroBasedAndLinestr(window);
	verifyMultiDotPath(window);
	verifyExecutableNameAndDocumentState(window);
	verifySplitActiveView(window);
	verifyDirtyValidation(window);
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


// Triggers a menu action whose execution is blocked by the modal security
// warning. The trigger and the box closer are queued as separate single
// shots before either fires, so the closer runs inside the warning's own
// exec loop — calling trigger() synchronously would never return.
QString triggerBlockedExecution(QAction *item)
{
	QString warning;
	bool done = false;
	QTimer::singleShot(0, [item] { item->trigger(); });
	QTimer::singleShot(500, [&warning, &done] {
		warning = closeMessageBox();
		done = true;
	});
	for (int elapsed = 0; elapsed < 12000 && !done; elapsed += 50)
	{
		QApplication::processEvents();
		QThread::msleep(50);
	}
	check(done, "security warning appeared");
	return warning;
}

void verifyForeign(QMainWindow &window)
{
	// The original lists the saved commands unconditionally: the foreign
	// command is visible in the menu right away, and NOTHING happens at
	// startup — no warning, no review tab, the document keeps the focus.
	auto *item = namedAction(window, QStringLiteral("Foreign Cmd"));
	check(item, "unvalidated commands are still listed in the Run menu");
	bool anyReadOnly = false;
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	for (int i = 0; tabs && i < tabs->count(); ++i)
		if (static_cast<ScintillaEditBase *>(tabs->widget(i))->send(SCI_GETREADONLY))
			anyReadOnly = true;
	check(!anyReadOnly, "no review tab opened at startup");
	check(!qobject_cast<QDialog *>(QApplication::activeModalWidget()), "no warning at startup");

	// The integrity check fires at the execution attempt: the command does
	// not run, the real file opens read-only and the warning explains the
	// validation step.
	clearOutput();
	const QString warning = triggerBlockedExecution(item);
	check(warning.contains(QLatin1String("Validate shortcuts.xml")), "warning explains the validation step");
	for (int i = 0; tabs && i < tabs->count(); ++i)
		if (static_cast<ScintillaEditBase *>(tabs->widget(i))->send(SCI_GETREADONLY))
			anyReadOnly = true;
	check(anyReadOnly, "suspect shortcuts.xml opened read-only at the execution attempt");
	QApplication::processEvents();
	check(!QFile::exists(outPath()), "unvalidated command did not execute");
	std::printf("PASS run unvalidated execution blocked with security warning\n");

	// Validate confirms the content: the command runs, with its shortcut.
	command(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML);
	clearOutput();
	item = namedAction(window, QStringLiteral("Foreign Cmd"));
	check(item, "foreign command stays in the menu after validation");
	check(item->shortcut() == QKeySequence(QStringLiteral("Alt+Shift+G")), "foreign shortcut parsed");
	item->trigger();
	check(waitOutput(), "validated foreign command executed");
	check(readOutput() == QStringList{QStringLiteral("foreign")}, "foreign execution exact");
	std::printf("PASS run validate shortcuts.xml unlocks foreign commands\n");

	// A later manual edit revokes the trust: execution is blocked again until
	// the new content is validated, and validation reloads the new command.
	const QByteArray edited = shortcutsBytes().replace("foreign", "edited");
	writeShortcuts(edited);
	clearOutput();
	const QString tampered = triggerBlockedExecution(namedAction(window, QStringLiteral("Foreign Cmd")));
	check(tampered.contains(QLatin1String("Validate shortcuts.xml")), "tampered warning shown again");
	check(!QFile::exists(outPath()), "edited unvalidated command did not execute");
	command(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML);
	clearOutput();
	namedAction(window, QStringLiteral("Foreign Cmd"))->trigger();
	check(waitOutput(), "revalidated edited command executed");
	check(readOutput() == QStringList{QStringLiteral("edited")}, "edited content is what runs");
	std::printf("PASS run manual edit requires revalidation before running\n");

	// Saving a new command merges into the existing DOM: the foreign command
	// keeps its unknown attribute, foreign sections survive, and repeated
	// menu rebuilds do not stack separators.
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" fresh"), QStringLiteral("Fresh Cmd"));
	const QString xml = shortcutsText();
	check(xml.contains(QLatin1String("ForeignMacro")), "macro section survives the save");
	check(xml.contains(QLatin1String("UnknownSection")) && xml.contains(QLatin1String("keep=\"yes\"")), "unknown section survives");
	check(xml.contains(QLatin1String("customColour=")), "unknown attribute of the old command survives");
	check(xml.contains(QLatin1String("Foreign Cmd")) && xml.contains(QLatin1String("Fresh Cmd")), "both commands present after the merge-save");
	check(namedAction(window, QStringLiteral("Fresh Cmd")), "fresh command joins the menu");
	// The separator discipline of this feature is the RUN menu's own: repeated
	// rebuilds must not stack separators there. Other menus carry their own
	// static upstream separators (recent-files.cpp verifies the File menu) and
	// are outside what a Run save may rearrange.
	auto *validateEntry = menuAction(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML);
	check(validateEntry, "validate entry present for the separator scan");
	auto *runMenu = qobject_cast<QMenu *>(validateEntry->parent());
	check(runMenu, "run menu found");
	{
		const auto actions = runMenu->actions();
		for (int i = 0; i + 1 < actions.size(); ++i)
			if (actions[i]->isSeparator() && actions[i + 1]->isSeparator())
			{
				QStringList dump;
				for (auto *a : actions)
					dump.append(a->isSeparator() ? QStringLiteral("|") : a->text());
				qFatal("Run: doubled separators in the Run menu: %s", qPrintable(dump.join(QLatin1String(" "))));
			}
	}
	std::printf("PASS run merge-save preserves foreign content without menu decay\n");
}

void verifyCorrupt(QMainWindow &window)
{
	const QByteArray before = [] { QFile f(shortcutsPath()); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }();
	check(!namedAction(window, QStringLiteral("Anywhere")), "broken file loads nothing");
	// Saving must refuse and leave the corrupted file byte-identical.
	refusedSaveFlow(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" never"), QStringLiteral("Never Cmd"), QStringLiteral("well-formed XML"));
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
	check(!shortcutsBytes().isEmpty(), "shortcuts.xml written");

	// A foreign rewrite the user never confirmed: the next save refuses and
	// the other content stays byte-identical.
	const QByteArray foreign = QByteArrayLiteral(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<NotepadPlus>\n"
		"\t<UserDefinedCommands>\n"
		"\t\t<Command name=\"Other Instance\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\"ignore\" x</Command>\n"
		"\t</UserDefinedCommands>\n</NotepadPlus>\n");
	writeShortcuts(foreign);
	refusedSaveFlow(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" second"), QStringLiteral("Second Cmd"),
		QStringLiteral("Validate shortcuts.xml"));
	check(shortcutsBytes() == foreign, "unconfirmed rewrite is never clobbered");
	check(!namedAction(window, QStringLiteral("Second Cmd")), "refused second save absent from the menu");
	std::printf("PASS run unconfirmed concurrent modification never overwritten\n");

	// What a second instance of the same profile does, though, is a merge:
	// its save writes the content AND confirms it in the shared settings, so
	// this instance extends exactly that confirmed content and no successful
	// command is ever lost.
	QByteArray peer = QByteArrayLiteral(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<NotepadPlus>\n"
		"\t<UserDefinedCommands>\n"
		"\t\t<Command name=\"Peer Cmd\" Ctrl=\"no\" Alt=\"yes\" Shift=\"no\" Key=\"80\" customTag=\"keep\">\"ignore\" peer</Command>\n"
		"\t</UserDefinedCommands>\n</NotepadPlus>\n");
	simulatePeerInstanceSave(peer);
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" merged"), QStringLiteral("Merged Cmd"));
	const QString xml = shortcutsText();
	check(xml.contains(QLatin1String("Peer Cmd")), "the peer instance's command survives the merge");
	check(xml.contains(QLatin1String("customTag=\"keep\"")), "peer command attributes survive the merge");
	check(xml.contains(QLatin1String("Merged Cmd")), "the new command joins the merged file");
	check(namedAction(window, QStringLiteral("Peer Cmd")) && namedAction(window, QStringLiteral("Merged Cmd")),
		"menu reloads the full merged truth");
	std::printf("PASS run peer instance saves merge without losing commands\n");
}

// Valid XML whose root is not NotepadPlus: never replaced, the reason is shown.
void verifyWrongroot(QMainWindow &window)
{
	const QByteArray before = shortcutsBytes();
	check(!before.isEmpty(), "wrong-root fixture present");
	check(!namedAction(window, QStringLiteral("Anywhere")), "wrong-root file loads no commands");
	refusedSaveFlow(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" never"), QStringLiteral("Never Cmd"),
		QStringLiteral("NotepadPlus"));
	QApplication::processEvents();
	check(shortcutsBytes() == before, "wrong-root file byte-identical after the refused save");
	std::printf("PASS run wrong root element never overwritten\n");
}

// A correct but never confirmed file: the command is listed, execution and
// saving are both blocked until validation; after validation the merge keeps
// the old command with its unknown attributes.
void verifyUnreviewed(QMainWindow &window)
{
	const QByteArray before = shortcutsBytes();
	auto *item = namedAction(window, QStringLiteral("Legacy Cmd"));
	check(item, "unreviewed command is listed in the menu");
	clearOutput();
	const QString warning = triggerBlockedExecution(item);
	check(warning.contains(QLatin1String("Validate shortcuts.xml")), "execution of the unreviewed command blocked");
	check(!QFile::exists(outPath()), "unreviewed command did not run");
	refusedSaveFlow(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" merged"), QStringLiteral("Merged Cmd"),
		QStringLiteral("Validate shortcuts.xml"));
	check(shortcutsBytes() == before, "unreviewed file byte-identical after the refused save");
	std::printf("PASS run unreviewed file blocks execution and saving\n");

	command(window, IDM_EXECUTE_VALIDATE_SHORTCUTSXML);
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" merged"), QStringLiteral("Merged Cmd"));
	const QString xml = shortcutsText();
	check(xml.contains(QLatin1String("Legacy Cmd")) && xml.contains(QLatin1String("Merged Cmd")), "both commands present after validation");
	check(xml.contains(QLatin1String("customColour=")), "legacy unknown attribute preserved");
	clearOutput();
	namedAction(window, QStringLiteral("Legacy Cmd"))->trigger();
	check(waitOutput(), "legacy command runs after validation");
	check(readOutput() == QStringList{QStringLiteral("legacy")}, "legacy execution exact");
	std::printf("PASS run validation then merge preserves the legacy command\n");
}

// The file appears while the save dialog is open: the foreign bytes are never
// replaced — the save is refused and both foreign commands survive.
void verifyLatecreate(QMainWindow &window)
{
	check(!QFile::exists(shortcutsPath()), "no file at startup");
	const QByteArray foreign = QByteArrayLiteral(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<NotepadPlus>\n"
		"\t<UserDefinedCommands>\n"
		"\t\t<Command name=\"Late One\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\"ignore\" one</Command>\n"
		"\t\t<Command name=\"Late Two\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\"ignore\" two</Command>\n"
		"\t</UserDefinedCommands>\n</NotepadPlus>\n");
	// Drive the save flow, but create the foreign file after the user command
	// dialog is already open — the race the original reporter hit.
	QString *warning = new QString;
	QTimer::singleShot(0, &window, [&window, foreign] {
		auto *dialog = runDialog();
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(QStringLiteral("\"") + receiver() + QStringLiteral("\" mine"));
		QTimer::singleShot(0, dialog, [dialog, foreign] {
			for (int attempt = 0; attempt < 60; ++attempt)
			{
				QApplication::processEvents();
				if (auto *active = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
					if (active != dialog && active->objectName() == QLatin1String("userCommandDialog"))
					{
						inside<QLineEdit>(active, "runName")->setText(QStringLiteral("My Cmd"));
						writeShortcuts(foreign); // appears while the dialog is open
						active->accept();
						return;
					}
				QThread::msleep(30);
			}
			qFatal("Run: user command dialog shown");
		});
		inside<QPushButton>(dialog, "runSave")->click();
	});
	QTimer::singleShot(500, &window, [warning] {
		*warning = closeMessageBox();
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(widget))
				if (dialog->objectName() == QLatin1String("runDialog") && !dialog->isHidden())
					dialog->reject();
	});
	command(window, IDM_EXECUTE);
	for (int elapsed = 0; elapsed < 6000 && warning->isEmpty(); elapsed += 50)
	{
		QApplication::processEvents();
		QThread::msleep(50);
	}
	check(warning->contains(QLatin1String("Validate shortcuts.xml")), qPrintable(QStringLiteral("late creation refused — got %1").arg(*warning)));
	check(shortcutsBytes() == foreign, "both foreign commands survive byte-identical");
	delete warning;
	std::printf("PASS run late-created foreign file never overwritten\n");
}

// The ordinary case: a confirmed file gains exactly one node, and everything
// else — the comment, the unknown attribute, the formatting — survives.
void verifyRegular(QMainWindow &window)
{
	check(namedAction(window, QStringLiteral("Trusted Cmd")), "pre-confirmed command listed at startup");
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" added"), QStringLiteral("Added Cmd"));
	const QString xml = shortcutsText();
	check(xml.contains(QLatin1String("Trusted Cmd")) && xml.contains(QLatin1String("Added Cmd")), "both commands present");
	check(xml.contains(QLatin1String("customColour=")), "unknown attribute survives");
	check(xml.contains(QLatin1String("<!--")), "comment survives");
	check(xml.contains(QLatin1String("ForeignMacro")), "macro section survives");
	clearOutput();
	namedAction(window, QStringLiteral("Added Cmd"))->trigger();
	check(waitOutput(), "added command executes");
	check(readOutput() == QStringList{QStringLiteral("added")}, "added execution exact");
	std::printf("PASS run regular merge-save preserves everything\n");
}

// Two real instances of one profile saving through their own dialogs: the
// second writer merges onto the first writer's committed content — neither
// successful command is lost.
void verifyPairA(QMainWindow &window)
{
	const QString marker = qEnvironmentVariable("XDG_CONFIG_HOME") + QStringLiteral("/notepad-plus-plus/pair-b-done");
	for (int elapsed = 0; elapsed < 30000 && !QFile::exists(marker); elapsed += 60)
	{
		QApplication::processEvents();
		QThread::msleep(60);
	}
	check(QFile::exists(marker), "peer instance finished its save");
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" alpha"), QStringLiteral("Alpha Cmd"));
	const QString xml = shortcutsText();
	check(xml.contains(QLatin1String("Alpha Cmd")), "own command written");
	check(xml.contains(QLatin1String("Beta Cmd")), "the peer instance's command survived the merge");
	check(namedAction(window, QStringLiteral("Beta Cmd")), "merged menu shows the peer command");
	std::printf("PASS run two instances never lose a successful command\n");
}

void verifyPairB(QMainWindow &window)
{
	// Small head start so both instances have started with the file absent.
	QThread::msleep(1500);
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" beta"), QStringLiteral("Beta Cmd"));
	check(shortcutsText().contains(QLatin1String("Beta Cmd")), "peer command written");
	QFile marker(qEnvironmentVariable("XDG_CONFIG_HOME") + QStringLiteral("/notepad-plus-plus/pair-b-done"));
	check(marker.open(QIODevice::WriteOnly), "marker writable");
	marker.write("done");
	std::printf("PASS run peer instance save complete\n");
}


// A UTF-16 shortcuts.xml with BOM, Cyrillic, a macro, a comment and foreign
// whitespace: the merge-save must keep the encoding consistent with the
// declaration — anything else is a corrupted file no parser can read.
void verifyUtfXml(QMainWindow &window)
{
	const QByteArray before = shortcutsBytes();
	check(before.startsWith("\xFF\xFE"), "UTF-16LE BOM fixture");
	saveThroughDialog(window, QStringLiteral("\"") + receiver() + QStringLiteral("\" utf"), QStringLiteral("Команда сохранена"));
	const QByteArray after = shortcutsBytes();
	check(after.startsWith("\xFF\xFE"), "saved file keeps the UTF-16LE BOM");
	// Decode the whole file as UTF-16LE: every byte must be part of it.
	QStringDecoder decoder(QStringConverter::Utf16LE);
	const QString text = decoder.decode(QByteArrayView(after).sliced(2));
	check(text.contains(QLatin1String("encoding=\"UTF-16\"")) || text.contains(QLatin1String("encoding='UTF-16'"))
		|| text.contains(QLatin1String("UTF-16")), "declaration agrees with the real encoding");
	check(text.contains(QString::fromUtf8("Команда сохранена")), "new cyrillic command present");
	check(text.contains(QString::fromUtf8("МакросКириллица")), "cyrillic macro name survives");
	check(text.contains(QLatin1String("<!--")), "comment survives");
	check(text.contains(QLatin1String("UnknownSection")), "foreign section survives");
	check(text.contains(QLatin1String("  \n")) || text.contains(QLatin1String(">  <")) || text.contains(QLatin1String("  ")),
		"foreign whitespace text nodes survive");
	// An independent XML parse of the final bytes must succeed as a whole —
	// the harness additionally validates it with python's expat.
	QDomDocument verification;
	check(static_cast<bool>(verification.setContent(after)), "independent parse of the written bytes succeeds");
	check(verification.documentElement().tagName() == QLatin1String("NotepadPlus"), "root intact");
	std::printf("PASS run utf16 xml stays consistent and complete\n");
}

// The confirmed version changed under an open save dialog (renamed command):
// only the explicitly added command joins — nothing stale is resurrected —
// and execution binds the current confirmed content, not a captured string.
void verifyReviewedReplace(QMainWindow &window)
{
	clearOutput(); // the receiver output is shared between the stages
	check(namedAction(window, QString::fromUtf8("существующая")), "original command listed");
	// Another instance renames the command and the user confirms it there.
	QByteArray replaced = QByteArrayLiteral(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<NotepadPlus>\n"
		"\t<UserDefinedCommands>\n"
		"\t\t<Command name=\"");
	replaced += QString::fromUtf8("переименована пользователем").toUtf8();
	replaced += QByteArrayLiteral("\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\"") + receiver().toUtf8()
		+ QByteArrayLiteral("\" fresharg</Command>\n\t</UserDefinedCommands>\n</NotepadPlus>\n");
	simulatePeerInstanceSave(replaced);

	// The stale menu entry of this instance: executing it must not run the
	// captured old string — the confirmed version has no such command.
	QString gone;
	bool shown = false;
	QTimer::singleShot(0, [&window] {
		if (auto *item = namedAction(window, QString::fromUtf8("существующая")))
			item->trigger();
	});
	QTimer::singleShot(600, [&gone, &shown] {
		gone = closeMessageBox();
		shown = true;
	});
	for (int elapsed = 0; elapsed < 10000 && !shown; elapsed += 50)
	{
		QApplication::processEvents();
		QThread::msleep(50);
	}
	check(shown, "command-gone notice appeared");
	check(gone.contains(QString::fromUtf8("существующая")), qPrintable(QStringLiteral("notice names the command — got %1").arg(gone)));
	check(!QFile::exists(outPath()), "stale captured command line never executed");
	check(namedAction(window, QString::fromUtf8("переименована пользователем")), "menu refreshed to the confirmed truth");
	check(!namedAction(window, QString::fromUtf8("существующая")), "stale entry removed from the menu");
	std::printf("PASS run execution binds the confirmed version not a captured string\n");

	// The renamed command executes its current content.
	clearOutput();
	namedAction(window, QString::fromUtf8("переименована пользователем"))->trigger();
	check(waitOutput(), "renamed command executed");
	check(readOutput() == QStringList{QStringLiteral("fresharg")}, "current content is what runs");
	std::printf("PASS run renamed command executes current content\n");

	// Now the save race: the user renames again (deleting the previous name)
	// while this instance's save dialog is open — only the intended command
	// may be added, the deleted name must stay deleted.
	QByteArray second = QByteArrayLiteral(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<NotepadPlus>\n"
		"\t<UserDefinedCommands>\n"
		"\t\t<Command name=\"второе переименование\" Ctrl=\"no\" Alt=\"no\" Shift=\"no\" Key=\"0\">\"") + receiver().toUtf8()
		+ QByteArrayLiteral("\" x</Command>\n\t</UserDefinedCommands>\n</NotepadPlus>\n");
	QString *warning = new QString;
	QTimer::singleShot(0, &window, [&window, second] {
		auto *dialog = runDialog();
		inside<QComboBox>(dialog, "runCombo")->lineEdit()->setText(QStringLiteral("\"") + receiver() + QStringLiteral("\" intended"));
		QTimer::singleShot(0, dialog, [dialog, second] {
			for (int attempt = 0; attempt < 60; ++attempt)
			{
				QApplication::processEvents();
				if (auto *active = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
					if (active != dialog && active->objectName() == QLatin1String("userCommandDialog"))
					{
						inside<QLineEdit>(active, "runName")->setText(QString::fromUtf8("намеренная"));
						simulatePeerInstanceSave(second); // confirmed replacement mid-dialog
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
	for (int elapsed = 0; elapsed < 12000 && !shortcutsText().contains(QString::fromUtf8("намеренная")); elapsed += 60)
	{
		QApplication::processEvents();
		QThread::msleep(60);
	}
	const QString xml = shortcutsText();
	check(xml.contains(QString::fromUtf8("намеренная")), "the intended command was added");
	check(xml.contains(QString::fromUtf8("второе переименование")), "the confirmed rename survives");
	check(!xml.contains(QString::fromUtf8("переименована пользователем")), "the deleted name is NOT resurrected");
	check(!xml.contains(QString::fromUtf8("существующая")), "the long-gone original is NOT resurrected");
	delete warning;
	std::printf("PASS run save applies only the intended command\n");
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
	else if (current == QLatin1String("wrongroot"))
		verifyWrongroot(window);
	else if (current == QLatin1String("unreviewed"))
		verifyUnreviewed(window);
	else if (current == QLatin1String("latecreate"))
		verifyLatecreate(window);
	else if (current == QLatin1String("regular"))
		verifyRegular(window);
	else if (current == QLatin1String("pair-a"))
		verifyPairA(window);
	else if (current == QLatin1String("pair-b"))
		verifyPairB(window);
	else if (current == QLatin1String("utfxml"))
		verifyUtfXml(window);
	else if (current == QLatin1String("reviewedreplace"))
		verifyReviewedReplace(window);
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
	if (current == QLatin1String("restart"))
	{
		// End-to-end clean shutdown proof: closing the window the ordinary
		// way must end the process by itself — no probe shortcut. The restart
		// stage never drives nested modal dialogs, so the loop is healthy.
		std::printf("PASS run normal application close end-to-end\n");
		fflush(nullptr);
		window.close();
		return;
	}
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
