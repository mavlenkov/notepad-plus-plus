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

void keepPanels(QMainWindow &window, bool document, bool clipboard, bool characters)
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
			if (box->isVisible() && (box->text() == "Document List" || box->text() == "Clipboard History" || box->text() == "Character Panel"))
			{
				++found;
				box->setChecked(box->text() == "Document List" ? document : box->text() == "Clipboard History" ? clipboard : characters);
			}
		require(found == 3, "all three preference controls are accessible");
		dialog->accept();
	});
	command(window, IDM_SETTING_PREFERENCE)->trigger();
}

void verify(QMainWindow &window)
{
	// The layout is window chrome saved at the normal close of an ORDINARY
	// window: a -nosession instance never overwrites it (the original copies
	// the existing DockingManager node verbatim), so only ordinary stages of
	// this chain publish positions — temporary stages verify what survives.
	const auto mode = qgetenv("PREVIEW_DOCK_STAGE");
	auto *docs = window.findChild<QDockWidget *>("documentList");
	auto *clips = window.findChild<QDockWidget *>("clipboardHistory");
	auto *chars = window.findChild<QDockWidget *>("characterPanel");
	auto *showDocs = command(window, IDM_VIEW_DOCLIST);
	auto *showClips = command(window, IDM_EDIT_CLIPBOARDHISTORY_PANEL);
	auto *showChars = command(window, IDM_EDIT_CHAR_PANEL);
	require(docs && clips && chars, "all three panels are installed");
	auto expect = [&](bool docVisible, bool clipVisible, bool charVisible, const char *stage) {
		require(docs->isVisible() == docVisible && showDocs->isChecked() == docVisible, stage);
		require(clips->isVisible() == clipVisible && showClips->isChecked() == clipVisible, stage);
		require(chars->isVisible() == charVisible && showChars->isChecked() == charVisible, stage);
	};
	if (mode == "save")
	{
		expect(false, false, false, "fresh profile hides all panels");
		keepPanels(window, true, false, true);
		showDocs->trigger();
		showClips->trigger();
		showChars->trigger();
		window.addDockWidget(Qt::BottomDockWidgetArea, docs);
	}
	else if (mode == "isolated")
	{
		// The ordinary save published both panels visible with the document
		// list docked at the bottom. This temporary window keeps only the
		// document list: it stays visible at its docked position while the
		// unkept clipboard history is hidden despite the stored layout.
		expect(true, false, true, "-nosession keeps only the kept panels");
		require(window.dockWidgetArea(docs) == Qt::BottomDockWidgetArea, "docking position restored in a temporary window");
		keepPanels(window, false, true, false);
	}
	else if (mode == "keep-document")
	{
		// The swapped preferences now keep only the clipboard history.
		expect(false, true, false, "swapped keep hides the document list and character panel, keeps the clipboard history");
	}
	else if (mode == "keep-clipboard")
	{
		// The first ordinary window after the temporary ones: nothing they
		// showed or hid ever reached the stored layout, so everything the
		// ordinary save wrote — both panels, the bottom position — is intact.
		expect(true, true, true, "ordinary layout intact through every temporary window");
		require(window.dockWidgetArea(docs) == Qt::BottomDockWidgetArea, "position intact through temporary windows");
		clips->close();
		require(!showClips->isChecked(), "dock close button synchronizes the menu");
		window.addDockWidget(Qt::LeftDockWidgetArea, docs);
	}
	else if (mode == "restore")
	{
		expect(true, false, true, "close-button state persists across restart");
		require(window.dockWidgetArea(docs) == Qt::LeftDockWidgetArea, "repositioned dock persists across restart");
	}
	else if (mode == "closed")
	{
		expect(true, false, true, "final restart keeps the same layout");
		require(window.dockWidgetArea(docs) == Qt::LeftDockWidgetArea, "final position unchanged");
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
