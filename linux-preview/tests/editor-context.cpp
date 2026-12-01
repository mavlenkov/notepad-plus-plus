#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace
{
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Editor context menu: %s", message);
}

QAction *action(QObject &owner, int id)
{
	for (auto *item : owner.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return item;
	qFatal("Editor context menu: command %d missing", id);
}

void key(QWidget &widget, int code, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
	QKeyEvent press(QEvent::KeyPress, code, mods);
	QKeyEvent release(QEvent::KeyRelease, code, mods);
	QApplication::sendEvent(&widget, &press);
	QApplication::sendEvent(&widget, &release);
}

QMenu &popup()
{
	auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
	check(menu && menu->isVisible() && menu->objectName() == "editorContextMenu", "text menu is visible");
	return *menu;
}

QMenu &at(ScintillaEditBase &editor, int pos)
{
	const qreal scale = editor.send(SCI_GETSCALETECHNIQUE) == SCALE_TECHNIQUE_PIXEL_ALIGNED ? editor.devicePixelRatioF() : 1;
	const QPoint pixel(editor.send(SCI_POINTXFROMPOSITION, 0, pos),
		editor.send(SCI_POINTYFROMPOSITION, 0, pos) + editor.send(SCI_TEXTHEIGHT, 0) / 2);
	const QPoint local = pixel / scale;
	QContextMenuEvent click(QContextMenuEvent::Mouse, local, editor.viewport()->mapToGlobal(local));
	QApplication::sendEvent(editor.viewport(), &click);
	return popup();
}

QMenu &keyboard(ScintillaEditBase &editor, bool shiftF10 = false)
{
	key(editor, shiftF10 ? Qt::Key_F10 : Qt::Key_Menu, shiftF10 ? Qt::ShiftModifier : Qt::NoModifier);
	return popup();
}

void choose(QMenu &menu, int id)
{
	auto *item = action(menu, id);
	check(item->isEnabled(), "chosen command is enabled");
	menu.setActiveAction(item);
	key(menu, Qt::Key_Return);
	check(!QApplication::activePopupWidget(), "Enter dismissed the menu");
}

QByteArray bytes(ScintillaEditBase &editor)
{
	QByteArray text(editor.send(SCI_GETLENGTH) + 1, Qt::Uninitialized);
	editor.sends(SCI_GETTEXT, text.size(), text.data());
	text.chop(1);
	return text;
}

void verify(QMainWindow &window)
{
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	auto *main = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	check(main && main->count() == 2 && sub, "two startup documents");
	auto *copy = action(window, IDM_EDIT_COPY);
	const auto shortcuts = copy->shortcuts();
	action(window, IDM_VIEW_GOTO_ANOTHER_VIEW)->trigger();
	QApplication::processEvents();
	check(sub->isVisible() && main->count() == 1 && sub->count() == 1, "two visible views");
	auto &left = *static_cast<ScintillaEditBase *>(main->currentWidget());
	auto &right = *static_cast<ScintillaEditBase *>(sub->currentWidget());
	left.sends(SCI_SETTEXT, 0, "alpha beta");
	left.send(SCI_EMPTYUNDOBUFFER);
	right.sends(SCI_SETTEXT, 0, "other pane");
	right.send(SCI_SETSEL, 0, 5);
	right.setFocus();
	QApplication::clipboard()->clear();

	auto &initial = at(left, 6);
	const QStringList expected = ru ?
		QStringList{"Отмена", "Повтор", {}, "Вырезать", "Копировать", "Вставить", "Удалить", {}, "Выделить Всё"} :
		QStringList{"&Undo", "&Redo", {}, "Cu&t", "&Copy", "&Paste", "&Delete", {}, "&Select All"};
	QStringList labels;
	for (auto *item : initial.actions())
	{
		check(item->isSeparator() == item->text().isEmpty(), "two menu separators");
		check(item->shortcuts().isEmpty(), "context actions do not register duplicate shortcuts");
		labels.append(item->text());
	}
	check(labels == expected, "seven translated commands in native order");
	check(!action(initial, IDM_EDIT_UNDO)->isEnabled() && !action(initial, IDM_EDIT_REDO)->isEnabled()
		&& !action(initial, IDM_EDIT_CUT)->isEnabled() && !action(initial, IDM_EDIT_COPY)->isEnabled()
		&& !action(initial, IDM_EDIT_DELETE)->isEnabled() && action(initial, IDM_EDIT_SELECTALL)->isEnabled(),
		"clean document, empty selection");
	check(action(initial, IDM_EDIT_PASTE)->isEnabled() == bool(left.send(SCI_CANPASTE)), "paste follows Scintilla clipboard formats");
	check(left.send(SCI_GETCURRENTPOS) == 6 && window.windowFilePath().endsWith("second.txt"),
		"mouse selects the target pane and places its caret at the click");
	key(initial, Qt::Key_Escape);

	left.send(SCI_SETSEL, 5, 0);
	auto &selected = at(left, 2);
	check(left.send(SCI_GETANCHOR) == 5 && left.send(SCI_GETCURRENTPOS) == 0, "right-click inside preserves the backwards selection");
	choose(selected, IDM_EDIT_COPY);
	check(QApplication::clipboard()->text() == "alpha", "copy works on the clicked document");
	choose(keyboard(left, true), IDM_EDIT_CUT);
	check(bytes(left) == " beta" && bytes(right) == "other pane", "Shift+F10 preserves selection and Cut targets only its view");
	auto &edited = keyboard(left);
	check(action(edited, IDM_EDIT_PASTE)->isEnabled() && action(edited, IDM_EDIT_UNDO)->isEnabled(), "clipboard and undo are available");
	choose(edited, IDM_EDIT_UNDO);
	check(bytes(left) == "alpha beta", "Undo restores the selection's text");
	choose(keyboard(left), IDM_EDIT_REDO);
	choose(keyboard(left), IDM_EDIT_PASTE);
	check(bytes(left) == "alpha beta", "Redo and Paste target the same view");

	left.send(SCI_SETSEL, 0, 5);
	auto &outside = at(left, 8);
	check(left.send(SCI_GETSELECTIONEMPTY) && left.send(SCI_GETCURRENTPOS) == 8, "right-click outside collapses the selection");
	choose(outside, IDM_EDIT_SELECTALL);
	left.send(SCI_SETREADONLY, true);
	auto &locked = keyboard(left);
	for (int id : {IDM_EDIT_UNDO, IDM_EDIT_REDO, IDM_EDIT_CUT, IDM_EDIT_PASTE, IDM_EDIT_DELETE})
		check(!action(locked, id)->isEnabled(), "read-only commands are disabled");
	check(action(locked, IDM_EDIT_COPY)->isEnabled() && action(locked, IDM_EDIT_SELECTALL)->isEnabled(), "read-only text remains copyable");
	key(locked, Qt::Key_Escape);
	left.send(SCI_SETREADONLY, false);
	choose(keyboard(left), IDM_EDIT_DELETE);
	check(bytes(left).isEmpty() && bytes(right) == "other pane" && right.send(SCI_GETSELECTIONEND) == 5, "Delete preserves the other view and its selection");
	check(!shortcuts.isEmpty() && copy->shortcuts() == shortcuts, "Edit menu shortcuts survive the popup");
	left.send(SCI_SETSAVEPOINT);
	right.send(SCI_SETSAVEPOINT);
	std::printf("PASS %s editor context menu, seven commands, mouse and keyboard, clipboard, selection, read-only and split views\n", ru ? "russian" : "english");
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
		qFatal("Editor context menu: main window missing");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
