#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../../lexilla/include/SciLexer.h"
#include "../bookmarks.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDebug>
#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace {
using Ranges = QList<std::pair<int, int>>;

void check(bool ok, const char *reason)
{
	if (!ok)
		qFatal("Mark dialog: %s", reason);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id && item->isEnabled())
			return *item;
	qFatal("Missing enabled action %d", id);
}

template <typename T>
T &child(QWidget &parent, const char *name)
{
	if (auto *found = parent.findChild<T *>(name))
		return *found;
	qFatal("Missing widget %s", name);
}

QAbstractButton &control(QDialog &dialog, const QString &name)
{
	for (auto *button : dialog.findChildren<QAbstractButton *>())
		if (button->objectName() == name || button->text().remove('&') == name)
			return *button;
	qFatal("Missing Mark control %s", qPrintable(name));
}

void click(QDialog &dialog, const QString &name)
{
	auto &button = control(dialog, name);
	check(button.isEnabled() && button.isVisible(), "button available to the user");
	button.click();
	QCoreApplication::processEvents();
}

void set(QDialog &dialog, const QString &name, bool checked)
{
	if (control(dialog, name).isChecked() != checked)
		click(dialog, name);
}

QComboBox &field(QDialog &dialog)
{
	for (auto *combo : dialog.findChildren<QComboBox *>())
		if (combo->accessibleName() == QStringLiteral("Найти"))
			return *combo;
	qFatal("Missing query field");
}

void query(QDialog &dialog, const QString &value)
{
	field(dialog).setEditText(value);
}

void key(QWidget &widget, Qt::Key code, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
	QKeyEvent press(QEvent::KeyPress, code, mods), release(QEvent::KeyRelease, code, mods);
	QApplication::sendEvent(&widget, &press);
	QApplication::sendEvent(&widget, &release);
	QCoreApplication::processEvents();
}

void prepare(ScintillaEditBase &editor, const char *bytes)
{
	editor.sends(SCI_SETTEXT, 0, bytes);
	editor.send(SCI_EMPTYUNDOBUFFER);
	editor.send(SCI_SETSAVEPOINT);
	editor.send(SCI_SETSEL, 0, 0);
}

void expect(ScintillaEditBase &editor, const Ranges &expected, const QList<int> &bookmarks)
{
	Ranges actual;
	for (int pos = 0, size = editor.send(SCI_GETLENGTH); pos < size; ++pos)
		if (editor.send(SCI_INDICATORVALUEAT, SCE_UNIVERSAL_FOUND_STYLE, pos))
		{
			const int end = editor.send(SCI_INDICATOREND, SCE_UNIVERSAL_FOUND_STYLE, pos);
			check(end > pos, "indicator has a positive extent");
			actual.emplaceBack(pos, end);
			pos = end - 1;
		}
	QList<int> markedLines;
	for (int i = 0; i < editor.send(SCI_GETLINECOUNT); ++i)
		if (NppBookmarks::has(editor, i))
			markedLines.append(i);
	if (actual != expected || markedLines != bookmarks)
		qFatal("Unexpected marks: %s / %s, expected %s / %s", qUtf8Printable(QDebug::toString(actual)),
			qUtf8Printable(QDebug::toString(markedLines)), qUtf8Printable(QDebug::toString(expected)),
			qUtf8Printable(QDebug::toString(bookmarks)));
	check(!editor.send(SCI_GETMODIFY) && !editor.send(SCI_CANUNDO), "marking preserves text and Undo history");
}

void copy(QDialog &dialog, const QString &expected)
{
	click(dialog, "copyMarked");
	check(QApplication::clipboard()->text() == expected, "exact marked clipboard text");
}

void navigation(QMainWindow &window, ScintillaEditBase &editor)
{
	prepare(editor, "0123456789ab");
	editor.send(SCI_SETINDICATORCURRENT, SCE_UNIVERSAL_FOUND_STYLE);
	for (int start : {0, 5, 10})
		editor.send(SCI_INDICATORFILLRANGE, start, 2);
	auto &next = action(window, IDM_SEARCH_GONEXTMARKER_DEF);
	auto &prev = action(window, IDM_SEARCH_GOPREVMARKER_DEF);
	check(next.shortcut() == QKeySequence("Ctrl+0") && prev.shortcut() == QKeySequence("Ctrl+Shift+0"),
		"upstream default mark navigation shortcuts");
	// Expected start offsets measured on Windows for a document marked at both boundaries.
	struct Case { int caret, nextStart, prevStart; };
	const Case cases[] = {{0, 5, 5}, {2, 5, 0}, {3, 5, 0}, {5, 10, 0},
		{7, 10, 5}, {9, 10, 5}, {10, 5, 5}, {12, 5, 5}};
	for (const auto &entry : cases)
	{
		editor.send(SCI_GOTOPOS, entry.caret);
		next.trigger();
		check(editor.send(SCI_GETANCHOR) == entry.nextStart && editor.send(SCI_GETCURRENTPOS) == entry.nextStart + 2,
			"next mark selects forward");
		editor.send(SCI_GOTOPOS, entry.caret);
		prev.trigger();
		check(editor.send(SCI_GETANCHOR) == entry.prevStart + 2 && editor.send(SCI_GETCURRENTPOS) == entry.prevStart,
			"previous mark selects backward");
	}
	editor.send(SCI_INDICATORCLEARRANGE, 0, 12);
	prepare(editor, "");
	const auto bytes = QByteArrayLiteral("я\0к");
	editor.sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
	editor.send(SCI_INDICATORFILLRANGE, 0, bytes.size());
	action(window, IDM_SEARCH_MARKEDTOCLIP).trigger();
	check(QApplication::clipboard()->text() == QString::fromUtf8(bytes), "copy mark keeps embedded NUL and following Unicode");
	editor.send(SCI_INDICATORCLEARRANGE, 0, bytes.size());
}

void selectionScope(QMainWindow &window, ScintillaEditBase &editor)
{
	const QByteArray body = QByteArray("я").repeated(1025) + "\nend";
	prepare(editor, body.constData());
	const auto verifyScope = [&](int command, bool enabled, bool checked) {
		window.activateWindow();
		editor.setFocus();
		action(window, command).trigger();
		QCoreApplication::processEvents();
		auto &dialog = child<QDialog>(window, "findDialog");
		auto &box = control(dialog, "inSelection");
		check(box.isEnabled() == enabled && box.isChecked() == checked, "selection scope on opening");
		key(*field(dialog).lineEdit(), Qt::Key_Escape);
	};
	for (int id : {IDM_SEARCH_FIND, IDM_SEARCH_REPLACE, IDM_SEARCH_MARK})
	{
		editor.send(SCI_SETSEL, 2, 2);
		verifyScope(id, false, false);
	}
	const int unit = QByteArray("я").size();
	editor.send(SCI_SETSEL, 0, unit * 1023);
	verifyScope(IDM_SEARCH_MARK, true, false);
	editor.send(SCI_SETSEL, 0, unit * 1024);
	verifyScope(IDM_SEARCH_MARK, true, true);
	editor.send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE);
	editor.send(SCI_SETRECTANGULARSELECTIONANCHOR, 0);
	editor.send(SCI_SETRECTANGULARSELECTIONCARET, 4);
	verifyScope(IDM_SEARCH_MARK, false, false);
	editor.send(SCI_CHANGESELECTIONMODE, SC_SEL_STREAM);
	editor.send(SCI_SETSEL, 0, 2);
	editor.send(SCI_ADDSELECTION, 6, 4);
	verifyScope(IDM_SEARCH_MARK, false, false);
	editor.send(SCI_CLEARSELECTIONS);
}

bool statusContains(QDialog &dialog, const QString &expected)
{
	for (auto *label : dialog.findChildren<QLabel *>())
		if (label->isVisible() && label->text().contains(expected))
			return true;
	return false;
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *w : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(w); main && main->isVisible())
			window = main;
	if (!window)
	{
		QTimer::singleShot(10, verify);
		return;
	}
	auto &tabs = child<QTabWidget>(*window, "mainDocumentTabs");
	check(tabs.count() == 2, "two seeded files");
	tabs.setCurrentIndex(0);
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.widget(0));
	auto &other = *static_cast<ScintillaEditBase *>(tabs.widget(1));
	navigation(*window, editor);
	selectionScope(*window, editor);
	prepare(editor, "aaXaa\nbb\naaXaa\nbb\n");
	prepare(other, "Кот КОТ Котик\n");
	window->activateWindow();
	editor.setFocus();
	QCoreApplication::processEvents();
	auto &menu = action(*window, IDM_SEARCH_MARK);
	check(menu.shortcut() == QKeySequence("Ctrl+M"), "official Mark shortcut");
	menu.trigger();
	QCoreApplication::processEvents();
	auto &dialog = child<QDialog>(*window, "findDialog");
	check(dialog.isVisible() && !dialog.isModal() && dialog.windowTitle() == "Пометки", "modeless Mark tab opens");
	auto *tab = dialog.findChild<QTabBar *>();
	check(tab && tab->currentIndex() == 4 && tab->isTabEnabled(4), "resource Mark tab is active");
	auto &input = *field(dialog).lineEdit();
	check(!control(dialog, "inSelection").isEnabled(), "a word under a lone caret does not enable In selection");
	dialog.activateWindow();
	input.setFocus();
	QCoreApplication::processEvents();
	key(input, Qt::Key_Tab, Qt::ControlModifier);
	check(dialog.windowTitle() == "Найти" && tabs.currentIndex() == 0, "Ctrl+Tab cycles the dialog");
	key(input, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
	check(dialog.windowTitle() == "Пометки", "reverse dialog tab order");
	key(input, Qt::Key_Escape);
	check(!dialog.isVisible(), "Escape returns to the editor");
	editor.setFocus();
	editor.send(SCI_SETSEL, 11, 3);
	key(editor, Qt::Key_M, Qt::ControlModifier);
	check(dialog.isVisible() && dialog.windowTitle() == "Пометки", "Ctrl+M reopens Mark from the editor");
	click(dialog, "Обычный");
	set(dialog, "Только целые слова", false);
	set(dialog, "Учитывать регистр", true);
	set(dialog, "Зациклить поиск", false);
	set(dialog, "bookmarkLine", true);
	set(dialog, "purgeMarks", true);
	set(dialog, "inSelection", false);
	set(dialog, "Обратное направление поиска", false);
	query(dialog, "aa");
	key(input, Qt::Key_Return);
	expect(editor, {{3, 5}, {9, 11}, {12, 14}}, {0, 2});
	editor.send(SCI_SETSEL, 6, 6);
	click(dialog, "markAll");
	expect(editor, {{9, 11}, {12, 14}}, {2});
	editor.send(SCI_SETSEL, 3, 11);
	set(dialog, "Обратное направление поиска", true);
	click(dialog, "markAll");
	expect(editor, {{0, 2}, {3, 5}, {9, 11}}, {0, 2});
	set(dialog, "Зациклить поиск", true);
	set(dialog, "Обратное направление поиска", false);
	click(dialog, "markAll");
	expect(editor, {{0, 2}, {3, 5}, {9, 11}, {12, 14}}, {0, 2});
	copy(dialog, "aa\r\naa\r\naa\r\naa\r\n");
	set(dialog, "purgeMarks", false);
	query(dialog, "X");
	click(dialog, "markAll");
	expect(editor, {{0, 5}, {9, 14}}, {0, 2});
	copy(dialog, "aaXaa\r\naaXaa\r\n");

	key(input, Qt::Key_Escape);
	editor.send(SCI_SETSEL, 2, 11);
	menu.trigger();
	QCoreApplication::processEvents();
	set(dialog, "inSelection", true);
	click(dialog, "clearMarks");
	expect(editor, {{0, 2}, {11, 14}}, {});
	query(dialog, "aa");
	click(dialog, "markAll");
	expect(editor, {{0, 2}, {3, 5}, {9, 14}}, {0, 2});
	click(dialog, "clearMarks");
	expect(editor, {{0, 2}, {11, 14}}, {});
	set(dialog, "inSelection", false);
	set(dialog, "purgeMarks", true);
	click(dialog, QStringLiteral("Расширенный (\\n, \\r, \\t, \\0, \\x...)"));
	query(dialog, QStringLiteral("aa\\nbb"));
	click(dialog, "markAll");
	expect(editor, {{3, 8}, {12, 17}}, {0, 1, 2, 3});
	copy(dialog, "aa\nbb\r\n----\r\naa\nbb\r\n");
	key(input, Qt::Key_Escape);
	editor.send(SCI_SETSEL, 3, 8);
	menu.trigger();
	QCoreApplication::processEvents();
	set(dialog, "inSelection", true);
	click(dialog, "clearMarks");
	expect(editor, {{12, 17}}, {2, 3});
	copy(dialog, "aa\nbb");
	set(dialog, "inSelection", false);
	click(dialog, "Регуляр. выражен.");
	query(dialog, "^");
	click(dialog, "markAll");
	expect(editor, {}, {0, 1, 2, 3, 4});
	check(statusContains(dialog, "Пометки: 5 совпадений"), "zero-width matches counted without coloured bytes");
	copy(dialog, "aa\nbb");
	set(dialog, "bookmarkLine", false);
	click(dialog, "clearMarks");
	expect(editor, {}, {0, 1, 2, 3, 4});
	set(dialog, "bookmarkLine", true);
	query(dialog, "(?<=X)aa");
	click(dialog, "markAll");
	expect(editor, {{3, 5}, {12, 14}}, {0, 2});
	query(dialog, "(");
	click(dialog, "markAll");
	expect(editor, {}, {});
	query(dialog, "(?<=X)aa");
	click(dialog, "markAll");

	tabs.setCurrentIndex(1);
	expect(other, {}, {});
	click(dialog, "Обычный");
	set(dialog, "Только целые слова", true);
	set(dialog, "Учитывать регистр", false);
	query(dialog, "кот");
	click(dialog, "markAll");
	expect(other, {{0, 6}, {7, 13}}, {0});
	expect(editor, {{3, 5}, {12, 14}}, {0, 2});
	copy(dialog, QStringLiteral("Кот\r\nКОТ\r\n"));
	action(*window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW).trigger();
	auto &sub = child<QTabWidget>(*window, "subDocumentTabs");
	auto &clone = *static_cast<ScintillaEditBase *>(sub.currentWidget());
	expect(clone, {{0, 6}, {7, 13}}, {0});
	click(dialog, "clearMarks");
	expect(clone, {}, {});
	expect(other, {}, {});
	expect(editor, {{3, 5}, {12, 14}}, {0, 2});
	clone.send(SCI_SETSEL, 6, 6);
	dialog.activateWindow();
	input.setFocus();
	QCoreApplication::processEvents();
	key(input, Qt::Key_F3);
	key(input, Qt::Key_F3, Qt::ShiftModifier);
	check(clone.send(SCI_GETANCHOR) == 6 && clone.send(SCI_GETCURRENTPOS) == 6, "F3 stays in the Mark dialog");
	key(input, Qt::Key_Escape);
	clone.setFocus();
	key(clone, Qt::Key_F3);
	check(clone.send(SCI_GETSELECTIONSTART) == 7 && clone.send(SCI_GETSELECTIONEND) == 13,
		"editor F3 repeats the last executed Mark query");
	std::puts("PASS Mark shortcuts, ranges, regexp, clipboard, bookmarks, tabs and clones");
	qApp->quit();
}

void start() { QTimer::singleShot(20, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(start)
