#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QClipboard>
#include <QDockWidget>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace {
void check(bool ok, const char *description)
{
	if (!ok)
		qFatal("Clipboard history: %s", description);
}

QAction *command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id && qobject_cast<QMenu *>(action->parent()))
			return action;
	qFatal("Missing command %d", id);
}

QByteArray contents(ScintillaEditBase &editor)
{
	const auto length = editor.send(SCI_GETLENGTH);
	QByteArray data(length + 1, Qt::Uninitialized);
	editor.send(SCI_GETTEXT, data.size(), reinterpret_cast<sptr_t>(data.data()));
	data.chop(1);
	return data;
}

void doubleClick(QListWidget &list, int index)
{
	list.scrollToItem(list.item(index));
	QApplication::processEvents();
	auto *view = list.viewport();
	const auto pos = list.visualItemRect(list.item(index)).center();
	for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease})
	{
		QMouseEvent click(type, pos, view->mapToGlobal(pos), Qt::LeftButton,
			type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(view, &click);
	}
	QApplication::processEvents();
}

void verify(QMainWindow &window)
{
	auto *clipboard = QApplication::clipboard();
	auto *dock = window.findChild<QDockWidget *>("clipboardHistory");
	auto *list = window.findChild<QListWidget *>("clipboardEntries");
	auto *toggle = command(window, IDM_EDIT_CLIPBOARDHISTORY_PANEL);
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	check(dock && list && !dock->isVisible() && toggle->isEnabled() && !toggle->isChecked(), "initially closed");
	check(dock->windowTitle() == (ru ? "История Буфера" : "Clipboard History"), "localized panel caption");
	check(toggle->text() == (ru ? "&Панель истории Буфера" : "Clipboard &History") && toggle->shortcut().isEmpty(), "localized Edit command");
	const auto menu = qobject_cast<QMenu *>(toggle->parent())->actions();
	check(menu.indexOf(toggle) == menu.indexOf(command(window, IDM_EDIT_CHAR_PANEL)) + 1, "directly after the Character Panel");
	check(window.dockWidgetArea(dock) == Qt::RightDockWidgetArea, "default docking area");

	command(window, IDM_FILE_NEW)->trigger();
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *editor = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	editor->sends(SCI_SETTEXT, 0, "base");
	clipboard->setText("untracked");
	clipboard->setText("latest");
	check(list->count() == 0, "no tracking before first show");
	toggle->trigger();
	QApplication::processEvents();
	check(dock->isVisible() && list->hasFocus() && toggle->isChecked(), "open and focus the list");
	auto value = [list](int row) { return list->item(row)->data(Qt::UserRole).toString(); };
	check(list->count() == 1 && value(0) == "latest", "first show reads the current clipboard only");
	editor->send(SCI_SETSEL, 1, 3);
	command(window, IDM_EDIT_COPY)->trigger();
	check(list->count() == 2 && value(0) == "as", "editor Copy is tracked");
	clipboard->setText("latest");
	clipboard->setText("latest");
	check(list->count() == 2 && value(0) == "latest" && value(1) == "as", "duplicates move to the top once");
	auto *binary = new QMimeData;
	binary->setData("application/octet-stream", "bytes");
	clipboard->setMimeData(binary);
	if (clipboard->supportsSelection())
		clipboard->setText("primary", QClipboard::Selection);
	check(list->count() == 2, "non-text data and the X11 primary selection are ignored");
	clipboard->clear();
	clipboard->setText(QStringLiteral(""));
	check(list->count() == 2 && value(0) == "latest", "cleared clipboard and empty text add no entries");

	dock->close();
	check(!toggle->isChecked(), "closing the dock updates its menu check");
	const QString sample = QStringLiteral("Ж\r\nA\0🌍B");
	clipboard->setText(sample);
	check(list->count() == 3 && value(0) == sample, "hidden panel tracks Unicode, CRLF and NUL");
	toggle->trigger();
	for (const auto &suffix : {QStringLiteral("first"), QStringLiteral("second")})
		clipboard->setText(QString(255, u'x') + QStringLiteral("🌍") + suffix);
	check(list->count() == 5 && list->item(0)->text() == QString(255, u'x') + "..."
		&& list->item(0)->text() == list->item(1)->text(), "distinct entries retain a surrogate-safe short label");
	const auto newest = clipboard->text();
	doubleClick(*list, 2);
	const auto result = "b" + sample.toUtf8() + "e";
	check(contents(*editor) == result && editor->hasFocus(), "double-click replaces the selection with all original bytes");
	check(clipboard->text() == newest && value(0) == newest, "history paste leaves the clipboard and ordering intact");

	command(window, IDM_VIEW_GOTO_ANOTHER_VIEW)->trigger();
	command(window, IDM_FILE_NEW)->trigger();
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	auto *other = static_cast<ScintillaEditBase *>(sub->currentWidget());
	check(other && other != editor, "second pane is active");
	doubleClick(*list, 1);
	check(contents(*other) == value(1).toUtf8() && contents(*editor) == result, "second pane receives the complete long entry");
	command(window, IDM_EDIT_UNDO)->trigger();
	check(contents(*other).isEmpty(), "undo removes the insertion");
	command(window, IDM_EDIT_TOGGLEREADONLY)->trigger();
	doubleClick(*list, 0);
	check(contents(*other).isEmpty() && other->hasFocus(), "read-only editor stays intact");
	toggle->trigger();
	check(!dock->isVisible() && !toggle->isChecked(), "Edit command closes the panel");
	editor->send(SCI_SETSAVEPOINT);
	std::printf("PASS %s clipboard history, duplicate copies, external text, full paste into either pane and read-only\n", ru ? "Russian" : "English");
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
		qFatal("Clipboard history: missing main window");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
