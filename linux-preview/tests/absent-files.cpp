#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <unistd.h>

namespace {
const QString shared = QStringLiteral("общий.rs"), neighbor = QStringLiteral("сосед.txt"), second = QStringLiteral("второй.txt");
const QString dirty = QStringLiteral("правка.txt"), locked = QStringLiteral("защищён.txt"), right = QStringLiteral("справа.txt");
const QString input = QStringLiteral("исходная сессия.xml");
const QByteArray initial = QStringLiteral("исходный текст\n").toUtf8(), extra = QStringLiteral("правка в памяти").toUtf8();
QByteArray stage;
int questions = 0;
QString expectedReturn;
bool returnAnswered = false;

void require(bool state, const QString &message)
{
	if (!state)
		qFatal("absent files [%s]: %s", stage.constData(), qPrintable(message));
}

void settle()
{
	QEventLoop loop;
	QTimer::singleShot(35, &loop, &QEventLoop::quit);
	loop.exec();
}

void answer()
{
	auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
	if (!box || !box->isVisible() || box->property("testAnswered").toBool())
		return;
	box->setProperty("testAnswered", true);
	require(box->standardButtons() == (QMessageBox::Yes | QMessageBox::No), box->text());
	QMessageBox::StandardButton choice;
	if (box->objectName() == "sessionAbsentFilesQuestion")
	{
		require(++questions == 1 && !stage.endsWith("off") && stage != "seed" && stage != "skipped-again", box->text());
		require(box->windowTitle() == QStringLiteral("Файл недоступен"), box->windowTitle());
		const bool manual = stage.startsWith("manual");
		require(box->text().contains(manual ? QStringLiteral("вручную") : QStringLiteral("прошлой")), box->text());
		if (manual)
			require(box->text().contains(QFileInfo(input).absoluteFilePath()), box->text());
		choice = stage == "auto-no" || stage == "manual-no" ? QMessageBox::No : QMessageBox::Yes;
	}
	else
	{
		require(!expectedReturn.isEmpty() && !returnAnswered && box->text().contains(expectedReturn)
			&& box->windowTitle() == QStringLiteral("Обновление файла"), box->text());
		returnAnswered = true;
		choice = QMessageBox::No;
	}
	box->button(choice)->click();
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id && qobject_cast<QMenu *>(item->parent()))
			return *item;
	qFatal("absent files: missing menu action %d", id);
}

void choose(QMainWindow &window, int id, const QString &name)
{
	QTimer::singleShot(0, [name] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		require(dialog, "file chooser required");
		dialog->selectFile(QFileInfo(name).absoluteFilePath());
		QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
	});
	action(window, id).trigger();
}

QStringList names(QTabWidget &tabs)
{
	QStringList result;
	for (int i = 0; i < tabs.count(); ++i)
		result.append(tabs.tabText(i).remove('*').trimmed());
	return result;
}

ScintillaEditBase &page(QTabWidget &tabs, const QString &name)
{
	const auto index = names(tabs).indexOf(name);
	require(index >= 0, name + " missing in " + names(tabs).join(", "));
	return *static_cast<ScintillaEditBase *>(tabs.widget(index));
}

ScintillaEditBase &activate(QTabWidget &tabs, const QString &name)
{
	auto &editor = page(tabs, name);
	tabs.window()->activateWindow();
	QApplication::processEvents();
	tabs.setCurrentWidget(&editor);
	editor.setFocus();
	settle();
	// A modal file-change decision may have returned keyboard focus to the other pane.
	tabs.window()->activateWindow();
	editor.setFocus();
	QApplication::processEvents();
	return editor;
}

QByteArray contents(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

void positions(ScintillaEditBase &editor, sptr_t anchor, sptr_t caret)
{
	require(editor.send(SCI_GETANCHOR) == anchor && editor.send(SCI_GETCURRENTPOS) == caret,
		QString("selection %1→%2 instead of %3→%4").arg(editor.send(SCI_GETANCHOR)).arg(editor.send(SCI_GETCURRENTPOS)).arg(anchor).arg(caret));
	require(editor.send(SCI_MARKERGET, 2) != 0, "bookmark on restored line 2");
}

void retained(ScintillaEditBase &editor)
{
	require(editor.send(SCI_GETREADONLY) && !editor.send(SCI_GETMODIFY) && contents(editor).isEmpty(), "placeholder must be locked, clean and empty");
}

void inspectLocked(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	auto &a = activate(main, shared);
	for (int id : {IDM_FILE_SAVE, IDM_FILE_SAVEAS, IDM_FILE_SAVECOPYAS, IDM_EDIT_TOGGLEREADONLY})
		require(!action(window, id).isEnabled(), QString("placeholder action %1 must be disabled").arg(id));
	if (action(window, IDM_EDIT_CLEARREADONLYFORALLDOCS).isEnabled())
		action(window, IDM_EDIT_CLEARREADONLYFORALLDOCS).trigger();
	a.sends(SCI_REPLACESEL, 0, "ignored");
	retained(a);
	auto &b = page(sub, shared);
	retained(b);
	retained(page(main, second));
	require(!main.tabText(main.indexOf(&a)).contains('*') && !sub.tabText(sub.indexOf(&b)).contains('*')
		&& !window.windowTitle().startsWith('*'), "neither the tab labels nor the window title marks the missing document as modified");
	require(a.send(SCI_GETDOCPOINTER) == b.send(SCI_GETDOCPOINTER), "two panes must share the same document");
	auto &ordinary = activate(main, locked);
	require(ordinary.send(SCI_GETREADONLY) && !contents(ordinary).isEmpty(), "ordinary read-only file retains its contents");
	for (int id : {IDM_FILE_SAVEAS, IDM_FILE_SAVECOPYAS})
		require(action(window, id).isEnabled(), QString("ordinary read-only file should permit %1, active file %2").arg(id).arg(window.windowFilePath()));
	activate(main, neighbor);
	activate(sub, shared);
}

void refocus()
{
	QMetaObject::invokeMethod(qApp, "applicationStateChanged", Qt::DirectConnection,
		Q_ARG(Qt::ApplicationState, Qt::ApplicationActive));
	settle();
}

void returnShared(QMainWindow &window, QTabWidget &main, QTabWidget &sub, bool explicitReload)
{
	activate(main, neighbor);
	activate(sub, right);
	expectedReturn = QFileInfo(shared).absoluteFilePath();
	require(QFile::copy(shared + ".disk", shared), "restore external file");
	auto &a = activate(main, shared);
	refocus();
	require(returnAnswered, "file detection should ask whether to load the returning file");
	retained(a);
	retained(page(sub, shared));
	refocus();
	require(action(window, IDM_FILE_RELOAD).isEnabled(), "manual reload is available after declining automatic reload");
	if (explicitReload)
	{
		action(window, IDM_FILE_RELOAD).trigger();
		auto &b = page(sub, shared);
		positions(a, 31, 8);
		positions(b, 7, 53);
		require(!a.send(SCI_GETREADONLY) && !b.send(SCI_GETREADONLY) && contents(a).startsWith("fn row_0"), "reload unlocks both real views");
		a.sends(SCI_REPLACESEL, 0, "test");
		require(a.send(SCI_GETMODIFY) && contents(a) == contents(b), "reconnected document is editable in both panes");
		b.send(SCI_UNDO);
		require(!a.send(SCI_GETMODIFY) && contents(a).startsWith("fn row_0"), "undo returns to the reconnected disk version");
	}
	activate(main, neighbor);
	activate(sub, shared);
}

void reloadWithoutFocusChange(QMainWindow &window, QTabWidget &main)
{
	QSettings settings(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	settings.setValue("File/Auto-detection", "no");
	auto &editor = activate(main, second);
	auto &reload = action(window, IDM_FILE_RELOAD);
	retained(editor);
	require(!reload.isEnabled(), "missing file cannot reload");
	require(reload.shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_R)), "Reload from Disk is bound to Ctrl+R");
	auto waitForReload = [&] {
		auto *focus = QApplication::focusWidget();
		QElapsedTimer timeout;
		timeout.start();
		while (!reload.isEnabled() && timeout.elapsed() < 2000)
			settle();
		require(reload.isEnabled() && QApplication::focusWidget() == focus && main.currentWidget() == &editor,
			"directory watcher enabled Reload without switching focus or tabs");
	};
	require(QFile::copy(second + ".disk", second), "second path reappears in the watched directory");
	waitForReload();
	if (geteuid() != 0)
	{
		activate(main, neighbor);
		const auto parent = QFileInfo(second).absolutePath();
		const auto permissions = QFile::permissions(parent);
		require(QFile::setPermissions(parent, {}), "deny access to the fixture directory");
		main.setCurrentWidget(&editor);
		editor.setFocus();
		settle();
		const bool unavailable = !reload.isEnabled();
		require(QFile::setPermissions(parent, permissions), "restore access to the fixture directory");
		require(unavailable, "Reload stays disabled while the file's parent is inaccessible");
		waitForReload();
	}
	retained(editor);
	reload.trigger();
	require(!editor.send(SCI_GETREADONLY) && contents(editor) == second.toUtf8() + '\n',
		"manual reload works with automatic change detection disabled");
}

bool skipsAbsentFiles()
{
	return stage.endsWith("-off") || stage == "auto-no" || stage == "manual-no" || stage == "skipped-again";
}

void verify(QMainWindow &window)
{
	auto *main = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	require(main && sub, "both document panes required");
	const bool manual = stage.startsWith("manual-");
	if (manual)
		choose(window, IDM_FILE_LOADSESSION, input);
	const bool skip = skipsAbsentFiles();
	const bool prompt = stage != "seed" && !stage.endsWith("off") && stage != "skipped-again";
	require(questions == int(prompt), QString("expected %1 session questions, got %2").arg(prompt).arg(questions));
	const QStringList left = skip ? QStringList{neighbor, dirty, locked} : QStringList{shared, neighbor, second, dirty, locked};
	const QStringList other = skip ? QStringList{right} : QStringList{right, shared};
	require(names(*main) == left && names(*sub) == other, names(*main).join(", ") + " | " + names(*sub).join(", "));
	auto &memory = page(*main, dirty);
	if (stage == "seed")
	{
		positions(page(*main, shared), 31, 8);
		positions(page(*sub, shared), 7, 53);
		require(contents(memory) == initial, "saved source before disconnect");
		activate(*main, dirty).sends(SCI_APPENDTEXT, extra.size(), extra.constData());
		activate(*main, neighbor);
		activate(*sub, shared);
	}
	else
	{
		require(contents(memory) == (manual ? initial : initial + extra), "dirty backup takes precedence over absent data");
		require(bool(memory.send(SCI_GETMODIFY)) == !manual, "real dirty backup remains editable");
		if (!skip && stage != "return-silent")
			inspectLocked(window, *main, *sub);
		if (stage == "auto-yes")
			choose(window, IDM_FILE_SAVESESSION, QStringLiteral("экспорт.xml"));
		else if (stage == "return-no" || stage == "manual-yes")
		{
			returnShared(window, *main, *sub, manual);
			if (manual)
				reloadWithoutFocusChange(window, *main);
		}
		else if (stage == "return-silent")
		{
			auto &a = page(*main, shared);
			auto &b = page(*sub, shared);
			require(contents(a).startsWith("fn row_0") && !a.send(SCI_GETREADONLY) && !b.send(SCI_GETREADONLY), "restart uses the file that returned after a declined reload");
			positions(a, 31, 8);
			positions(b, 7, 53);
			retained(page(*main, second));
			require(QFile::copy(second + ".disk", second), "second external file returns");
			auto &back = activate(*main, second);
			refocus();
			require(!back.send(SCI_GETREADONLY) && contents(back) == second.toUtf8() + '\n', "silent reload of another path");
			activate(*main, neighbor);
			activate(*sub, shared);
		}
	}
	require(window.close(), "ordinary window close must succeed");
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, [] {
		stage = qgetenv("NPP_SESSION_TEST_STAGE");
		auto *dialogs = new QTimer(qApp);
		QObject::connect(dialogs, &QTimer::timeout, answer);
		dialogs->start(10);
		auto *startup = new QTimer(qApp);
		const bool manual = stage.startsWith("manual-");
		const auto pane = manual ? "mainDocumentTabs" : "subDocumentTabs";
		const QStringList readyTabs = manual ? QStringList{QStringLiteral("новый 1")} :
			skipsAbsentFiles() ? QStringList{right} : QStringList{right, shared};
		QElapsedTimer wait;
		wait.start();
		QObject::connect(startup, &QTimer::timeout, [startup, pane, readyTabs, wait] {
			if (QApplication::activeModalWidget())
				return;
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					// A dismissed startup question can still be unwinding its event loop.
					auto *tabs = window->findChild<QTabWidget *>(pane);
					if (wait.elapsed() < 3000 && (!tabs || names(*tabs) != readyTabs))
						continue;
					startup->stop();
					verify(*window);
					break;
				}
		});
		startup->start(35);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
