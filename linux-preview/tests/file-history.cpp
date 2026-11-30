#include "menuCmdID.h"
#include "ScintillaEditBase.h"
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <cassert>
#include <cstdio>

namespace {
void verifyHistory()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	assert(window);
	auto action = [window](int id) -> QAction * {
		for (auto *item : window->findChildren<QAction *>())
			if (item->data().toInt() == id)
				return item;
		return nullptr;
	};
	auto chooseName = [](const QString &name) {
		QTimer::singleShot(0, [name] {
			auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
			assert(dialog);
			dialog->selectFile(QDir::current().absoluteFilePath(name));
			QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
	};
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	auto *restore = action(IDM_FILE_RESTORELASTCLOSEDFILE);
	assert(restore && restore->shortcut() == QKeySequence("Ctrl+Shift+T"));
	auto first = [&] { return action(IDM_FILEMENU_LASTONE + 1); };

	if (qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART"))
	{
		assert(tabs->count() == 1 && restore->isVisible());
		restore->trigger();
		assert(window->windowFilePath().endsWith("/unicode.txt"));
		assert(first()->toolTip().endsWith("/renamed.txt"));
		action(IDM_CLEAN_RECENT_FILE_LIST)->trigger();
		assert(!restore->isVisible());
		std::puts("PASS clean exit persists history in closing order and clear removes it");
		qApp->quit();
		return;
	}

	assert(tabs->count() == 2 && !restore->isVisible());
	auto *edited = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	edited->sends(SCI_APPENDTEXT, 1, "x");
	QTimer::singleShot(0, [] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		assert(dialog);
		dialog->reject();
	});
	action(IDM_FILE_CLOSE)->trigger();
	assert(tabs->currentWidget() == edited && !restore->isVisible());
	action(IDM_EDIT_UNDO)->trigger();
	chooseName("copy.txt");
	action(IDM_FILE_SAVECOPYAS)->trigger();
	assert(!restore->isVisible());
	chooseName("renamed.txt");
	action(IDM_FILE_SAVEAS)->trigger();
	assert(window->windowFilePath().endsWith("/renamed.txt"));
	assert(first()->toolTip().endsWith("/unicode.txt"));
	first()->trigger();
	assert(tabs->count() == 3 && window->windowFilePath().endsWith("/unicode.txt"));
	action(IDM_FILE_CLOSEALL)->trigger();
	assert(tabs->count() == 1 && first()->toolTip().endsWith("/second.txt"));
	action(IDM_OPEN_ALL_RECENT_FILE)->trigger();
	assert(tabs->count() == 3 && window->windowFilePath().endsWith("/second.txt") && !restore->isVisible());
	assert(tabs->tabText(0) == "unicode.txt" && tabs->tabText(1) == "renamed.txt");
	assert(window->close());
	std::puts("PASS cancel, Save a Copy, Save As, individual history entry, Close All and Open All");
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verifyHistory);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
