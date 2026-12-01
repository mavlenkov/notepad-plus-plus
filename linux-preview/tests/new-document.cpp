#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../../lexilla/include/SciLexer.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QInputMethodEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QRadioButton>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <cstdio>
#include <functional>

namespace {
void check(bool passed, const char *what)
{
	if (!passed)
		qFatal("New Document: %s", what);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *entry : window.findChildren<QAction *>())
		if (entry->data().toInt() == id && qobject_cast<QMenu *>(entry->parent()))
			return *entry;
	qFatal("New Document: missing menu command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	check(item.isEnabled(), "menu command enabled");
	item.trigger();
	QApplication::processEvents();
}

ScintillaEditBase &current(QTabWidget &tabs)
{
	check(tabs.currentWidget(), "an editor tab is active");
	return *static_cast<ScintillaEditBase *>(tabs.currentWidget());
}

ScintillaEditBase &newTab(QTabWidget &tabs)
{
	const int count = tabs.count();
	auto &old = current(tabs);
	tabs.window()->activateWindow();
	old.setFocus();
	QApplication::processEvents();
	QTest::keyClick(&old, Qt::Key_N, Qt::ControlModifier);
	QApplication::processEvents();
	check(tabs.count() == count + 1 && tabs.currentWidget() != &old, "Ctrl+N adds an independent new tab");
	return current(tabs);
}

struct Format { int eol, encodingCommand, languageCommand; const char *charset; };
constexpr Format normal{SC_EOL_LF, IDM_FORMAT_AS_UTF_8, IDM_LANG_TEXT, "UTF-8"};
constexpr Format archive{SC_EOL_CR, IDM_FORMAT_WIN_1251, IDM_LANG_RUST, "Windows-1251"};
constexpr Format unicode{SC_EOL_CRLF, IDM_FORMAT_UTF_16LE, IDM_LANG_PYTHON, "UTF-16 LE BOM"};

void checkDraft(QMainWindow &window, ScintillaEditBase &editor, Format expected)
{
	auto *status = window.findChild<QLabel *>("statusCharset");
	check(editor.send(SCI_GETLENGTH) == 0 && !editor.send(SCI_CANUNDO) && !window.isWindowModified(), "blank editor is clean and has no undo history");
	check(editor.send(SCI_GETEOLMODE) == expected.eol, "new document uses the requested input line ending");
	check(status && status->text() == expected.charset && action(window, expected.encodingCommand).isChecked(), "encoding status and menu choice match the draft");
	check(action(window, expected.languageCommand).isChecked(), "the default syntax is selected in the Language menu");
	if (expected.languageCommand != IDM_LANG_TEXT)
		check(editor.send(SCI_GETLEXER) == (expected.languageCommand == IDM_LANG_RUST ? SCLEX_RUST : SCLEX_PYTHON), "the selected lexer is installed in Scintilla");
}

template <typename T>
T &control(QWidget &page, const char *name)
{
	auto *item = page.findChild<T *>(name);
	if (!item || !item->isVisible())
		qFatal("New Document: missing visible control %s", name);
	return *item;
}

QString pageTitle()
{
	const auto language = qEnvironmentVariable("NPP_UI_LANGUAGE");
	if (language == "russian") return QStringLiteral("Новый Документ");
	if (language == "german") return QStringLiteral("Neues Dokument");
	return QStringLiteral("New Document");
}

void preferences(QMainWindow &window, const std::function<void(QWidget &)> &use)
{
	QTimer::singleShot(0, [&] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		check(dialog, "Preferences opened");
		auto *list = dialog->findChild<QListWidget *>();
		auto *pages = dialog->findChild<QStackedWidget *>();
		check(list && pages, "Preferences category list and page stack");
		const auto matches = list->findItems(pageTitle(), Qt::MatchExactly);
		check(matches.size() == 1, "the original localized category is present once");
		list->setCurrentItem(matches.first());
		QApplication::processEvents();
		auto &page = control<QWidget>(*dialog, "newDocumentPreferences");
		check(pages->currentWidget() == &page, "the selected category displays New Document preferences");
		use(page);
		dialog->accept();
	});
	command(window, IDM_SETTING_PREFERENCE);
}

void selectData(QComboBox &combo, int value)
{
	const int index = combo.findData(value);
	check(combo.isEnabled() && index >= 0, "requested list entry is available");
	combo.setCurrentIndex(index);
}

void archiveSettings(QMainWindow &window, bool restart)
{
	preferences(window, [&](QWidget &page) {
		auto &codePages = control<QComboBox>(page, "newDocumentCodePage");
		auto &languages = control<QComboBox>(page, "newDocumentLanguage");
		auto &other = control<QRadioButton>(page, "newDocumentOtherEncoding");
		auto &apply = control<QCheckBox>(page, "newDocumentOpenAnsiAsUtf8");
		auto &extra = control<QCheckBox>(page, "newDocumentAddOnStartup");
		auto &titles = control<QCheckBox>(page, "newDocumentUseContentAsTabName");
		check(codePages.count() == 46 && codePages.itemData(0) == 1250 && codePages.itemData(45) == 20866,
			"the regional encoding list retains the upstream order");
		check(languages.itemData(0) == IDM_LANG_TEXT && languages.findData(IDM_LANG_RUST) > 0 && languages.findData(IDM_LANG_PYTHON) > 0,
			"normal text comes first and the lexer choices carry command IDs");
		check(!control<QRadioButton>(page, "newDocumentAnsi").isEnabled() && !apply.isEnabled(), "a UTF-8 regional locale disables both system ANSI controls");
		if (!restart)
		{
			check(control<QRadioButton>(page, "newDocumentLf").isChecked() && control<QRadioButton>(page, "newDocumentUtf8").isChecked()
				&& languages.currentData() == IDM_LANG_TEXT && !other.isChecked() && !codePages.isEnabled() && codePages.currentIndex() == -1,
				"fresh Linux profile starts with LF, UTF-8 and normal text");
			check(!extra.isChecked() && !titles.isChecked(), "the two document options default to off");
			control<QRadioButton>(page, "newDocumentCr").click();
			other.click();
			selectData(codePages, 1251);
			selectData(languages, IDM_LANG_RUST);
			extra.click();
			titles.click();
			return;
		}
		check(control<QRadioButton>(page, "newDocumentCr").isChecked() && other.isChecked() && codePages.currentData() == 1251
			&& languages.currentData() == IDM_LANG_RUST && extra.isChecked() && titles.isChecked(), "explicit format, default lexer and both options survive a new process");
		control<QRadioButton>(page, "newDocumentCrLf").click();
		control<QRadioButton>(page, "newDocumentUtf16Le").click();
		check(!other.isChecked() && !codePages.isEnabled(), "a Unicode preset disables the regional encoding list");
		selectData(languages, IDM_LANG_PYTHON);
		extra.click();
		titles.click();
	});
}

void ansiSettings(QMainWindow &window)
{
	preferences(window, [&](QWidget &page) {
		auto &utf8 = control<QRadioButton>(page, "newDocumentUtf8");
		auto &ansi = control<QRadioButton>(page, "newDocumentAnsi");
		auto &apply = control<QCheckBox>(page, "newDocumentOpenAnsiAsUtf8");
		check(utf8.isChecked() && ansi.isEnabled() && apply.isEnabled() && apply.isChecked(), "CP1251 locale allows applying UTF-8 to opened ANSI files by default");
		control<QRadioButton>(page, "newDocumentUtf8Bom").click();
		check(!apply.isChecked() && !apply.isEnabled(), "leaving UTF-8 clears the dependent option");
		utf8.click();
		check(apply.isEnabled() && !apply.isChecked(), "returning to UTF-8 enables the option without restoring its check");
		apply.click();
		ansi.click();
		check(ansi.isChecked() && !apply.isEnabled() && !apply.isChecked(), "the ANSI default clears the UTF-8-only option");
	});
}

void type(ScintillaEditBase &editor, const QString &string)
{
	QInputMethodEvent event;
	event.setCommitString(string);
	QApplication::sendEvent(&editor, &event);
}

void saveText(QMainWindow &window, ScintillaEditBase &editor, const QString &lastLine, const QByteArray &bytes, const QString &suffix)
{
	QTemporaryDir dir(QDir::current().filePath("new-document-XXXXXX"));
	check(dir.isValid(), "private fixture directory");
	const auto path = dir.filePath("output." + suffix);
	editor.setFocus();
	type(editor, QStringLiteral("Я"));
	QTest::keyClick(&editor, Qt::Key_Return);
	type(editor, lastLine);
	check(window.isWindowModified(), "typing marks the draft dirty");
	QTimer::singleShot(0, [&] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(dialog, "Save As displays the file picker");
		control<QLineEdit>(*dialog, "fileNameEdit").setText(path);
		QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
	});
	command(window, IDM_FILE_SAVEAS);
	QFile output(path);
	check(output.open(QIODevice::ReadOnly) && output.readAll() == bytes && window.windowFilePath() == path && !window.isWindowModified(),
		"Save As writes the typed characters, configured EOL and exact encoding signature");
	// Close while this named file still exists so file-state detection also observes the real case.
	command(window, IDM_FILE_CLOSEALL_BUT_CURRENT);
	command(window, IDM_FILE_CLOSE);
}

void verify(QMainWindow &window)
{
	const auto stage = qEnvironmentVariable("PREVIEW_NEW_DOCUMENT_STAGE");
	const bool restart = stage == "restart";
	const bool ansi = stage == "ansi";
	check(restart || ansi || stage == "setup", "runner supplied a valid stage");
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 1, "a blank tab opened at startup");
	auto &old = current(*tabs);
	const Format initial = restart ? archive : normal;
	checkDraft(window, old, initial);
	if (ansi) ansiSettings(window);
	else archiveSettings(window, restart);
	check(tabs->currentWidget() == &old, "changing preferences retains the already open empty tab");
	checkDraft(window, old, initial);
	const Format expected = ansi ? Format{SC_EOL_LF, IDM_FORMAT_ANSI, IDM_LANG_TEXT, "ANSI"} : (restart ? unicode : archive);
	auto &fresh = newTab(*tabs);
	checkDraft(window, fresh, expected);
	if (restart)
		saveText(window, fresh, QStringLiteral("🌍"), QByteArray::fromHex("fffe2f040d000a003cd80ddf"), "py");
	else
		saveText(window, fresh, QStringLiteral("ё"), QByteArray::fromHex(ansi ? "df0ab8" : "df0db8"), ansi ? "txt" : "rs");
	check(tabs->count() == 1, "closing the last named tab creates one empty tab");
	checkDraft(window, current(*tabs), expected);
	std::printf("PASS %s New Document %s: preferences, existing draft, Ctrl+N, lexer, real Save As and last-tab replacement\n",
		qPrintable(qEnvironmentVariable("NPP_UI_LANGUAGE")), qPrintable(stage));
	qApp->quit();
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
			{
				verify(*window);
				return;
			}
		qFatal("New Document: missing main window");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
