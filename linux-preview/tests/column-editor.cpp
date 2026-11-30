#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace {
constexpr int block = IDM_EDIT_BEGINENDSELECT_COLUMNMODE;
constexpr int stream = IDM_EDIT_BEGINENDSELECT;

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Column editor: %s", message);
}

template <typename T> T &child(QWidget &parent, const char *name)
{
	auto *widget = parent.findChild<T *>(name);
	if (!widget)
		qFatal("Missing %s", name);
	return *widget;
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Missing command %d", id);
}

void trigger(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	check(item.isEnabled(), "requested menu command enabled");
	item.trigger();
	QCoreApplication::processEvents();
}

void key(QWidget &widget, Qt::Key code, Qt::KeyboardModifiers modifiers = Qt::NoModifier, const QString &input = {})
{
	QKeyEvent press(QEvent::KeyPress, code, modifiers, input), release(QEvent::KeyRelease, code, modifiers, input);
	QApplication::sendEvent(&widget, &press);
	QApplication::sendEvent(&widget, &release);
	QCoreApplication::processEvents();
}

QByteArray text(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

void expect(ScintillaEditBase &editor, const QByteArray &bytes)
{
	const auto current = text(editor);
	if (current != bytes)
		qFatal("Wrong bytes: %s, expected %s", current.toHex(' ').constData(), bytes.toHex(' ').constData());
}

void reset(ScintillaEditBase &editor, const QByteArray &bytes)
{
	editor.send(SCI_CHANGESELECTIONMODE, SC_SEL_STREAM);
	editor.send(SCI_CLEARALL);
	editor.sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
	editor.send(SCI_SETSEL, 0, 0);
	editor.send(SCI_EMPTYUNDOBUFFER);
	editor.send(SCI_SETSAVEPOINT);
}

void undo(QMainWindow &window, ScintillaEditBase &editor, const QByteArray &bytes)
{
	trigger(window, IDM_EDIT_UNDO);
	expect(editor, bytes);
	check(!editor.send(SCI_CANUNDO) && !editor.send(SCI_GETMODIFY), "one Undo restored the save point");
}

QDialog &open(QMainWindow &window)
{
	trigger(window, IDM_EDIT_COLUMNMODE);
	auto &dialog = child<QDialog>(window, "columnEditor");
	check(dialog.isVisible() && !dialog.isModal() && dialog.windowTitle() == "Генератор Столбца", "modeless localized dialog");
	return dialog;
}

void submit(QDialog &dialog)
{
	auto &ok = child<QPushButton>(dialog, "columnOk");
	check(ok.isEnabled(), "OK accepts input");
	ok.click();
	QCoreApplication::processEvents();
	check(!dialog.isVisible(), "successful insertion closes the dialog");
}

void numbers(QDialog &dialog, const char *radix, QString first, QString step, QString repeat, int leading, bool upper = false)
{
	child<QRadioButton>(dialog, "columnNumberMode").click();
	child<QRadioButton>(dialog, radix).click();
	if (child<QComboBox>(dialog, "columnHexCase").isEnabled())
		child<QComboBox>(dialog, "columnHexCase").setCurrentIndex(upper ? 1 : 0);
	child<QLineEdit>(dialog, "columnInitial").setText(first);
	child<QLineEdit>(dialog, "columnIncrement").setText(step);
	child<QLineEdit>(dialog, "columnRepeat").setText(repeat);
	child<QComboBox>(dialog, "columnLeading").setCurrentIndex(leading);
}

void setText(QDialog &dialog, const QString &value)
{
	child<QRadioButton>(dialog, "columnTextMode").click();
	child<QLineEdit>(dialog, "columnText").setText(value);
}

void selectBlock(QMainWindow &window, ScintillaEditBase &editor)
{
	check(action(window, block).shortcut() == QKeySequence("Alt+Shift+B") &&
		action(window, stream).shortcut() == QKeySequence("Ctrl+Shift+B") &&
		action(window, IDM_EDIT_COLUMNMODE).shortcut() == QKeySequence("Alt+C"), "upstream shortcut bindings");
	check(editor.send(SCI_GETMULTIPLESELECTION) && editor.send(SCI_GETADDITIONALSELECTIONTYPING) &&
		editor.send(SCI_GETMULTIPASTE) == SC_MULTIPASTE_EACH && editor.send(SCI_GETVIRTUALSPACEOPTIONS) == SCVS_RECTANGULARSELECTION,
		"multiple carets and rectangular virtual space enabled on the real editor");
	reset(editor, "abcd\n1234\nabcd");
	editor.send(SCI_GOTOPOS, 2);
	trigger(window, stream);
	check(action(window, stream).isChecked() && !action(window, block).isEnabled(), "only pending selection can finish");
	editor.sends(SCI_INSERTTEXT, 0, "XY");
	editor.send(SCI_GOTOPOS, 13);
	trigger(window, stream);
	check(editor.send(SCI_GETANCHOR) == 4 && editor.send(SCI_GETCURRENTPOS) == 13, "pending marker follows text inserted before it");
	check(action(window, block).isEnabled() && !action(window, stream).isChecked(), "ending selection re-enables both commands");
	reset(editor, "abcd\n1234\nabcd");
	editor.send(SCI_GOTOPOS, 12);
	trigger(window, block);
	editor.send(SCI_GOTOPOS, 1);
	trigger(window, block);
	check(editor.send(SCI_SELECTIONISRECTANGLE) && editor.send(SCI_GETSELECTIONS) == 3 &&
		editor.send(SCI_GETRECTANGULARSELECTIONANCHOR) == 12 && editor.send(SCI_GETRECTANGULARSELECTIONCARET) == 1,
		"bottom-up right-to-left rectangle from two menu invocations");
	auto &dialog = open(window);
	setText(dialog, "Ж");
	submit(dialog);
	expect(editor, "aЖcd\n1Ж34\naЖcd");
	check(editor.send(SCI_GETSELECTIONMODE) == SC_SEL_RECTANGLE && editor.send(SCI_GETSELECTIONS) == 3 &&
		editor.send(SCI_GETSELECTIONEMPTY), "backward rectangle leaves one caret per line");
	undo(window, editor, "abcd\n1234\nabcd");

	reset(editor, "abc\nabc\nabc");
	editor.send(SCI_GOTOPOS, 1);
	key(editor, Qt::Key_Down, Qt::AltModifier | Qt::ShiftModifier);
	key(editor, Qt::Key_Right, Qt::AltModifier | Qt::ShiftModifier);
	check(editor.send(SCI_SELECTIONISRECTANGLE) && editor.send(SCI_GETSELECTIONS) == 2,
		"Alt+Shift+arrows make a rectangular selection");
	bool tip = false;
	QTimer::singleShot(0, [&tip] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		check(box && box->windowTitle() == "Режим выделения Столбца" && box->text().contains("Alt+Shift"),
			"column selection help from the Edit menu");
		tip = true;
		box->accept();
	});
	trigger(window, IDM_EDIT_COLUMNMODETIP);
	check(tip, "help appeared");
}

void caretAndRanges(QMainWindow &window, ScintillaEditBase &editor)
{
	const QByteArray input = QByteArrayLiteral("skip\r\nabXY\r\nq\r\n\tZ\r\nЖЯ!\0tail\r\n");
	reset(editor, input);
	editor.send(SCI_SETSEL, 0, 8); // Active endpoint is after "ab", on the second line.
	auto &dialog = open(window);
	setText(dialog, "🌍");
	submit(dialog);
	expect(editor, QByteArrayLiteral("skip\r\nab🌍XY\r\nq 🌍\r\n🌍\tZ\r\nЖЯ🌍!\0tail\r\n  🌍"));
	undo(window, editor, input);

	reset(editor, "AAAA\nBBBB\nCCCC");
	editor.send(SCI_SETSELECTION, 13, 11);  // Positions are added out of document order.
	editor.send(SCI_ADDSELECTION, 1, 3);
	editor.send(SCI_ADDSELECTION, 8, 6);
	numbers(open(window), "columnHex", "e", "1", "1", 1, true);
	submit(dialog);
	expect(editor, "A0EA\nB0FB\nC10C");
	check(editor.send(SCI_GETSELECTIONS) == 3, "disjoint ranges survive replacement");
	undo(window, editor, "AAAA\nBBBB\nCCCC");

	reset(editor, "abcd\nx\nabcd");
	editor.send(SCI_GOTOPOS, 2);
	trigger(window, block);
	editor.send(SCI_GOTOPOS, editor.send(SCI_POSITIONFROMLINE, 2) + 3);
	trigger(window, block);
	setText(open(window), "|");
	submit(dialog);
	expect(editor, "ab|d\nx |\nab|d");
	check(editor.send(SCI_GETSELECTIONMODE) == SC_SEL_STREAM && editor.send(SCI_GETSELECTIONS) == 1 &&
		editor.send(SCI_GETSELECTIONSTART) == 2 && editor.send(SCI_GETSELECTIONEND) == 3,
		"realizing virtual spaces leaves the first inserted cell selected");
	undo(window, editor, "abcd\nx\nabcd");

	reset(editor, "abcdef\nx\nabcdef");
	editor.send(SCI_GOTOPOS, editor.send(SCI_POSITIONFROMLINE, 2) + 4);
	trigger(window, block);
	editor.send(SCI_GOTOPOS, 2);
	trigger(window, block);
	setText(open(window), "XY");
	submit(dialog);
	expect(editor, "abXYef\nx XY\nabXYef");
	undo(window, editor, "abcdef\nx\nabcdef");

	reset(editor, "яаб\nйцук");
	editor.send(SCI_GOTOPOS, editor.send(SCI_POSITIONAFTER, 0));
	numbers(open(window), "columnDecimal", "1", "1", "1", 0);
	submit(dialog);
	expect(editor, "я1аб\nй2цук");
	undo(window, editor, "яаб\nйцук");
}

void numbering(QMainWindow &window, ScintillaEditBase &editor)
{
	struct Example { const char *radix, *first, *step, *repeat; int leading; QByteArray result; };
	const Example examples[]{
		{"columnDecimal", "9", "2", "2", 0, "9 x\n9 x\n11x\n11x"},
		{"columnBinary", "1", "1", "0", 1, "001x\n010x\n011x\n100x"},
		{"columnOctal", "7", "1", "1", 2, " 7x\n10x\n11x\n12x"},
		{"columnHex", "e", "1", "1", 1, "0ex\n0fx\n10x\n11x"},
		{"columnDecimal", "2147483647", "1", "1", 0, "2147483647x\n2147483648x\n2147483649x\n2147483650x"}
	};
	for (const auto &example : examples)
	{
		reset(editor, "x\nx\nx\nx");
		auto &dialog = open(window);
		numbers(dialog, example.radix, example.first, example.step, example.repeat, example.leading);
		submit(dialog);
		expect(editor, example.result);
		undo(window, editor, "x\nx\nx\nx");
	}
}

void keyboardEdits(QMainWindow &window, ScintillaEditBase &editor)
{
	const QByteArray input = "abc\r\ndef\nghi";
	reset(editor, input);
	editor.send(SCI_GOTOPOS, 1);
	trigger(window, block);
	editor.send(SCI_GOTOPOS, 11);
	trigger(window, block);
	key(editor, Qt::Key_Left);
	check(editor.send(SCI_GETSELECTIONMODE) == SC_SEL_STREAM && editor.send(SCI_GETSELECTIONS) == 3 &&
		editor.send(SCI_GETSELECTIONEMPTY), "Left leaves one editable stream caret on each line of the block");
	check(editor.send(SCI_GETSELECTIONNCARET, 0) == 1 && editor.send(SCI_GETSELECTIONNCARET, 2) == 10,
		"Left leaves each caret at the corresponding left edge");

	reset(editor, input);
	editor.send(SCI_SETSELECTION, 3, 3);
	editor.send(SCI_ADDSELECTION, 8, 8);
	key(editor, Qt::Key_Delete);
	expect(editor, "abcdefghi");
	undo(window, editor, input);
	check(editor.send(SCI_GETSELECTIONS) == 2 && editor.send(SCI_GETSELECTIONNCARET, 0) == 3 &&
		editor.send(SCI_GETSELECTIONNCARET, 1) == 8, "Undo restores both stream carets at the original line endings");

	editor.send(SCI_GOTOPOS, 3);
	trigger(window, block);
	editor.send(SCI_GOTOPOS, 12);
	trigger(window, block);
	key(editor, Qt::Key_Delete);
	expect(editor, input);
	key(editor, Qt::Key_Escape);
	check(editor.send(SCI_GETSELECTIONS) == 1 && editor.send(SCI_GETSELECTIONMODE) == SC_SEL_STREAM &&
		editor.send(SCI_GETCURRENTPOS) == 12, "Escape returns to the main caret of the block");

	const QByteArray mixed = "ab\r\ncde\nwxyz";
	reset(editor, mixed);
	editor.send(SCI_SETSELECTION, 2, 2);
	editor.send(SCI_ADDSELECTION, 7, 7);
	editor.send(SCI_ADDSELECTION, 9, 9);
	key(editor, Qt::Key_Delete);
	expect(editor, "abcdewyz");
	trigger(window, IDM_EDIT_UNDO);
	expect(editor, "ab\r\ncde\nwyz");
	undo(window, editor, mixed);
}

template<typename Callback> void editingPreferences(QMainWindow &window, Callback inspect)
{
	bool visited = false;
	QTimer::singleShot(0, &window, [&] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		check(dialog && dialog->windowTitle() == "Настройки", "Preferences opened from its menu action");
		auto *categories = dialog->findChild<QListWidget *>();
		check(categories, "Preferences category list");
		const auto page = categories->findItems("Правка 2", Qt::MatchExactly);
		check(page.size() == 1, "localized Editing 2 category");
		categories->setCurrentItem(page.first());
		auto &multi = child<QCheckBox>(*dialog, "multiEdit");
		auto &column = child<QCheckBox>(*dialog, "columnToMultiEdit");
		check(multi.isVisible() && column.isVisible() && multi.text() == "Включить (Ctrl + Мышь клик / выделение)" &&
			column.text() == "Включить Выделение Столбцом при Мультиредактировании", "localized options on the chosen page");
		inspect(multi, column);
		visited = true;
		dialog->accept();
	});
	trigger(window, IDM_SETTING_PREFERENCE);
	check(visited, "Editing 2 page exercised");
}

void checkEditors(QMainWindow &window, bool enabled)
{
	for (const auto name : {"mainDocumentTabs", "subDocumentTabs"})
	{
		auto &tabs = child<QTabWidget>(window, name);
		for (int i = 0; i < tabs.count(); ++i)
		{
			auto &editor = *static_cast<ScintillaEditBase *>(tabs.widget(i));
			check((editor.send(SCI_GETMULTIPLESELECTION) != 0) == enabled, "multi-edit flag on every open editor");
			check(editor.send(SCI_GETADDITIONALSELECTIONTYPING) && editor.send(SCI_GETMULTIPASTE) == SC_MULTIPASTE_EACH,
				"column typing and paste stay available independently of Ctrl+click");
		}
	}
}

void rectangleLeft(QMainWindow &window, ScintillaEditBase &editor, bool convert)
{
	const QByteArray source = "keep\nabcdef\nbcdefg\ncdefgh\nlast";
	reset(editor, source);
	editor.send(SCI_GOTOPOS, 7);
	trigger(window, block);
	editor.send(SCI_GOTOPOS, 23);
	trigger(window, block);
	check(editor.send(SCI_SELECTIONISRECTANGLE) && !editor.send(SCI_GETMOVEEXTENDSSELECTION),
		"menu creates the same unlatched rectangle as Alt+drag");
	key(editor, Qt::Key_Left);
	check(editor.send(SCI_GETSELECTIONMODE) == SC_SEL_STREAM && editor.send(SCI_GETSELECTIONEMPTY) &&
		editor.send(SCI_GETSELECTIONS) == (convert ? 3 : 1) && editor.send(SCI_GETSELECTIONNCARET, 0) == 7,
		"Left collapses to three left edges when conversion is on and to one upper-left caret when off");
	key(editor, Qt::Key_X, Qt::NoModifier, "x");
	expect(editor, convert ? "keep\nabxcdef\nbcxdefg\ncdxefgh\nlast" : "keep\nabxcdef\nbcdefg\ncdefgh\nlast");
	undo(window, editor, source);

	if (!convert)
	{
		// SETSELECTIONMODE latches extension, unlike the menu and the mouse gesture.
		editor.send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE);
		editor.send(SCI_SETRECTANGULARSELECTIONANCHOR, 7);
		editor.send(SCI_SETRECTANGULARSELECTIONCARET, 23);
		check(editor.send(SCI_GETMOVEEXTENDSSELECTION), "latched rectangle fixture");
		key(editor, Qt::Key_Left);
		check(editor.send(SCI_GETSELECTIONMODE) == SC_SEL_RECTANGLE && editor.send(SCI_GETSELECTIONS) == 3 &&
			editor.send(SCI_GETRECTANGULARSELECTIONCARET) == 22, "Left shrinks the latched rectangle by one column");
		key(editor, Qt::Key_X, Qt::NoModifier, "x");
		expect(editor, "keep\nabxdef\nbcxefg\ncdxfgh\nlast");
		undo(window, editor, source);
	}
}

void multiEditSettings(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	check(main.count() == 2 && sub.count() == 1, "fixture includes a background tab and a clone in the other view");
	editingPreferences(window, [&](QCheckBox &multi, QCheckBox &column) {
		check(multi.isChecked() && column.isEnabled() && column.isChecked(), "both upstream defaults on");
		column.click();
		check(multi.isChecked() && !column.isChecked(), "conversion can be turned off independently");
		checkEditors(window, true);
	});
	rectangleLeft(window, *static_cast<ScintillaEditBase *>(main.currentWidget()), false);
	editingPreferences(window, [&](QCheckBox &multi, QCheckBox &column) {
		check(multi.isChecked() && !column.isChecked(), "conversion setting survives closing Preferences");
		column.click();
		multi.click();
		check(!multi.isChecked() && !column.isChecked() && !column.isEnabled(), "turning off multi-edit clears and disables conversion");
		checkEditors(window, false);
	});
	trigger(window, IDM_FILE_NEW);
	trigger(window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
	trigger(window, IDM_FILE_NEW);
	check(main.count() == 3 && sub.count() == 2, "new document in each view while multi-edit is off");
	checkEditors(window, false);
	auto &newSub = *static_cast<ScintillaEditBase *>(sub.currentWidget());
	rectangleLeft(window, newSub, false);
	editingPreferences(window, [&](QCheckBox &multi, QCheckBox &column) {
		multi.click();
		check(multi.isChecked() && column.isEnabled() && !column.isChecked(), "re-enabling multi-edit leaves conversion off");
		checkEditors(window, true);
		column.click();
	});
	rectangleLeft(window, newSub, true);
	editingPreferences(window, [&](QCheckBox &multi, QCheckBox &column) {
		check(column.isChecked(), "conversion was explicitly re-enabled");
		multi.click();
		check(!column.isChecked() && !column.isEnabled(), "persist both nondefault settings");
		checkEditors(window, false);
	});
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real main window");
	auto &tabs = child<QTabWidget>(*window, "mainDocumentTabs");
	tabs.setCurrentIndex(0);
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());
	if (qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART"))
	{
		auto &dialog = open(*window);
		check(child<QRadioButton>(dialog, "columnHex").isChecked() && child<QRadioButton>(dialog, "columnNumberMode").isChecked()
			&& child<QComboBox>(dialog, "columnHexCase").currentIndex() == 1 && child<QComboBox>(dialog, "columnLeading").currentIndex() == 2
			&& child<QLineEdit>(dialog, "columnInitial").text().compare("2A", Qt::CaseInsensitive) == 0
			&& child<QLineEdit>(dialog, "columnText").text() == "строка", "last edited values and mode restored even after Cancel");
		std::puts("PASS column editor restores both modes and number format after restart");
		key(child<QLineEdit>(dialog, "columnInitial"), Qt::Key_Escape);
		checkEditors(*window, false);
		editingPreferences(*window, [&](QCheckBox &multi, QCheckBox &column) {
			check(!multi.isChecked() && !column.isChecked() && !column.isEnabled(), "new process restores both switches off");
			multi.click();
			check(!column.isChecked() && column.isEnabled(), "saved conversion stays off after enabling multi-edit");
			checkEditors(*window, true);
		});
		rectangleLeft(*window, editor, false);
		std::puts("PASS editing preferences and independent rectangular keyboard behavior survive restart");
		qApp->quit();
		return;
	}
	selectBlock(*window, editor);
	caretAndRanges(*window, editor);
	numbering(*window, editor);
	keyboardEdits(*window, editor);
	reset(editor, "original");
	auto &dialog = open(*window);
	setText(dialog, "строка");
	tabs.setCurrentIndex(1);
	auto &other = *static_cast<ScintillaEditBase *>(tabs.currentWidget());
	reset(other, "x\ny");
	submit(dialog);
	expect(editor, "original");
	expect(other, "строкаx\nстрокаy");
	undo(*window, other, "x\ny");
	trigger(*window, IDM_EDIT_TOGGLEREADONLY);
	submit(open(*window));
	expect(other, "x\ny");
	check(!other.send(SCI_CANUNDO), "read-only target unchanged");
	trigger(*window, IDM_EDIT_TOGGLEREADONLY);
	trigger(*window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &sub = child<QTabWidget>(*window, "subDocumentTabs");
	auto &clone = *static_cast<ScintillaEditBase *>(sub.currentWidget());
	clone.send(SCI_GOTOPOS, 1);
	setText(open(*window), "!");
	submit(dialog);
	expect(clone, "x!\ny!");
	expect(other, "x!\ny!");
	trigger(*window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
	undo(*window, other, "x\ny");
	expect(clone, "x\ny");
	setText(open(*window), "строка");
	numbers(dialog, "columnHex", "2A", "1", "2", 2, true);
	key(child<QLineEdit>(dialog, "columnInitial"), Qt::Key_Escape);
	check(!dialog.isVisible() && !other.send(SCI_CANUNDO), "Escape closes without applying");
	std::puts("PASS Alt+C, text and numeric insertion, four bases, repeats, padding, range commands, virtual space, multi-selection, active tab, read-only and one Undo");
	multiEditSettings(*window, tabs, sub);
	std::puts("PASS both Editing 2 options update existing documents and new tabs in both views");
	qApp->quit();
}
void schedule() { QTimer::singleShot(20, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
