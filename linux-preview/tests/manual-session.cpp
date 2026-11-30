#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../session-file.h"
#include <QAction>
#include <QApplication>
#include <QFileDialog>
#include <QMainWindow>
#include <QTabWidget>
#include <QTimer>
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
	auto *tabs = window->findChild<QTabWidget *>();
	assert(tabs->count() == 2);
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
	auto choose = [](const QString &name) {
		QTimer::singleShot(0, [name] {
			auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
			assert(dialog);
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
	saved.activeView = 1;
	assert(NppSession::write("группа/группа.xml", saved).isEmpty());
	page->sends(SCI_APPENDTEXT, 3, "new");
	command(IDM_FILE_NEW);
	choose("группа/группа.xml");
	command(IDM_FILE_LOADSESSION);
	assert(tabs->count() == 4 && window->windowFilePath().endsWith("/группа/третий.txt"));
	assert(page->send(SCI_GETMODIFY) && page->send(SCI_GETLENGTH) == 11);
	assert(page->send(SCI_GETANCHOR) == 6 && page->send(SCI_GETCURRENTPOS) == 0);
	assert(page->send(SCI_MARKERGET, 0) != 0);
	page->send(SCI_UNDO);
	assert(!page->send(SCI_GETMODIFY));
	std::puts("PASS manual session commands, extensionless Unicode name, relative second view, selection, bookmarks and live unsaved content");
	qApp->quit();
}
void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
