#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStatusBar>
#include <QStringConverter>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <cstdio>

namespace {
void check(bool passed, const char *message)
{
	if (!passed)
		qFatal("Monitoring: %s", message);
}

void events(int milliseconds = 15)
{
	QEventLoop loop;
	QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
	loop.exec();
}

template<class Predicate>
void waitFor(Predicate ready, const char *message)
{
	QElapsedTimer timer;
	timer.start();
	while (!ready() && timer.elapsed() < 4000)
		events();
	check(ready(), message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *a : window.findChildren<QAction *>())
		if (a->data().toInt() == id)
			return *a;
	qFatal("Monitoring: missing command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &a = action(window, id);
	check(a.isEnabled(), "requested menu command enabled");
	a.trigger();
	events();
}

class Warnings : public QObject
{
public:
	enum Kind { None, Dirty, Missing };
	explicit Warnings(bool russian) : ru(russian) {}
	void expect(Kind kind) { expected = kind; }
	void received() const { check(expected == None, "warning was displayed"); }
protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		auto *box = qobject_cast<QMessageBox *>(object);
		if (!box || event->type() != QEvent::Show)
			return false;
		if (expected == None)
			qFatal("Monitoring: unexpected dialog %s: %s", qPrintable(box->windowTitle()), qPrintable(box->text()));
		const auto body = expected == Dirty
			? (ru ? "Документ в работе. Сохраните внесённые изменения перед его мониторингом."
			      : "The document is dirty. Please save the modification before monitoring it.")
			: (ru ? "Для мониторинга файл должен существовать." : "The file should exist to be monitored.");
		check(box->windowTitle() == (ru ? "Проблема Мониторинга" : "Monitoring problem") && box->text() == body,
			"localized monitoring warning matches upstream");
		check(box->standardButtons() == QMessageBox::Ok, "warning only offers OK");
		expected = None;
		QTimer::singleShot(0, box->button(QMessageBox::Ok), &QAbstractButton::click);
		return false;
	}
private:
	bool ru;
	Kind expected = None;
};

void disableOrdinaryDetection(QMainWindow &window, bool ru)
{
	QTimer::singleShot(0, [&] {
		auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		check(dlg, "Preferences opened");
		auto *categories = dlg->findChild<QListWidget *>();
		const auto misc = categories->findItems(ru ? "Разное" : "MISC.", Qt::MatchExactly);
		check(misc.size() == 1, "MISC preferences category");
		categories->setCurrentItem(misc.first());
		auto *scope = dlg->findChild<QComboBox *>("fileDetectionScope");
		check(scope && scope->isVisible(), "file auto-detection settings visible");
		scope->setCurrentIndex(2);
		dlg->accept();
	});
	command(window, IDM_SETTING_PREFERENCE);
}

void writeFile(const QString &path, const QByteArray &bytes)
{
	QFile file(path);
	check(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size(), "write fixture");
}

void externalWrite(const QString &path, const QByteArray &bytes, bool append = false)
{
	QProcess writer;
	auto environment = QProcessEnvironment::systemEnvironment();
	environment.remove("LD_PRELOAD");
	writer.setProcessEnvironment(environment);
	writer.start("python3", {"-c", "import sys\nwith open(sys.argv[1], sys.argv[2]) as f: f.write(sys.stdin.buffer.read())",
		path, append ? "ab" : "wb"});
	check(writer.waitForStarted(2000) && writer.write(bytes) == bytes.size(), "start independent writer");
	writer.closeWriteChannel();
	if (!writer.waitForFinished(2000) || writer.exitStatus() != QProcess::NormalExit || writer.exitCode())
		qFatal("Monitoring: independent writer failed: %s", writer.readAllStandardError().constData());
}

ScintillaEditBase &current(QTabWidget &view)
{
	auto *page = qobject_cast<ScintillaEditBase *>(view.currentWidget());
	check(page, "selected tab has an editor");
	return *page;
}

ScintillaEditBase &open(QMainWindow &window, QTabWidget &view, const QString &name)
{
	QTimer::singleShot(0, [&] {
		auto *dlg = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(dlg, "Open file chooser");
		dlg->findChild<QLineEdit *>("fileNameEdit")->setText(name);
		QMetaObject::invokeMethod(dlg, "accept", Qt::DirectConnection);
	});
	command(window, IDM_FILE_OPEN);
	check(window.windowFilePath() == name, "requested file active in the correct pane");
	return current(view);
}

void select(QMainWindow &window, QTabWidget &view, QWidget &page)
{
	window.activateWindow();
	view.setCurrentWidget(&page);
	page.setFocus();
	events();
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

bool atEnd(ScintillaEditBase &page)
{
	const auto end = page.send(SCI_GETLENGTH);
	return page.send(SCI_GETCURRENTPOS) == end && page.send(SCI_GETANCHOR) == end;
}

void appendSplitEmoji(QMainWindow &window, ScintillaEditBase &page, const QString &path, const QByteArray &encoded, const char *encoding)
{
	const auto before = contents(page);
	externalWrite(path, encoded.first(2), true);
	waitFor([&] { return window.statusBar()->currentMessage().contains(QLatin1String(encoding)); },
		"status bar reports the incomplete character without prompting");
	check(contents(page) == before && atEnd(page) && page.send(SCI_GETREADONLY) && !page.send(SCI_GETMODIFY),
		"an incomplete character preserves the last readable document and selection");
	externalWrite(path, encoded.sliced(2), true);
	waitFor([&] { return contents(page) == before + "🌍" && atEnd(page) && window.statusBar()->currentMessage().isEmpty(); },
		"completing the character updates the document and clears the transient error");
}

bool lastLineVisible(ScintillaEditBase &page)
{
	const auto first = page.send(SCI_GETFIRSTVISIBLELINE);
	return first > 0 && first + page.send(SCI_LINESONSCREEN) >= page.send(SCI_GETLINECOUNT) - 1;
}

QImage icon(QTabWidget &view, QWidget &page)
{
	const auto image = view.tabIcon(view.indexOf(&page)).pixmap(16, 16).toImage();
	check(!image.isNull(), "status icon visible on tab");
	return image;
}

void verify(QMainWindow &window)
{
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	Warnings warnings(ru);
	qApp->installEventFilter(&warnings);
	auto *main = window.findChild<QTabWidget *>("mainDocumentTabs"), *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	auto *bar = window.findChild<QToolBar *>("editorToolBar");
	check(main && main->count() == 2 && sub && bar, "two startup files and editor toolbar");
	auto &monitor = action(window, IDM_VIEW_MONITORING);
	auto &readOnly = action(window, IDM_EDIT_TOGGLEREADONLY);
	auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(&monitor));
	const auto label = ru ? "Мониторинг (tail -f)" : "Monitoring (tail -f)";
	check(button && button->defaultAction() == &monitor && button->accessibleName() == label &&
		monitor.text().remove('&') == label && monitor.shortcuts().isEmpty(), "localized menu and toolbar command without a preset shortcut");
	const auto off = [&] { return !monitor.isChecked() && !button->isChecked(); };
	const auto on = [&] { return monitor.isChecked() && button->isChecked(); };
	disableOrdinaryDetection(window, ru);

	QTemporaryDir fixtures;
	check(fixtures.isValid(), "private document directory");
	const auto pathA = fixtures.filePath("first.log"), pathB = fixtures.filePath("second.log"), missing = fixtures.filePath("missing.log");
	const QByteArray initial = "start\n", initialB = "журнал\r\n";
	writeFile(pathA, initial);
	const auto utf16 = [](const QString &text) -> QByteArray { return QStringEncoder(QStringEncoder::Utf16LE)(text); };
	writeFile(pathB, QByteArray::fromHex("fffe") + utf16(QString::fromUtf8(initialB)));
	writeFile(missing, "saved");
	command(window, IDM_FILE_NEW);
	check(!monitor.isEnabled() && !button->isEnabled() && off(), "untitled documents cannot start monitoring");
	button->click();
	check(off(), "clicking disabled toolbar button leaves the draft editable");
	command(window, IDM_FILE_CLOSE);
	auto &doomed = open(window, *main, missing);
	doomed.sends(SCI_APPENDTEXT, 1, "x");
	check(QFile::remove(missing), "remove the named fixture");
	warnings.expect(Warnings::Missing);
	command(window, IDM_VIEW_MONITORING);
	warnings.received();
	check(off() && contents(doomed) == "savedx" && doomed.send(SCI_GETMODIFY), "missing path takes precedence over the dirty warning");
	command(window, IDM_EDIT_UNDO);
	command(window, IDM_FILE_CLOSE);
	auto &a = open(window, *main, pathA);
	a.sends(SCI_APPENDTEXT, 1, "x");
	warnings.expect(Warnings::Dirty);
	button->click();
	warnings.received();
	check(off() && contents(a) == initial + 'x' && a.send(SCI_GETMODIFY), "declined monitoring leaves unsaved edits intact");
	command(window, IDM_EDIT_UNDO);
	check(contents(a) == initial && !a.send(SCI_GETMODIFY), "undo restores clean file");

	const auto normalIcon = icon(*main, a);
	button->click();
	check(on() && a.send(SCI_GETREADONLY) && !readOnly.isEnabled() && readOnly.isChecked(),
		"toolbar starts monitoring, locks editing and disables the manual read-only toggle");
	const auto monitoringIcon = icon(*main, a);
	check(monitoringIcon != normalIcon, "tab switches to its monitoring indicator");
	a.sends(SCI_REPLACESEL, 0, "cannot edit");
	check(contents(a) == initial && !a.send(SCI_GETMODIFY), "read-only editor rejects a replacement");
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &clone = current(*sub);
	check(&clone != &a && main->currentWidget() == &a && on() && clone.send(SCI_GETREADONLY) && icon(*sub, clone) == monitoringIcon,
		"both pages show monitoring for the shared document");
	a.send(SCI_SETSEL, 0, 2);
	clone.send(SCI_SETSEL, 3, 1);
	QLineEdit unrelated;
	unrelated.show();
	unrelated.activateWindow();
	unrelated.setFocus();
	waitFor([&] { return unrelated.isActiveWindow() && unrelated.hasFocus(); }, "the editor window is inactive");
	const QByteArray lines = QByteArray("строка\n").repeated(300);
	const auto sharedDocument = a.send(SCI_GETDOCPOINTER);
	externalWrite(pathA, lines, true);
	waitFor([&] { return contents(a) == initial + lines && contents(clone) == contents(a) && atEnd(a) && atEnd(clone); },
		"external append refreshes both visible clones and moves both selections to EOF without focus");
	check(lastLineVisible(a) && lastLineVisible(clone) && unrelated.hasFocus() && !a.send(SCI_GETMODIFY),
		"both scroll to the last line without stealing focus or making the buffer dirty");
	check(a.send(SCI_GETDOCPOINTER) == sharedDocument && !a.send(SCI_CANUNDO),
		"a verified append retains the shared Scintilla document without an Undo step");
	const auto rewritten = "different first line\n" + initial + lines;
	externalWrite(pathA, rewritten);
	waitFor([&] { return contents(a) == rewritten && contents(clone) == rewritten && atEnd(clone); },
		"a larger rewrite with a different prefix replaces the shared text");
	unrelated.hide();
	select(window, *main, a);

	auto &b = open(window, *main, pathB);
	check(off() && !b.send(SCI_GETREADONLY), "a different document starts unchecked and writable");
	command(window, IDM_VIEW_MONITORING);
	check(on() && b.send(SCI_GETREADONLY), "menu starts monitoring a second file");
	externalWrite(pathA, "replacement\n");
	externalWrite(pathB, utf16("next\r\n"), true);
	waitFor([&] { return contents(clone) == "replacement\n" && contents(a) == contents(clone) && atEnd(clone) &&
		contents(b) == initialB + "next\r\n" && atEnd(b); }, "two watched files independently process truncation and append");
	appendSplitEmoji(window, b, pathB, utf16("🌍"), "UTF-16");
	command(window, IDM_VIEW_MONITORING);
	check(off() && !b.send(SCI_GETREADONLY) && readOnly.isEnabled(), "stopping the second monitor unlocks only its document");
	const auto stopped = contents(b);
	externalWrite(pathB, "unwatched\n");
	a.send(SCI_SETSEL, 3, 1);
	externalWrite(pathA, "still observed", true);
	waitFor([&] { return contents(clone) == "replacement\nstill observed" && atEnd(clone); }, "first monitor continues");
	check(a.send(SCI_GETANCHOR) == 3 && a.send(SCI_GETCURRENTPOS) == 1, "the hidden clone retains its independent selection");
	check(contents(b) == stopped && window.windowFilePath() == pathB && off(), "background change keeps active file, contents and unchecked menu");

	select(window, *sub, clone);
	check(on(), "selecting the watched clone restores its checked command");
	command(window, IDM_FILE_CLOSE);
	select(window, *main, a);
	check(!sub->isVisible() && off() && !a.send(SCI_GETREADONLY) && icon(*main, a) == normalIcon,
		"closing one representation stops monitoring on its surviving clone");
	command(window, IDM_VIEW_MONITORING);
	command(window, IDM_VIEW_GOTO_ANOTHER_VIEW);
	auto &moved = current(*sub);
	check(on() && moved.send(SCI_GETREADONLY) && window.windowFilePath() == pathA && icon(*sub, moved) == monitoringIcon,
		"moving a monitored file to the other view keeps its monitor");
	externalWrite(pathA, "after move\n");
	waitFor([&] { return contents(moved) == "after move\n" && atEnd(moved); }, "the moved file still tails");
	appendSplitEmoji(window, moved, pathA, QByteArray("🌍"), "UTF-8");
	const auto lastText = contents(moved);

	select(window, *main, b);
	command(window, IDM_EDIT_TOGGLEREADONLY);
	const auto manualIcon = icon(*main, b);
	command(window, IDM_VIEW_MONITORING);
	check(on() && icon(*main, b) == monitoringIcon && monitoringIcon != manualIcon, "monitoring overrides the manual read-only icon");
	check(QFile::rename(pathA, fixtures.filePath("rotated.log")), "rename the first monitored path");
	// Complete rotation before the event loop can deliver the next timer tick.
	writeFile(pathA, "new file under old name");
	waitFor([&] { return !moved.send(SCI_GETREADONLY); }, "rotation stops monitoring even when the path immediately exists again");
	check(on() && window.windowFilePath() == pathB && contents(moved) == lastText && sub->currentWidget() == &moved,
		"rotation retains the last text and tab without disturbing the active monitor");
	externalWrite(pathB, "tail\n", true);
	waitFor([&] { return contents(b) == "unwatched\ntail\n" && atEnd(b); }, "another monitored file continues after rename");
	check(contents(moved) == lastText, "a stopped monitor does not attach to a new file under the old name");
	check(QFile::remove(pathB), "remove the second monitored file");
	waitFor([&] { return off() && !b.send(SCI_GETREADONLY); }, "removal stops monitoring and clears its manual lock");
	check(main->currentWidget() == &b && contents(b) == "unwatched\ntail\n" && !b.send(SCI_GETMODIFY),
		"removal preserves the clean tab and the last data read from disk");

	const auto locked = fixtures.filePath("read-only.log");
	writeFile(locked, "locked");
	check(QFile::setPermissions(locked, QFile::ReadOwner), "make fixture read-only on disk");
	auto &systemReadOnly = open(window, *main, locked);
	check(systemReadOnly.send(SCI_GETREADONLY) && monitor.isEnabled(), "filesystem read-only document is eligible");
	command(window, IDM_VIEW_MONITORING);
	check(on() && icon(*main, systemReadOnly) == monitoringIcon, "monitoring takes precedence over system read-only");
	command(window, IDM_VIEW_MONITORING);
	check(off() && systemReadOnly.send(SCI_GETREADONLY) && !readOnly.isEnabled(), "stopping monitoring preserves filesystem read-only");
	qApp->removeEventFilter(&warnings);
	std::printf("PASS %s monitoring warnings, toolbar/menu, background append and truncation, both clones at EOF, partial UTF-8/UTF-16, independent files, close/move, rotation and deletion\n",
		ru ? "Russian" : "English");
	qApp->exit(0);
}

void schedule()
{
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
			{
				verify(*window);
				return;
			}
		qFatal("Monitoring: missing main window");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
