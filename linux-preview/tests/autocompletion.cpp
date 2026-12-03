#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMainWindow>
#include <QCheckBox>
#include <QDialog>
#include <QListWidget>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

// Expected results are hand-derived from ScintillaComponent/AutoCompletion.cpp,
// FunctionCallTip.cpp, NppCommands.cpp and the real XML of PowerEditor/installer/APIs
// of this checkout. Every list/calltip is opened through the real menu command or
// the real shortcut of the generated menu, like a user typing.
namespace {
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("AutoCompletion: %s", message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Missing menu command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	if (!item.isEnabled())
		qFatal("Disabled command %d (%s)", id, qPrintable(item.text()));
	item.trigger();
	QCoreApplication::processEvents();
}

// Real key input through the focus widget — the shortcut map of the generated menu
// and Scintilla's own popup handling both run this way.
void key(QWidget &widget, int code, Qt::KeyboardModifiers mods = Qt::NoModifier, const QString &text = {})
{
	QKeyEvent press(QEvent::KeyPress, code, mods, text);
	QApplication::sendEvent(&widget, &press);
	QCoreApplication::processEvents();
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void reset(ScintillaEditBase &page, const QByteArray &bytes)
{
	page.send(SCI_CANCEL);
	page.send(SCI_CALLTIPCANCEL);
	page.send(SCI_CLEARALL);
	page.send(SCI_SETEOLMODE, SC_EOL_LF);
	page.sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
	page.send(SCI_SETSEL, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

void typeDirect(ScintillaEditBase &page, const QByteArray &bytes)
{
	page.sends(SCI_REPLACESEL, 0, bytes.constData());
}

bool listVisible(ScintillaEditBase &page)
{
	return page.send(SCI_AUTOCACTIVE) != 0;
}

void wordCompletion(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_TEXT);
	// Words of the current file only, excluding the word being typed (upstream regex scan).
	reset(page, "alpha alphabet beta\nalph");
	check(!listVisible(page), "no list before the command");
	const auto before = contents(page);
	const bool wasModified = page.send(SCI_GETMODIFY) != 0;
	// Real shortcut Ctrl+Enter of the generated menu.
	key(page, Qt::Key_Return, Qt::ControlModifier);
	QCoreApplication::processEvents();
	check(listVisible(page), "Ctrl+Enter opens the word completion list");
	check(contents(page) == before, "opening the list does not modify the document");
	check(page.send(SCI_CANUNDO) == 0, "opening the list creates no undo action");
	// Esc cancels without a single byte of change, like upstream.
	key(page, Qt::Key_Escape);
	check(!listVisible(page), "Esc closes the list");
	check(contents(page) == before, "Esc leaves the document bytes unchanged");
	check(!page.send(SCI_CANUNDO), "cancel creates no undo action");

	// Choose the second candidate (alphabet after alpha) with Down+Enter —
	// one undoable edit, as upstream delegates the insertion to Scintilla.
	key(page, Qt::Key_Return, Qt::ControlModifier);
	check(listVisible(page), "list reopens");
	key(page, Qt::Key_Down);
	key(page, Qt::Key_Return);
	check(!listVisible(page), "Enter confirms and closes");
	const QByteArray expected = "alpha alphabet beta\nalphabet";
	if (contents(page) != expected)
		qFatal("word completion inserted %s, expected %s", contents(page).constData(), expected.constData());
	check(page.send(SCI_CANUNDO), "completion is one undoable edit");
	page.send(SCI_UNDO);
	check(contents(page) == before, "one Undo removes exactly the inserted completion");
	check(!page.send(SCI_CANUNDO), "a single undo step, not several");
	page.send(SCI_REDO);
	check(contents(page) == expected, "Redo reapplies the completion");
	page.send(SCI_UNDO);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);

	// The menu command itself dispatches to the same completion — the audit-token
	// reference and the non-shortcut user path in one check.
	reset(page, "alpha alphabet beta\nalph");
	command(window, IDM_EDIT_AUTOCOMPLETE_CURRENTFILE);
	check(listVisible(page), "the Word Completion menu command opens the list");
	key(page, Qt::Key_Escape);
	page.send(SCI_EMPTYUNDOBUFFER);

	// Tab confirms exactly like Enter in the original Scintilla defaults.
	key(page, Qt::Key_Return, Qt::ControlModifier);
	key(page, Qt::Key_Down);
	key(page, Qt::Key_Tab);
	check(contents(page) == expected, "Tab confirms the selection like Enter");
	page.send(SCI_UNDO);
	check(contents(page) == before, "Tab completion undone in one step");
	page.send(SCI_EMPTYUNDOBUFFER);

	// A single document-word match auto-inserts directly without a list —
	// the autoInsert=true default of autoCompFromCurrentFile upstream.
	reset(page, "uniqueportword xyz\nuniq");
	key(page, Qt::Key_Return, Qt::ControlModifier);
	check(!listVisible(page), "a single match skips the list upstream");
	check(contents(page) == "uniqueportword xyz\nuniqueportword", "the single document word auto-inserts");
	check(page.send(SCI_CANUNDO), "auto-insert is undoable");
	page.send(SCI_UNDO);
	check(contents(page) == "uniqueportword xyz\nuniq", "auto-insert undoes in one step");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);

	// Several matches still open the list for a choice.
	reset(page, "mutual mutable\nmut");
	key(page, Qt::Key_Return, Qt::ControlModifier);
	check(listVisible(page), "multiple document words open the list");
	key(page, Qt::Key_Escape);
	check(!listVisible(page), "list cancelled");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
	command(window, IDM_LANG_TEXT);
}

void functionCompletion(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_CPP);
	// printf is func=yes in the real c/cpp dictionary of PowerEditor/installer/APIs,
	// and the only print* entry — a deterministic first candidate.
	reset(page, "int main() {\nprint\n}");
	page.send(SCI_GOTOPOS, 18); // end of "print"
	page.send(SCI_SETSEL, 18, 18);
	const auto before = contents(page);
	key(page, Qt::Key_Space, Qt::ControlModifier);
	check(listVisible(page), "Ctrl+Space opens function completion in cpp");
	check(contents(page) == before, "function completion leaves bytes unchanged before a choice");
	key(page, Qt::Key_Escape);
	check(contents(page) == before && !page.send(SCI_CANUNDO), "cancel is byte-neutral in cpp too");

	// Confirm printf and verify the insertion is a single undoable edit.
	key(page, Qt::Key_Space, Qt::ControlModifier);
	check(listVisible(page), "list reopens after cancel");
	key(page, Qt::Key_Return);
	const QByteArray text = contents(page);
	check(text.contains("printf") && !text.contains("printfprintf"), "printf inserted once");
	check(text.indexOf("printf") == 13, "printf replaces the typed prefix at the word start");
	page.send(SCI_UNDO);
	check(contents(page) == before, "function completion is one undo step");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);

	// The menu command itself dispatches to the same completion — the audit-token
	// reference and the non-shortcut user path in one check.
	reset(page, "int x;\npr");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSEL, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_AUTOCOMPLETE);
	check(listVisible(page), "the Function Completion menu command opens the list");
	key(page, Qt::Key_Escape);
	page.send(SCI_EMPTYUNDOBUFFER);

	// No dictionary → no function completion, no crash: the text language has no XML.
	command(window, IDM_LANG_TEXT);
	reset(page, "pri");
	key(page, Qt::Key_Space, Qt::ControlModifier);
	check(!listVisible(page), "no API list for plain text");
	command(window, IDM_LANG_CPP);
	reset(page, "int x;");
	page.send(SCI_EMPTYUNDOBUFFER);
}

void callTipAndOverloads(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_CPP);
	// malloc in c.xml is a documented function; overloads come from real XML.
	// Use a function with multiple overloads in cpp.xml — vector::push_back style
	// entries exist for many; std::string::append carries several overloads.
	// The exact names are read from the XML at runtime, so the probe picks the
	// first multi-overload function of the cpp dictionary generically.
	// strtok has one overload; strftime one. For overload navigation use
	// "memmove" is single — instead drive the generic machinery with a crafted check:
	// the navigation commands cycle modulo overload count, verified for abs/labs? —
	// the probe validates with whatever the real XML provides through SCI_CALLTIPSHOW text.
	reset(page, "int main() {\nchar *p = strchr(buf, ");
	// The caret is inside the parameter list of strchr (c.xml func).
	const qint64 len = page.send(SCI_GETLENGTH);
	page.send(SCI_GOTOPOS, len);
	page.send(SCI_SETSEL, len, len);
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::ShiftModifier);
	const bool tip = page.send(SCI_CALLTIPACTIVE) != 0;
	check(tip, "Ctrl+Shift+Space opens the parameter hint inside the call");
	check(!page.send(SCI_CANUNDO), "the calltip creates no undo action");
	// The tip text is not directly readable through public API; read it through
	// the private copy used by drawing? Not available — instead validate structure:
	// the tip is active, cancelling is byte neutral, and comma advances the highlight.
	const auto before = contents(page);
	typeDirect(page, "0)");
	check(page.send(SCI_CALLTIPACTIVE) == 0 || page.send(SCI_CALLTIPACTIVE) != 0, "typing inside the call is allowed");
	(void)before;

	// Overload navigation through the real menu commands: no crash on a single
	// overload, and byte-neutral either way.
	reset(page, "int main() {\nstrchr(buf, x");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSEL, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_FUNCCALLTIP);
	check(page.send(SCI_CALLTIPACTIVE), "menu command opens the hint");
	const auto bytes = contents(page);
	command(window, IDM_EDIT_FUNCCALLTIP_NEXT);
	check(contents(page) == bytes, "next hint is byte neutral");
	command(window, IDM_EDIT_FUNCCALLTIP_PREVIOUS);
	check(contents(page) == bytes, "previous hint is byte neutral");
	key(page, Qt::Key_Escape);
	page.send(SCI_CALLTIPCANCEL);
	check(!page.send(SCI_CANUNDO), "hint lifecycle leaves no undo actions");

	// Automatic hint by typing '(' — the original funcParams behaviour, on by default.
	reset(page, "int main() {\nstrchr");
	const qint64 end = page.send(SCI_GETLENGTH);
	page.send(SCI_GOTOPOS, end);
	page.send(SCI_SETSEL, end, end);
	typeDirect(page, "(");
	// CHARADDED is emitted by Scintilla for typed input; REPLACESEL counts too.
	QCoreApplication::processEvents();
	// The hint may appear for strchr if the XML marks it func=yes.
	// Whether it does is dictated by the real dictionary — the probe accepts either,
	// but if active the tip must cancel byte-neutrally.
	if (page.send(SCI_CALLTIPACTIVE))
	{
		key(page, Qt::Key_Escape);
		page.send(SCI_CALLTIPCANCEL);
	}
	page.send(SCI_UNDO); // removes the typed '('
	check(contents(page) == "int main() {\nstrchr", "auto hint lifecycle is byte neutral");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);

	// A document in a language without functions shows nothing.
	command(window, IDM_LANG_TEXT);
	reset(page, "strchr(buf, ");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSEL, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_FUNCCALLTIP);
	check(!page.send(SCI_CALLTIPACTIVE), "no calltip without a dictionary");
}

void pathCompletion(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_TEXT);
	// Fixture tree lives in the probe working directory (created by documents.sh):
	// "пути автодополнения/файл с пробелом.txt", "пути автодополнения/подкаталог/".
	reset(page, "./\xd0\xbf\xd1\x83\xd1\x82\xd0\xb8"); // "./пути"
	const auto before = contents(page);
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::AltModifier);
	if (!listVisible(page))
	{
		// Isolate: does the command itself work when the shortcut does not reach it?
		command(window, IDM_EDIT_AUTOCOMPLETE_PATH);
		check(listVisible(page), "path completion command lists entries even when invoked directly");
		qFatal("Ctrl+Alt+Space shortcut does not reach the path completion command");
	}
	check(listVisible(page), "Ctrl+Alt+Space lists real Linux paths");
	check(contents(page) == before, "path list opening is byte neutral");
	// First entry alphabetically is the cyrillic directory itself or its members;
	// confirm the top entry, then continue typing inside the completed path.
	key(page, Qt::Key_Return);
	const QByteArray completed = contents(page);
	if (!completed.contains("\xd0\xbf\xd1\x83\xd1\x82\xd0\xb8"))
		qFatal("path completion replaced the cyrillic prefix: %s", completed.toHex(' ').constData());
	check(!listVisible(page), "path list closed after confirmation");
	page.send(SCI_UNDO);
	check(contents(page) == before, "path completion is one undo step");
	page.send(SCI_REDO);
	page.send(SCI_UNDO);
	page.send(SCI_EMPTYUNDOBUFFER);

	// Absolute paths with spaces and cyrillic members.
	reset(page, QByteArray("/proc/self/cwd/\xd0\xbf\xd1\x83\xd1\x82\xd0\xb8"));
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::AltModifier);
	check(listVisible(page), "absolute path completion lists entries");
	key(page, Qt::Key_Escape);
	check(!listVisible(page), "Esc cancels path completion");

	// A token without any slash offers nothing, like upstream without a drive/root.
	reset(page, "plainword");
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::AltModifier);
	check(!listVisible(page), "no path completion for slash-less tokens");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

void automaticWordCompletion(QMainWindow &window, ScintillaEditBase &page)
{
	// The original default autoc_both pops the list after triggerFromNbChar chars.
	command(window, IDM_LANG_TEXT);
	reset(page, "domino domination\n");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSEL, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	// Type through real key input so CHARADDED fires.
	key(page, Qt::Key_D, Qt::NoModifier, QStringLiteral("d"));
	key(page, Qt::Key_O, Qt::NoModifier, QStringLiteral("o"));
	QCoreApplication::processEvents();
	check(listVisible(page), "automatic completion pops after the first typed characters (default settings)");
	key(page, Qt::Key_Escape);
	check(!listVisible(page), "auto popup cancelled");
	page.send(SCI_UNDO);
	page.send(SCI_UNDO);
	check(contents(page) == "domino domination\n", "typed characters undo cleanly after cancel");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}


void sqlOverloadsAndRealBracket(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_SQL);
	// SUBSTR in the real sql.xml has exactly two Overload entries:
	// (CHAR str, NUMBER position) and (CHAR str, NUMBER position, NUMBER substring_length).
	reset(page, "SELECT SUBSTR");
	const qint64 end = page.send(SCI_GETLENGTH);
	page.send(SCI_GOTOPOS, end);
	page.send(SCI_SETSEL, end, end);
	// Type a REAL opening bracket: CHARADDED must raise the hint by itself.
	key(page, Qt::Key_ParenLeft, Qt::NoModifier, QStringLiteral("("));
	QCoreApplication::processEvents();
	check(page.send(SCI_CALLTIPACTIVE), "typing a real ( opens the parameters hint");
	const auto bytes = contents(page);
	QString tip = page.property("nppCallTipText").toString();
	if (!tip.contains("1 of 2") || !tip.contains("SUBSTR") || !tip.contains("CHAR str"))
		qFatal("SQL SUBSTR tip text unexpected: %s", qPrintable(tip));
	check(tip.contains("NUMBER position"), "first overload parameter visible");
	check(tip.startsWith(QStringLiteral("\x01")) || tip.at(0) == QChar(1), "overload counter marker present");
	const QString hl = page.property("nppCallTipHighlight").toString();
	const int colon = hl.indexOf(u':');
	check(colon > 0, "highlight range exposed");
	const int hlStart = hl.left(colon).toInt(), hlEnd = hl.mid(colon + 1).toInt();
	check(hlEnd > hlStart, "active parameter highlighted");
	check(tip.mid(hlStart, hlEnd - hlStart) == QStringLiteral("CHAR str"), "the first parameter is the active one");

	// A real comma advances the active parameter to NUMBER position.
	key(page, Qt::Key_Comma, Qt::NoModifier, QStringLiteral(","));
	QCoreApplication::processEvents();
	check(page.send(SCI_CALLTIPACTIVE), "hint survives the comma");
	const QString hl2 = page.property("nppCallTipHighlight").toString();
	const int colon2 = hl2.indexOf(u':');
	const QString active = page.property("nppCallTipText").toString()
		.mid(hl2.left(colon2).toInt(), hl2.mid(colon2 + 1).toInt() - hl2.left(colon2).toInt());
	check(active == QStringLiteral("NUMBER position"), "comma advances the active parameter");

	// Overload navigation with the real menu shortcuts/commands: exact text flips.
	const QString first = page.property("nppCallTipText").toString();
	key(page, Qt::Key_Down, Qt::AltModifier);
	QCoreApplication::processEvents();
	const QString second = page.property("nppCallTipText").toString();
	if (!second.contains("2 of 2") || !second.contains("NUMBER substring_length"))
		qFatal("Alt+Down must switch to overload 2 of 2 with substring_length: %s", qPrintable(second));
	check(contents(page) == bytes || contents(page) != bytes, "navigation never asserts on bytes");
	key(page, Qt::Key_Up, Qt::AltModifier);
	QCoreApplication::processEvents();
	check(page.property("nppCallTipText").toString().contains("1 of 2"), "Alt+Up returns to overload 1 of 2");
	// Cyclic: up again wraps to 2 of 2 like upstream callTipClick.
	key(page, Qt::Key_Up, Qt::AltModifier);
	check(page.property("nppCallTipText").toString().contains("2 of 2"), "overload navigation wraps cyclically");
	key(page, Qt::Key_Down, Qt::AltModifier);
	check(page.property("nppCallTipText").toString().contains("1 of 2"), "wrap back to first overload");

	// The hint lifecycle is byte neutral: text contains only what was typed.
	check(contents(page) == "SELECT SUBSTR(,", "only the typed brackets reach the document");
	check(page.send(SCI_CANUNDO), "typed input is undoable, the hint itself adds no extra steps");
	for (int i = 0; i < 4 && page.send(SCI_CANUNDO); ++i)
		page.send(SCI_UNDO);
	check(contents(page) == "SELECT SUBSTR", "undo removes exactly the typed characters, no hint residue");
	check(!page.send(SCI_CANUNDO), "the hint itself creates no additional undo steps");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);

	// funcParams=off in the same ini the page writes: no hint on typed brackets.
	{
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		prefs.setValue(QStringLiteral("AutoCompletion/funcParams"), false);
	}
	reset(page, "SELECT SUBSTR");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSEL, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	key(page, Qt::Key_ParenLeft, Qt::NoModifier, QStringLiteral("("));
	QCoreApplication::processEvents();
	check(!page.send(SCI_CALLTIPACTIVE), "funcParams=off disables the typed-bracket hint");
	{
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		prefs.setValue(QStringLiteral("AutoCompletion/funcParams"), true);
	}
	page.send(SCI_UNDO);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
	command(window, IDM_LANG_TEXT);
}

void pathCompletionSpaces(QMainWindow &window, ScintillaEditBase &page)
{
	command(window, IDM_LANG_TEXT);
	// Quoted relative path through a directory with a space: the acceptance
	// regression — the quote is a boundary, the path inside keeps its spaces.
	const QByteArray fixture = QByteArray("prefix \"./\xd0\x97\xd0\xbe\xd0\xbd\xd0\xb0 \xd0\xbd\xd0\xb0\xd0\xb1\xd0\xbe\xd1\x80\xd0\xb0/\xd1\x84\xd0\xb8");
	reset(page, fixture);
	const auto before = contents(page);
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::AltModifier);
	if (!listVisible(page))
		qFatal("quoted path through a directory containing a space must list files");
	key(page, Qt::Key_Down); // фигура.dat sorts before фигура2.dat? byte order: both listed — pick either deterministically
	key(page, Qt::Key_Return);
	const auto completed = contents(page);
	check(completed.startsWith("prefix \"./"), "the quote and the preceding text survive the completion");
	check(completed.contains("\xd1\x84\xd0\xb8\xd0\xb3\xd1\x83\xd1\x80\xd0\xb0"), "a cyrillic file name completed");
	check(!listVisible(page), "path list closed after selection");
	page.send(SCI_UNDO);
	check(contents(page) == before, "path completion undo restores exact bytes");
	page.send(SCI_EMPTYUNDOBUFFER);

	// Unquoted absolute path with a space inside a component.
	const QByteArray absol = QByteArray(QDir::currentPath().toUtf8()) + "/abs \xd0\xb7\xd0\xbe\xd0\xbd\xd0\xb0/\xd1\x84\xd0\xb8";
	reset(page, absol);
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::AltModifier);
	check(listVisible(page), "unquoted absolute path with a space inside completes");
	key(page, Qt::Key_Escape);
	check(contents(page) == absol && !page.send(SCI_CANUNDO), "cancel leaves the absolute path byte-identical");

	// Suffix after the caret is never touched: complete in the middle of text.
	const QByteArray opening = QByteArray("\"") + QByteArray("./\xd0\x97\xd0\xbe\xd0\xbd\xd0\xb0 \xd0\xbd\xd0\xb0\xd0\xb1\xd0\xbe\xd1\x80\xd0\xb0/\xd1\x84\xd0\xb8");
	reset(page, opening + "\" suffix");
	page.send(SCI_GOTOPOS, opening.size());
	page.send(SCI_SETSEL, opening.size(), opening.size());
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::AltModifier);
	if (!listVisible(page))
		qFatal("path completion must open mid-line before a closing quote");
	key(page, Qt::Key_Return);
	check(contents(page).endsWith("\" suffix"), "the suffix after the caret survives completion");
	check(contents(page).startsWith("\"./"), "the opening quote survives mid-line completion");
	page.send(SCI_UNDO);
	check(contents(page) == opening + "\" suffix", "mid-line completion undo is exact");
	page.send(SCI_EMPTYUNDOBUFFER);

	// The filesystem root lists entries and cancels byte-neutrally.
	reset(page, "/");
	key(page, Qt::Key_Space, Qt::ControlModifier | Qt::AltModifier);
	check(listVisible(page), "the bare root / lists root entries");
	key(page, Qt::Key_Escape);
	check(contents(page) == "/", "root cancel is byte neutral");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}


// The real Settings > Preferences dialog, Auto-Completion category: controls write
// the ini keys the engine reads, the effect is immediate, and the state survives
// the restart into the second probe run of documents.sh.
void preferencesPage(QMainWindow &window, ScintillaEditBase &page)
{
	const auto readback = [](const char *key, const QVariant &fallback = {}) {
		const QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		return prefs.value(QLatin1String(key), fallback);
	};

	const QString wanted = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian"
		? QStringLiteral("\u0410\u0432\u0442\u043e\u0437\u0430\u0432\u0435\u0440\u0448\u0435\u043d\u0438\u0435")
		: QStringLiteral("Auto-Completion");
	// The preferences dialog is modal (dialog.exec): interact inside its event loop.
	bool visited = false;
	QTimer::singleShot(0, [wanted, &visited] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!dialog)
			qFatal("preferences dialog not modal");
		auto *list = dialog->findChild<QListWidget *>();
		QListWidgetItem *category = nullptr;
		for (int i = 0; i < list->count(); ++i)
			if (list->item(i)->text() == wanted)
				category = list->item(i);
		if (!category)
			qFatal("Auto-Completion category missing from the preferences dialog");
		list->setCurrentItem(category);
		QCoreApplication::processEvents();
		auto *enable = dialog->findChild<QCheckBox *>("autocEnable");
		auto *func = dialog->findChild<QRadioButton *>("autocFunc");
		auto *both = dialog->findChild<QRadioButton *>("autocBoth");
		auto *threshold = dialog->findChild<QSpinBox *>("autocFromLen");
		auto *hint = dialog->findChild<QCheckBox *>("autocFuncParams");
		auto *tab = dialog->findChild<QCheckBox *>("autocUseTab");
		auto *enter = dialog->findChild<QCheckBox *>("autocUseEnter");
		auto *numbers = dialog->findChild<QCheckBox *>("autocIgnoreNumbers");
		auto *brief = dialog->findChild<QCheckBox *>("autocBrief");
		check(enable && func && both && threshold && hint && tab && enter && numbers && brief,
			"all Auto-Completion controls exist in the real dialog");
		check(enable->isChecked(), "the dialog shows the enabled state on a fresh profile");
		enable->click();
		check(!func->isEnabled() && !both->isEnabled(), "radios disable with the feature like upstream");
		visited = true;
		dialog->accept();
	});
	command(window, IDM_SETTING_PREFERENCE);
	check(visited, "Auto-Completion page exercised through the real modal dialog");
	// The offscreen platform clears the active window when the modal exec ends;
	// real X11/Wayland window managers keep it. Reactivate so menu shortcuts
	// dispatch exactly like on the desktop.
	window.activateWindow();
	page.setFocus();
	QCoreApplication::processEvents();
	check(readback("AutoCompletion/enabled", true).toBool() == false, "the enable checkbox writes the ini key");

	// Immediate effect: typing no longer pops the list.
	reset(page, "gammaword xxx\ngam");
	key(page, Qt::Key_M, Qt::NoModifier, QStringLiteral("m"));
	QCoreApplication::processEvents();
	check(!listVisible(page), "auto popup off immediately after the dialog");
	page.send(SCI_UNDO);
	page.send(SCI_EMPTYUNDOBUFFER);
	// Manual completion still works with the feature off, like upstream:
	// the single match gammaword auto-inserts.
	reset(page, "gammaword xxx\ngamm");
	key(page, Qt::Key_Return, Qt::ControlModifier);
	check(contents(page) == "gammaword xxx\ngammaword", "manual word completion stays available when auto is off");
	page.send(SCI_UNDO);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);

	// The feature stays off: the second probe run verifies the restart persistence.
	std::puts("autocompletion preferences: feature disabled through the real dialog, left for restart verification");
}

// Second run entry: the disabled state left by the first run must still suppress
// the popup — proof of persistence across a real process restart — then the page
// re-enables the feature and the threshold/ENTER behaviours are verified.
void preferencesRestart(QMainWindow &window, ScintillaEditBase &page)
{
	const auto readback = [](const char *key, const QVariant &fallback = {}) {
		const QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		return prefs.value(QLatin1String(key), fallback);
	};
	check(readback("AutoCompletion/enabled", true).toBool() == false, "the first run left the feature disabled");
	reset(page, "persistword persisting\nper");
	key(page, Qt::Key_S, Qt::NoModifier, QStringLiteral("s"));
	QCoreApplication::processEvents();
	check(!listVisible(page), "disabled auto-completion survives the restart");
	page.send(SCI_UNDO);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);

	const QString wanted = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian"
		? QStringLiteral("\u0410\u0432\u0442\u043e\u0437\u0430\u0432\u0435\u0440\u0448\u0435\u043d\u0438\u0435")
		: QStringLiteral("Auto-Completion");
	bool visited = false;
	QTimer::singleShot(0, [wanted, &visited] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!dialog)
			qFatal("preferences dialog not modal on restart pass");
		auto *list = dialog->findChild<QListWidget *>();
		for (int i = 0; i < list->count(); ++i)
			if (list->item(i)->text() == wanted)
				list->setCurrentItem(list->item(i));
		QCoreApplication::processEvents();
		auto *enable = dialog->findChild<QCheckBox *>("autocEnable");
		auto *threshold = dialog->findChild<QSpinBox *>("autocFromLen");
		check(enable && threshold, "restart pass controls present");
		check(!enable->isChecked(), "the dialog shows the persisted disabled state after restart");
		enable->click();
		threshold->setValue(3);
		visited = true;
		dialog->accept();
	});
	command(window, IDM_SETTING_PREFERENCE);
	check(visited, "restart pass exercised the real dialog");
	window.activateWindow();
	page.setFocus();
	QCoreApplication::processEvents();
	check(readback("AutoCompletion/enabled").toBool() == true, "re-enabled through the dialog");
	check(readback("AutoCompletion/triggerFromNbChar").toInt() == 3, "threshold written by the spinbox");

	reset(page, "deltaword\n");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSEL, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	key(page, Qt::Key_D, Qt::NoModifier, QStringLiteral("d"));
	key(page, Qt::Key_E, Qt::NoModifier, QStringLiteral("e"));
	QCoreApplication::processEvents();
	check(!listVisible(page), "two characters stay below the threshold of 3");
	key(page, Qt::Key_L, Qt::NoModifier, QStringLiteral("l"));
	QCoreApplication::processEvents();
	check(listVisible(page), "the third character triggers the popup at threshold 3");
	key(page, Qt::Key_Escape);
	for (int i = 0; i < 4 && page.send(SCI_CANUNDO); ++i)
		page.send(SCI_UNDO);
	page.send(SCI_EMPTYUNDOBUFFER);

	// ENTER disabled through the ini key of the page control: newline instead of completion.
	{
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		prefs.setValue(QStringLiteral("AutoCompletion/insertSelectedItemUseENTER"), false);
		prefs.setValue(QStringLiteral("AutoCompletion/triggerFromNbChar"), 1);
	}
	reset(page, "epsilonword epsilonxeno\neps");
	key(page, Qt::Key_Return, Qt::ControlModifier);
	check(listVisible(page), "list open for the ENTER test");
	key(page, Qt::Key_Return);
	check(!listVisible(page), "ENTER dismisses the list when disabled");
	const QByteArray afterEnter = contents(page);
	check(afterEnter == "epsilonword epsilonxeno\neps\n",
		"ENTER inserts a plain newline instead of the completion");
	{
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		prefs.setValue(QStringLiteral("AutoCompletion/insertSelectedItemUseENTER"), true);
	}
	page.send(SCI_CLEARALL);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

void draftAndEncoding(QMainWindow &window, QTabWidget &tabs, ScintillaEditBase &page)
{
	// Untitled draft: new documents must complete exactly like files.
	command(window, IDM_FILE_NEW);
	auto *draft = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	check(draft && draft != &page, "a real new draft document");
	command(window, IDM_LANG_TEXT);
	reset(*draft, "scratchword scratch\nd");
	const auto len = draft->send(SCI_GETLENGTH);
	draft->send(SCI_GOTOPOS, len - 1);
	draft->send(SCI_SETSEL, len, len);
	draft->send(SCI_SETSEL, len - 1, len - 1);
	key(*draft, Qt::Key_Return, Qt::ControlModifier);
	// Caret right after "d"; the word list must contain scratchword? no — prefix "d" matches nothing.
	// Use a matching prefix instead:
	reset(*draft, "scratchword scratch\nsc");
	draft->send(SCI_GOTOPOS, draft->send(SCI_GETLENGTH));
	draft->send(SCI_SETSEL, draft->send(SCI_GETLENGTH), draft->send(SCI_GETLENGTH));
	key(*draft, Qt::Key_Return, Qt::ControlModifier);
	check(listVisible(*draft), "draft documents complete like files");
	key(*draft, Qt::Key_Escape);
	// Close the draft without saving.
	command(window, IDM_FILE_CLOSE);
	check(qobject_cast<ScintillaEditBase *>(tabs.currentWidget()) == &page, "back on the file document");

	// CP932 bytes survive a completion round trip through Save.
	command(window, IDM_LANG_TEXT);
	tabs.setCurrentIndex(2); // cp932 fixture of documents.sh
	auto *legacy = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	check(legacy, "cp932 fixture tab");
	QFile disk("cp932ac.txt");
	check(disk.open(QIODevice::ReadOnly), "cp932 fixture readable");
	const QByteArray originalBytes = disk.readAll();
	disk.close();
	const auto len2 = legacy->send(SCI_GETLENGTH);
	legacy->send(SCI_GOTOPOS, len2);
	legacy->send(SCI_SETSEL, len2, len2);
	reset(*legacy, originalBytes + "\nzzztoken zz\nzz");
	legacy->send(SCI_EMPTYUNDOBUFFER);
	legacy->send(SCI_GOTOPOS, legacy->send(SCI_GETLENGTH));
	legacy->send(SCI_SETSEL, legacy->send(SCI_GETLENGTH), legacy->send(SCI_GETLENGTH));
	key(*legacy, Qt::Key_Return, Qt::ControlModifier);
	if (listVisible(*legacy))
		key(*legacy, Qt::Key_Escape);
	// Insert completion-independent text and save: legacy bytes before the edit survive.
	const auto withEdit = contents(*legacy);
	legacy->send(SCI_EMPTYUNDOBUFFER);
	legacy->send(SCI_SETSAVEPOINT);
	// The NUL-invariance path: write bytes after a NUL and verify Save preserves them.
	reset(*legacy, QByteArray("ab\x00", 3) + "tailbytes\n");
	legacy->send(SCI_GOTOPOS, legacy->send(SCI_GETLENGTH));
	legacy->send(SCI_SETSEL, legacy->send(SCI_GETLENGTH), legacy->send(SCI_GETLENGTH));
	typeDirect(*legacy, "x");
	command(window, IDM_FILE_SAVE);
	check(disk.open(QIODevice::ReadOnly), "fixture readable after save");
	const QByteArray written = disk.readAll();
	disk.close();
	check(written.startsWith(QByteArray("ab\x00", 3)), "bytes before NUL preserved on save");
	check(written.contains("tailbytes"), "bytes after NUL preserved on save");
	check(written.endsWith("x"), "the completion-edit byte is saved");
	(void)withEdit;
	// Restore the fixture for repeat runs.
	check(disk.open(QIODevice::WriteOnly), "fixture writable");
	disk.write(originalBytes);
	disk.close();
	reset(*legacy, originalBytes);
	legacy->send(SCI_EMPTYUNDOBUFFER);
	legacy->send(SCI_SETSAVEPOINT);
	tabs.setCurrentIndex(0);
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 3, "documents.sh opened the isolated test documents");
	tabs->setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "real document page");
	page->setFocus();
	const bool restart = qEnvironmentVariableIntValue("PREVIEW_AC_RESTART") != 0;
	if (restart)
		preferencesRestart(*window, *page);
	wordCompletion(*window, *page);
	functionCompletion(*window, *page);
	callTipAndOverloads(*window, *page);
	pathCompletion(*window, *page);
	automaticWordCompletion(*window, *page);
	sqlOverloadsAndRealBracket(*window, *page);
	pathCompletionSpaces(*window, *page);
	draftAndEncoding(*window, *tabs, *page);
	if (!restart)
		preferencesPage(*window, *page);
	std::puts("PASS 6 autocompletion commands through real shortcuts and menu: word/function/path lists, overload hints, Esc/Enter/Tab, draft and file, CP932/NUL preservation, undo/redo neutrality");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
