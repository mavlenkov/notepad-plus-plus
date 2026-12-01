#include "ScintillaEditBase.h"
#include "Scintilla.h"
#include "menuCmdID.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <langinfo.h>
#include <locale.h>

namespace {
void check(bool passed, const char *message)
{
	if (!passed)
		qFatal("Encodings: %s", message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *a : window.findChildren<QAction *>())
		if (a->data().toInt() == id && qobject_cast<QMenu *>(a->parent()))
			return *a;
	qFatal("Encodings: missing menu command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &a = action(window, id);
	if (!a.isEnabled())
		qFatal("Encodings: disabled command %d (%s)", id, qPrintable(a.text()));
	a.trigger();
	QApplication::processEvents();
}

QByteArray text(const ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

void append(ScintillaEditBase &editor, const QByteArray &bytes)
{
	editor.sends(SCI_APPENDTEXT, bytes.size(), bytes.constData());
	QApplication::processEvents();
}

QByteArray read(const QString &path)
{
	QFile file(path);
	check(file.open(QIODevice::ReadOnly), "read fixture");
	return file.readAll();
}

QString fixture(QTemporaryDir &dir, const QString &name, const QByteArray &bytes)
{
	const auto path = dir.filePath(name);
	QFile file(path);
	check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush(), "create fixture");
	check(file.setFileTime(QDateTime::fromSecsSinceEpoch(1500000000), QFileDevice::FileModificationTime),
		"give the fixture a known old modification time");
	return path;
}

void choose(QMainWindow &window, int commandId, const QString &path)
{
	QTimer::singleShot(0, [&] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(dialog, "requested file dialog appeared");
		auto *name = dialog->findChild<QLineEdit *>("fileNameEdit");
		check(name, "file name field");
		name->setText(path);
		QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
	});
	command(window, commandId);
}

ScintillaEditBase &open(QMainWindow &window, QTabWidget &tabs, const QString &path)
{
	choose(window, IDM_FILE_OPEN, path);
	check(window.windowFilePath() == path, "the file chosen in Open is current");
	return *static_cast<ScintillaEditBase *>(tabs.currentWidget());
}

void format(QMainWindow &window, int id, const QString &label)
{
	auto *status = window.findChild<QLabel *>("statusCharset");
	check(status && status->text() == label, "status displays the selected encoding");
	check(action(window, id).isChecked(), "the current encoding is checked in its submenu");
}

class Warnings : public QObject
{
public:
	void expect(const QString &title, QMessageBox::StandardButton button) { nextTitle = title; answer = button; }
	void received() const { check(nextTitle.isEmpty(), "expected warning appeared"); }

protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		auto *box = qobject_cast<QMessageBox *>(object);
		if (!box || event->type() != QEvent::Show)
			return false;
		if (nextTitle.isEmpty() || box->windowTitle() != nextTitle)
			qFatal("Encodings: expected '%s', saw '%s': %s", qPrintable(nextTitle), qPrintable(box->windowTitle()), qPrintable(box->text()));
		check(!box->text().isEmpty() && box->button(answer), "warning explains the operation and offers the requested response");
		nextTitle.clear();
		QTimer::singleShot(0, box->button(answer), &QAbstractButton::click);
		return false;
	}
private:
	QString nextTitle;
	QMessageBox::StandardButton answer = QMessageBox::No;
};

void menu(QMainWindow &window, bool ru)
{
	auto *cyrillic = qobject_cast<QMenu *>(action(window, IDM_FORMAT_WIN_1251).parent());
	auto *western = qobject_cast<QMenu *>(action(window, IDM_FORMAT_WIN_1252).parent());
	auto *sets = qobject_cast<QMenu *>(cyrillic->parentWidget());
	auto *encoding = sets ? qobject_cast<QMenu *>(sets->parentWidget()) : nullptr;
	check(cyrillic->title() == (ru ? "Кириллица" : "Cyrillic") && western->title() == (ru ? "Западно-Европейский" : "Western European"),
		"localized regional submenus");
	check(encoding && western->parentWidget() == sets && sets->title() == (ru ? "Кодировки" : "Character Set")
		&& encoding->title().remove('&') == (ru ? "Кодировки" : "Encoding"), "localized Encoding > Character Set hierarchy");
	check(action(window, IDM_FORMAT_CONV2_UTF_8).text() == (ru ? "Преобразовать в UTF-8 с BOM" : "Convert to UTF-8-BOM"),
		"localized conversion command");
	const auto locale = newlocale(LC_CTYPE_MASK, "", nullptr);
	const auto codeset = locale ? QByteArray(nl_langinfo_l(CODESET, locale)).toUpper().replace("-", "") : QByteArray();
	if (locale)
		freelocale(locale);
	if (codeset == "UTF8")
		check(!action(window, IDM_FORMAT_ANSI).isEnabled() && !action(window, IDM_FORMAT_CONV2_ANSI).isEnabled(),
			"a UTF-8 regional locale has no distinct ANSI mode");
	int count = 0;
	for (auto *a : sets->findChildren<QAction *>())
	{
		const int id = a->data().toInt();
		if (id >= IDM_FORMAT_ENCODE && id <= IDM_FORMAT_ENCODE_END)
		{
			check(a->isEnabled() && a->isCheckable(), "every upstream regional encoding is selectable");
			++count;
		}
	}
	check(count == 46, "all 46 regional menu entries are present");
}

void verifySystemAnsi(QMainWindow &window, QTabWidget &tabs, QTemporaryDir &dir)
{
	// In Windows-1251, the same bytes D0 AF spell РЇ when read as ANSI, and Я when read as UTF-8.
	const auto ambiguous = QByteArray::fromHex("d0af0d0a");
	const auto rawPath = fixture(dir, "read-as-ansi.txt", ambiguous);
	auto &raw = open(window, tabs, rawPath);
	format(window, IDM_FORMAT_AS_UTF_8, "UTF-8");
	check(text(raw) == "Я\r\n", "a valid UTF-8 sequence is read as Unicode before choosing ANSI");
	command(window, IDM_FORMAT_ANSI);
	format(window, IDM_FORMAT_ANSI, "ANSI");
	check(text(raw) == "РЇ\r\n" && !action(window, IDM_FORMAT_WIN_1251).isChecked() && !window.isWindowModified()
		&& read(rawPath) == ambiguous, "upper ANSI command reinterprets bytes using the regional system code page");
	command(window, IDM_FORMAT_WIN_1251);
	format(window, IDM_FORMAT_WIN_1251, "Windows-1251");
	check(!action(window, IDM_FORMAT_ANSI).isChecked() && text(raw) == "РЇ\r\n", "the explicit code page and system ANSI have distinct status and menu markers");
	command(window, IDM_FORMAT_ANSI);
	append(raw, "€!");
	const auto rawCopy = dir.filePath("upper-ansi.txt");
	choose(window, IDM_FILE_SAVEAS, rawCopy);
	check(read(rawCopy) == ambiguous + QByteArray::fromHex("8821") && read(rawPath) == ambiguous && !window.isWindowModified(),
		"Save As in ANSI mode preserves source bytes and encodes the newly typed euro in Windows-1251");

	const QByteArray unicode = "Я ё €\r\n";
	const auto unicodePath = fixture(dir, "convert-to-ansi.txt", unicode);
	auto &page = open(window, tabs, unicodePath);
	command(window, IDM_FORMAT_CONV2_ANSI);
	format(window, IDM_FORMAT_ANSI, "ANSI");
	check(text(page) == unicode && read(unicodePath) == unicode && window.isWindowModified(), "lower Convert to ANSI command keeps all Unicode characters");
	const auto converted = dir.filePath("lower-ansi.txt");
	choose(window, IDM_FILE_SAVEAS, converted);
	check(read(converted) == QByteArray::fromHex("df20b820880d0a") && read(unicodePath) == unicode && !window.isWindowModified(),
		"Save As after conversion writes the exact regional encoding and leaves the UTF-8 original intact");
	format(window, IDM_FORMAT_ANSI, "ANSI");
	std::puts("PASS system ANSI in ru_RU.cp1251: selection, conversion, status, distinct menu marker and byte-exact Save As");
}

void verify(QMainWindow &window)
{
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	const QString saveWarning = ru ? "Сохранение Текущих Изменений" : "Save Current Modification";
	const QString undoWarning = ru ? "Потеря Возможности Отката" : "Lose Undo Ability Warning";
	const QString saveFailed = ru ? "Сохранение не удалось" : "Save failed";
	Warnings warnings;
	qApp->installEventFilter(&warnings);
	auto *main = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	QTemporaryDir dir(QDir::current().filePath("encoding-case-XXXXXX"));
	check(main && sub && dir.isValid(), "editor views and private fixtures");
	if (qEnvironmentVariableIsSet("PREVIEW_TEST_SYSTEM_ANSI"))
	{
		verifySystemAnsi(window, *main, dir);
		qApp->quit();
		return;
	}
	menu(window, ru);

	const QByteArray russian = "Вечером редактор открыл старый журнал. В нём сохранились заметки о работе и письма друзей.\r\n";
	const auto cp1251 = QByteArray::fromHex("c2e5f7e5f0eeec20f0e5e4e0eaf2eef020eef2eaf0fbeb20f1f2e0f0fbe920e6f3f0ede0eb2e20"
		"c220edb8ec20f1eef5f0e0ede8ebe8f1fc20e7e0ece5f2eae820ee20f0e0e1eef2e520e820efe8f1fcece020e4f0f3e7e5e92e0d0a");
	const auto storyPath = fixture(dir, "Хроника.txt", cp1251);
	auto &story = open(window, *main, storyPath);
	format(window, IDM_FORMAT_WIN_1251, "Windows-1251");
	check(text(story) == russian && !window.isWindowModified(), "automatic Windows-1251 detection produces the full Cyrillic text");
	command(window, IDM_FORMAT_CONV2_AS_UTF_8);
	format(window, IDM_FORMAT_AS_UTF_8, "UTF-8");
	check(text(story) == russian && window.isWindowModified() && read(storyPath) == cp1251, "conversion marks the document dirty without writing");
	const auto copy = dir.filePath("unicode-copy.txt");
	choose(window, IDM_FILE_SAVECOPYAS, copy);
	check(read(copy) == russian && read(storyPath) == cp1251 && window.isWindowModified() && window.windowFilePath() == storyPath,
		"Save a Copy As writes UTF-8 and preserves the source, active name and dirty state");
	command(window, IDM_FILE_SAVE);
	check(read(storyPath) == russian && !window.isWindowModified(), "Save writes UTF-8 without BOM");
	command(window, IDM_FORMAT_CONV2_UTF_8);
	format(window, IDM_FORMAT_UTF_8, "UTF-8-BOM");
	command(window, IDM_FILE_SAVE);
	check(read(storyPath) == QByteArray::fromHex("efbbbf") + russian && !window.isWindowModified(), "UTF-8-BOM has exactly one signature and original CRLF");

	const QByteArray prefix = "Archive 1998\r\n";
	const auto raw = prefix + QByteArray::fromHex("80818898a8b8b9c0df0d0a");
	const QByteArray east = prefix + "ЂЃ€" + QByteArray::fromHex("c298") + "Ёё№АЯ\r\n";
	const QByteArray west = prefix + "€" + QByteArray::fromHex("c281") + "ˆ˜¨¸¹Àß\r\n";
	const auto rarePath = fixture(dir, "rare.txt", raw);
	auto &a = open(window, *main, rarePath);
	command(window, IDM_FORMAT_WIN_1251);
	format(window, IDM_FORMAT_WIN_1251, "Windows-1251");
	check(text(a) == east, "manual Windows-1251 handles uncommon punctuation and letters");
	command(window, IDM_FORMAT_WIN_1252);
	format(window, IDM_FORMAT_WIN_1252, "Windows-1252");
	check(text(a) == west && !action(window, IDM_FORMAT_WIN_1251).isChecked() && !window.isWindowModified() && read(rarePath) == raw
		&& QFileInfo(rarePath).lastModified().toSecsSinceEpoch() == 1500000000, "reinterpretation changes the decoding, without rewriting the original");
	const auto legacyCopy = dir.filePath("legacy-copy.txt");
	choose(window, IDM_FILE_SAVECOPYAS, legacyCopy);
	check(read(legacyCopy) == raw, "Save a Copy As reproduces the original legacy bytes");
	command(window, IDM_FORMAT_WIN_1251);
	append(a, "Ж");
	warnings.expect(saveWarning, QMessageBox::No);
	command(window, IDM_FORMAT_WIN_1252);
	warnings.received();
	format(window, IDM_FORMAT_WIN_1251, "Windows-1251");
	check(text(a) == east + "Ж" && read(rarePath) == raw && window.isWindowModified() && a.send(SCI_CANUNDO), "declining the dirty warning preserves both versions and undo");
	warnings.expect(saveWarning, QMessageBox::Yes);
	command(window, IDM_FORMAT_WIN_1252);
	warnings.received();
	format(window, IDM_FORMAT_WIN_1252, "Windows-1252");
	const auto saved = raw + char(0xc6);
	check(read(rarePath) == saved && text(a) == west + "Æ" && !window.isWindowModified() && !a.send(SCI_CANUNDO),
		"accepting the dirty warning writes using the old encoding, then reloads using the newly selected one");

	append(a, "!");
	command(window, IDM_FILE_SAVE);
	check(!window.isWindowModified() && a.send(SCI_CANUNDO), "a regular save retains undo history");
	warnings.expect(undoWarning, QMessageBox::No);
	command(window, IDM_FORMAT_WIN_1251);
	warnings.received();
	check(text(a) == west + "Æ!" && a.send(SCI_CANUNDO), "declining the clean-document warning retains undo and the decoded text");
	format(window, IDM_FORMAT_WIN_1252, "Windows-1252");
	warnings.expect(undoWarning, QMessageBox::Yes);
	command(window, IDM_FORMAT_WIN_1251);
	warnings.received();
	check(text(a) == east + "Ж!" && !a.send(SCI_CANUNDO) && read(rarePath) == saved + "!", "accepting the warning rereads the same bytes with a fresh undo history");

	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &b = *static_cast<ScintillaEditBase *>(sub->currentWidget());
	check(&b != &a && b.send(SCI_GETDOCPOINTER) == a.send(SCI_GETDOCPOINTER), "clone shares the named document");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	check(a.send(SCI_GETREADONLY) && b.send(SCI_GETREADONLY) && !action(window, IDM_FORMAT_CONV2_UTF_8).isEnabled(), "both read-only views disallow conversion");
	command(window, IDM_FORMAT_WIN_1252);
	format(window, IDM_FORMAT_WIN_1252, "Windows-1252");
	check(text(a) == west + "Æ!" && text(b) == text(a) && a.send(SCI_GETREADONLY) && b.send(SCI_GETREADONLY) && !window.isWindowModified(),
		"a read-only file can be reinterpreted and the new decoding is visible in both views");
	command(window, IDM_VIEW_GOTO_ANOTHER_VIEW);
	format(window, IDM_FORMAT_WIN_1252, "Windows-1252");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	append(a, "🌍");
	warnings.expect(saveFailed, QMessageBox::Ok);
	command(window, IDM_FILE_SAVE);
	warnings.received();
	check(read(rarePath) == saved + "!" && window.isWindowModified() && a.send(SCI_CANUNDO) && text(a) == west + "Æ!🌍" && text(b) == text(a),
		"an unrepresentable edit leaves the old file and complete editable version in both views");
	const auto badCopy = dir.filePath("cannot-encode.txt");
	warnings.expect(saveFailed, QMessageBox::Ok);
	choose(window, IDM_FILE_SAVECOPYAS, badCopy);
	warnings.received();
	check(!QFileInfo::exists(badCopy) && read(legacyCopy) == raw && window.isWindowModified(), "failed Save a Copy As leaves no partial output");
	command(window, IDM_FORMAT_CONV2_UTF_8);
	command(window, IDM_FILE_SAVE);
	check(read(rarePath) == QByteArray::fromHex("efbbbf") + text(a) && !window.isWindowModified(), "explicit Unicode conversion recovers and saves the entire buffer");

	const QByteArray cafe = "café\r\n";
	const auto utf8Path = fixture(dir, "utf8.txt", cafe);
	auto &unicode = open(window, *main, utf8Path);
	command(window, IDM_EDIT_TOGGLEREADONLY);
	command(window, IDM_FORMAT_WIN_1252);
	check(text(unicode) == "cafÃ©\r\n" && unicode.send(SCI_GETREADONLY), "a regional choice explicitly reinterprets valid UTF-8 bytes");
	command(window, IDM_FORMAT_AS_UTF_8);
	format(window, IDM_FORMAT_AS_UTF_8, "UTF-8");
	check(text(unicode) == cafe && unicode.send(SCI_GETREADONLY) && !window.isWindowModified() && read(utf8Path) == cafe,
		"returning a read-only file from a regional encoding to UTF-8 restores its text without writing");

	command(window, IDM_FILE_NEW);
	auto &draft = *static_cast<ScintillaEditBase *>(main->currentWidget());
	command(window, IDM_FORMAT_WIN_1251);
	format(window, IDM_FORMAT_WIN_1251, "Windows-1251");
	check(!window.isWindowModified() && !draft.send(SCI_CANUNDO), "selecting a legacy encoding on an empty draft keeps it clean");
	QInputMethodEvent input;
	input.setCommitString(QStringLiteral("Я"));
	QApplication::sendEvent(&draft, &input);
	check(text(draft) == "Я" && window.isWindowModified(), "Cyrillic input in a new legacy document");
	const auto draftPath = dir.filePath("fresh.txt");
	choose(window, IDM_FILE_SAVEAS, draftPath);
	check(read(draftPath) == QByteArray::fromHex("df") && window.windowFilePath() == draftPath && !window.isWindowModified(),
		"Save As writes exactly the Windows-1251 byte for the typed character");

	struct Example { int command; const char *name; const char *hex; const char *decoded; };
	for (const auto &example : {Example{IDM_FORMAT_SHIFT_JIS, "japanese.txt", "93fa967b0d0a", "日本\r\n"},
		Example{IDM_FORMAT_BIG5, "traditional.txt", "a4a4a4e50d0a", "中文\r\n"}})
	{
		const auto bytes = QByteArray::fromHex(example.hex);
		const auto path = fixture(dir, example.name, bytes);
		auto &page = open(window, *main, path);
		command(window, example.command);
		format(window, example.command, example.command == IDM_FORMAT_SHIFT_JIS ? "Shift-JIS" : (ru ? "Big5 (Традиционный)" : "Big5 (Traditional)"));
		check(text(page) == example.decoded && read(path) == bytes && !window.isWindowModified(), "explicit multibyte interpretation preserves source bytes");
		const auto target = path + ".copy";
		choose(window, IDM_FILE_SAVECOPYAS, target);
		check(read(target) == bytes, "multibyte Save a Copy As is byte-exact");
	}
	std::printf("PASS %s encoding menus, detection, reinterpretation, confirmations, round trips, clones, read-only and lossless failure\n", ru ? "Russian" : "English");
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
		qFatal("Encodings: main window missing");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
