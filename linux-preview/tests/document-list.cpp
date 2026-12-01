#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QWindow>
#include <cstdio>

namespace {
void check(bool condition, const char *message)
{
	if (!condition)
		qFatal("Document List: %s", message);
}

void settle()
{
	QApplication::processEvents();
	QApplication::processEvents();
}

QAction &action(QObject &owner, int id)
{
	for (auto *a : owner.findChildren<QAction *>())
		if (a->data().toInt() == id)
			return *a;
	qFatal("Document List: missing command %d", id);
}

void run(QAction &a)
{
	check(a.isEnabled(), "requested action is enabled");
	a.trigger();
	settle();
}

void key(QWidget &w, int code)
{
	QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier), up(QEvent::KeyRelease, code, Qt::NoModifier);
	QApplication::sendEvent(&w, &down);
	QApplication::sendEvent(&w, &up);
	settle();
}

QPoint windowPoint(QWidget &widget, QPoint local)
{
	return widget.window()->windowHandle()->mapFromGlobal(widget.mapToGlobal(local));
}

void click(QWidget &w, QPoint at, Qt::MouseButton button = Qt::LeftButton, Qt::KeyboardModifiers mods = {})
{
	QTest::mouseClick(w.window()->windowHandle(), button, mods, windowPoint(w, at));
	settle();
}

QMenu &context(QWidget &widget, QPoint at, const char *expected)
{
	click(widget, at, Qt::RightButton);
	if (!QApplication::activePopupWidget())
	{
		QContextMenuEvent e(QContextMenuEvent::Mouse, at, widget.mapToGlobal(at));
		QApplication::sendEvent(&widget, &e);
	}
	auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
	check(menu && menu->objectName() == expected, "right click opens the correct popup");
	return *menu;
}

void choose(QMenu &menu, QAction &a)
{
	check(a.isEnabled(), "context action is enabled");
	menu.setActiveAction(&a);
	key(menu, Qt::Key_Return);
	check(!QApplication::activePopupWidget(), "Enter applies the command and closes the popup");
}

QList<QWidget *> pages(QTreeWidget &list)
{
	QList<QWidget *> result;
	for (QTreeWidgetItemIterator it(&list); *it; ++it)
		if (auto *page = (*it)->data(0, Qt::UserRole).value<QWidget *>())
			result.append(page);
	return result;
}

QTreeWidgetItem &row(QTreeWidget &list, QWidget *page)
{
	for (QTreeWidgetItemIterator it(&list); *it; ++it)
		if ((*it)->data(0, Qt::UserRole).value<QWidget *>() == page)
			return **it;
	qFatal("Document List: visible editor page missing from the list");
}

QPoint position(QTreeWidget &list, QWidget *page)
{
	auto &item = row(list, page);
	list.scrollToItem(&item);
	const QRect rect = list.visualItemRect(&item);
	const QPoint at(rect.left() + 15, rect.center().y());
	check(list.itemAt(at) == &item, "the requested document has a hittable row");
	return at;
}

void select(QTreeWidget &list, QWidget *page, Qt::KeyboardModifiers mods = {})
{
	click(*list.viewport(), position(list, page), Qt::LeftButton, mods);
}

void blankDoubleClick(QTreeWidget &list)
{
	const QPoint at(25, list.viewport()->height() - 7);
	check(!list.itemAt(at), "the double click is below the last document");
	QTest::mouseDClick(list.window()->windowHandle(), Qt::LeftButton, Qt::NoModifier, windowPoint(*list.viewport(), at));
	settle();
}

QStringList headers(QTreeWidget &list)
{
	QStringList names;
	for (int i = 0; i < list.columnCount(); ++i)
		if (!list.isColumnHidden(i))
			names << list.headerItem()->text(i);
	return names;
}

QMenu &options(QTreeWidget &list)
{
	return context(*list.header()->viewport(), {15, list.header()->height() / 2}, "documentListOptions");
}

void option(QTreeWidget &list, const char *name)
{
	auto &menu = options(list);
	auto *a = menu.findChild<QAction *>(name);
	check(a && a->isCheckable(), "column settings are checkable");
	choose(menu, *a);
}

void verifyColumns(QTreeWidget &list, QWidget *first, QWidget *second, bool ru)
{
	const QString name = ru ? "Имя" : "Name", ext = ru ? "Расш." : "Ext.", path = ru ? "Путь" : "Path";
	const QList<QWidget *> original{first, second};
	check(headers(list) == QStringList{name, ext} && pages(list) == original, "default columns and tab order");
	check(row(list, first).text(0) == "second" && row(list, first).text(1) == ".txt" &&
		row(list, second).toolTip(0) == QDir::current().absoluteFilePath("unicode.txt"), "stem, dotted extension and full-path tooltip");
	check(row(list, first).parent() && row(list, first).parent()->text(0).isEmpty(), "default group has a blank heading");

	auto &menu = options(list);
	const auto choices = menu.actions();
	check(choices.size() == 4 && choices[0]->text() == ext && choices[0]->isChecked() &&
		choices[1]->text() == path && !choices[1]->isChecked() && choices[2]->isSeparator() &&
		choices[3]->text() == (ru ? "Сгруппир. по Виду" : "Group by View") && choices[3]->isChecked(),
		"upstream option labels, order and defaults");
	choose(menu, *choices[1]);
	option(list, "documentListExtension");
	check(headers(list) == QStringList{name, path} && row(list, second).text(0) == "unicode.txt", "hiding the extension restores the complete name");
	const int pathColumn = list.headerItem()->text(1) == path ? 1 : 2;
	check(row(list, second).text(pathColumn) == QDir::currentPath() + '/', "Path contains the directory and its separator");
	option(list, "documentListGroups");
	check(!row(list, first).parent() && !row(list, second).parent(), "disabling groups gives a flat list");

	auto *header = list.header();
	const QPoint at(header->sectionViewportPosition(0) + 22, header->height() / 2);
	click(*header->viewport(), at);
	check(pages(list) == original && header->isSortIndicatorShown() && header->sortIndicatorOrder() == Qt::AscendingOrder,
		"first header click sorts ascending");
	click(*header->viewport(), at);
	check(pages(list) == QList<QWidget *>{second, first} && header->sortIndicatorOrder() == Qt::DescendingOrder,
		"second header click sorts descending");
	click(*header->viewport(), at);
	check(pages(list) == original && !header->isSortIndicatorShown(), "third header click restores physical tab order");
}

void verifyBulk(QMainWindow &w, QTreeWidget &list, QTabWidget &tabs, QWidget *first, QWidget *second, bool ru)
{
	blankDoubleClick(list);
	check(tabs.count() == 3 && pages(list).size() == 3, "a double click on empty space creates a new file");
	select(list, first);
	select(list, second, Qt::ShiftModifier);
	check(tabs.currentWidget() == first && list.selectedItems().size() == 2, "Shift selects a range without activating its last document");
	const QStringList labels = ru ? QStringList{"Закрыть Выделенные", "Закрыть Другие", "Копировать Имена выделенных", "Копировать Пути выделенных"} :
		QStringList{"Close Selected", "Close Others", "Copy Selected Names", "Copy Selected Pathnames"};
	const QList<int> ids{IDM_DOCLIST_FILESCLOSE, IDM_DOCLIST_FILESCLOSEOTHERS, IDM_DOCLIST_COPYNAMES, IDM_DOCLIST_COPYPATHS};
	auto selected = [&](QWidget *at, int id) {
		auto &menu = context(*list.viewport(), position(list, at), "documentListSelectionMenu");
		const auto entries = menu.actions();
		check(entries.size() == ids.size(), "multi-selection menu contains four commands");
		for (qsizetype i = 0; i < ids.size(); ++i)
			check(entries[i]->data().toInt() == ids[i] && entries[i]->text() == labels[i], "bulk command IDs, labels and order");
		choose(menu, *entries[ids.indexOf(id)]);
	};
	selected(second, IDM_DOCLIST_COPYNAMES);
	check(QApplication::clipboard()->text() == "second.txt\r\nunicode.txt\r\n", "copy names in visual order with a trailing CRLF");
	selected(second, IDM_DOCLIST_COPYPATHS);
	const auto cwd = QDir::current();
	check(QApplication::clipboard()->text() == cwd.absoluteFilePath("second.txt") + "\r\n" + cwd.absoluteFilePath("unicode.txt") + "\r\n",
		"copy full paths with upstream delimiters");
	selected(second, IDM_DOCLIST_FILESCLOSEOTHERS);
	check(pages(list) == QList<QWidget *>{first, second} && tabs.count() == 2, "Close Others retains both selected documents");

	blankDoubleClick(list);
	auto *draftA = tabs.currentWidget();
	run(action(w, IDM_FILE_NEW));
	auto *draftB = tabs.currentWidget();
	select(list, draftA);
	select(list, draftB, Qt::ControlModifier);
	check(draftA != draftB && tabs.currentWidget() == draftA && list.selectedItems().size() == 2,
		"Ctrl adds another row to the selection without activating it");
	selected(draftB, IDM_DOCLIST_FILESCLOSE);
	check(pages(list) == QList<QWidget *>{first, second} && tabs.count() == 2, "Close Selected removes only the two drafts");
}

void verifyClones(QMainWindow &w, QTreeWidget &list, QTabWidget &main, QTabWidget &sub, QWidget *other, QWidget *shared)
{
	select(list, shared);
	run(action(w, IDM_VIEW_CLONE_TO_ANOTHER_VIEW));
	auto *clone = static_cast<ScintillaEditBase *>(sub.currentWidget());
	check(clone && clone != shared && sub.isVisible() && pages(list).size() == 3 &&
		row(list, shared).parent() != row(list, clone).parent() && row(list, clone).isSelected(), "distinct rows and active clone in two groups");
	option(list, "documentListPath");
	select(list, shared);
	select(list, clone, Qt::ControlModifier);
	check(list.selectedItems().size() == 2 && row(list, shared).isSelected() && row(list, clone).isSelected(),
		"after using the header, the first row click establishes the anchor across groups");
	auto &popup = context(*list.viewport(), position(list, clone), "documentListSelectionMenu");
	choose(popup, action(popup, IDM_DOCLIST_COPYPATHS));
	const auto file = QDir::current().absoluteFilePath("unicode.txt") + "\r\n";
	check(QApplication::clipboard()->text() == file + file, "two selected clones copy the same full path twice");
	option(list, "documentListPath");
	for (auto *pane : {&main, &sub})
	{
		auto *page = pane == &main ? shared : clone;
		select(list, page);
		const int count = pane->count();
		run(action(w, IDM_FILE_NEW));
		check(pane->count() == count + 1 && row(list, pane->currentWidget()).isSelected(), "commands target the view selected in the Document List");
		click(*list.viewport(), position(list, pane->currentWidget()), Qt::MiddleButton);
		check(pane->count() == count && pane->currentWidget() == page, "middle-click closes the targeted draft");
	}
	auto icon = [&](QWidget *page) { return row(list, page).icon(0).pixmap(16).toImage(); };
	const auto clean = icon(clone);
	clone->sends(SCI_APPENDTEXT, 1, "x");
	settle();
	const auto dirty = icon(shared);
	check(!dirty.isNull() && dirty != clean && icon(clone) == dirty, "both rows show shared unsaved changes");
	run(action(w, IDM_EDIT_TOGGLEREADONLY));
	check(icon(shared) != dirty && icon(clone) == icon(shared), "read-only updates both clone icons");
	run(action(w, IDM_EDIT_TOGGLEREADONLY));
	click(*list.viewport(), position(list, shared), Qt::MiddleButton);
	check(main.count() == 1 && main.currentWidget() == other && sub.currentWidget() == clone && pages(list).size() == 2,
		"middle click removes only the background dirty copy");
	for (auto role : {QMessageBox::RejectRole, QMessageBox::DestructiveRole})
	{
		bool prompted = false;
		QTimer timer;
		timer.setSingleShot(true);
		QObject::connect(&timer, &QTimer::timeout, [&] {
			auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			check(dialog && dialog->text().contains("unicode.txt"), "closing the last dirty clone asks about the correct file");
			for (auto *button : dialog->buttons())
				if (dialog->buttonRole(button) == role)
				{
					prompted = true;
					button->click();
					return;
				}
			qFatal("Document List: missing close confirmation button");
		});
		timer.start(0);
		click(*list.viewport(), position(list, clone), Qt::MiddleButton);
		check(prompted, "the last modified copy requested confirmation");
		if (role == QMessageBox::RejectRole)
			check(sub.currentWidget() == clone && row(list, clone).isSelected(), "Cancel retains the dirty clone");
	}
	check(pages(list) == QList<QWidget *>{other} && !sub.isVisible(), "discarding the last clone removes the second group");
}

void verify(QMainWindow &w)
{
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	auto *main = w.findChild<QTabWidget *>("mainDocumentTabs");
	auto *sub = w.findChild<QTabWidget *>("subDocumentTabs");
	auto *dock = w.findChild<QDockWidget *>("documentList");
	auto *toolbar = w.findChild<QToolBar *>("editorToolBar");
	check(main && main->count() == 2 && sub && dock && toolbar, "two startup files and a docked document list");
	auto *list = dock->findChild<QTreeWidget *>("documentListView");
	auto *first = main->widget(0), *second = main->widget(1);
	auto &toggle = action(w, IDM_VIEW_DOCLIST), &focus = action(w, IDM_VIEW_SWITCHTO_DOCLIST);
	auto *tool = qobject_cast<QAbstractButton *>(toolbar->widgetForAction(&toggle));
	check(list && tool && !dock->isVisible() && !toggle.isChecked() && toggle.shortcuts().isEmpty() && focus.shortcuts().isEmpty(),
		"the dock starts hidden and the two original commands have no default shortcuts");
	tool->click();
	settle();
	check(dock->isVisible() && tool->isChecked() && toggle.isChecked() && w.dockWidgetArea(dock) == Qt::LeftDockWidgetArea &&
		dock->windowTitle() == (ru ? "Список Файлов" : "Document List"), "toolbar opens the localized left dock and checks View");
	check(row(*list, second).isSelected(), "the active startup document is selected");
	run(focus);
	check(list->hasFocus(), "Switch to Document List transfers keyboard focus");
	key(*list, Qt::Key_Up);
	check(main->currentWidget() == second && row(*list, first).isSelected(), "arrow keys move the selection without activating a tab");
	key(*list, Qt::Key_Return);
	check(main->currentWidget() == first && w.windowFilePath().endsWith("/second.txt"), "Enter activates the focused document");
	auto &popup = context(*list->viewport(), position(*list, second), "tabContext");
	check(main->currentWidget() == second && w.windowFilePath().endsWith("/unicode.txt"), "single-row context menu targets the clicked tab");
	key(popup, Qt::Key_Escape);
	verifyColumns(*list, first, second, ru);
	auto *closeDock = dock->findChild<QAbstractButton *>("qt_dockwidget_closebutton");
	check(closeDock, "the dock has a native close button");
	closeDock->click();
	settle();
	check(!dock->isVisible() && !tool->isChecked() && !toggle.isChecked() && main->count() == 2, "closing the dock keeps files open");
	// In offscreen mode a dismissed popup can remain the platform's active window.
	w.activateWindow();
	settle();
	run(focus);
	check(dock->isVisible() && toggle.isChecked(), "Switch reopens the dock and checks its View action");
	check(list->hasFocus(), "Switch focuses the document list after reopening");
	check(row(*list, second).text(0) == "unicode.txt" && !row(*list, second).parent(), "column and grouping choices survive reopening");
	verifyBulk(w, *list, *main, first, second, ru);
	option(*list, "documentListGroups");
	option(*list, "documentListExtension");
	option(*list, "documentListPath");
	verifyClones(w, *list, *main, *sub, first, second);
	run(toggle);
	check(!dock->isVisible() && !tool->isChecked(), "View hides the panel and resets the toolbar button");
	std::printf("PASS %s Document List: localized toolbar and dock, columns and three-way sorting, selection, clipboard, split clones and dirty close\n",
		ru ? "Russian" : "English");
	qApp->quit();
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
		qFatal("Document List: application window not found");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
