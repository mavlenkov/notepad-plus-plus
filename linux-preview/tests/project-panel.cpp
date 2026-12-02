#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../project-panel.h"
#include "../../PowerEditor/src/WinControls/ProjectPanel/ProjectPanel_rc.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>

namespace {
const QString one = QStringLiteral("один.rs"), two = QStringLiteral("два.rs");
const QString marker = QStringLiteral("МЕТКА"), replacement = QStringLiteral("ЗАМЕНА");

QString localized(const char *en, const char *ru)
{
	return QString::fromUtf8(qgetenv("NPP_UI_LANGUAGE") == "russian" ? ru : en);
}
QString absolute(const QString &name) { return QFileInfo(name).absoluteFilePath(); }

void check(bool condition, const QString &reason)
{
	if (!condition)
		qFatal("ProjectPanel [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(reason));
}

template <typename Condition>
void waitFor(Condition condition, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!condition())
	{
		check(clock.elapsed() < 5000, reason);
		QEventLoop turn;
		QTimer::singleShot(10, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

template <typename T>
T &control(QObject &owner, const QString &name)
{
	auto *item = owner.findChild<T *>(name);
	check(item, "missing control " + name);
	return *item;
}

QAction &command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id)
			return *action;
	qFatal("ProjectPanel: missing command %d", id);
}

QAction &menuAction(QObject &owner, const QString &menuName, int id)
{
	auto &menu = control<QMenu>(owner, menuName);
	for (auto *action : menu.actions())
		if (action->data().toInt() == id)
			return *action;
	qFatal("ProjectPanel: missing menu action %d in %s", id, qPrintable(menuName));
}

QString caption(const QAction &action) { return action.text().section('\t', 0, 0).remove('&'); }

ProjectPanel &panel(QMainWindow &window, int index)
{
	return *static_cast<ProjectPanel *>(&control<QDockWidget>(window, QStringLiteral("projectPanel%1").arg(index)));
}

QTreeWidgetItem *fileItem(ProjectPanel &panel, const QString &path)
{
	const auto target = absolute(path);
	for (QTreeWidgetItemIterator it(panel.tree()); *it; ++it)
		if (ProjectTree::kind(*it) == ProjectTree::File && ProjectTree::path(*it) == target)
			return *it;
	return nullptr;
}

void key(QWidget &target, Qt::Key code, Qt::KeyboardModifiers modifiers = {})
{
	QKeyEvent down(QEvent::KeyPress, code, modifiers), up(QEvent::KeyRelease, code, modifiers);
	QApplication::sendEvent(&target, &down);
	QApplication::sendEvent(&target, &up);
	QApplication::processEvents();
}

void answerModal(QMessageBox::StandardButton standard, const QString &objectName = {})
{
	QTimer::singleShot(0, [standard, objectName] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		check(box, "expected a modal confirmation");
		if (!objectName.isEmpty())
			check(box->objectName() == objectName, "modal object " + box->objectName());
		auto *button = box->button(standard);
		check(button, "requested modal button exists");
		button->click();
	});
}

QByteArray bytes(const QString &path)
{
	QFile file(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void closeWindow(QMainWindow &window)
{
	QTimer::singleShot(0, [] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (dialog)
			qFatal("Unexpected exit dialog: %s", qPrintable(dialog->text()));
	});
	check(window.close(), "window close accepted");
}

void exercisePanels(QMainWindow &window)
{
	auto &toggle1 = command(window, IDM_VIEW_PROJECT_PANEL_1);
	auto &toggle2 = command(window, IDM_VIEW_PROJECT_PANEL_2);
	auto &toggle3 = command(window, IDM_VIEW_PROJECT_PANEL_3);
	for (auto *action : {&toggle1, &toggle2, &toggle3})
		check(action->isCheckable() && !action->isChecked(), "project panel actions start unchecked");
	check(caption(toggle1) == localized("Project Panel 1", "Проект-панель 1"), "localized first panel menu caption");
	auto &first = panel(window, 1), &second = panel(window, 2), &third = panel(window, 3);
	check(first.isHidden() && second.isHidden() && third.isHidden(), "panels start hidden");
	toggle1.trigger();
	toggle2.trigger();
	QApplication::processEvents();
	check(first.isVisible() && second.isVisible() && toggle1.isChecked() && toggle2.isChecked(), "menu commands open the first two panels");
	check(first.windowTitle() == localized("Project 1", "Проект 1"), "localized dock title");
	auto *tree = first.tree();
	check(tree->topLevelItemCount() == 1 && tree->topLevelItem(0)->text(0) == localized("Workspace", "Рабочая область"),
		"empty workspace root uses the localized upstream name");
	auto *workspaceButton = first.findChild<QAbstractButton *>("projectWorkspaceButton");
	auto *editButton = first.findChild<QAbstractButton *>("projectEditButton");
	check(workspaceButton && editButton && workspaceButton->text() == localized("Workspace", "Проект") &&
		editButton->text() == localized("Edit", "Правка"), "localized panel toolbar buttons");
	auto &workspaceMenu = control<QMenu>(first, "projectWorkspaceMenu");
	const auto workspaceCaptions = QStringList{
		localized("New Workspace", "Новый проект"), localized("Open Workspace", "Открыть проект"),
		localized("Reload Workspace", "Обновить проект"), localized("Save", "Сохранить"),
		localized("Save As...", "Сохранить как..."), localized("Save a Copy As...", "Сохранить копию как..."), {},
		localized("Add New Project", "Добавить Новый проект"), {}, localized("Find in Projects...", "Найти в Проекте...")};
	QStringList actual;
	for (auto *action : workspaceMenu.actions())
		actual << (action->isSeparator() ? QString() : caption(*action));
	check(actual == workspaceCaptions, "workspace menu order and translations: " + actual.join('|'));

	check(first.openWorkspace(absolute("панель-1.xml"), true), "load first XML workspace");
	check(second.openWorkspace(absolute("панель-2.xml"), true), "load second XML workspace");
	auto *root = tree->root();
	check(root && root->text(0) == QStringLiteral("панель-1.xml") && root->childCount() == 1, "workspace root adopts the file name");
	auto *project = root->child(0);
	check(ProjectTree::kind(project) == ProjectTree::Project && project->text(0) == QStringLiteral("Проект один"),
		"project node parsed");
	auto *folder = project->child(0);
	check(ProjectTree::kind(folder) == ProjectTree::Folder && folder->text(0) == QStringLiteral("каталог") && folder->childCount() == 2,
		"nested folder parsed");
	check(fileItem(first, "каталог/один.rs") && fileItem(first, "каталог/один.txt") && fileItem(first, "корень.rs"),
		"relative file paths resolve against the workspace file");
	check(!fileItem(first, "каталог/один.rs")->icon(0).isNull() && !fileItem(first, "отсутствует.rs")->icon(0).isNull(),
		"valid and invalid project file icons are assigned");
	check(!first.openWorkspace(absolute("повреждено.xml"), true) && first.workspaceFilePath() == absolute("панель-1.xml") &&
		fileItem(first, "каталог/один.rs"), "malformed workspace XML leaves the current tree intact");

	tree->setCurrentItem(fileItem(first, "каталог/один.rs"));
	tree->setFocus();
	key(*tree, Qt::Key_Return);
	waitFor([&] { return window.windowFilePath() == absolute("каталог/один.rs"); }, "Enter opens the project file");
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() == 1, "opening a project file replaces the empty startup draft");

	// Rename a folder through the same inline editor used by F2.
	tree->setCurrentItem(folder);
	key(*tree, Qt::Key_F2);
	waitFor([&] { return !tree->findChildren<QLineEdit *>().isEmpty(); }, "F2 opens the inline tree editor");
	auto editors = tree->findChildren<QLineEdit *>();
	editors.first()->setText(QStringLiteral("переименован"));
	editors.first()->setFocus();
	QApplication::processEvents();
	QFocusEvent focusOut(QEvent::FocusOut, Qt::OtherFocusReason);
	QApplication::sendEvent(editors.first(), &focusOut);
	tree->setFocus();
	QApplication::processEvents();
	waitFor([&] { return folder->text(0) == QStringLiteral("переименован") && first.isDirty(); },
		QString("inline rename marks the workspace dirty; text=%1 dirty=%2 editors=%3").arg(folder->text(0)).arg(first.isDirty()).arg(tree->findChildren<QLineEdit *>().size()));
	// Move the first file below its sibling, then save and verify the exact virtual order in XML.
	tree->setCurrentItem(fileItem(first, "каталог/один.rs"));
	menuAction(first, "projectFolderMenu", IDM_PROJECT_MOVEDOWN).trigger();
	check(ProjectTree::kind(folder->child(0)) == ProjectTree::File && folder->child(0)->text(0) == QStringLiteral("один.txt"),
		"Move Down changes virtual project order");
	menuAction(first, "projectWorkspaceMenu", IDM_PROJECT_SAVEWS).trigger();
	check(!first.isDirty(), "Save clears the dirty workspace state");
	const auto saved = bytes("панель-1.xml");
	check(saved.contains("<Folder name=\"переименован\">") && saved.indexOf("один.txt") < saved.indexOf("один.rs") &&
		saved.contains("<File name=\"каталог\\корень.rs\"/>") == false, "workspace save preserves project structure and order");

	// Removal uses the upstream confirmation, then saving persists the virtual deletion.
	tree->setCurrentItem(fileItem(first, "каталог/один.txt"));
	answerModal(QMessageBox::Yes);
	key(*tree, Qt::Key_Delete);
	QApplication::processEvents();
	waitFor([&] { return !fileItem(first, "каталог/один.txt"); }, "confirmed Delete removes the file node");
	menuAction(first, "projectWorkspaceMenu", IDM_PROJECT_SAVEWS).trigger();

	// Cancelling the dirty-workspace question keeps the panel open and its menu checked.
	tree->setCurrentItem(fileItem(first, "корень.rs"));
	menuAction(first, "projectFileMenu", IDM_PROJECT_MOVEUP).trigger();
	check(first.isDirty(), "moving a root-level file makes the workspace dirty");
	answerModal(QMessageBox::Cancel);
	toggle1.trigger();
	QApplication::processEvents();
	check(first.isVisible() && toggle1.isChecked(), "cancel closing a dirty project panel preserves the checked menu item");
	menuAction(first, "projectWorkspaceMenu", IDM_PROJECT_SAVEWS).trigger();
	check(!first.isDirty(), "saving after the cancelled close makes the workspace clean");

	// The Workspace menu opens Find in Projects with only this panel preselected.
	menuAction(first, "projectWorkspaceMenu", IDM_PROJECT_FINDINPROJECTSWS).trigger();
	auto &find = control<QDialog>(window, "findDialog");
	waitFor([&] { return find.isVisible(); }, "Find in Projects dialog opens");
	auto *findTabs = find.findChild<QTabBar *>();
	check(findTabs && findTabs->currentIndex() == 3 && findTabs->isTabEnabled(3), "Find in Projects tab is active and enabled");
	auto &check1 = control<QCheckBox>(find, "findProject1");
	auto &check2 = control<QCheckBox>(find, "findProject2");
	auto &check3 = control<QCheckBox>(find, "findProject3");
	check(check1.isEnabled() && check1.isChecked() && check2.isEnabled() && !check2.isChecked() &&
		!check3.isEnabled() && !check3.isChecked(), "project checkboxes follow visible panels and the invoking panel");
	check(check1.text().remove('&') == localized("Project Panel 1", "Проект-панель 1"), "localized project checkbox");
	check2.setChecked(true);
	auto &findWhat = control<QComboBox>(find, "findWhat");
	auto &filters = control<QComboBox>(find, "findFilters");
	auto &all = control<QPushButton>(find, "findFilesAll");
	findWhat.setEditText(marker);
	filters.setEditText(QStringLiteral("*.rs"));
	auto &resultsDock = control<QDockWidget>(window, "searchResults");
	auto *results = resultsDock.findChild<QTreeView *>();
	check(results && results->model(), "search result tree exists");
	check(all.isEnabled(), "project Find All button is enabled");
	check(first.filePaths().size() == 3 && second.filePaths().size() == 1,
		QString("workspace file enumeration %1/%2").arg(first.filePaths().size()).arg(second.filePaths().size()));
	const int before = results->model()->rowCount();
	all.click();
	waitFor([&] { return results->model()->rowCount() > before || !control<QLabel>(find, "findStatus").text().isEmpty(); }, "project search finishes");
	check(results->model()->rowCount() > before, QString("project search status: %1 visible=%2 enabled=%3 tab=%4")
		.arg(control<QLabel>(find, "findStatus").text()).arg(all.isVisible()).arg(all.isEnabled()).arg(findTabs->currentIndex()));
	const auto group = results->model()->index(before, 0);
	QStringList found;
	for (int i = 0; i < results->model()->rowCount(group); ++i)
		found << results->model()->index(i, 0, group).data(Qt::ToolTipRole).toString();
	found.sort();
	QStringList expected{absolute("каталог/один.rs"), absolute("два.rs")};
	expected.sort();
	check(found == expected, "project search enumerates exactly the selected panels and *.rs files: " + found.join('|'));

	// Cancel must leave every byte intact; OK performs the replacement in the selected panels.
	auto &replaceProjects = control<QPushButton>(find, "replaceInProjects");
	auto &replaceWith = control<QComboBox>(find, "replaceWith");
	replaceWith.setEditText(replacement);
	answerModal(QMessageBox::Cancel, "replaceInProjectsConfirm");
	replaceProjects.click();
	waitFor([&] { return !QApplication::activeModalWidget(); }, "cancel closes the project replacement confirmation");
	check(bytes("каталог/один.rs").contains(marker.toUtf8()) && bytes("два.rs").contains(marker.toUtf8()),
		"cancelling project replacement leaves files unchanged");
	answerModal(QMessageBox::Ok, "replaceInProjectsConfirm");
	replaceProjects.click();
	waitFor([&] { return bytes("каталог/один.rs").contains(replacement.toUtf8()) &&
		bytes("два.rs").contains(replacement.toUtf8()); }, "confirmed replacement updates selected project files");
	check(!bytes("каталог/один.rs").contains(marker.toUtf8()) && !bytes("два.rs").contains(marker.toUtf8()),
		"replacement removed the original marker");

	// Hiding a panel disables its checkbox again without closing the dialog.
	toggle2.trigger();
	QApplication::processEvents();
	check(!second.isVisible() && !check2.isEnabled() && !check2.isChecked(), "hidden panels are excluded from project searches");
	toggle2.trigger();
	QApplication::processEvents();
	check(second.isVisible() && check2.isEnabled(), "reopened panels become searchable again");
	check2.setChecked(true);

	key(find, Qt::Key_Escape);
	closeWindow(window);
}

void verifyRestart(QMainWindow &window)
{
	auto &first = panel(window, 1), &second = panel(window, 2), &third = panel(window, 3);
	check(first.isVisible() && second.isVisible() && third.isHidden(), "open project panels restore their visibility");
	check(first.workspaceFilePath() == absolute("панель-1.xml") && second.workspaceFilePath() == absolute("панель-2.xml"),
		"workspace file paths persist across restart");
	check(first.tree()->root() && first.tree()->root()->text(0) == QStringLiteral("панель-1.xml") &&
		fileItem(first, "каталог/один.rs") && !fileItem(first, "каталог/один.txt"), "workspace XML reloads with saved virtual edits");
	command(window, IDM_SEARCH_FINDINFILES).trigger();
	auto &find = control<QDialog>(window, "findDialog");
	waitFor([&] { return find.isVisible(); }, "Find dialog reopens after restart");
	check(control<QCheckBox>(find, "findProject1").isChecked() && control<QCheckBox>(find, "findProject2").isChecked() &&
		!control<QCheckBox>(find, "findProject3").isChecked(), "selected project panels persist in find history");
	key(find, Qt::Key_Escape);
	closeWindow(window);
}

void verifyWorkspaceOpen(QMainWindow &window)
{
	auto &first = panel(window, 1), &second = panel(window, 2), &third = panel(window, 3);
	check(first.isVisible() && command(window, IDM_VIEW_PROJECT_PANEL_1).isChecked() && second.isHidden() && third.isHidden(),
		"opening a configured workspace file launches only Project Panel 1");
	check(first.workspaceFilePath() == absolute("запуск.NPPWSP") && first.tree()->root() &&
		first.tree()->root()->text(0) == QStringLiteral("запуск.NPPWSP"), "the command-line workspace loads into the first panel");
	auto *project = first.tree()->root()->child(0);
	check(project && project->text(0) == QStringLiteral("Проект запуска"), "workspace XML project parsed from the custom extension");
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() == 1 && window.windowFilePath().isEmpty(), "workspace file does not open as a document");
	closeWindow(window);
}


void verifyNestedWorkspaceOpen(QMainWindow &window)
{
	auto &first = panel(window, 1);
	check(first.isVisible() && first.workspaceFilePath() == absolute("снаружи.NPPWSP"), "outer workspace opens in the first panel");
	auto *tree = first.tree();
	auto *inner = fileItem(first, "внутри.NPPWSP"), *plain = fileItem(first, "файл.rs");
	check(inner && plain, "outer workspace lists the nested workspace and a plain file");

	// Make the workspace dirty, then Cancel the save prompt: activation must leave the tree untouched.
	tree->setCurrentItem(plain);
	menuAction(first, "projectFileMenu", IDM_PROJECT_MOVEUP).trigger();
	check(first.isDirty(), "reordering a file marks the outer workspace dirty");
	tree->setCurrentItem(inner);
	tree->setFocus();
	answerModal(QMessageBox::Cancel);
	key(*tree, Qt::Key_Return);
	QApplication::processEvents();
	check(first.workspaceFilePath() == absolute("снаружи.NPPWSP") && fileItem(first, "внутри.NPPWSP") && first.isDirty(),
		"cancelling the dirty prompt keeps the outer workspace");

	// Saving the dirty outer workspace allows the intercepted open. Rebuilding the tree during activation must not crash.
	answerModal(QMessageBox::Yes);
	key(*tree, Qt::Key_Return);
	waitFor([&] { return first.workspaceFilePath() == absolute("внутри.NPPWSP"); }, "nested workspace replaces the saved outer workspace");
	check(first.tree()->root() && first.tree()->root()->text(0) == QStringLiteral("внутри.NPPWSP") &&
		fileItem(first, "файл.rs"), "nested workspace tree loaded after activation");
	closeWindow(window);
}

void verifyNoSession(QMainWindow &window)
{
	auto &first = panel(window, 1), &second = panel(window, 2);
	check(first.isHidden() && second.isHidden(), "-nosession ignores project panel visibility by default");
	check(first.workspaceFilePath() == absolute("панель-1.xml") && first.tree()->root() &&
		first.tree()->root()->text(0) == QStringLiteral("панель-1.xml"), "hidden restored panel still loads its workspace");
	closeWindow(window);
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "main window exists");
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (stage == "project-panels")
		exercisePanels(*window);
	else if (stage == "project-open-workspace")
		verifyWorkspaceOpen(*window);
	else if (stage == "project-open-nested")
		verifyNestedWorkspaceOpen(*window);
	else if (stage == "project-restart")
		verifyRestart(*window);
	else if (stage == "project-nosession")
		verifyNoSession(*window);
	else
		qFatal("unknown project panel stage %s", stage.constData());
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
