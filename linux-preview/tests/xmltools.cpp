#include "ScintillaEditBase.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>

namespace {

void check(bool condition, const QString &reason)
{
	if (!condition)
		qFatal("XML Tools [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(reason));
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

QString absolute(const QString &name) { return QDir::current().absoluteFilePath(name); }

QByteArray disk(const QString &name)
{
	QFile file(absolute(name));
	check(file.open(QIODevice::ReadOnly), "read fixture " + name);
	return file.readAll();
}

QByteArray contents(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

QMenu *pluginMenu(QMainWindow &window)
{
	for (auto *menu : window.menuBar()->findChildren<QMenu *>())
		if (menu->title() == QStringLiteral("XML Tools"))
			return menu;
	return nullptr;
}

QAction *pluginCommand(QMainWindow &window, const QString &title)
{
	if (auto *menu = pluginMenu(window))
		for (auto *action : menu->actions())
			if (action->text() == title)
				return action;
	return nullptr;
}

void trigger(QMainWindow &window, const QString &title)
{
	auto *action = pluginCommand(window, title);
	check(action, "menu command present: " + title);
	action->trigger();
	QApplication::processEvents();
}

QString messageBoxText(const QString &title, int *icon = nullptr)
{
	waitUntil([&] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *box = qobject_cast<QMessageBox *>(widget); box && box->isVisible() && box->windowTitle().contains(title))
				return true;
		return false;
	}, "plugin message box appears: " + title);
	QString seen;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *box = qobject_cast<QMessageBox *>(widget); box && box->isVisible())
		{
			if (box->windowTitle().contains(title))
			{
				seen = box->text();
				if (icon)
					*icon = static_cast<int>(box->icon());
			}
			box->close();
		}
	return seen;
}

void exercise(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());

	// Menu order and entry names mirror nppMenu.cpp of XML Tools 3.1.1.13.
	const QStringList order{QStringLiteral("Check XML syntax now"), QStringLiteral("Pretty print"),
		QStringLiteral("Pretty print - indent attributes"), QStringLiteral("Linearize"), QStringLiteral("Current XML Path")};
	QStringList actual;
	for (auto *action : pluginMenu(window)->actions())
		if (!action->isSeparator())
			actual.append(action->text());
	check(actual == order, "menu entries in upstream order: " + actual.join('|'));
	check(pluginCommand(window, QStringLiteral("Pretty print"))->shortcut().toString() == QStringLiteral("Ctrl+Alt+Shift+B"), "pretty print shortcut");
	check(pluginCommand(window, QStringLiteral("Pretty print - indent attributes"))->shortcut().toString() == QStringLiteral("Ctrl+Alt+Shift+A"), "indent attributes shortcut");
	check(pluginCommand(window, QStringLiteral("Linearize"))->shortcut().toString() == QStringLiteral("Ctrl+Alt+Shift+L"), "linearize shortcut");

	const QByteArray original = disk("образец.xml");
	const QByteArray body = original.mid(3); // the editor decodes and strips the BOM
	check(contents(editor) == body, "document opens decoded, BOM stripped");
	check(editor.send(SCI_GETMODIFY) == 0, "freshly opened document is unmodified");

	// Whole document in tab mode matches the upstream QuickXml formatter byte for byte.
	editor.send(SCI_SETUSETABS, 1);
	editor.send(SCI_SETTABWIDTH, 4);
	editor.send(SCI_SETEMPTYSELECTION, 0);
	trigger(window, QStringLiteral("Pretty print"));
	const QByteArray formatted = contents(editor);
	const QByteArray expected = "<?xml version=\"1.0\"?>\r\n<root>\r\n\t<head/>\r\n\t<piece extra=\"1\" more=\"2\">\r\n\t\t<a>Кириллица</a>\r\n\t\t<empty/>\r\n\t</piece>\r\n\t<tail>конец</tail>\r\n</root>";
	check(formatted == expected, "whole-document output matches the upstream formatter with tabs");
	check(formatted.contains("<empty/>"), "ppAutoclose folds empty tags like upstream");
	check(editor.send(SCI_GETMODIFY) != 0, "pretty print marks the document modified");
	check(disk("образец.xml") == original, "the disk bytes stay untouched until an explicit save");

	editor.send(SCI_UNDO);
	check(contents(editor) == body, "a single undo restores the original bytes");

	// Spaces mode honours the configured tab width.
	editor.send(SCI_SETUSETABS, 0);
	editor.send(SCI_SETTABWIDTH, 3);
	trigger(window, QStringLiteral("Pretty print"));
	check(contents(editor).contains("\r\n   <head/>"), "spaces mode indents with the configured width");
	editor.send(SCI_UNDO);
	editor.send(SCI_SETUSETABS, 1);
	editor.send(SCI_SETTABWIDTH, 4);

	// Selection: only the selected fragment is reformatted, prefix and suffix survive.
	const int selStart = body.indexOf("<piece");
	const int selEnd = body.indexOf("</piece>") + 8;
	editor.send(SCI_SETSEL, selStart, selEnd);
	trigger(window, QStringLiteral("Pretty print"));
	const QByteArray pieceExpected = "<piece extra=\"1\" more=\"2\">\r\n\t<a>Кириллица</a>\r\n\t<empty/>\r\n</piece>";
	const QByteArray selectionExpected = body.left(selStart) + pieceExpected + body.mid(selEnd);
	check(contents(editor) == selectionExpected, "selection formatting preserves prefix and suffix byte for byte");
	editor.send(SCI_UNDO);
	check(contents(editor) == body, "single undo after selection formatting");
	editor.send(SCI_SETEMPTYSELECTION, 0);

	// Indent attributes moves extra attributes onto their own lines (upstream behavior).
	editor.send(SCI_SETSEL, body.indexOf("<piece"), body.indexOf("</piece>") + 8);
	trigger(window, QStringLiteral("Pretty print - indent attributes"));
	check(contents(editor).contains("\r\n       more=\"2\">"), "indent attributes moves extra attributes onto aligned lines like upstream");
	editor.send(SCI_UNDO);
	editor.send(SCI_SETEMPTYSELECTION, 0);

	// Linearize collapses the document, keeping the trailing newline like upstream.
	trigger(window, QStringLiteral("Linearize"));
	const QByteArray linear = contents(editor);
	check(linear.count("\r\n") <= 1 && !linear.mid(0, linear.size() - 2).contains("\r\n"), "linearize collapses the document onto one line");
	editor.send(SCI_UNDO);
	check(contents(editor) == body, "undo after linearize");

	// Current XML Path at the caret inside the cyrillic text.
	trigger(window, QStringLiteral("Pretty print"));
	const int target = contents(editor).indexOf("Кирилл");
	editor.send(SCI_SETCURRENTPOS, target);
	editor.send(SCI_SETANCHOR, target);
	trigger(window, QStringLiteral("Current XML Path"));
	const QString path = messageBoxText(QStringLiteral("Current XML Path"));
	check(path.contains("root") && path.contains("piece"), "current path names the element chain: " + path);
	editor.send(SCI_UNDO);
	check(contents(editor) == body, "undo after the last formatting");

	// Well-formed document passes the syntax check without touching anything.
	trigger(window, QStringLiteral("Check XML syntax now"));
	int icon = 0;
	const QString ok = messageBoxText(QStringLiteral("Check XML syntax"), &icon);
	check(ok.contains("No error"), "well-formed document passes the syntax check: " + ok);
	check(icon == 1, "success is an information box");
	check(contents(editor) == body, "the syntax check never modifies the buffer");

	// Save persists exactly the buffer bytes; the plugin still operates afterwards.
	trigger(window, QStringLiteral("Pretty print"));
	check(contents(editor) == expected, "formatting before save matches the upstream output");
	bool saved = false;
	for (auto *action : window.menuBar()->findChildren<QAction *>())
		if (action->data().toInt() == 41006) // IDM_FILE_SAVE
		{
			action->trigger();
			saved = true;
		}
	check(saved, "save command present");
	QApplication::processEvents();
	waitUntil([&] { return disk("образец.xml") != original; }, "the bytes reach the disk only on explicit save");
	check(disk("образец.xml").contains("<empty/>"), "the saved bytes are the formatted document");
	editor.send(SCI_UNDO);
	check(contents(editor) == body, "undo after save still reverts the formatting");
	// Return to a clean state so the window close at the end does not prompt.
	editor.send(SCI_REDO);
	for (auto *action : window.menuBar()->findChildren<QAction *>())
		if (action->data().toInt() == 41006)
			action->trigger();
	QApplication::processEvents();
	waitUntil([&] { return editor.send(SCI_GETMODIFY) == 0; }, "the second save settles");
}

void syntaxCase(QMainWindow &window, bool valid)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());
	const QByteArray before = contents(editor);
	trigger(window, QStringLiteral("Check XML syntax now"));
	int icon = 0;
	const QString text = messageBoxText(QStringLiteral("Check XML syntax"), &icon);
	if (valid)
	{
		check(icon == 1 && text.contains("No error"), "valid namespaced cyrillic XML passes: " + text);
	}
	else
	{
		check(icon == 2 || icon == 3, "invalid XML is a warning, not a pass: " + text);
		check(text.contains("line") && text.contains("column"), "the error carries a position: " + text);
	}
	check(contents(editor) == before, "the check never modifies the buffer");
	check(editor.send(SCI_GETMODIFY) == 0, "the check never modifies the document state");
}

void schedule()
{
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (!stage.startsWith("xmltools-"))
		return;
	QTimer::singleShot(0, [stage] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [stage, ready] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
					if (!tabs || tabs->count() != 1)
						return;
					ready->stop();
					if (stage == "xmltools-main")
						exercise(*window);
					else if (stage == "xmltools-valid")
						syntaxCase(*window, true);
					else if (stage == "xmltools-roots" || stage == "xmltools-attrs" || stage == "xmltools-amp")
						syntaxCase(*window, false);
					else
						qFatal("XML Tools: unknown stage %s", stage.constData());
					check(window->close(), "normal exit after XML Tools checks");
					return;
				}
		});
		ready->start(30);
	});
}
}

Q_COREAPP_STARTUP_FUNCTION(schedule)
