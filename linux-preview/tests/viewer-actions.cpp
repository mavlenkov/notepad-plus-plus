#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../../PowerEditor/src/WinControls/FileBrowser/fileBrowser_rc.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

namespace {
const QString folder = QStringLiteral("Файлы #1 100%/");
const QString firstName = folder + QStringLiteral("из меню #0 %.txt"), secondName = folder + QStringLiteral("вкладка #1 %20.txt");
const QString outside = folder + QStringLiteral("только в дереве #2 %.txt");
const QByteArray extra = QStringLiteral("Не сохранено.\n").toUtf8();
QString absolute(const QString &name) { return QDir::current().absoluteFilePath(name); }
QString label(const char *english, const char *russian) { return QString::fromUtf8(qgetenv("NPP_UI_LANGUAGE") == "russian" ? russian : english); }
QString caption(const QAction &a) { return a.text().section('\t', 0, 0).remove('&'); }

void check(bool ok, const QString &message)
{
	if (!ok)
		qFatal("Default viewer [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(message));
}

template <typename Condition>
void waitFor(Condition condition, const QString &reason)
{
	QElapsedTimer time;
	time.start();
	while (!condition())
	{
		check(time.elapsed() < 4500, reason);
		QEventLoop turn;
		QTimer::singleShot(15, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

QAction &command(QMainWindow &w, int id)
{
	for (auto *a : w.menuBar()->findChildren<QAction *>())
		if (a->data().toInt() == id)
			return *a;
	qFatal("Default viewer: missing menu command %d", id);
}

void key(QWidget &w, Qt::Key value)
{
	QKeyEvent down(QEvent::KeyPress, value, Qt::NoModifier), up(QEvent::KeyRelease, value, Qt::NoModifier);
	QApplication::sendEvent(&w, &down);
	QApplication::sendEvent(&w, &up);
}

QMenu &tabMenu(QTabWidget &tabs, int i)
{
	auto *bar = tabs.tabBar();
	const auto local = bar->tabRect(i).center();
	QContextMenuEvent event(QContextMenuEvent::Mouse, local, bar->mapToGlobal(local));
	QApplication::sendEvent(bar, &event);
	auto *menu = tabs.findChild<QMenu *>("tabContext");
	check(tabs.currentIndex() == i && menu && menu->isVisible(), "right-click activates the selected tab and opens its context menu");
	return *menu;
}

QAction &tabViewer(QMenu &menu)
{
	const auto text = label("Open in Default Viewer", "Открыть стандартным приложением");
	for (auto *entry : menu.actions())
		if (auto *group = entry->menu(); group && caption(*entry) == label("Open into", "Открыть папку файла"))
		{
			menu.setActiveAction(entry);
			key(menu, Qt::Key_Right);
			waitFor([&] { return group->isVisible(); }, "tab context opens its containing-folder submenu");
			for (auto *a : group->actions())
				if (!a->menu() && caption(*a) == text)
					return *a;
		}
	qFatal("Default viewer: missing tab viewer entry %s", qPrintable(text));
}

QAction &workspaceViewer(QTreeWidget &tree)
{
	const auto name = absolute(outside);
	for (QTreeWidgetItemIterator it(&tree); *it; ++it)
		if ((*it)->data(0, Qt::UserRole).toString() == name)
		{
			tree.setCurrentItem(*it);
			tree.scrollToItem(*it);
			tree.setFocus();
			key(tree, Qt::Key_Menu);
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			check(menu && menu->objectName() == "workspaceContext", "keyboard opens context menu for the selected tree row");
			for (auto *a : menu->actions())
				if (a->data().toInt() == IDM_FILEBROWSER_SHELLEXECUTE)
				{
					check(a->isEnabled() && caption(*a) == label("Run by system", "Запустить системой"), "enabled localized workspace action 3514");
					return *a;
				}
		}
	qFatal("Default viewer: could not find the workspace file action");
}

void choose(QAction &action)
{
	auto *menu = qobject_cast<QMenu *>(action.parent());
	check(action.isEnabled() && menu && menu->isVisible(), "the external viewer command is accessible in its popup");
	menu->setActiveAction(&action);
	key(*menu, Qt::Key_Return);
}

void focus(QTabWidget &tabs, int i)
{
	tabs.setCurrentIndex(i);
	tabs.currentWidget()->setFocus();
	QApplication::processEvents();
}

QByteArray bytes(const QString &path)
{
	QFile f(path);
	return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QByteArray buffer(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

void receipt(int count, const QString &name, const QByteArray &body)
{
	const auto log = qEnvironmentVariable("NPP_VIEWER_RECEIPTS");
	waitFor([&] { return bytes(log).count('\n') >= count; }, "external handler did not receive " + name);
	const auto lines = bytes(log).trimmed().split('\n');
	check(lines.size() == count, "one launch per command");
	const auto value = QJsonDocument::fromJson(lines.last()).array();
	check(value.size() == 2 && value[0].toArray() == QJsonArray{absolute(name)} && value[1].toString().toLatin1() == body.toHex(),
		"external viewer receives one unescaped filesystem path and the original disk bytes");
}

void success(QMainWindow &w, QTabWidget &tabs, QAction &viewer)
{
	auto &first = *static_cast<ScintillaEditBase *>(tabs.widget(0));
	auto &second = *static_cast<ScintillaEditBase *>(tabs.widget(1));
	const auto firstDisk = bytes(firstName), secondDisk = bytes(secondName), treeDisk = bytes(outside);
	const auto firstText = buffer(first), secondText = buffer(second);
	for (auto *page : {&first, &second})
		page->sends(SCI_APPENDTEXT, extra.size(), extra.constData());
	first.send(SCI_SETSEL, 8, 2);
	second.send(SCI_SETSEL, 1, 5);

	focus(tabs, 0);
	check(w.windowFilePath() == absolute(firstName) && viewer.isEnabled(), "normally active file is eligible");
	viewer.trigger();
	receipt(1, firstName, firstDisk);
	auto &popup = tabMenu(tabs, 1);
	check(w.windowFilePath() == absolute(secondName), "tab menu targets the formerly inactive document");
	choose(tabViewer(popup));
	receipt(2, secondName, secondDisk);
	command(w, IDM_FILE_CONTAININGFOLDERASWORKSPACE).trigger();
	auto *tree = w.findChild<QTreeWidget *>("workspaceTree");
	check(tree && tree->isVisible(), "containing folder opened in the workspace");
	choose(workspaceViewer(*tree));
	receipt(3, outside, treeDisk);
	check(tabs.count() == 2 && tabs.currentWidget() == &second && w.windowFilePath() == absolute(secondName)
		&& tree->currentItem()->data(0, Qt::UserRole).toString() == absolute(outside), "the tree-selected file stays outside the editor tabs");
	check(buffer(first) == firstText + extra && buffer(second) == secondText + extra &&
		first.send(SCI_GETMODIFY) && second.send(SCI_GETMODIFY) && first.send(SCI_CANUNDO) && second.send(SCI_CANUNDO) &&
		first.send(SCI_GETANCHOR) == 8 && first.send(SCI_GETCURRENTPOS) == 2 && second.send(SCI_GETANCHOR) == 1 && second.send(SCI_GETCURRENTPOS) == 5,
		"both dirty buffers, selections and undo survive all three commands");

	command(w, IDM_FILE_NEW).trigger();
	check(!viewer.isEnabled(), "untitled draft has no external viewer action");
	auto &draft = tabMenu(tabs, tabs.currentIndex());
	check(!tabViewer(draft).isEnabled(), "draft tab context also disables the viewer");
	draft.hide();
	command(w, IDM_FILE_CLOSE).trigger();
	const auto held = absolute(secondName) + ".held";
	check(QFile::rename(absolute(secondName), held), "fixture disappears from its saved path");
	focus(tabs, 0);
	auto &missing = tabMenu(tabs, 1);
	check(!viewer.isEnabled() && !tabViewer(missing).isEnabled(), "missing file disables File and tab-context actions");
	missing.hide();
	check(QFile::rename(held, absolute(secondName)), "restore original directory entry");
}

void failure(QMainWindow &w, QTabWidget &tabs, QAction &viewer)
{
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());
	const auto original = buffer(editor);
	editor.sends(SCI_APPENDTEXT, extra.size(), extra.constData());
	editor.send(SCI_SETSEL, 6, 1);
	bool sawError = false;
	QTimer poll;
	QObject::connect(&poll, &QTimer::timeout, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box || sawError)
			return;
		check(box->windowTitle() == caption(viewer) && box->informativeText() == absolute(firstName)
			&& box->text().startsWith(label("Could not open the file in its default application (error ",
				"Не удалось открыть файл стандартным приложением (ошибка ")) && box->text().contains('\n')
			&& box->button(QMessageBox::Ok), "localized launch error includes the actual filename and GIO details");
		sawError = true;
		box->button(QMessageBox::Ok)->click();
	});
	poll.start(10);
	check(viewer.isEnabled(), "valid registered association is available before its failed exec");
	viewer.trigger();
	waitFor([&] { return sawError && !QApplication::activeModalWidget(); }, "document launch failure gets a user-visible error");
	check(buffer(editor) == original + extra && editor.send(SCI_GETMODIFY) &&
		editor.send(SCI_GETANCHOR) == 6 && editor.send(SCI_GETCURRENTPOS) == 1, "a launch failure preserves unsaved text and selection");
	editor.send(SCI_UNDO);
	check(!editor.send(SCI_GETMODIFY) && buffer(editor) == original, "Undo is intact after failure");

	command(w, IDM_FILE_CONTAININGFOLDERASWORKSPACE).trigger();
	auto *tree = w.findChild<QTreeWidget *>("workspaceTree");
	check(tree && tree->isVisible(), "workspace available for the failed launch");
	sawError = false;
	choose(workspaceViewer(*tree));
	check(!sawError && !QApplication::activeModalWidget() && tabs.count() == 1 && w.windowFilePath() == absolute(firstName),
		"workspace launch failure silently preserves the active editor");
}

void schedule()
{
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (!stage.startsWith("viewer-"))
		return;
	QTimer::singleShot(0, [stage] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready, stage] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *w = qobject_cast<QMainWindow *>(widget); w && w->isVisible())
				{
					auto *tabs = w->findChild<QTabWidget *>("mainDocumentTabs");
					if (!tabs || tabs->count() != (stage == "viewer-actions" ? 2 : 1) || w->windowFilePath().isEmpty())
						return;
					ready->stop();
					w->activateWindow();
					QApplication::processEvents();
					auto &viewer = command(*w, IDM_FILE_OPEN_DEFAULT_VIEWER);
					const auto text = label("Open in Default Viewer", "Открыть стандартным приложением");
					check(caption(viewer) == text && viewer.shortcuts().isEmpty(), "localized File menu command without a default shortcut");
					if (stage == "viewer-actions")
						success(*w, *tabs, viewer);
					else if (stage == "viewer-broken")
						failure(*w, *tabs, viewer);
					else
					{
						check(!viewer.isEnabled(), "a self-handler or absent MIME association disables the File action");
						auto &menu = tabMenu(*tabs, 0);
						check(!tabViewer(menu).isEnabled(), "unavailable association also disables the tab context action");
						menu.hide();
					}
					check(w->close(), "normal close after viewer action checks");
					return;
				}
		});
		ready->start(35);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
