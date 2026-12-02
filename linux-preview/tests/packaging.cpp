#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>

namespace {

void check(bool condition, const QString &reason)
{
	if (!condition)
		qFatal("Packaging [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(reason));
}

template <typename Condition>
void waitUntil(Condition done, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!done())
	{
		check(clock.elapsed() < 10000, reason);
		QEventLoop turn;
		QTimer::singleShot(10, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

QByteArray disk(const QString &name)
{
	QFile file(name);
	check(file.open(QIODevice::ReadOnly), "read " + name);
	return file.readAll();
}

QByteArray contents(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

void command(QMainWindow &window, int id)
{
	for (auto *action : window.menuBar()->findChildren<QAction *>())
		if (action->data().toInt() == id)
		{
			action->trigger();
			return;
		}
	qFatal("Packaging: missing menu command %d", id);
}

// File-save dialog driver: accepts both the KDE-native and the Qt dialog by typing
// the target name into the visible line edit and pressing the save button.
void saveDialog(const QString &path)
{
	auto *driver = new QTimer(qApp);
	QObject::connect(driver, &QTimer::timeout, [driver, path] {
		for (auto *widget : QApplication::topLevelWidgets())
		{
			auto *dialog = qobject_cast<QDialog *>(widget);
			if (!dialog || !dialog->isVisible())
				continue;
			const QString kind = QString::fromLatin1(dialog->metaObject()->className());
			if (!kind.contains("FileDialog"))
				continue;
			auto *edit = dialog->findChild<QLineEdit *>();
			if (!edit)
				continue;
			driver->stop();
			edit->setText(path);
			for (auto *button : dialog->findChildren<QPushButton *>())
			{
				const auto label = button->text().remove('&');
				if (label.compare("Save", Qt::CaseInsensitive) == 0 || label.compare("Сохранить", Qt::CaseInsensitive) == 0)
				{
					button->click();
					return;
				}
			}
			return;
		}
	});
	driver->start(150);
}

void installed(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());

	check(QCoreApplication::applicationDirPath().contains("lib/notepad-plus-plus"), "running from the installed libdir");
	bool found = false;
	for (auto *menu : window.menuBar()->findChildren<QMenu *>())
		if (menu->title() == QStringLiteral("XML Tools"))
			found = true;
	check(found, "XML Tools plugin loaded from the installed module");

	const QByteArray original = disk("sample.xml");
	check(contents(editor) == original, "UTF-8 cyrillic document opens decoded");
	check(contents(editor).contains("Кириллица"), "cyrillic content present");

	// Edit, undo, then a real modification and plain save with byte verification.
	editor.send(SCI_REPLACESEL, 0, reinterpret_cast<intptr_t>("XYZ"));
	check(contents(editor).startsWith("XYZ"), "edit applies");
	editor.send(SCI_UNDO);
	check(contents(editor) == original, "undo restores bytes");
	editor.send(SCI_REPLACESEL, 0, reinterpret_cast<intptr_t>("⚠"));
	const QByteArray modified = contents(editor);
	qInfo() << "STEP save";
	command(window, IDM_FILE_SAVE);
	waitUntil([&] { return disk("sample.xml") == modified; }, "plain save writes exact bytes");

	// Save as: a copy is written to the new path through the file-save dialog.
	const QString copyPath = QDir::current().absoluteFilePath(QStringLiteral("копия.xml"));
	qInfo() << "STEP saveas";
	saveDialog(copyPath);
	command(window, IDM_FILE_SAVEAS);
	waitUntil([&] { return QFile::exists(copyPath); }, "save-as writes the copy");
	qInfo() << "STEP copycheck";
	check(disk(copyPath) == modified, "save-as copy has exact bytes");

	// XML Tools runs on the installed module.
	for (auto *menu : window.menuBar()->findChildren<QMenu *>())
		if (menu->title() == QStringLiteral("XML Tools"))
			for (auto *action : menu->actions())
				if (action->text() == QStringLiteral("Linearize"))
					action->trigger();
	QApplication::processEvents();
	check(contents(editor).count("\r\n") <= 1 && !contents(editor).mid(0, contents(editor).size() - 2).contains("\r\n"),
		"linearize from the installed plugin collapses the document");
	editor.send(SCI_UNDO);
	check(contents(editor) == modified, "undo after linearize returns to the saved state");
}

QAction *pluginCommand(QMainWindow &window, const QString &title)
{
	for (auto *menu : window.menuBar()->findChildren<QMenu *>())
		if (menu->title() == QStringLiteral("XML Tools"))
			for (auto *action : menu->actions())
				if (action->text() == title)
					return action;
	return nullptr;
}

// Reference outputs copied from tests/xmltools.cpp, where they were verified
// byte for byte against an independent build of the upstream QuickXml engine
// (XML Tools tag 3.1.1.13). No network access is involved.
void pretty(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());

	const QByteArray original = disk("pretty.xml");
	const QByteArray body = original.mid(3); // the editor decodes and strips the BOM
	check(contents(editor) == body, "BOM/CRLF document opens decoded");
	check(editor.send(SCI_GETMODIFY) == 0, "freshly opened document is unmodified");

	// The standard first-release command: Pretty print on Ctrl+Alt+Shift+B.
	auto *action = pluginCommand(window, QStringLiteral("Pretty print"));
	check(action, "Pretty print command present in the installed plugin");
	check(action->shortcut().toString() == QStringLiteral("Ctrl+Alt+Shift+B"),
		"pretty print shortcut is Ctrl+Alt+Shift+B");

	editor.send(SCI_SETUSETABS, 1);
	editor.send(SCI_SETTABWIDTH, 4);
	editor.send(SCI_SETEMPTYSELECTION, 0);
	editor.setFocus();
	window.activateWindow();
	QApplication::processEvents();
	waitUntil([&] { return window.isActiveWindow(); }, "window active for shortcut dispatch");
	const QByteArray expected = "<?xml version=\"1.0\"?>\r\n<root>\r\n\t<head/>\r\n\t<piece extra=\"1\" more=\"2\">\r\n\t\t<a>Кириллица</a>\r\n\t\t<empty/>\r\n\t</piece>\r\n\t<tail>конец</tail>\r\n</root>";

	// Dispatch the real shortcut through the application, as the user presses it.
	{
		QKeyEvent press(QEvent::KeyPress, Qt::Key_B, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier, QStringLiteral("b"));
		QApplication::sendEvent(&editor, &press);
		QKeyEvent release(QEvent::KeyRelease, Qt::Key_B, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
		QApplication::sendEvent(&editor, &release);
	}
	QApplication::processEvents();
	waitUntil([&] { return contents(editor) != body; }, "Ctrl+Alt+Shift+B formats the whole document");
	if (contents(editor) != expected)
	{
		QFile dump(QStringLiteral("pretty-actual.bin"));
		dump.open(QIODevice::WriteOnly);
		dump.write(contents(editor));
	}
	check(contents(editor) == expected, "whole-document output matches the upstream formatter byte for byte");
	check(contents(editor).contains("<empty/>"), "ppAutoclose folds empty tags like upstream");
	check(editor.send(SCI_GETMODIFY) != 0, "pretty print marks the document modified");
	check(disk("pretty.xml") == original, "the disk bytes stay untouched until an explicit save");

	editor.send(SCI_UNDO);
	check(contents(editor) == body, "a single undo restores the original bytes");

	// Selection: only the selected fragment is reformatted, prefix/suffix survive.
	const int selStart = body.indexOf("<piece");
	const int selEnd = body.indexOf("</piece>") + 8;
	editor.send(SCI_SETSEL, selStart, selEnd);
	action->trigger();
	QApplication::processEvents();
	const QByteArray pieceExpected = "<piece extra=\"1\" more=\"2\">\r\n\t<a>Кириллица</a>\r\n\t<empty/>\r\n</piece>";
	const QByteArray selectionExpected = body.left(selStart) + pieceExpected + body.mid(selEnd);
	check(contents(editor) == selectionExpected, "selection formatting is scoped strictly to the selection");
	check(disk("pretty.xml") == original, "disk still untouched after selection formatting");
	editor.send(SCI_UNDO);
	check(contents(editor) == body, "single undo after selection formatting");
	editor.send(SCI_SETEMPTYSELECTION, 0);

	// Format the whole document again and save: the disk receives exactly the
	// reference bytes with the BOM and CRLF preserved.
	action->trigger();
	QApplication::processEvents();
	check(contents(editor) == expected, "formatting before save matches the reference");
	command(window, IDM_FILE_SAVE);
	waitUntil([&] { return disk("pretty.xml") != original; }, "bytes reach the disk only on explicit save");
	const QByteArray saved = disk("pretty.xml");
	check(saved == "\xef\xbb\xbf" + expected, "saved bytes are the QuickXml reference with BOM and CRLF");
	check(editor.send(SCI_GETMODIFY) == 0, "document clean after save");
	editor.send(SCI_UNDO);
	check(contents(editor) == body, "undo after save still reverts the formatting");
	editor.send(SCI_REDO);
	command(window, IDM_FILE_SAVE);
	waitUntil([&] { return editor.send(SCI_GETMODIFY) == 0; }, "the final save settles");
}

void bombed(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());
	const QByteArray body = disk("bom.xml").mid(3);
	check(contents(editor) == body, "BOM is stripped and CRLF content decoded");
	check(editor.send(SCI_GETEOLMODE) == SC_EOL_CRLF, "CRLF line endings detected");
	qInfo().noquote() << "EOL" << editor.send(SCI_GETEOLMODE);
}

void schedule()
{
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (!stage.startsWith("packaging-"))
		return;
	QTimer::singleShot(0, [stage] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [stage, ready] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
					if (!tabs || tabs->count() < 1)
						return;
					ready->stop();
					if (stage == "packaging-installed")
						installed(*window);
					else if (stage == "packaging-bom")
						bombed(*window);
					else if (stage == "packaging-pretty")
						pretty(*window);
					else
						qFatal("Packaging: unknown stage %s", stage.constData());
					QApplication::processEvents();
					QCoreApplication::exit(0);
					return;
				}
		});
		ready->start(30);
	});
}
}

Q_COREAPP_STARTUP_FUNCTION(schedule)
