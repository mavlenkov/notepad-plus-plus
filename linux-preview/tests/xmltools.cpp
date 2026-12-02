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

QAction *pluginCommand(QMainWindow &window, const QString &title)
{
	for (auto *menu : window.menuBar()->findChildren<QMenu *>())
		if (menu->title() == QStringLiteral("XML Tools"))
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

QString messageBoxText(const QString &title)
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
				seen = box->text();
			box->close();
		}
	return seen;
}

void exercise(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());

	for (const QString &title : {QStringLiteral("Pretty print"), QStringLiteral("Pretty print - indent attributes"),
		QStringLiteral("Linearize XML"), QStringLiteral("Current XML Path"), QStringLiteral("Check XML syntax now")})
		check(pluginCommand(window, title), "XML Tools submenu entry present: " + title);

	const QByteArray original = disk("образец.xml");
	check(contents(editor) == original, "document opens with the fixture bytes");
	check(editor.send(SCI_GETMODIFY) == 0, "freshly opened document is unmodified");

	trigger(window, QStringLiteral("Pretty print"));
	const QByteArray formatted = contents(editor);
	check(formatted != original, "pretty print rewrites the buffer");
	bool indented = false;
	for (const auto &line : formatted.split('\n'))
		if ((line.startsWith(' ') || line.startsWith('\t')) && line.trimmed().startsWith("<элемент"))
			indented = true;
	check(indented, "pretty print indents child elements of the root");
	check(formatted.contains("Привет"), "cyrillic content survives formatting");
	check(editor.send(SCI_GETMODIFY) != 0, "pretty print marks the document modified");
	check(disk("образец.xml") == original, "the disk bytes stay untouched until an explicit save");
	trigger(window, QStringLiteral("Pretty print"));
	check(contents(editor) == formatted, "pretty print is stable on already formatted input");

	editor.send(SCI_UNDO);
	check(contents(editor) == original, "a single undo restores the original bytes after formatting");
	editor.send(SCI_REDO);
	check(contents(editor) == formatted, "redo reapplies the formatting");

	trigger(window, QStringLiteral("Pretty print - indent attributes"));
	const QByteArray attributes = contents(editor);
	bool attributeLine = false;
	for (const auto &line : attributes.split('\n'))
		if (line.trimmed().startsWith("второй="))
			attributeLine = true;
	check(attributeLine, "indent attributes moves extra attributes onto their own lines");
	editor.send(SCI_UNDO);
	check(contents(editor) == formatted, "undo after indent attributes");

	trigger(window, QStringLiteral("Linearize XML"));
	const QByteArray linear = contents(editor);
	check(linear.count('\n') <= 1 && (!linear.contains('\n') || linear.endsWith('\n')), "linearize collapses the document onto one line");
	check(linear.startsWith("<корень"), "linearized document starts with the root tag");
	editor.send(SCI_UNDO);
	check(contents(editor) == formatted, "undo after linearize restores the formatted buffer");

	const int target = formatted.indexOf("Привет");
	editor.send(SCI_SETCURRENTPOS, target);
	editor.send(SCI_SETANCHOR, target);
	trigger(window, QStringLiteral("Current XML Path"));
	const QString path = messageBoxText(QStringLiteral("Current XML Path"));
	check(path.contains("корень") && path.contains("элемент"), "current path names the element chain: " + path);

	trigger(window, QStringLiteral("Check XML syntax now"));
	const QString ok = messageBoxText(QStringLiteral("Check XML syntax"));
	check(ok.contains("No error"), "well-formed document passes the syntax check: " + ok);
	check(contents(editor) == formatted, "the syntax check never modifies the buffer");

	bool saved = false;
	for (auto *action : window.menuBar()->findChildren<QAction *>())
		if (action->data().toInt() == 41006) // IDM_FILE_SAVE
		{
			action->trigger();
			saved = true;
		}
	check(saved, "save command present");
	QApplication::processEvents();
	waitUntil([&] { return disk("образец.xml") == formatted; }, "the formatted bytes reach the disk on save");

	trigger(window, QStringLiteral("Linearize XML"));
	check(contents(editor) == linear, "repeat linearize after save reproduces the same bytes");
	editor.send(SCI_UNDO);
}

void broken(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());
	const QByteArray damaged = contents(editor);
	trigger(window, QStringLiteral("Check XML syntax now"));
	const QString error = messageBoxText(QStringLiteral("Check XML syntax"));
	check(error.contains("syntax error"), "broken XML is rejected with an error: " + error);
	check(error.contains("byte"), "the error names a byte position: " + error);
	check(contents(editor) == damaged, "a failed check leaves the buffer untouched");
	check(editor.send(SCI_GETMODIFY) == 0, "a failed check leaves the document unmodified");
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
					else if (stage == "xmltools-broken")
						broken(*window);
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
