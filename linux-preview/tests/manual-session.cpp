#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../session-file.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QFileDialog>
#include <QMainWindow>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <cassert>
#include <cstdio>

namespace {
void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	assert(window);
	const auto views = window->centralWidget()->findChildren<QTabWidget *>();
	assert(views.size() == 2);
	auto *tabs = views[0]->count() ? views[0] : views[1];
	auto *other = tabs == views[0] ? views[1] : views[0];
	assert(tabs->count() == 2 && other->count() == 0);
	auto command = [window](int id) {
		for (auto *item : window->findChildren<QAction *>())
			if (item->data().toInt() == id)
			{
				assert(item->isEnabled());
				item->trigger();
				return;
			}
		assert(false && "missing command");
	};
	auto choose = [](const QString &name, bool include = false) {
		QTimer::singleShot(0, [name, include] {
			auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
			assert(dialog);
			if (dialog->acceptMode() == QFileDialog::AcceptSave)
			{
				auto *check = dialog->findChild<QCheckBox *>("sessionIncludeWorkspace");
				auto *panel = dialog->parentWidget()->findChild<QDockWidget *>("folderWorkspace");
				assert(panel && check && check->isEnabled() == !panel->isHidden() && !check->isChecked());
				if (include)
				{
					assert(check->isEnabled());
					check->click();
				}
			}
			dialog->selectFile(QFileInfo(name).absoluteFilePath());
			QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
	};
	auto *page = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	page->send(SCI_SETSEL, 6, 0);
	command(IDM_SEARCH_TOGGLE_BOOKMARK);
	command(IDM_LANG_PYTHON);
	choose("набор без расширения");
	command(IDM_FILE_SAVESESSION);
	NppSession::Document saved;
	assert(NppSession::read("набор без расширения", saved).isEmpty());
	assert(saved.mainView.files.size() == 2 && saved.mainView.activeIndex == 1);
	const auto info = saved.mainView.files.at(1);
	assert(info.filename.endsWith("/unicode.txt") && info.startPos == 6 && info.endPos == 0);
	assert(info.lang == "Python" && info.marks == QList<qint64>{0});
	assert(QDir().mkdir("группа"));
	assert(QFile::copy("second.txt", "группа/третий.txt"));
	NppSession::File third;
	third.filename = "третий.txt";
	third.lang = "Python";
	saved.subView.files.append(third);
	auto secondViewOfFile = info;
	secondViewOfFile.startPos = 0;
	secondViewOfFile.endPos = 2;
	saved.subView.files.append(secondViewOfFile);
	saved.activeView = 1;
	assert(NppSession::write("группа/группа.xml", saved).isEmpty());
	page->sends(SCI_APPENDTEXT, 3, "new");
	command(IDM_FILE_NEW);
	choose("группа/группа.xml");
	command(IDM_FILE_LOADSESSION);
	assert(tabs->count() == 3 && other->count() == 2 && window->windowFilePath().endsWith("/группа/третий.txt"));
	assert(tabs->currentWidget() == page && other->currentIndex() == 0);
	auto *clone = static_cast<ScintillaEditBase *>(other->widget(1));
	assert(clone != page && clone->send(SCI_GETDOCPOINTER) == page->send(SCI_GETDOCPOINTER));
	assert(clone->send(SCI_GETANCHOR) == 0 && clone->send(SCI_GETCURRENTPOS) == 2);
	assert(page->send(SCI_GETMODIFY) && page->send(SCI_GETLENGTH) == 11);
	assert(page->send(SCI_GETANCHOR) == 6 && page->send(SCI_GETCURRENTPOS) == 0);
	assert(page->send(SCI_MARKERGET, 0) != 0);
	choose("две области.xml");
	command(IDM_FILE_SAVESESSION);
	assert(NppSession::read("две области.xml", saved).isEmpty() && saved.activeView == 1);
	assert(saved.mainView.files.size() == 2 && saved.mainView.activeIndex == 1);
	assert(saved.subView.files.size() == 2 && saved.subView.activeIndex == 0);
	assert(saved.subView.files[1].filename == saved.mainView.files[1].filename);
	assert(saved.subView.files[1].endPos == 2 && saved.mainView.files[1].endPos == 0);
	saved.activeView = 0;
	saved.mainView.activeIndex = 0;
	saved.subView.activeIndex = 1;
	saved.mainView.files[1].startPos = 3;
	saved.mainView.files[1].endPos = 1;
	saved.subView.files[1].startPos = 1;
	saved.subView.files[1].endPos = 4;
	saved.mainView.files[1].tabColourId = 1;
	saved.subView.files[1].tabColourId = 3;
	assert(NppSession::write("повтор.xml", saved).isEmpty());
	choose("повтор.xml");
	command(IDM_FILE_LOADSESSION);
	assert(tabs->count() == 3 && other->count() == 2 && window->windowFilePath().endsWith("/second.txt"));
	assert(tabs->currentIndex() == 0 && other->currentWidget() == clone && tabs->widget(1) == page);
	assert(page->send(SCI_GETMODIFY) && page->send(SCI_GETANCHOR) == 3 && page->send(SCI_GETCURRENTPOS) == 1);
	assert(clone->send(SCI_GETANCHOR) == 1 && clone->send(SCI_GETCURRENTPOS) == 4);
	choose("после повтора.xml");
	command(IDM_FILE_SAVESESSION);
	assert(NppSession::read("после повтора.xml", saved).isEmpty() && saved.activeView == 0);
	assert(saved.mainView.activeIndex == 0 && saved.subView.activeIndex == 1);
	assert(saved.mainView.files[1].tabColourId == 3 && saved.subView.files[1].tabColourId == 3);
	clone->send(SCI_UNDO);
	assert(!page->send(SCI_GETMODIFY));
	command(IDM_FILE_CLOSEALL);
	assert(tabs->count() + other->count() == 1);
	saved.mainView = {};
	saved.activeView = 1;
	assert(NppSession::write("только вторая.xml", saved).isEmpty());
	choose("только вторая.xml");
	command(IDM_FILE_LOADSESSION);
	assert(tabs->count() == 0 && other->count() == 2 && other->currentIndex() == 1);
	assert(window->windowFilePath().endsWith("/unicode.txt") && !tabs->isVisible() && other->isVisible());
	choose("только вторая сохранена.xml");
	command(IDM_FILE_SAVESESSION);
	assert(NppSession::read("только вторая сохранена.xml", saved).isEmpty() && saved.activeView == 1);
	assert(saved.mainView.files.isEmpty() && saved.subView.files.size() == 2 && saved.subView.activeIndex == 1);
	std::puts("PASS two-view and sub-only manual sessions, cloned edits and undo, repeated import, positions, colour and active tabs");
	assert(!saved.fileBrowser);
	assert(QDir().mkpath("группа/дерево/lib") && QDir().mkpath("группа/пустая"));
	assert(QFile::copy("unicode.txt", "группа/дерево/lib/модуль.txt"));
	NppSession::Document workspaceOnly;
	workspaceOnly.fileBrowser = NppSession::FileBrowser{"дерево/lib/модуль.txt", {{"дерево", {"дерево", "дерево/lib"}}, {"пустая", {}}}};
	assert(NppSession::write("группа/переносимая.xml", workspaceOnly).isEmpty());
	choose("группа/переносимая.xml");
	command(IDM_FILE_LOADSESSION);
	auto *panel = window->findChild<QDockWidget *>("folderWorkspace");
	auto *tree = panel->findChild<QTreeWidget *>("workspaceTree");
	assert(panel->isVisible() && tree->topLevelItemCount() == 2 && tree->currentItem()->text(0) == "модуль.txt");
	assert(other->count() == 2 && window->windowFilePath().endsWith("/unicode.txt"));
	choose("с деревом.xml", true);
	command(IDM_FILE_SAVESESSION);
	assert(NppSession::read("с деревом.xml", saved).isEmpty() && saved.fileBrowser);
	const auto &browser = *saved.fileBrowser;
	const auto root = QFileInfo("группа/дерево").absoluteFilePath();
	assert(browser.roots.size() == 2 && browser.roots[0].name == root && browser.roots[1].name == QFileInfo("группа/пустая").absoluteFilePath());
	assert(browser.roots[0].expanded == QStringList({root, root + "/lib"}) && browser.selected == root + "/lib/модуль.txt");
	choose("без дерева.xml");
	command(IDM_FILE_SAVESESSION);
	assert(NppSession::read("без дерева.xml", saved).isEmpty() && !saved.fileBrowser);
	choose("без дерева.xml");
	command(IDM_FILE_LOADSESSION);
	assert(tree->topLevelItemCount() == 2 && tree->currentItem()->text(0) == "модуль.txt");
	std::puts("PASS optional workspace session export, portable relative roots, expansion and selection, and import without workspace");
	qApp->quit();
}
void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
