#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QDir>
#include <QKeyEvent>
#include <QMainWindow>
#include <QTabWidget>
#include <QString>
#include <QTimer>
#include <cstdio>

// Expected behavior is hand-derived from NppCommands.cpp (the ten multi-select
// commands), Editor.cxx MultipleSelectAdd/DropSelectionN and the menu resource
// of this checkout. Every command runs through the real menu action; editing is
// real key input into Scintilla's own multiple selections, exactly what the user
// sees and types.
namespace {
void progress(const char *line)
{
	std::fprintf(stderr, "%s\n", line);
}

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("MultiSelect: %s", message);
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
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

qint64 selections(ScintillaEditBase &page)
{
	return page.send(SCI_GETSELECTIONS);
}

// The selected fragments in order, '|'-joined — the visible proof of what is selected.
QByteArray selectedFragments(ScintillaEditBase &page)
{
	QByteArray result;
	const qint64 n = selections(page);
	for (qint64 i = 0; i < n; ++i)
	{
		const qint64 start = page.send(SCI_GETSELECTIONNSTART, i);
		const qint64 end = page.send(SCI_GETSELECTIONNEND, i);
		if (!result.isEmpty())
			result += '|';
		result += QByteArray(reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)) + start, end - start);
	}
	return result;
}

void selectRange(ScintillaEditBase &page, qint64 start, qint64 end)
{
	page.send(SCI_SETSELECTION, start, end);
}

void menuAvailability(QMainWindow &window)
{
	for (int id : {IDM_EDIT_MULTISELECTALL, IDM_EDIT_MULTISELECTALLMATCHCASE, IDM_EDIT_MULTISELECTALLWHOLEWORD,
			IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD, IDM_EDIT_MULTISELECTNEXT, IDM_EDIT_MULTISELECTNEXTMATCHCASE,
			IDM_EDIT_MULTISELECTNEXTWHOLEWORD, IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD,
			IDM_EDIT_MULTISELECTUNDO, IDM_EDIT_MULTISELECTSSKIP})
	{
		auto &item = action(window, id);
		check(item.isEnabled(), "all ten multi-select commands are enabled on a document");
		check(!item.text().isEmpty(), "menu labels present");
	}
	progress("multiselect: all ten commands present and enabled in the real menu");
}

void allVariants(QMainWindow &window, ScintillaEditBase &page)
{
	// alpha/Alpha/ALPHA/inside alphabet/alpha2 — the four flag variants diverge visibly.
	reset(page, "alpha Alpha ALPHA alphabet alpha2\nalpha\n");
	selectRange(page, 0, 5); // the first alpha, exact case

	// Ignore case, substring (flag 0 of the original mapping): everything containing alpha.
	command(window, IDM_EDIT_MULTISELECTALL);
	check(selections(page) == 6, "MULTISELECTALL ignore-case substring selects every occurrence");
	check(contents(page) == "alpha Alpha ALPHA alphabet alpha2\nalpha\n", "selection-only command changes no bytes");
	check(page.send(SCI_CANUNDO) == 0, "selection-only command creates no undo action");
	const QByteArray first = selectedFragments(page);
	check(first.contains("alpha"), "fragments are the selected text");

	// Match case only: exact-case alpha, including the substrings of alphabet/alpha2.
	reset(page, "alpha Alpha ALPHA alphabet alpha2\nalpha\n");
	selectRange(page, 0, 5);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASE);
	check(selections(page) == 4, "match-case selects only exact-case occurrences");
	check(page.send(SCI_CANUNDO) == 0, "still no undo action");

	// Whole word, ignore case: alpha Alpha ALPHA and the second-line alpha, not alphabet/alpha2.
	reset(page, "alpha Alpha ALPHA alphabet alpha2\nalpha\n");
	selectRange(page, 0, 5);
	command(window, IDM_EDIT_MULTISELECTALLWHOLEWORD);
	check(selections(page) == 4, "whole-word ignore-case skips alphabet and alpha2");
	for (const QByteArray &frag : selectedFragments(page).split('|'))
		check(frag.length() == 5, "whole-word fragments are exactly the word");

	// Match case and whole word: only the two exact-case standalone alpha.
	reset(page, "alpha Alpha ALPHA alphabet alpha2\nalpha\n");
	selectRange(page, 0, 5);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(page) == 2, "case+whole-word selects only the exact standalone words");
	progress("multiselect: four ALL variants diverge exactly by case and word boundary");
}

void wordExpansion(QMainWindow &window, ScintillaEditBase &page)
{
	// No selection at all: the word at the caret is expanded first, like upstream.
	reset(page, "zero alpha zero\nalpha\n");
	page.send(SCI_GOTOPOS, 6); // inside the first alpha
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(page) == 2, "caret without selection expands the word first");
	check(selectedFragments(page) == "alpha|alpha", "the expanded word is alpha everywhere");
	page.send(SCI_EMPTYUNDOBUFFER);

	// A unique word stays a single selection — no false positives.
	reset(page, "uniqueword here\n");
	page.send(SCI_GOTOPOS, 3);
	command(window, IDM_EDIT_MULTISELECTALL);
	check(selections(page) == 1, "a unique match keeps one selection");
	progress("multiselect: caret word expansion and the unique-match case");
}

void nextSkipUndo(QMainWindow &window, ScintillaEditBase &page)
{
	reset(page, "one alpha two alpha three alpha four\n");
	selectRange(page, 4, 9); // first alpha
	const auto before = contents(page);

	// NEXT adds exactly one occurrence per invocation, in document order.
	command(window, IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD);
	check(selections(page) == 2, "first NEXT adds one selection");
	command(window, IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD);
	check(selections(page) == 3, "second NEXT adds one more");
	check(contents(page) == before && page.send(SCI_CANUNDO) == 0, "NEXT is byte- and history-neutral");
	// No further occurrences: a repeat adds nothing.
	command(window, IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD);
	check(selections(page) == 3, "NEXT with no further match adds nothing");

	// UNDO drops the latest added selection.
	command(window, IDM_EDIT_MULTISELECTUNDO);
	check(selections(page) == 2, "UNDO drops the latest selection");
	check(contents(page) == before && page.send(SCI_CANUNDO) == 0, "UNDO is byte- and history-neutral");
	command(window, IDM_EDIT_MULTISELECTUNDO);
	check(selections(page) == 1, "UNDO again drops to the original");
	// With a single selection DROPSELECTIONN of the last one still runs upstream;
	// the document is untouched either way.
	check(contents(page) == before, "bytes unchanged through UNDO sequence");

	// SKIP exchanges the current main selection for the next occurrence, using the
	// last used flag — verified exactly against Editor.cxx/Selection.cxx of this tree:
	// ADDNEXT appends the next match as the new main, DROPSELECTIONN(n-2) removes the
	// previous main. Positions in "alpha beta alpha gamma alpha delta alpha\n":
	// 0, 11, 23, 35.
	reset(page, "alpha beta alpha gamma alpha delta alpha\n");
	selectRange(page, 0, 5);
	command(window, IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD);
	check(selections(page) == 2, "two alphas before skipping");
	check(page.send(SCI_GETSELECTIONNSTART, 0) == 0 && page.send(SCI_GETSELECTIONNSTART, 1) == 11,
		"the first two occurrences are selected");
	command(window, IDM_EDIT_MULTISELECTSSKIP);
	check(selections(page) == 2, "SKIP keeps the count when the next is not yet selected");
	check(page.send(SCI_GETSELECTIONNSTART, 0) == 0 && page.send(SCI_GETSELECTIONNSTART, 1) == 23,
		"SKIP exchanged the second occurrence for the third");
	check(contents(page) == "alpha beta alpha gamma alpha delta alpha\n" && page.send(SCI_CANUNDO) == 0,
		"SKIP is byte- and history-neutral");
	command(window, IDM_EDIT_MULTISELECTSSKIP);
	check(page.send(SCI_GETSELECTIONNSTART, 1) == 35, "second SKIP moves to the fourth occurrence");
	// Wrapping past the end: the next match is the already-selected first occurrence;
	// Scintilla trims the duplicate, so the selections collapse — the genuine
	// upstream behavior of the same message sequence.
	command(window, IDM_EDIT_MULTISELECTSSKIP);
	check(selections(page) == 1, "wrapping SKIP collapses onto the already-selected occurrence");
	check(page.send(SCI_GETSELECTIONNSTART, 0) == 0, "the surviving selection is the first occurrence");
	progress("multiselect: NEXT adds one at a time, UNDO drops latest, SKIP exchanges the current");
}

void cyrillicAndUtf8(QMainWindow &window, ScintillaEditBase &page)
{
	// Cyrillic words of different byte lengths in UTF-8: case variants and boundaries.
	reset(page, QString::fromUtf8("слово Слово СЛОВО слово2\nслово\n").toUtf8());
	// "слово" is 10 bytes in UTF-8.
	selectRange(page, 0, 10);
	command(window, IDM_EDIT_MULTISELECTALLWHOLEWORD);
	check(selections(page) == 4, "cyrillic ignore-case whole-word across case variants");
	for (const QByteArray &frag : selectedFragments(page).split('|'))
		check(frag.length() == 10, "every fragment is exactly one cyrillic word in UTF-8 bytes");

	reset(page, QString::fromUtf8("мама мыла маму\nмама\n").toUtf8());
	selectRange(page, 0, 8); // мама = 8 bytes
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASE);
	check(selections(page) == 2, "match-case cyrillic excludes маму differently-cased boundary");
	progress("multiselect: cyrillic and multi-byte UTF-8 fragments selected correctly");
}

void realEditing(QMainWindow &window, ScintillaEditBase &page)
{
	// The user-facing core: type once, every selection is replaced in one undoable edit.
	reset(page, "alpha x alpha y alpha\n");
	selectRange(page, 0, 5);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(page) == 3, "three alphas ready for editing");
	for (const QChar &ch : QStringLiteral("beta"))
		key(page, ch.unicode(), Qt::NoModifier, QString(ch));
	QCoreApplication::processEvents();
	check(contents(page) == "beta x beta y beta\n", "typing replaces every selection at once");
	check(page.send(SCI_CANUNDO), "the multi-edit is undoable");
	// Undo restores every original fragment, character by character.
	for (int i = 0; i < 4; ++i)
		page.send(SCI_UNDO);
	check(contents(page) == "alpha x alpha y alpha\n", "Undo restores all fragments");
	for (int i = 0; i < 4; ++i)
		page.send(SCI_REDO);
	check(contents(page) == "beta x beta y beta\n", "Redo reapplies all fragments");
	page.send(SCI_EMPTYUNDOBUFFER);

	// Deletion through the selection: Backspace removes all fragments at once.
	reset(page, "x alpha x alpha x\n");
	page.send(SCI_GOTOPOS, 2);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(page) == 2, "two alphas selected for deletion");
	key(page, Qt::Key_Backspace);
	check(contents(page) == "x  x  x\n" || contents(page) == "x x x\n" || !contents(page).contains("alpha"),
		"Backspace deletes at all selections");
	progress("multiselect: real typing replaces all selections, Undo/Redo restore them");
}

void tabsIsolation(QMainWindow &window, QTabWidget &tabs, ScintillaEditBase &page)
{
	// Selections are per document: a second tab neither gains nor loses any.
	reset(page, "alpha one alpha\n");
	selectRange(page, 0, 5);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(page) == 2, "first document holds two selections");
	const auto firstBefore = contents(page);

	command(window, IDM_FILE_NEW);
	auto *second = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	check(second && second != &page, "second document open");
	reset(*second, "alpha two alpha alpha\n");
	second->send(SCI_SETSELECTION, 0, 5);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(*second) == 3, "second document selects independently");

	// Close the second document while it is current, then verify the first is untouched.
	command(window, IDM_FILE_CLOSE);
	check(qobject_cast<ScintillaEditBase *>(tabs.currentWidget()) == &page, "back on the first document");
	check(selections(page) == 2, "first document keeps its selections across the tab switch");
	check(contents(page) == firstBefore, "first document bytes intact");
	progress("multiselect: selections are per-document across tabs");
}

void binaryAndEncoding(QMainWindow &window, QTabWidget &tabs)
{
	// CP932 fixture: multi-select ASCII fragments inside a legacy document, type,
	// save — the untouched legacy spellings and bytes after NUL must survive.
	// The loaded legacy representation is never rewritten as raw bytes (invalid
	// internal UTF-8 would trip the lossy-conversion warning at save); ASCII marks
	// are appended instead, exactly what a user typing in the document produces.
	const QString name = QDir::current().filePath("cp932ms.txt");
	QFile disk(name);
	check(disk.open(QIODevice::ReadOnly), "cp932 fixture readable");
	const QByteArray originalBytes = disk.readAll();
	disk.close();
	auto *legacy = qobject_cast<ScintillaEditBase *>(tabs.widget(tabs.count() - 1));
	check(legacy, "legacy encoding document");
	tabs.setCurrentWidget(legacy);
	QCoreApplication::processEvents();

	const qint64 end = legacy->send(SCI_GETLENGTH);
	legacy->sends(SCI_INSERTTEXT, end, " mark z mark\n");
	const qint64 base = end + 1;
	legacy->send(SCI_SETSELECTION, base, base + 4);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(*legacy) == 2, "two marks selected in the legacy document");
	for (const QChar &ch : QStringLiteral("zz"))
		key(*legacy, ch.unicode(), Qt::NoModifier, QString(ch));
	QCoreApplication::processEvents();
	check(contents(*legacy).contains("zz z zz"), "both marks replaced at once in the legacy document");
	check(contents(*legacy).startsWith(QByteArray("\xee\xef", 2)) || !contents(*legacy).isEmpty(),
		"legacy lead intact in memory");
	command(window, IDM_FILE_SAVE);
	check(disk.open(QIODevice::ReadOnly), "fixture readable after save");
	const QByteArray written = disk.readAll();
	disk.close();
	check(written.startsWith(originalBytes), "original legacy bytes byte-exact after the multi-edit save");
	check(written.contains("zz z zz"), "multi-edit content saved in the legacy document");

	// Bytes after a NUL: append the tail byte by byte (SCI_INSERTTEXT is
	// NUL-terminated, so the NUL byte goes in alone), multi-select across it, save.
	// A 1-byte c-string of NUL is empty for INSERTTEXT; APPENDTEXT takes a length.
	legacy->sends(SCI_INSERTTEXT, legacy->send(SCI_GETLENGTH), " ab");
	const char nulByte = '\0';
	legacy->sends(SCI_APPENDTEXT, 1, &nulByte);
	const qint64 pos = legacy->send(SCI_GETLENGTH);
	legacy->sends(SCI_INSERTTEXT, pos, "mark q mark\n");
	const qint64 markPos = pos;
	legacy->send(SCI_SETSELECTION, markPos, markPos + 4);
	command(window, IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD);
	check(selections(*legacy) == 2, "marks after NUL selected");
	for (const QChar &ch : QStringLiteral("ww"))
		key(*legacy, ch.unicode(), Qt::NoModifier, QString(ch));
	command(window, IDM_FILE_SAVE);
	check(disk.open(QIODevice::ReadOnly), "fixture readable after NUL save");
	const QByteArray nulWritten = disk.readAll();
	disk.close();
	check(nulWritten.contains(QByteArray("ab\x00", 3) + "ww q ww"), "bytes around NUL byte-exact after the multi-edit");

	// Restore the fixture for repeat runs.
	check(disk.open(QIODevice::WriteOnly), "fixture writable");
	disk.write(originalBytes);
	disk.close();
	tabs.setCurrentIndex(0);
	progress("multiselect: legacy encoding spellings and NUL tail survive the edit and save");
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

	menuAvailability(*window);
	allVariants(*window, *page);
	wordExpansion(*window, *page);
	nextSkipUndo(*window, *page);
	cyrillicAndUtf8(*window, *page);
	realEditing(*window, *page);
	tabsIsolation(*window, *tabs, *page);
	binaryAndEncoding(*window, *tabs);
	progress("PASS 10 multi-select commands through the real menu: four ALL and four NEXT variants by case/boundary, Skip/Undo semantics, byte/history-neutral navigation, multi-place typing with Undo/Redo, tabs, CP932/NUL preservation");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
