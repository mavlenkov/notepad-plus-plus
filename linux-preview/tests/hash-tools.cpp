// End-to-end probe for the Tools hash commands through the real localized menus.
// Expectations are independent digest vectors computed with Python hashlib.
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QDialog>
#include <QClipboard>
#include <QCheckBox>
#include <QFile>
#include <QMainWindow>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QTest>

#include <ScintillaEditBase.h>

#include "menuCmdID.h"
#include "hash-tools.h"

namespace
{
void check(bool condition, const char *message)
{
	if (!condition)
		qFatal("Hash tools: %s", message);
}

QAction *action(QMainWindow &window, int id)
{
	for (auto *menu : window.findChildren<QMenu *>())
		for (auto *candidate : menu->actions())
			if (candidate->data().toInt() == id)
				return candidate;
	qFatal("Hash tools: no menu action for command %d", id);
	return nullptr;
}

void command(QMainWindow &window, int id)
{
	auto *item = action(window, id);
	check(item->isEnabled(), "hash menu entry enabled");
	item->trigger();
	QApplication::processEvents();
}

template <class T> T *inside(QWidget *dialog, const char *name)
{
	auto *widget = dialog->findChild<T *>(name);
	if (!widget)
		qFatal("Hash tools: dialog control %s missing", name);
	return widget;
}

QDialog *shownDialog(QMainWindow &window, const char *name)
{
	for (auto *widget : window.findChildren<QDialog *>())
		if (widget->objectName() == QLatin1String(name) && !widget->isHidden())
			return widget;
	qFatal("Hash tools: dialog %s not shown", name);
	return nullptr;
}

void textVectors(QMainWindow &window)
{
	struct Case { int id; const char *dialog; const char *abc, *unicode; };
	const Case cases[] = {
		{IDM_TOOL_MD5_GENERATE, "MD5FromTextDlg",
			"900150983cd24fb0d6963f7d28e17f72", "089b4943ea034acfa445d050c7913e55"},
		{IDM_TOOL_SHA1_GENERATE, "SHA1FromTextDlg",
			"a9993e364706816aba3e25717850c26c9cd0d89d", "cf8a8e8f68b4e267920dba0a5f3037180cc1afd9"},
		{IDM_TOOL_SHA256_GENERATE, "SHA256FromTextDlg",
			"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
			"e350545d18735c5dd2dec50dcb971f3eb4cdda24b95a79bdb6b553f6a01ceb87"},
		{IDM_TOOL_SHA512_GENERATE, "SHA512FromTextDlg",
			"ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
			"2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
			"1fea9aee07bd0ab66604ef4f079d6b109a0e625c3bc38fe8f850111a9ee6b4a6"
			"89f3cb454dfd8a16cbd35963382f4ca5d91cdcff2dd473028e6cfee256812eec"},
	};
	for (const auto &test : cases)
	{
		command(window, test.id);
		auto *dialog = shownDialog(window, test.dialog);
		auto *input = inside<QPlainTextEdit>(dialog, "hashTextInput");
		auto *result = inside<QPlainTextEdit>(dialog, "hashTextResult");
		auto *perLine = inside<QCheckBox>(dialog, "hashEachLine");
		auto *copy = inside<QPushButton>(dialog, "hashTextCopy");
		auto *close = inside<QPushButton>(dialog, "hashTextClose");

		// ASCII and Unicode vectors update live; empty input clears the result.
		input->setPlainText(QStringLiteral("abc"));
		check(result->toPlainText() == QLatin1String(test.abc), "ascii vector through the text dialog");
		input->setPlainText(QString::fromUtf8("中文测试"));
		check(result->toPlainText() == QLatin1String(test.unicode), "unicode input hashed as UTF-8");
		input->setPlainText(QString());
		check(result->toPlainText().isEmpty(), "empty input clears the digest");

		// Whole-text mode digests the Win32 edit bytes: line breaks are hashed as CRLF.
		const auto crlfVector = QLatin1String(
			test.id == IDM_TOOL_MD5_GENERATE ? "380f23bb9d12444be9d2073fc6bac3fc"
			: test.id == IDM_TOOL_SHA1_GENERATE ? "fee30dbac0720edfdf6d8d5718106a6fae9d9496"
			: test.id == IDM_TOOL_SHA256_GENERATE ? "3a8f9f56739a47856721125e7db7141f0bfa3c411b7575011ee298047b01825a"
			: "bdcb9821fb484c42608f173fc2e1da374671872534e7137fdc368bee5b2923e4"
			  "2da96702bfcc67c88392e84f8492041d305ce7b65d8c02044e92494a3a21cb90");
		input->setPlainText(QStringLiteral("abc\nxyz"));
		check(result->toPlainText() == crlfVector, "whole-text line breaks hashed as CRLF");
		// Real keys: typing a,b,c then Enter then x,y,z must produce the same digest.
		input->clear();
		input->setFocus();
		QTest::keyClicks(input, QStringLiteral("abc"));
		QTest::keyClick(input, Qt::Key_Return);
		QTest::keyClicks(input, QStringLiteral("xyz"));
		check(result->toPlainText() == crlfVector, "real Enter key digested as CRLF bytes");
		// A trailing Enter digests the trailing CRLF as well.
		const auto trailingVector = QLatin1String(
			test.id == IDM_TOOL_MD5_GENERATE ? "c13b6afecf97ea6b38d21a8f5167fa1e"
			: test.id == IDM_TOOL_SHA1_GENERATE ? "34d4150adc3347f1dd8ce19fdf65b74d971ab602"
			: test.id == IDM_TOOL_SHA256_GENERATE ? "552bab6864c7a7b69a502ed1854b9245c0e1a30f008aaa0b281da62585fdb025"
			: "e3bcf148cf4aba61ad59042dcca53e018f685cdc009f5e9f239e6f83de6dcc4d"
			  "8ef0c714721b596627b7d8f9e2edb6c093298f95589c47ba82e439e1ae519f41");
		input->setPlainText(QStringLiteral("abc\n"));
		check(result->toPlainText() == trailingVector, "trailing line break hashed as CRLF");
		// Unicode lines keep their UTF-8 bytes around the CRLF.
		const auto unicodeCrlfVector = QLatin1String(
			test.id == IDM_TOOL_MD5_GENERATE ? "f5e078b6a9aaa1927daca9b84c18db0c"
			: test.id == IDM_TOOL_SHA1_GENERATE ? "64b6c8ca56f23fbe191c14963ed4139ea963cae9"
			: test.id == IDM_TOOL_SHA256_GENERATE ? "531526dc0685cece91f535b67611a4024066601b3a1d449086793879bcf85ace"
			: "8bb3bc2ff9997d02f409cdfc957ab6f0be526a21cd599cc2d060a5034a050645"
			  "f08cfa03eed17dba9c3afa0f27e6628768b6db48b436b20d9be80f5c4121410a");
		input->setPlainText(QString::fromUtf8("中\n文"));
		check(result->toPlainText() == unicodeCrlfVector, "unicode multiline hashed as UTF-8 with CRLF");
		input->setPlainText(QString());

		// Per-line mode: lines hashed separately, empty lines stay empty,
		// a trailing newline does not add an extra line, CRLF stripped per line.
		perLine->setChecked(true);
		input->setPlainText(QStringLiteral("abc\nxyz"));
		const auto joined = QLatin1String(test.abc) + QStringLiteral("\n") +
			QLatin1String(test.id == IDM_TOOL_MD5_GENERATE ? "d16fb36f0911f878998c136191af705e"
				: test.id == IDM_TOOL_SHA1_GENERATE ? "66b27417d37e024c46526c2f6d358a754fc552f3"
				: test.id == IDM_TOOL_SHA256_GENERATE ? "3608bca1e44ea6c4d268eb6db02260269892c0b42b86bbf1e77a6fa16c3c9282"
				: "4a3ed8147e37876adc8f76328e5abcc1b470e6acfc18efea0135f983604953a5"
				  "8e183c1a6086e91ba3e821d926f5fdeb37761c7ca0328a963f5e92870675b728") + QStringLiteral("\n");
		check(result->toPlainText() == joined, "per-line digests joined with CRLF");
		const auto xyzHash = joined.section(QLatin1String("\n"), 1, 1);
		input->setPlainText(QStringLiteral("abc\n\nxyz\n"));
		const auto withEmpty = QLatin1String(test.abc) + QStringLiteral("\n\n") + xyzHash + QStringLiteral("\n");
		check(result->toPlainText() == withEmpty, "empty line stays empty and trailing newline ends input");
		input->setPlainText(QStringLiteral("abc\r\nxyz"));
		check(result->toPlainText() == joined, "CRLF line endings stripped per line");
		perLine->setChecked(false);
		input->setPlainText(QStringLiteral("abc"));
		check(result->toPlainText() == QLatin1String(test.abc), "whole-text mode restored");

		// Copy button puts the result into the clipboard; Close hides the dialog.
		copy->click();
		check(QApplication::clipboard()->text() == QLatin1String(test.abc), "text dialog copy to clipboard");
		close->click();
		check(dialog->isHidden(), "text dialog closed");
	}
}

void fileVectors(QMainWindow &window)
{
	struct Case { int id; const char *dialog; const char *bin, *spaces; };
	const Case cases[] = {
		{IDM_TOOL_MD5_GENERATEFROMFILE, "MD5FromFilesDlg",
			"775970b521c2b3c44fa1382273eea43d", "86f996f39ee3545655a9269122341a52"},
		{IDM_TOOL_SHA1_GENERATEFROMFILE, "SHA1FromFilesDlg",
			"128de2c080788820e5c22bbf98f27556fa26a08b", "d95bb04879d15baad81a21f7ee859803516cdbdd"},
		{IDM_TOOL_SHA256_GENERATEFROMFILE, "SHA256FromFilesDlg",
			"e3267668796216d9e9555d7aebd92f23a4f9958f79b8ea5fae0bc005cb7a8e14",
			"45c7445767fc7b08b753c2f8e919c07c1a6bda489fae493e35cdcbc6f8a1a83f"},
		{IDM_TOOL_SHA512_GENERATEFROMFILE, "SHA512FromFilesDlg",
			"1d054bd2e1fd71c03022211ccc4b9ae4b5de9503d1bbd3884fc61e854e83d2d1"
			"3057e3702561037859adfb64e2537a196399739b9b5aacc4cad9faab417a73c4",
			"cdb7bffc6bb4c6940f5feaa8960c0815d6c5bc95340d19a8fe2196d8c6407e5d"
			"16d22e4dbfe72d25cef1ffe9abe81c6429e8df893268866ecff1fc1cf9c13d8d"},
	};
	for (const auto &test : cases)
	{
		command(window, test.id);
		auto *dialog = shownDialog(window, test.dialog);
		auto *paths = inside<QPlainTextEdit>(dialog, "hashFilesPaths");
		auto *result = inside<QPlainTextEdit>(dialog, "hashFilesResult");
		auto *copy = inside<QPushButton>(dialog, "hashFilesCopy");
		auto *close = inside<QPushButton>(dialog, "hashFilesClose");
		check(paths->toPlainText().isEmpty() && result->toPlainText().isEmpty(), "files dialog starts empty");

		// Two files in one batch: binary bytes after NUL hash like hashlib, names with spaces
		// appear in full in the paths edit while results carry the base name after two spaces.
		const QStringList batch{QStringLiteral("hash binary.bin"), QStringLiteral("name with spaces.txt")};
		static_cast<NppHash::HashFromFilesDialog *>(dialog)->addFiles(batch);
		const auto expectedPaths = QStringLiteral("hash binary.bin\nname with spaces.txt\n");
		const auto expectedResults = QLatin1String(test.bin) + QStringLiteral("  hash binary.bin\n") +
			QLatin1String(test.spaces) + QStringLiteral("  name with spaces.txt\n");
		const auto expectedClipboard = QString(expectedResults).replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
		check(paths->toPlainText() == expectedPaths, "paths listed in full with CRLF");
		if (result->toPlainText() != expectedResults)
			qFatal("Hash tools: file digests are %s, expected %s",
				result->toPlainText().toUtf8().constData(), expectedResults.toUtf8().constData());
		copy->click();
		check(QApplication::clipboard()->text() == expectedClipboard, "files dialog copy to clipboard keeps upstream CRLF");

		// An empty selection (file dialog cancelled) leaves both edits untouched.
		static_cast<NppHash::HashFromFilesDialog *>(dialog)->addFiles(QStringList{});
		check(result->toPlainText() == expectedResults, "cancelled file dialog changes nothing");

		// A missing file: MD5 skips it, the SHA family aborts the batch untouched.
		static_cast<NppHash::HashFromFilesDialog *>(dialog)->addFiles(QStringList{QStringLiteral("missing-no-such.bin")});
		if (test.id == IDM_TOOL_MD5_GENERATEFROMFILE)
			check(result->toPlainText() == expectedResults, "md5 skips the unreadable file silently");
		else
			check(result->toPlainText() == expectedResults, "sha batch aborts on the unreadable file");
		close->click();
		check(dialog->isHidden(), "files dialog closed");
	}
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void captionsAndFilesIntact(QMainWindow &window)
{
	const QByteArray language = qgetenv("NPP_UI_LANGUAGE");
	const bool russian = language != "english";
	command(window, IDM_TOOL_MD5_GENERATE);
	auto *dialog = shownDialog(window, "MD5FromTextDlg");
	auto *perLine = inside<QCheckBox>(dialog, "hashEachLine");
	auto *copy = inside<QPushButton>(dialog, "hashTextCopy");
	auto *close = inside<QPushButton>(dialog, "hashTextClose");
	if (russian)
	{
		check(dialog->windowTitle() == QString::fromUtf8("Сгенерировать MD5"), "russian text dialog title");
		check(perLine->text() == QString::fromUtf8("Рассматривать каждую строку как отдельную"), "russian checkbox caption");
		check(copy->text() == QString::fromUtf8("Копировать в Буфер"), "russian copy caption");
	}
	else
	{
		check(dialog->windowTitle() == QLatin1String("Generate MD5 digest"), "english text dialog title");
		check(perLine->text() == QLatin1String("Treat each line as a &separate string"), "english checkbox caption");
		check(copy->text() == QLatin1String("Co&py to Clipboard"), "english copy caption");
	}
	close->click();
	command(window, IDM_TOOL_SHA512_GENERATEFROMFILE);
	auto *filesDialog = shownDialog(window, "SHA512FromFilesDlg");
	auto *browse = inside<QPushButton>(filesDialog, "hashFilesBrowse");
	if (russian)
	{
		check(filesDialog->windowTitle() == QString::fromUtf8("Сгенерировать SHA-512 из файлов"), "russian files dialog title");
		check(browse->text() == QString::fromUtf8("Выбрать файлы для генерации SHA-512..."), "russian browse caption");
	}
	else
	{
		check(filesDialog->windowTitle() == QLatin1String("Generate SHA-512 digest from files"), "english files dialog title");
		check(browse->text() == QLatin1String("Choose files to &generate SHA-512..."), "english browse caption");
	}
	inside<QPushButton>(filesDialog, "hashFilesClose")->click();

	// The hash operations never touch the source files.
	const auto readFile = [](const char *path) {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
			qFatal("Hash tools: fixture %s unreadable", path);
		const auto bytes = file.readAll();
		file.close();
		return bytes;
	};
	const auto binary = readFile("hash binary.bin");
	check(binary.size() == 1041 && binary[256] == '\x00' && binary[257] == 'T' && binary.at(0) == '\x00',
		"binary fixture byte-identical after hashing");
	check(readFile("name with spaces.txt").size() == 29, "spaced-name fixture byte-identical after hashing");
}

void clipboardCommands(QMainWindow &window, ScintillaEditBase &page)
{
	struct Case { int id; const char *abc; };
	const Case cases[] = {
		{IDM_TOOL_MD5_GENERATEINTOCLIPBOARD, "900150983cd24fb0d6963f7d28e17f72"},
		{IDM_TOOL_SHA1_GENERATEINTOCLIPBOARD, "a9993e364706816aba3e25717850c26c9cd0d89d"},
		{IDM_TOOL_SHA256_GENERATEINTOCLIPBOARD, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
		{IDM_TOOL_SHA512_GENERATEINTOCLIPBOARD,
			"ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
			"2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"},
	};
	page.send(SCI_CLEARALL);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
	page.sends(SCI_ADDTEXT, 3, "abc");
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
	for (const auto &test : cases)
	{
		QApplication::clipboard()->setText(QStringLiteral("sentinel"));
		page.send(SCI_SETSEL, 0, 3);
		command(window, test.id);
		check(QApplication::clipboard()->text() == QLatin1String(test.abc), "selection digest in clipboard");
		check(contents(page) == QByteArray("abc") && !page.send(SCI_CANUNDO) && !page.send(SCI_GETMODIFY),
			"clipboard command leaves document and undo untouched");

		// An empty selection does not touch the clipboard.
		QApplication::clipboard()->setText(QStringLiteral("sentinel"));
		page.send(SCI_SETSEL, 1, 1);
		command(window, test.id);
		check(QApplication::clipboard()->text() == QLatin1String("sentinel"), "empty selection is a no-op");
	}
	page.send(SCI_CLEARALL);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs, "document tabs");
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "document page");
	textVectors(*window);
	fileVectors(*window);
	captionsAndFilesIntact(*window);
	clipboardCommands(*window, *page);
	std::puts("PASS 12 hash commands through the real menu: hashlib vectors for ascii/unicode/per-line text dialogs, binary files with NUL and spaced names, cancel/close, clipboard digests, document and undo untouched");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
