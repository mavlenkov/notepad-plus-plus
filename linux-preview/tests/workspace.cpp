#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../../PowerEditor/src/WinControls/FileBrowser/fileBrowser_rc.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>

namespace {
const QString project = QStringLiteral("Метеостанция"), archive = project + QStringLiteral("-архив");
const QString src = project + "/src", sensors = src + QStringLiteral("/датчики");
const QString source = sensors + QStringLiteral("/температура.rs"), readme = project + "/README.md";
const QString notes = QStringLiteral("Заметки.txt");
const QByteArray edit = QStringLiteral("Ещё одна строка в редакторе.\n").toUtf8();

QString absolute(const QString &name) { return QFileInfo(name).absoluteFilePath(); }
QString path(const QTreeWidgetItem *item) { return item ? item->data(0, Qt::UserRole).toString() : QString(); }
QString tr(const char *en, const char *ru) { return QString::fromUtf8(qgetenv("NPP_UI_LANGUAGE") == "russian" ? ru : en); }

void check(bool value, const QString &message)
{
	if (!value)
		qFatal("Workspace [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(message));
}

template <typename Condition>
void waitFor(Condition condition, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!condition())
	{
		check(clock.elapsed() < 4000, reason);
		QEventLoop turn;
		QTimer::singleShot(15, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

template <typename T>
T &control(QObject &owner, const char *name)
{
	auto *item = owner.findChild<T *>(name);
	check(item, "missing control " + QString::fromLatin1(name));
	return *item;
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Workspace: missing command %d", id);
}

void run(QAction &item)
{
	check(item.isEnabled(), "expected available command " + item.text());
	item.trigger();
	QApplication::processEvents();
}

QString caption(QAction &item) { return item.text().section('\t', 0, 0).remove('&'); }

QTreeWidgetItem *find(QTreeWidget &tree, const QString &file)
{
	const QString target = absolute(file);
	for (QTreeWidgetItemIterator it(&tree); *it; ++it)
		if (path(*it) == target)
			return *it;
	return nullptr;
}

QTreeWidgetItem &row(QTreeWidget &tree, const QString &name)
{
	waitFor([&] { return find(tree, name); }, "missing tree item " + name);
	return *find(tree, name);
}

void roots(QTreeWidget &tree, const QStringList &names)
{
	QStringList expected, actual;
	for (const auto &name : names)
		expected << absolute(name);
	for (int i = 0; i < tree.topLevelItemCount(); ++i)
		actual << path(tree.topLevelItem(i));
	check(actual == expected, "root order: " + actual.join(" | "));
}

void select(QTreeWidget &tree, const QString &name)
{
	auto &item = row(tree, name);
	tree.setCurrentItem(&item);
	tree.scrollToItem(&item);
	tree.setFocus();
}

void key(QWidget &target, Qt::Key code)
{
	QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier), up(QEvent::KeyRelease, code, Qt::NoModifier);
	QApplication::sendEvent(&target, &down);
	QApplication::sendEvent(&target, &up);
	QApplication::processEvents();
}

void doubleClick(QTreeWidget &tree, const QString &name)
{
	auto &item = row(tree, name);
	tree.scrollToItem(&item);
	const auto point = tree.visualItemRect(&item).center();
	auto *view = tree.viewport();
	check(tree.itemAt(point) == &item, "double-click hits " + name);
	for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease})
	{
		QMouseEvent event(type, point, view->mapToGlobal(point), Qt::LeftButton,
			type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(view, &event);
	}
	QApplication::processEvents();
}

void choose(QAction &open, const QString &directory, bool expectConflict = false)
{
	bool picked = false, warned = false;
	QTimer poll;
	QObject::connect(&poll, &QTimer::timeout, [&] {
		auto *modal = QApplication::activeModalWidget();
		if (auto *dialog = qobject_cast<QFileDialog *>(modal); dialog && !picked)
		{
			check(dialog->windowTitle() == tr("Select a folder to add in Folder as Workspace panel",
				"Выберите папку, чтобы добавить в панель Папка как Проект"), "localized folder chooser title");
			check(dialog->fileMode() == QFileDialog::Directory, "folder picker accepts directories");
			picked = true;
			if (directory.isEmpty())
				key(*dialog, Qt::Key_Escape);
			else
			{
				control<QLineEdit>(*dialog, "fileNameEdit").setText(absolute(directory));
				QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
			}
		}
		else if (auto *box = qobject_cast<QMessageBox *>(modal); box && !warned)
		{
			check(expectConflict && box->text().contains(absolute(directory)) && box->button(QMessageBox::Ok),
				"unexpected workspace warning: " + box->text());
			warned = true;
			box->button(QMessageBox::Ok)->click();
		}
	});
	poll.start(12);
	run(open);
	waitFor([&] { return picked && (warned == expectConflict) && !QApplication::activeModalWidget(); }, "folder chooser completed");
}

ScintillaEditBase &page(QTabWidget &tabs, const QString &file)
{
	const QString expected = QFileInfo(file).fileName();
	for (int i = 0; i < tabs.count(); ++i)
		if (tabs.tabText(i).remove('*').trimmed() == expected)
			return *static_cast<ScintillaEditBase *>(tabs.widget(i));
	qFatal("Workspace: missing editor tab %s", qPrintable(file));
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

QByteArray readBytes(const QString &file)
{
	QFile input(file);
	return input.open(QIODevice::ReadOnly) ? input.readAll() : QByteArray();
}

void powerShellHere(QTreeWidget &tree, const QString &name, const QString &directory)
{
	select(tree, name);
	key(tree, Qt::Key_Menu);
	auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
	check(menu && menu->objectName() == "workspaceContext", "workspace keyboard context menu for PowerShell");
	QAction *powerShell = nullptr;
	for (auto *item : menu->actions())
		if (item->data().toInt() == IDM_FILEBROWSER_POWERSHELLHERE)
			powerShell = item;
	check(powerShell && powerShell->isEnabled() && caption(*powerShell) == tr("PowerShell here", "PowerShell здесь"),
		"localized enabled PowerShell command in the workspace menu");
	const QString log = qEnvironmentVariable("NPP_TEST_TERMINAL_LOG");
	check(!QFile::exists(log) || QFile::remove(log), "clear the terminal recorder before workspace PowerShell");
	powerShell->trigger();
	const auto bytes = QFile::encodeName(absolute(directory));
	const auto shell = QFile::encodeName(qEnvironmentVariable("NPP_TEST_PWSH"));
	const auto expected = bytes + '\0' + "3" + '\0' + "--dir=" + bytes + '\0' + "--" + '\0' + shell + '\0';
	waitFor([&] { return readBytes(qEnvironmentVariable("NPP_TEST_TERMINAL_LOG")) == expected; },
		"workspace PowerShell runs pwsh in the exact folder");
}

void verify(QMainWindow &w, QDockWidget &dock, QTreeWidget &tree, QTabWidget &tabs)
{
	auto &open = action(w, IDM_FILE_OPENFOLDERASWORKSPACE);
	auto &containing = action(w, IDM_FILE_CONTAININGFOLDERASWORKSPACE);
	auto &toggle = action(w, IDM_VIEW_FILEBROWSER);
	auto &focus = action(w, IDM_VIEW_SWITCHTO_FILEBROWSER);
	const auto title = tr("Folder as Workspace", "Папка как Проект");
	check(dock.windowTitle() == title && caption(toggle) == title &&
		caption(open) == tr("Open Folder as Workspace...", "Выбрать Папку как Проект") &&
		caption(containing) == tr("Folder as Workspace", "Папка файла как Проект"), "upstream panel and menu translations");
	auto *toolbarButton = qobject_cast<QAbstractButton *>(control<QToolBar>(w, "editorToolBar").widgetForAction(&toggle));
	check(toolbarButton && !toggle.isChecked() && dock.isHidden(), "new profile starts with the shared toolbar action off");
	choose(open, {});
	check(dock.isHidden() && !toggle.isChecked(), "cancelling the folder picker preserves the hidden panel");

	auto &neighbor = page(tabs, notes);
	neighbor.sends(SCI_APPENDTEXT, edit.size(), edit.constData());
	tabs.setCurrentWidget(&page(tabs, readme));
	tabs.currentWidget()->setFocus();
	run(containing);
	roots(tree, {project});
	check(dock.isVisible() && toggle.isChecked() && toolbarButton->isChecked() && path(tree.currentItem()) == absolute(readme),
		"containing-folder command selects the current file and checks the toolbar");
	toolbarButton->click();
	check(dock.isHidden() && !toggle.isChecked(), "toolbar hides the dock");
	run(focus);
	waitFor([&] { return dock.isVisible() && tree.hasFocus(); }, "switch command focuses the reopened tree");
	run(focus);
	check(dock.isVisible() && tree.hasFocus(), "repeating the focus command leaves the panel open");
	auto &tools = control<QToolBar>(dock, "workspaceToolbar");
	auto &locate = control<QAction>(tools, "workspaceLocate");
	auto &collapse = control<QAction>(tools, "workspaceCollapse");
	auto &expand = control<QAction>(tools, "workspaceExpand");
	check(tools.actions() == QList<QAction *>{&locate, &collapse, &expand} &&
		locate.toolTip() == tr("Locate current file", "Выбрать текущий файл") &&
		collapse.toolTip() == tr("Fold all", "Свернуть все папки") &&
		expand.toolTip() == tr("Unfold all", "Развернуть все папки"), "three localized workspace toolbar actions in order");
	select(tree, src);
	run(locate);
	check(path(tree.currentItem()) == absolute(readme), "Locate returns to the open file");
	run(collapse);
	waitFor([&] { return !row(tree, project).isExpanded(); }, "Fold all collapses the root");
	run(expand);
	waitFor([&] { return find(tree, source) && row(tree, sensors).isExpanded(); }, "Unfold all reveals deep files");
	auto &root = row(tree, project);
	check(root.childCount() >= 3 && root.child(0)->data(0, Qt::UserRole + 1).toBool() &&
		find(tree, project + "/.editorconfig") && !find(tree, project + QStringLiteral("/.скрытая")), "directories first, dotfile visible, hidden directory omitted");

	powerShellHere(tree, src, src);
	powerShellHere(tree, source, sensors);

	select(tree, sensors);
	key(tree, Qt::Key_Return);
	check(!row(tree, sensors).isExpanded() && tabs.count() == 2, "Enter collapses a folder without opening a tab");
	key(tree, Qt::Key_Return);
	select(tree, source);
	key(tree, Qt::Key_Return);
	check(w.windowFilePath() == absolute(source) && tabs.count() == 3 && contents(page(tabs, source)).contains("pub struct"),
		"Enter opens the selected source in the editor");
	doubleClick(tree, readme);
	check(w.windowFilePath() == absolute(readme) && tabs.count() == 3, "double-click reuses an existing file tab");
	doubleClick(tree, src + "/main.rs");
	check(w.windowFilePath() == absolute(src + "/main.rs") && tabs.count() == 4, "double-click opens a new file exactly once");

	choose(open, sensors);
	roots(tree, {project});
	check(path(tree.currentItem()) == absolute(sensors), "a nested root selects its existing row");
	choose(open, project);
	roots(tree, {project});
	choose(open, archive);
	choose(open, QDir::currentPath(), true);
	roots(tree, {project, archive});

	const QString created = sensors + "/new.txt", renamed = sensors + "/renamed.txt";
	row(tree, project).setExpanded(true);
	row(tree, src).setExpanded(true);
	row(tree, sensors).setExpanded(true);
	QFile createdFile(created);
	check(createdFile.open(QIODevice::WriteOnly) && createdFile.write("temporary\n") == 10, "create external fixture");
	createdFile.close();
	row(tree, created);
	check(QFile::rename(created, renamed), "rename external fixture");
	waitFor([&] { return !find(tree, created) && find(tree, renamed); }, "watcher updates the renamed entry in the expanded branch");
	check(QFile::remove(renamed), "remove external fixture");
	waitFor([&] { return !find(tree, renamed); }, "watcher removes the vanished row");
	select(tree, source);
	key(tree, Qt::Key_Return);
	check(w.windowFilePath() == absolute(source) && tabs.count() == 4 && contents(neighbor).endsWith(edit) && neighbor.send(SCI_GETMODIFY),
		"workspace actions preserve unsaved data in the neighboring tab");
}

void checkState(QTreeWidget &tree)
{
	roots(tree, {project, archive});
	check(row(tree, project).isExpanded() && row(tree, src).isExpanded() && row(tree, sensors).isExpanded() &&
		!row(tree, archive).isExpanded() && path(tree.currentItem()) == absolute(source), "saved branches and selected nested file");
}

void dropFiles(ScintillaEditBase &editor, const QStringList &paths, const QString &expectedTitle = {})
{
	QList<QUrl> urls;
	for (const auto &name : paths)
		urls << QUrl::fromLocalFile(absolute(name));
	QMimeData data;
	data.setUrls(urls);
	auto *viewport = editor.viewport();
	const auto position = viewport->rect().center();
	QDragEnterEvent enter(position, Qt::CopyAction, &data, Qt::LeftButton, {});
	QApplication::sendEvent(viewport, &enter);
	check(enter.isAccepted(), "the Scintilla viewport accepts local URL drops");
	QDragMoveEvent move(position, Qt::CopyAction, &data, Qt::LeftButton, {});
	QApplication::sendEvent(viewport, &move);
	QTimer poll;
	bool answered = false;
	QObject::connect(&poll, &QTimer::timeout, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box || answered)
			return;
		check(!expectedTitle.isEmpty() && box->windowTitle() == expectedTitle, "unexpected drop dialog: " + box->text());
		answered = true;
		if (box->button(QMessageBox::No))
		{
			check(box->text().contains("201") && box->button(QMessageBox::Yes), "large drop warning names the exact file count");
			box->button(QMessageBox::No)->click();
		}
		else
		{
			check(box->text().contains(QStringLiteral("файлы или папки")) && box->button(QMessageBox::Ok), "localized mixed-drop warning");
			box->button(QMessageBox::Ok)->click();
		}
	});
	poll.start(10);
	QDropEvent drop(position, Qt::CopyAction, &data, Qt::LeftButton, {});
	QApplication::sendEvent(viewport, &drop);
	check(drop.isAccepted() && answered == !expectedTitle.isEmpty(), "drop handler and expected confirmation completed");
}

void verifyDrops(QMainWindow &w, QDockWidget &dock, QTreeWidget &tree, QTabWidget &tabs)
{
	auto &editor = page(tabs, notes);
	const auto original = contents(editor);
	dropFiles(editor, {project, archive});
	roots(tree, {project, archive});
	check(dock.isVisible() && tabs.count() == 1, "dropping directories adds roots without opening their files");
	const auto reports = QStringLiteral("Отчёты");
	dropFiles(editor, {notes, reports}, QStringLiteral("Неправильное действие"));
	roots(tree, {project, archive});
	check(tabs.count() == 1 && contents(editor) == original, "mixed drop preserves the active editor and both roots");

	QTimer::singleShot(0, [] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *list = dialog ? dialog->findChild<QListWidget *>() : nullptr;
		check(list, "Preferences opened to select the folder drop behavior");
		const auto dirs = list->findItems(QStringLiteral("Путь По Умолчанию"), Qt::MatchExactly);
		check(dirs.size() == 1, "localized Default Directory category");
		list->setCurrentItem(dirs.first());
		for (auto *option : dialog->findChildren<QCheckBox *>())
			if (option->isVisible() && option->text() == QStringLiteral("Открывать все файлы папки при перетаскивании в окно Notepad++"))
			{
				check(!option->isChecked(), "fresh profile uses Folder as Workspace for dropped directories");
				option->click();
				dialog->accept();
				return;
			}
		qFatal("Workspace: missing folder drop checkbox 6431");
	});
	run(action(w, IDM_SETTING_PREFERENCE));
	run(action(w, IDM_VIEW_FILEBROWSER));
	dropFiles(editor, {reports});
	check(dock.isHidden() && tabs.count() == 3 &&
		contents(page(tabs, "итог.txt")) == QStringLiteral("Все измерения\n").toUtf8() &&
		contents(page(tabs, "день.csv")) == "1,-5\n", "drop opens both the top-level and nested files");
	roots(tree, {project, archive});
	dropFiles(static_cast<ScintillaEditBase &>(*tabs.currentWidget()), {QStringLiteral("Большая папка")}, QStringLiteral("Большое количество файлов"));
	check(tabs.count() == 3 && dock.isHidden() && contents(editor) == original, "declining 201 files leaves existing tabs untouched");
	roots(tree, {project, archive});
}

void verifyRestart(QMainWindow &w, QDockWidget &dock, QTreeWidget &tree, QTabWidget &tabs, const QByteArray &stage)
{
	auto &toggle = action(w, IDM_VIEW_FILEBROWSER);
	if (stage == "workspace-cli")
	{
		check(dock.isVisible() && toggle.isChecked(), "CLI folders open the dock");
		roots(tree, {QStringLiteral("Отчёты"), archive});
		check(tabs.count() == 1 && w.windowFilePath().isEmpty(), "CLI folders ignore a regular-file argument and start with a draft");
		return;
	}
	const bool hidden = stage == "workspace-hidden" || stage == "workspace-nosession";
	check(dock.isHidden() == hidden && toggle.isChecked() != hidden, "saved dock visibility and toolbar check state at startup");
	if (stage == "workspace-nosession")
	{
		// The temporary window of the original never rewrites the stored
		// layout: its hidden-by-default panels are not the user's layout.
		// This stage leaves the tree untouched entirely — the browser object
		// never exists — so the previous roots must survive verbatim into the
		// next ordinary run, together with the stored visibility.
		check(tabs.count() == 1 && w.windowFilePath().isEmpty() && !action(w, IDM_FILE_CONTAININGFOLDERASWORKSPACE).isEnabled(),
			"-nosession starts with a draft with no containing folder");
		return;
	}
	if (hidden)
		run(action(w, IDM_VIEW_SWITCHTO_FILEBROWSER));
	if (stage == "workspace-pruned")
	{
		// The temporary keep-state window deleted the second root and hid the
		// panel. Content is the browser's own — the ordinary window shows the
		// single remaining root — while the visibility is the preserved
		// ordinary layout, so the panel is open again.
		roots(tree, {project});
		check(tabs.count() == 4 && contents(page(tabs, notes)).endsWith(edit),
			"ordinary document session and pending changes survived the pruning temporary window");
		return;
	}
	if (stage == "workspace-final")
	{
		// The -nosession -openFoldersAsWorkspace window did open the browser,
		// so its CLI roots replaced the previous content; the layout — the
		// visible panel — still comes from the preserved ordinary layout.
		roots(tree, {QStringLiteral("Отчёты"), archive});
		check(tabs.count() == 4 && contents(page(tabs, notes)).endsWith(edit),
			"ordinary document session and pending changes survived every temporary window");
		return;
	}
	checkState(tree);
	if (stage == "workspace-keep")
	{
		check(tabs.count() == 1 && w.windowFilePath().isEmpty() && !action(w, IDM_FILE_CONTAININGFOLDERASWORKSPACE).isEnabled(),
			"-nosession starts with a draft with no containing folder");
		select(tree, archive);
		check(tree.hasFocus() && path(tree.currentItem()) == absolute(archive), "selected root has keyboard focus");
		QStringList triggered;
		QObject tracker;
		for (auto *candidate : w.findChildren<QAction *>())
			if (candidate->shortcuts().contains(QKeySequence(Qt::Key_Delete)))
				QObject::connect(candidate, &QAction::triggered, &tracker, [&triggered, candidate] {
					triggered.append(QString::number(candidate->data().toInt()) + " " + candidate->text());
				});
		key(tree, Qt::Key_Delete);
		check(triggered.isEmpty(), "Delete in the focused tree activated global command: " + triggered.join(", "));
		roots(tree, {project});
		check(QFileInfo::exists(archive + QStringLiteral("/архив.csv")), "removing a root from the panel preserves its files");
		run(toggle);
		return;
	}
	check(w.windowFilePath() == absolute(source) && tabs.count() == 4 && contents(page(tabs, notes)).endsWith(edit),
		"all four editor tabs and the neighbor's pending changes survived");
	if (stage == "workspace-hide")
		run(toggle);
	else if (stage == "workspace-hidden")
	{
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		prefs.setValue("Panels/KeepFolderWorkspace", true);
		prefs.sync();
		// Leave with the panel visible: the original opens a keep-state panel
		// in a temporary window only when the stored layout has it visible
		// (pdi._isVisible && showPanel), so the next stage proves the positive
		// half of the feature.
		if (!dock.isVisible())
			run(toggle);
		check(dock.isVisible(), "panel visible when the ordinary window closes");
	}
	else if (const auto image = qEnvironmentVariable("NPP_WORKSPACE_SCREENSHOT"); !image.isEmpty())
	{
		w.resize(1160, 675);
		w.resizeDocks({&dock}, {285}, Qt::Horizontal);
		QApplication::processEvents();
		check(w.grab().save(image), "save a screenshot of the restored window");
	}
}

void schedule()
{
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (!stage.startsWith("workspace-"))
		return;
	QTimer::singleShot(0, [stage] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready, stage] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					auto &tabs = control<QTabWidget>(*window, "mainDocumentTabs");
					const bool isolated = stage == "workspace-cli" || stage == "workspace-nosession" || stage == "workspace-keep" || stage == "workspace-drop";
					const int count = isolated ? 1 : stage == "workspace-create" ? 2 : 4;
					if (tabs.count() != count)
						return;
					ready->stop();
					window->activateWindow();
					QApplication::processEvents();
					auto &dock = control<QDockWidget>(*window, "folderWorkspace");
					auto &tree = control<QTreeWidget>(dock, "workspaceTree");
					if (stage == "workspace-create")
						verify(*window, dock, tree, tabs);
					else if (stage == "workspace-drop")
						verifyDrops(*window, dock, tree, tabs);
					else
						verifyRestart(*window, dock, tree, tabs, stage);
					check(window->close(), "normal close after workspace checks");
					return;
				}
		});
		ready->start(35);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
