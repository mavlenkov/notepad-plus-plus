// Behavioural regression of the original Windows Unicode regex semantics in
// the user-facing Find/Replace routes: current document, all opened documents,
// files on disk and saved Windows-format macros.
#include "menuCmdID.h"
#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>
#include <tuple>
#include <unistd.h>

namespace {

void check(bool ok, const QString &message)
{
	if (!ok)
		qFatal("regex-unicode [%s]: %s", qgetenv("PREVIEW_REGEX_STAGE").constData(), qPrintable(message));
}

template <typename T>
T &control(QObject &owner, const char *name)
{
	auto *item = owner.findChild<T *>(name);
	check(item, "missing control " + QString::fromLatin1(name));
	return *item;
}

template <typename Condition>
void waitUntil(Condition done, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!done())
	{
		check(clock.elapsed() < 7000, reason);
		QEventLoop turn;
		QTimer::singleShot(10, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

void pump(int turns = 30)
{
	for (int i = 0; i < turns; ++i)
		QCoreApplication::processEvents();
}

struct Editor
{
	QMainWindow &window;
	QTabWidget &tabs;
	ScintillaEditBase &page;

	QAction &action(int id) const
	{
		for (auto *item : window.findChildren<QAction *>())
			if (item->data().toInt() == id && qobject_cast<QMenu *>(item->parent()))
				return *item;
		qFatal("regex-unicode: missing menu action %d", id);
	}

	void run(int id) const
	{
		action(id).trigger();
		pump();
	}

	QByteArray text() const
	{
		return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
	}

	void reset(const QByteArray &content) const
	{
		page.send(SCI_SETREADONLY, 0);
		page.send(SCI_SETUNDOCOLLECTION, 0);
		page.send(SCI_CLEARALL);
		page.sends(SCI_ADDTEXT, content.size(), content.constData());
		page.send(SCI_EMPTYUNDOBUFFER);
		page.send(SCI_SETSAVEPOINT);
		page.send(SCI_SETUNDOCOLLECTION, 1);
		page.send(SCI_SETSEL, 0, 0);
		pump(3);
	}

	void resetText(const QString &text, const char *eol = "\r\n") const
	{
		reset(QString(text).replace("\n", QString::fromLatin1(eol)).toUtf8());
	}
};

QByteArray utf8Line(const QString &text, const char *eol = "\r\n")
{
	QString converted = QString(text).replace("\n", QString::fromLatin1(eol));
	converted += QString::fromLatin1(eol);
	return converted.toUtf8();
}

struct FindControls
{
	QDialog &dialog;
	QComboBox &what = control<QComboBox>(dialog, "findWhat");
	QComboBox &with = control<QComboBox>(dialog, "replaceWith");
	QRadioButton &normal = control<QRadioButton>(dialog, "searchModeNormal");
	QRadioButton &extended = control<QRadioButton>(dialog, "searchModeExtended");
	QRadioButton &regex = control<QRadioButton>(dialog, "searchModeRegex");
	QPushButton &replaceAll = control<QPushButton>(dialog, "replaceAll");
	QPushButton &replaceAllOpen = control<QPushButton>(dialog, "replaceAllOpened");
	QPushButton &replaceInFiles = control<QPushButton>(dialog, "replaceInFiles");
	QPushButton &findNext = control<QPushButton>(dialog, "findNext");
	QComboBox &filters = control<QComboBox>(dialog, "findFilters");
	QComboBox &directory = control<QComboBox>(dialog, "findDirectory");
	QLabel &status = control<QLabel>(dialog, "findStatus");
	QCheckBox &selection = control<QCheckBox>(dialog, "inSelection");
	QCheckBox &backwards = control<QCheckBox>(dialog, "backwardDirection");
	QCheckBox &matchCase = control<QCheckBox>(dialog, "matchCase");
	QCheckBox &wrap = control<QCheckBox>(dialog, "wrapAround");

	explicit FindControls(QDialog &owner) : dialog(owner) {}

	void fill(const QString &needle, const QString &insert, QRadioButton &mode)
	{
		what.setEditText(needle);
		with.setEditText(insert);
		mode.click();
		pump();
	}

	void replaceNow(const QString &needle, const QString &insert)
	{
		fill(needle, insert, regex);
		replaceAll.click();
		pump();
	}
};

FindControls openReplace(Editor &e)
{
	e.run(IDM_SEARCH_REPLACE);
	auto &dialog = control<QDialog>(e.window, "findDialog");
	waitUntil([&] { return dialog.isVisible(); }, "Replace dialog opens through the menu route");
	return FindControls(dialog);
}

FindControls openFiles(Editor &e)
{
	e.run(IDM_SEARCH_FINDINFILES);
	auto &dialog = control<QDialog>(e.window, "findDialog");
	waitUntil([&] { return dialog.isVisible(); }, "Find in Files dialog opens through the menu route");
	return FindControls(dialog);
}

void expectText(Editor &e, const QString &expected, const QString &what)
{
	const auto actual = e.text();
	check(actual == utf8Line(expected), what + " — actual: " + QString::fromUtf8(actual));
}

void writeFile(const QString &path, const QByteArray &bytes)
{
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	check(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "fixture opens for writing: " + path);
	check(file.write(bytes) == bytes.size(), "fixture write is complete: " + path);
}

QByteArray readFile(const QString &path)
{
	QFile file(path);
	check(file.open(QIODevice::ReadOnly), "fixture opens for reading: " + path);
	return file.readAll();
}

void acceptModal(const char *objectName, bool &answered)
{
	QTimer::singleShot(20, qApp, [objectName, &answered] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		check(box && box->objectName() == objectName, "expected modal confirmation " + QString::fromLatin1(objectName));
		answered = true;
		box->button(QMessageBox::Ok)->click();
	});
}

void interactiveDocumentChecks(Editor &e)
{
	const QByteArray originalBytes = readFile(QStringLiteral("regexwords.txt"));
	const QString original = QStringLiteral("Latin_42 Привет мир Δείγμα 和文 —!?");
	e.reset(utf8Line(original));
	auto find = openReplace(e);

	// The exact reported defect: a UTF-8 BOM/CRLF document, one regex Replace All,
	// one Undo and Save. Every script is one \w word, while punctuation stays.
	find.replaceNow(QStringLiteral("\\w+"), QStringLiteral("X"));
	expectText(e, QStringLiteral("X X X X X —!?"), "multilingual Replace All result");
	check(find.status.text().contains('5'), "Replace All counts five Unicode words: " + find.status.text());
	check(e.page.send(SCI_GETMODIFY), "replacement leaves the document dirty");
	// Saving the replaced state first makes the following Undo cross the save
	// point, so the second Save really writes instead of being a clean no-op.
	e.run(IDM_FILE_SAVE);
	waitUntil([&] { return !e.page.send(SCI_GETMODIFY); }, "Ctrl+S saves the replaced document");
	check(readFile(QStringLiteral("regexwords.txt")) == QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("X X X X X —!?")),
		"Save writes the replaced text with exact BOM and CRLF bytes");
	e.run(IDM_EDIT_UNDO);
	expectText(e, original, "one Undo restores the multilingual original");
	check(e.page.send(SCI_GETMODIFY), "Undo across the save point is dirty and therefore saveable");
	e.run(IDM_FILE_SAVE);
	waitUntil([&] { return !e.page.send(SCI_GETMODIFY); }, "Ctrl+S saves the restored original");
	check(readFile(QStringLiteral("regexwords.txt")) == originalBytes, "Undo+Save restores the exact BOM and CRLF bytes");

	struct Case {
		QString input, needle, insert, expected;
		const char *name;
	};
	const Case cases[] = {
		{QStringLiteral("βeta 和文 123."), QStringLiteral("\\w+"), QStringLiteral("X"), QStringLiteral("X X X."), "mixed Greek/CJK/decimal word runs"},
		{QStringLiteral("café naïve Ångström façade"), QStringLiteral("\\w+"), QStringLiteral("X"), QStringLiteral("X X X X"), "Latin letters with diacritics"},
		{QStringLiteral("١٢٣ ۱۲۳ १२३ ４５²"), QStringLiteral("\\w+"), QStringLiteral("X"), QStringLiteral("X X X X²"), "non-ASCII decimal digits, excluding superscript two"},
		{QStringLiteral("Привет-mundo Δείγμα-和文"), QStringLiteral("(\\w+)-(\\w+)"), QStringLiteral("$2/$1"), QStringLiteral("mundo/Привет 和文/Δείγμα"), "groups and numeric backreferences in replacement"},
		{QStringLiteral("xβeta βeta"), QStringLiteral("\\bβeta\\b"), QStringLiteral("X"), QStringLiteral("xβeta X"), "Unicode word boundaries do not split inside a word"},
		{QStringLiteral("é,ß;+"), QStringLiteral("\\w"), QStringLiteral("X"), QStringLiteral("X,X;+"), "punctuation and symbols are not word characters"},
		{QStringLiteral("a b c"), QStringLiteral("\\w\\s+\\w"), QStringLiteral("X"), QStringLiteral("X c"), "Unicode whitespace in regex classes"},
		{QStringLiteral("CAFÉ café"), QStringLiteral("café"), QStringLiteral("X"), QStringLiteral("X X"), "case-insensitive Unicode folding"},
	};
	for (const auto &test : cases)
	{
		e.reset(utf8Line(test.input));
		find.matchCase.setChecked(false);
		find.replaceNow(test.needle, test.insert);
		expectText(e, test.expected, QString::fromLatin1(test.name));
	}

	// Win32 CT_CTYPE1 keeps the historical ASCII punctuation boundary: + and $
	// are punctuation even though Unicode calls them math/currency symbols. The
	// graph class is the resulting alpha|digit|punct composite, so Unicode
	// symbols and combining marks outside that boundary are not graph either.
	QString asciiPunctuation;
	for (char32_t u = 0x21; u <= 0x7e; ++u)
		if (!QChar::isLetterOrNumber(u))
			asciiPunctuation.append(QChar(u));
	check(asciiPunctuation.size() == 32, "ASCII punctuation sweep covers 32 printable non-alphanumeric bytes");
	for (const auto &pattern : {QStringLiteral("[[:punct:]]"), QStringLiteral("[[:graph:]]")})
	{
		e.reset(utf8Line(asciiPunctuation));
		find.replaceNow(pattern, QStringLiteral("X"));
		expectText(e, QString(asciiPunctuation.size(), u'X'), "ASCII printable punctuation sweep for " + pattern);
	}

	const QStringList matrixChars{
		QStringLiteral("A"), QStringLiteral("Ж"), QStringLiteral("汉"), QStringLiteral("é"), QStringLiteral("_"),
		QStringLiteral("١"), QStringLiteral("９"), QStringLiteral("!"), QStringLiteral("—"), QStringLiteral("+"),
		QStringLiteral("$"), QStringLiteral("€"), QStringLiteral("∑"), QStringLiteral(" "), QStringLiteral("\t"),
		QStringLiteral("\u00a0"), QStringLiteral("\u0301"), QStringLiteral("\u200d"), QStringLiteral("😀"), QStringLiteral("𐐀")};
	const auto matrixInput = matrixChars.join(u'\n');
	const bool punctMatch[] = {false, false, false, false, true, false, false, true, true, true,
		true, false, false, false, false, false, false, false, false, false};
	const bool graphMatch[] = {true, true, true, true, true, true, true, true, true, true,
		true, false, false, false, false, false, false, false, false, false};
	for (const auto &[pattern, matches, count] : {
			std::tuple{QStringLiteral("[[:punct:]]"), static_cast<const bool *>(punctMatch), 5},
			std::tuple{QStringLiteral("[[:graph:]]"), static_cast<const bool *>(graphMatch), 11}})
	{
		QStringList expectedChars;
		for (int i = 0; i < matrixChars.size(); ++i)
			expectedChars.append(matches[i] ? QStringLiteral("X") : matrixChars[i]);
		e.reset(utf8Line(matrixInput));
		find.replaceNow(pattern, QStringLiteral("X"));
		expectText(e, expectedChars.join(u'\n'), "20-character Windows matrix for " + pattern);
		check(find.status.text().contains(QString::number(count)), "matrix replacement count for " + pattern + ": " + find.status.text());
	}

	// The compact reproduction from acceptance: every ASCII punctuation byte in
	// A+$!A is replaced, then one Undo restores the editable buffer exactly.
	const QString compactInput = QStringLiteral("A+$!A");
	e.reset(utf8Line(compactInput));
	find.replaceNow(QStringLiteral("[[:punct:]]"), QStringLiteral("X"));
	expectText(e, QStringLiteral("AXXXA"), "compact [[:punct:]] reproduction includes + and $");
	e.run(IDM_EDIT_UNDO);
	expectText(e, compactInput, "one Undo restores the compact POSIX-class replacement");

	// In-selection replacement uses byte positions of the original UTF-8 text:
	// only the selected first two Cyrillic words change, the third remains intact.
	const QString selectionInput = QStringLiteral("Привет мир Привет");
	e.reset(utf8Line(selectionInput));
	const auto inputBytes = utf8Line(selectionInput);
	const auto firstEnd = inputBytes.indexOf(QStringLiteral(" Привет").toUtf8(), 1);
	check(firstEnd > 0, "selection fixture has a repeated Cyrillic word");
	e.page.send(SCI_SETSEL, 0, firstEnd);
	// Reopening the dialog with the selection already present is the ordinary
	// user route that enables the scope checkbox; then checking it is the user's
	// explicit choice even though this short fixture is below the auto-check threshold.
	find.dialog.close();
	pump();
	e.page.send(SCI_SETSEL, 0, firstEnd);
	e.run(IDM_SEARCH_REPLACE);
	waitUntil([&] { return find.dialog.isVisible(); }, "Replace dialog reopens over the existing selection");
	check(find.selection.isEnabled(), "In selection is enabled for the pre-existing selection");
	find.selection.setChecked(true);
	find.replaceNow(QStringLiteral("\\w+"), QStringLiteral("X"));
	expectText(e, QStringLiteral("X X Привет"), "regex Replace All inside a byte-based UTF-8 selection");
	find.selection.setChecked(false);

	// The read-only refusal path must not depend on the ASCII/Unicode class of the needle.
	e.reset(utf8Line(original));
	e.page.send(SCI_SETREADONLY, 1);
	find.replaceNow(QStringLiteral("\\w+"), QStringLiteral("X"));
	expectText(e, original, "read-only buffer refuses Unicode regex replacement unchanged");
	e.page.send(SCI_SETREADONLY, 0);

	// Normal mode remains literal, including a dot that would be special in regex mode.
	e.reset(utf8Line(QStringLiteral("A.B ACB")));
	find.fill(QStringLiteral("A.B"), QStringLiteral("X"), find.normal);
	find.replaceAll.click();
	pump();
	expectText(e, QStringLiteral("X ACB"), "normal mode stays literal next to regex mode");

	// Extended mode still interprets numeric escapes in both fields.
	e.reset(utf8Line(QStringLiteral("AB")));
	find.fill(QStringLiteral("\\x42"), QStringLiteral("\\x58"), find.extended);
	find.replaceAll.click();
	pump();
	expectText(e, QStringLiteral("AX"), "extended mode keeps numeric escape semantics");

	// Find All uses the shared match-enumeration route feeding Search Results,
	// not the replacement loop: the same Unicode classes must apply there too.
	e.reset(utf8Line(original));
	find.dialog.close();
	pump();
	e.run(IDM_SEARCH_FIND);
	waitUntil([&] { return find.dialog.isVisible(); }, "Find dialog opens for the shared enumeration route");
	find.fill(QStringLiteral("\\w+"), QStringLiteral("X"), find.regex);
	control<QPushButton>(find.dialog, "findAllCurrent").click();
	pump(80);
	check(find.status.text().contains('5'), "Find All enumerates five Unicode words: " + find.status.text());
	find.dialog.close();
	pump();
	e.run(IDM_SEARCH_REPLACE);
	waitUntil([&] { return find.dialog.isVisible(); }, "Replace dialog reopens after Find All");

	// The Function List panel may hold the same Unicode regex locale internally;
	// replacing through the user route must behave identically with it visible.
	e.run(IDM_VIEW_FUNC_LIST);
	pump(60);
	e.reset(utf8Line(original));
	find.replaceNow(QStringLiteral("\\w+"), QStringLiteral("X"));
	expectText(e, QStringLiteral("X X X X X —!?"), "Unicode replacement with the Function List panel open");
	e.run(IDM_VIEW_FUNC_LIST);
	pump(30);

	// Replace All in All Opened Documents covers both real tabs, counts every
	// occurrence and keeps an independent undo chain in each document.
	auto *secondTabsWidget = e.tabs.widget(1);
	auto *second = qobject_cast<ScintillaEditBase *>(secondTabsWidget);
	check(second, "second opened document exists");
	e.reset(utf8Line(original));
	second->send(SCI_SETREADONLY, 0);
	second->send(SCI_SETUNDOCOLLECTION, 0);
	second->send(SCI_CLEARALL);
	const auto secondOriginal = utf8Line(QStringLiteral("βeta 和文 123."));
	second->sends(SCI_ADDTEXT, secondOriginal.size(), secondOriginal.constData());
	second->send(SCI_EMPTYUNDOBUFFER);
	second->send(SCI_SETSAVEPOINT);
	second->send(SCI_SETUNDOCOLLECTION, 1);
	// An unsaved typed prefix makes the second buffer genuinely dirty: the batch
	// route must use those in-memory edits and must not silently save or clean it.
	second->sends(SCI_INSERTTEXT, 0, "draft ");
	check(second->send(SCI_GETMODIFY), "second opened document starts dirty");
	find.fill(QStringLiteral("\\w+"), QStringLiteral("X"), find.regex);
	bool answered = false;
	acceptModal("replaceInOpenDocsConfirm", answered);
	find.replaceAllOpen.click();
	waitUntil([&] { return answered && !QApplication::activeModalWidget(); }, "opened-documents confirmation completes");
	expectText(e, QStringLiteral("X X X X X —!?"), "first document replaced through opened-documents route");
	const QByteArray secondResult {reinterpret_cast<const char *>(second->send(SCI_GETCHARACTERPOINTER)), second->send(SCI_GETLENGTH)};
	check(secondResult == utf8Line(QStringLiteral("X X X X.")), "second opened document replaced through opened-documents route");
	check(find.status.text().contains('9'), "opened-documents route counts nine Unicode replacements: " + find.status.text());
	check(e.page.send(SCI_CANUNDO) && second->send(SCI_CANUNDO), "each opened document keeps its replacement undo chain");
	check(second->send(SCI_GETMODIFY), "replacement in the dirty opened document does not silently save or clean it");
	find.dialog.close();
	pump();
	std::puts("PASS regex Unicode interactive document routes");
	fflush(stdout);
}

void fileChecks(Editor &e)
{
	const QString folder = QDir::current().absoluteFilePath(QStringLiteral("unicode-targets"));
	const QString firstPath = folder + QStringLiteral("/первый.txt");
	const QString secondPath = folder + QStringLiteral("/второй.txt");
	const QByteArray firstOriginal = QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("Latin_42 Привет мир Δείγμα 和文 —!?"));
	const QByteArray secondOriginal = utf8Line(QStringLiteral("βeta 和文 123."), "\n");
	writeFile(firstPath, firstOriginal);
	writeFile(secondPath, secondOriginal);

	auto find = openFiles(e);
	find.fill(QStringLiteral("\\w+"), QStringLiteral("X"), find.regex);
	find.filters.setEditText(QStringLiteral("*.txt"));
	find.directory.setEditText(folder);
	bool answered = false;
	acceptModal("replaceInFilesConfirm", answered);
	find.replaceInFiles.click();
	waitUntil([&] { return answered && !QApplication::activeModalWidget() && !find.status.text().isEmpty(); },
		"replace-in-files confirmation and worker complete");
	const QByteArray firstExpected = QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("X X X X X —!?"));
	const QByteArray secondExpected = utf8Line(QStringLiteral("X X X."), "\n");
	check(readFile(firstPath) == firstExpected, "replace-in-files preserves BOM/CRLF exactly");
	check(readFile(secondPath) == secondExpected, "replace-in-files preserves LF and surrounding punctuation exactly");
	check(find.status.text().contains('8'), "replace-in-files counts eight Unicode replacements: " + find.status.text());
	find.dialog.close();
	pump();

	// The same POSIX class semantics apply to real disk writes: both files keep
	// their BOM while one uses CRLF and the other LF, and +/$ are replaced.
	const QString classFolder = QDir::current().absoluteFilePath(QStringLiteral("unicode-class-targets"));
	const QString crlfPath = classFolder + QStringLiteral("/классы-crlf.txt");
	const QString lfPath = classFolder + QStringLiteral("/классы-lf.txt");
	writeFile(crlfPath, QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("A+$!A")));
	writeFile(lfPath, QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("A+$!A"), "\n"));
	auto classFind = openFiles(e);
	classFind.fill(QStringLiteral("[[:punct:]]"), QStringLiteral("X"), classFind.regex);
	classFind.filters.setEditText(QStringLiteral("*.txt"));
	classFind.directory.setEditText(classFolder);
	answered = false;
	acceptModal("replaceInFilesConfirm", answered);
	classFind.replaceInFiles.click();
	waitUntil([&] { return answered && !QApplication::activeModalWidget() && !classFind.status.text().isEmpty(); },
		"POSIX-class replace-in-files confirmation and worker complete");
	check(readFile(crlfPath) == QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("AXXXA")),
		"POSIX-class file replacement preserves BOM/CRLF exactly");
	check(readFile(lfPath) == QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("AXXXA"), "\n"),
		"POSIX-class file replacement preserves BOM/LF exactly");
	check(classFind.status.text().contains('6'), "POSIX-class replace-in-files counts six replacements: " + classFind.status.text());
	classFind.dialog.close();
	pump();
	std::puts("PASS regex Unicode replace-in-files route");
	fflush(stdout);
}

QAction *macroAction(Editor &e, const QString &name)
{
	for (auto *menu : e.window.findChildren<QMenu *>())
		for (auto *item : menu->actions())
			if (item->text() == name)
				return item;
	qFatal("regex-unicode: missing saved macro %s", qPrintable(name));
}

void macroChecks(Editor &e)
{
	const QByteArray original = utf8Line(QStringLiteral("Latin_42 Привет мир Δείγμα 和文 —!?"));
	e.reset(original);
	macroAction(e, QStringLiteral("unicode-current-regex"))->trigger();
	pump(80);
	expectText(e, QStringLiteral("X X X X X —!?"), "Windows-format current-document macro replays Unicode regex");
	e.page.send(SCI_UNDO);
	check(e.text() == original, "one Undo reverts the current-document macro replacement");

	bool answered = false;
	acceptModal("replaceInFilesConfirm", answered);
	macroAction(e, QStringLiteral("unicode-files-regex"))->trigger();
	waitUntil([&] { return answered && !QApplication::activeModalWidget(); }, "Windows-format file macro confirmation completes");
	const QString root = QStringLiteral("unicode-macro-targets");
	const QByteArray firstExpected = QByteArray("\xef\xbb\xbf") + utf8Line(QStringLiteral("X X X X X —!?"));
	const QByteArray secondExpected = utf8Line(QStringLiteral("X X X."), "\n");
	const auto firstActual = readFile(root + QStringLiteral("/Первый.txt"));
	check(firstActual == firstExpected, "Windows-format file macro preserves BOM/CRLF exactly — actual hex " + firstActual.toHex());
	const auto secondActual = readFile(root + QStringLiteral("/Второй.txt"));
	check(secondActual == secondExpected, "Windows-format file macro preserves LF exactly — actual hex " + secondActual.toHex());
	std::puts("PASS regex Unicode Windows-format macro playback");
	fflush(stdout);
}

void verify()
{
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(widget))
		{
			auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
			check(tabs && tabs->count() >= 1, "document tabs exist");
			// The file-opening order leaves the last command-line document active;
			// the byte-exact save checks below intentionally bind to the first tab.
			tabs->setCurrentIndex(0);
			pump();
			auto *page = qobject_cast<ScintillaEditBase *>(tabs->widget(0));
			check(page, "real editor");
			Editor editor{*window, *tabs, *page};
			const auto stage = qgetenv("PREVIEW_REGEX_STAGE");
			if (stage == "macro")
				macroChecks(editor);
			else if (stage == "user")
			{
				interactiveDocumentChecks(editor);
				fileChecks(editor);
			}
			else
				qFatal("regex-unicode: unknown stage %s", stage.constData());
			::_exit(0);
		}
	qFatal("regex-unicode: missing main editor window");
}

void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
