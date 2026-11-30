#include <QApplication>
#include <QMainWindow>
#include <QTest>

#include <iostream>
#include <stdexcept>

#include "../edit-commands.h"
#include "../upstream-menu.h"

namespace
{
void require(bool condition, const QString &message)
{
	if (!condition)
		throw std::runtime_error(message.toStdString());
}

void requireBytes(const QByteArray &actual, const QByteArray &expected, const QString &name)
{
	if (actual != expected)
		throw std::runtime_error(QString("%1: got %2, expected %3").arg(name,
			QString::fromLatin1(actual.toHex(' ')), QString::fromLatin1(expected.toHex(' '))).toStdString());
}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QMainWindow window;
	auto &editor = *new ScintillaEditBase(&window);
	window.setCentralWidget(&editor);
	UpstreamMenu menu(window.menuBar());
	QSet<int> triggered;
	for (int id : NppEdit::commandIds)
	{
		auto *action = menu.activate(id);
		require(action && action->isEnabled(), QString::number(id));
		QObject::connect(action, &QAction::triggered, &editor, [&, id] {
			triggered.insert(id);
			NppEdit::execute(editor, id);
		});
	}
	QObject::connect(menu.activate(IDM_EDIT_UNDO), &QAction::triggered, &editor, [&] { editor.send(SCI_UNDO); });
	window.resize(650, 370);
	window.show();
	window.activateWindow();
	editor.setFocus();
	require(QTest::qWaitForWindowActive(&window), "Window did not become active");

	auto key = [&](const char *sequence) {
		QTest::keySequence(&editor, QKeySequence::fromString(QString::fromLatin1(sequence), QKeySequence::PortableText));
		QApplication::processEvents();
	};
	QByteArray before;
	auto document = [&](QByteArray initial, int mode = SC_EOL_LF) {
		editor.send(SCI_SETREADONLY, false);
		editor.send(SCI_SETSELECTIONMODE, SC_SEL_STREAM);
		editor.send(SCI_CLEARSELECTIONS);
		editor.send(SCI_SETCODEPAGE, SC_CP_UTF8);
		editor.send(SCI_SETEOLMODE, mode);
		editor.send(SCI_SETTABWIDTH, 4);
		editor.send(SCI_SETUSETABS, false);
		editor.send(SCI_SETEDGEMODE, EDGE_NONE);
		editor.send(SCI_CLEARALL);
		editor.sends(SCI_ADDTEXT, initial.size(), initial.constData());
		editor.send(SCI_SETEMPTYSELECTION, 0);
		editor.send(SCI_EMPTYUNDOBUFFER);
		editor.send(SCI_SETSAVEPOINT);
		before = initial;
	};
	auto bytes = [&] { return NppEdit::textRange(editor, 0, editor.send(SCI_GETLENGTH)); };
	auto select = [&](sptr_t anchor, sptr_t caret) { editor.send(SCI_SETSEL, anchor, caret); };
	auto undo = [&] {
		require(editor.send(SCI_GETMODIFY) && editor.send(SCI_CANUNDO), "A changed document must be undoable");
		key("Ctrl+Z");
		requireBytes(bytes(), before, "Ctrl+Z");
		require(!editor.send(SCI_CANUNDO) && !editor.send(SCI_GETMODIFY), "One Ctrl+Z must restore the save point");
	};
	auto command = [&](int id, const QByteArray &expected, const char *shortcut = nullptr) {
		triggered.remove(id);
		if (shortcut)
			key(shortcut);
		else
			menu.command(id)->trigger();
		require(triggered.contains(id), QString("Shortcut did not trigger the menu action %1").arg(id));
		requireBytes(bytes(), expected, menu.command(id)->text());
	};

	try
	{
		document("  abc\ndef");
		select(3, 5);
		command(IDM_EDIT_INS_TAB, "      abc\ndef");
		require(editor.send(SCI_GETSELECTIONSTART) == 7 && editor.send(SCI_GETSELECTIONEND) == 9,
			"Indent moved the selected word");
		undo();
		select(1, 1);
		command(IDM_EDIT_RMV_TAB, "abc\ndef");
		require(editor.send(SCI_GETCURRENTPOS) == 0, "Outdent must clamp the caret inside indentation");
		undo();
		select(0, before.size());
		command(IDM_EDIT_INS_TAB, "      abc\n    def");
		undo();

		document("раз ПРИВЕТ😀");
		select(before.size(), 0);
		command(IDM_EDIT_UPPERCASE, "РАЗ ПРИВЕТ😀", "Ctrl+Shift+U");
		undo();
		select(0, before.size());
		command(IDM_EDIT_LOWERCASE, "раз привет😀", "Ctrl+U");
		undo();
		select(0, before.size());
		command(IDM_EDIT_INVERTCASE, "РАЗ привет😀");
		undo();

		document("don't d’ART iPhone. аБВ");
		editor.send(SCI_SELECTALL);
		command(IDM_EDIT_PROPERCASE_FORCE, "Don't D’art Iphone. Абв", "Alt+U");
		undo();
		editor.send(SCI_SELECTALL);
		command(IDM_EDIT_PROPERCASE_BLEND, "Don't D’ART IPhone. АБВ", "Alt+Shift+U");
		undo();
		document("аБВ. иМя?x i am\r\n\r\nеЩё");
		editor.send(SCI_SELECTALL);
		command(IDM_EDIT_SENTENCECASE_FORCE, "Абв. Имя?x I am\r\n\r\nЕщё", "Ctrl+Alt+U");
		undo();
		editor.send(SCI_SELECTALL);
		command(IDM_EDIT_SENTENCECASE_BLEND, "АБВ. ИМя?x I am\r\n\r\nЕЩё", "Ctrl+Alt+Shift+U");
		undo();

		document(QByteArray("ab.").repeated(60) + " 😀");
		editor.send(SCI_SELECTALL);
		menu.command(IDM_EDIT_RANDOMCASE)->trigger();
		require(bytes().toLower() == before && bytes().size() == before.size(), "Random case modified punctuation or emoji");
		if (bytes() != before)
			undo();

		document("ıx:ſz");
		select(0, 2);
		editor.send(SCI_ADDSELECTION, before.size() - 1, before.size() - 3);
		command(IDM_EDIT_UPPERCASE, "Ix:Sz", "Ctrl+Shift+U");
		require(editor.send(SCI_GETSELECTIONS) == 2 && editor.send(SCI_GETSELECTIONNEND, 1) == 4,
			"UTF-8 length changes must preserve both selections");
		undo();

		document("one\r\ntwo", SC_EOL_CRLF);
		select(0, 2);
		command(IDM_EDIT_DUP_LINE, "one\r\none\r\ntwo");
		undo();
		select(0, 2);
		key("Ctrl+D");
		requireBytes(bytes(), "onone\r\ntwo", "Scintilla Ctrl+D duplicates the selection");
		undo();
		select(2, 2);
		key("Ctrl+D");
		requireBytes(bytes(), "one\r\none\r\ntwo", "Scintilla Ctrl+D duplicates the current line with no selection");
		undo();

		document("alpha\nbeta\ngamma");
		select(6, 9);
		command(IDM_EDIT_LINE_UP, "beta\nalpha\ngamma", "Ctrl+Shift+Up");
		undo();
		select(6, 9);
		command(IDM_EDIT_LINE_DOWN, "alpha\ngamma\nbeta", "Ctrl+Shift+Down");
		undo();
		select(2, 11); // Include the ending of beta, stopping at the start of gamma.
		command(IDM_EDIT_JOIN_LINES, "alpha beta\ngamma", "Ctrl+J");
		undo();

		document("above\r\nbelow", SC_EOL_CRLF);
		select(1, 3);
		command(IDM_EDIT_BLANKLINEABOVECURRENT, "\r\nabove\r\nbelow", "Ctrl+Alt+Return");
		require(editor.send(SCI_GETCURRENTPOS) == 0, "Blank line above must receive the caret");
		undo();
		select(before.size(), before.size());
		command(IDM_EDIT_BLANKLINEBELOWCURRENT, "above\r\nbelow\r\n", "Ctrl+Alt+Shift+Return");
		require(editor.send(SCI_GETCURRENTPOS) == editor.send(SCI_GETLENGTH), "Blank line below must receive the caret");
		undo();

		document("λ\r\nλ\r\nX\r\nλ\r\nλ", SC_EOL_CRLF);
		command(IDM_EDIT_REMOVE_CONSECUTIVE_DUP_LINES, "λ\r\nX\r\nλ");
		undo();
		command(IDM_EDIT_REMOVE_ANY_DUP_LINES, "λ\r\nX");
		undo();
		document("first\nx\nx\nx\nafter\nx\n");
		select(6, 12);
		command(IDM_EDIT_REMOVE_ANY_DUP_LINES, "first\nx\nafter\nx\n");
		undo();

		document("a\r\n\r\n \t\r\nb\r\n", SC_EOL_CRLF);
		command(IDM_EDIT_REMOVEEMPTYLINES, "a\r\n \t\r\nb");
		undo();
		command(IDM_EDIT_REMOVEEMPTYLINESWITHBLANK, "a\r\nb");
		undo();
		document("\nx\n\n \t\ny\n\n");
		select(1, 7);
		command(IDM_EDIT_REMOVEEMPTYLINESWITHBLANK, "\nx\ny\n\n");
		undo();

		document(QByteArray("word ").repeated(36) + "\nuntouched");
		editor.send(SCI_SETEDGEMODE, EDGE_LINE);
		editor.send(SCI_SETEDGECOLUMN, 12);
		key("Ctrl+I");
		auto split = bytes();
		require(split.count('\n') > 2 && split.endsWith("\nuntouched"), "Split did not wrap only the current line");
		split.chop(int(sizeof("\nuntouched") - 1));
		split.replace("\n", "");
		requireBytes(split, QByteArray("word ").repeated(36), "Split discarded original text");
		undo();

		document("a\nb");
		select(1, 1);
		command(IDM_EDIT_UPPERCASE, before, "Ctrl+Shift+U");
		command(IDM_EDIT_JOIN_LINES, before, "Ctrl+J");
		require(!editor.send(SCI_CANUNDO), "A collapsed case conversion and a single-line join are no-ops");
		editor.send(SCI_SELECTALL);
		editor.send(SCI_SETREADONLY, true);
		for (int id : NppEdit::commandIds)
			menu.command(id)->trigger();
		requireBytes(bytes(), before, "Read-only document");
		require(!editor.send(SCI_CANUNDO), "Read-only operations created undo entries");

		std::cout << "PASS 21 Edit commands on Scintilla documents, upstream shortcuts, UTF-8, CRLF, selection scope, read-only and single-step Undo\n";
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
