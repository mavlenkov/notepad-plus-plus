#include "menuCmdID.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDockWidget>
#include <QListWidget>
#include <QMainWindow>
#include <QTimer>
#include <cstdio>

namespace {
void require(bool ok, const char *message)
{
	if (!ok)
		qFatal("Dock layout: %s", message);
}

QAction *command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id && action->isEnabled())
			return action;
	qFatal("Missing dock test command %d", id);
}

void keepPanels(QMainWindow &window, bool document, bool clipboard)
{
	QTimer::singleShot(0, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		require(dialog, "Preferences opens");
		auto *categories = dialog->findChild<QListWidget *>();
		const auto rows = categories->findItems("Multi-Instance & Date", Qt::MatchExactly);
		require(rows.size() == 1, "original preferences category");
		categories->setCurrentItem(rows.first());
		int found = 0;
		for (auto *box : dialog->findChildren<QCheckBox *>())
			if (box->isVisible() && (box->text() == "Document List" || box->text() == "Clipboard History"))
			{
				++found;
				box->setChecked(box->text() == "Document List" ? document : clipboard);
			}
		require(found == 2, "both preference controls are accessible");
		dialog->accept();
	});
	command(window, IDM_SETTING_PREFERENCE)->trigger();
}

void verify(QMainWindow &window)
{
	const auto mode = qgetenv("PREVIEW_DOCK_STAGE");
	auto *docs = window.findChild<QDockWidget *>("documentList");
	auto *clips = window.findChild<QDockWidget *>("clipboardHistory");
	auto *showDocs = command(window, IDM_VIEW_DOCLIST);
	auto *showClips = command(window, IDM_EDIT_CLIPBOARDHISTORY_PANEL);
	require(docs && clips, "both panels are installed");
	const bool expectDocs = mode == "keep-document" || mode == "restore" || mode == "closed";
	const bool expectClips = mode == "keep-clipboard" || mode == "restore";
	require(docs->isVisible() == expectDocs && showDocs->isChecked() == expectDocs, "Document List visibility and menu check");
	require(clips->isVisible() == expectClips && showClips->isChecked() == expectClips, "Clipboard History visibility and menu check");
	if (mode == "save")
	{
		showDocs->trigger();
		showClips->trigger();
		window.addDockWidget(Qt::BottomDockWidgetArea, docs);
	}
	else
		require(window.dockWidgetArea(docs) == Qt::BottomDockWidgetArea, "docking position survives restart");
	if (mode == "isolated")
	{
		keepPanels(window, true, false);
		window.addDockWidget(Qt::LeftDockWidgetArea, docs);
		showClips->trigger();
	}
	else if (mode == "keep-document")
		keepPanels(window, false, true);
	else if (mode == "restore")
	{
		clips->close();
		require(!showClips->isChecked(), "dock close button synchronizes the menu");
	}
	require(window.close(), "normal close accepts the layout");
	std::printf("PASS dock layout %s\n", mode.constData());
	qApp->quit();
}

void schedule()
{
	QTimer::singleShot(0, [] {
		for (auto *w : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(w))
			{
				verify(*window);
				return;
			}
		qFatal("Dock test window not found");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
