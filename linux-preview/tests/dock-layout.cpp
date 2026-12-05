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
	// The layout is window chrome and is saved at every normal close, even for
	// -nosession instances (upstream keeps it in config.xml, outside sessions).
	// Every stage therefore both reads what the previous one published and
	// leaves an explicit, self-consistent state for the next one.
	const auto mode = qgetenv("PREVIEW_DOCK_STAGE");
	auto *docs = window.findChild<QDockWidget *>("documentList");
	auto *clips = window.findChild<QDockWidget *>("clipboardHistory");
	auto *showDocs = command(window, IDM_VIEW_DOCLIST);
	auto *showClips = command(window, IDM_EDIT_CLIPBOARDHISTORY_PANEL);
	require(docs && clips, "both panels are installed");
	auto expect = [&](bool docVisible, bool clipVisible, const char *stage) {
		require(docs->isVisible() == docVisible && showDocs->isChecked() == docVisible, stage);
		require(clips->isVisible() == clipVisible && showClips->isChecked() == clipVisible, stage);
	};
	if (mode == "save")
	{
		expect(false, false, "fresh profile hides both panels");
		showDocs->trigger();
		showClips->trigger();
		window.addDockWidget(Qt::BottomDockWidgetArea, docs);
	}
	else if (mode == "isolated")
	{
		// -nosession still restores the saved layout, but the preferences hide
		// panels that are not kept yet (fresh profile keeps nothing).
		expect(false, false, "-nosession startup hides unkept panels");
		keepPanels(window, true, false);
		window.addDockWidget(Qt::LeftDockWidgetArea, docs);
		showDocs->trigger();
		require(docs->isVisible(), "kept panel shown again in isolated stage");
	}
	else if (mode == "keep-document")
	{
		// The isolated stage published docs visible on the left, clips hidden.
		expect(true, false, "-nosession restores the kept document list");
		require(window.dockWidgetArea(docs) == Qt::LeftDockWidgetArea, "docking position survives -nosession restart");
		keepPanels(window, false, true);
		showClips->trigger();
		require(clips->isVisible(), "clipboard history shown before close");
	}
	else if (mode == "keep-clipboard")
	{
		// Both panels were visible at close, but the swapped preferences keep
		// only the clipboard history: the document list is hidden at startup.
		expect(false, true, "unkept panel hidden, kept panel restored");
		showDocs->trigger();
		require(docs->isVisible(), "document list reshown for the session stages");
	}
	else if (mode == "restore")
	{
		expect(true, true, "session restart restores both panels");
		require(window.dockWidgetArea(docs) == Qt::LeftDockWidgetArea, "docking position survives into the session mode");
		clips->close();
		require(!showClips->isChecked(), "dock close button synchronizes the menu");
	}
	else if (mode == "closed")
	{
		expect(true, false, "close-button state persists across restart");
	}
	else
		qFatal("Dock layout: unknown stage");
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
