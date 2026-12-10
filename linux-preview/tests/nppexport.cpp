#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QTabWidget>
#include <QTimer>

namespace {

void check(bool condition, const char *reason)
{
	if (!condition)
		qFatal("NppExport test: %s", reason);
}

void setDocBytes(ScintillaEditBase *editor, const QByteArray &data)
{
	editor->send(SCI_SETREADONLY, 0);
	editor->send(SCI_SETTARGETSTART, 0);
	editor->send(SCI_SETTARGETEND, editor->send(SCI_GETLENGTH));
	editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(data.size()), reinterpret_cast<sptr_t>(data.constData()));
	editor->send(SCI_SETSEL, 0, 0);
}

QMenu *findExportMenu(QMainWindow &window)
{
	for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
		if (menu->title() == QLatin1String("NppExport"))
			return menu;
	}
	return nullptr;
}

QAction *findAction(QMenu *menu, const char *title)
{
	for (QAction *action : menu->actions()) {
		if (action->text() == QLatin1String(title))
			return action;
	}
	return nullptr;
}

void verify(QMainWindow &window)
{
	QMenu *exp = findExportMenu(window);
	check(exp != nullptr, "NppExport submenu registered under Plugins");

	const QList<const char *> expectedOrder = {
		"Export to RTF",
		"Export to HTML",
		"Copy RTF to clipboard",
		"Copy HTML to clipboard",
		"Copy all formats to clipboard",
	};
	check(exp->actions().size() == expectedOrder.size(), "exact 5 NppExport commands");
	for (int i = 0; i < expectedOrder.size(); ++i)
		check(exp->actions().at(i)->text() == QLatin1String(expectedOrder.at(i)), "command title and order");

	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 1, "main document tab exists");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(editor != nullptr, "active Scintilla editor");

	// Seed two distinct styles so we verify real style color conversion (BGR -> RGB).
	editor->send(SCI_STYLESETFORE, 1, 0x00112233); // BGR -> #332211
	editor->send(SCI_STYLESETBOLD, 1, 1);
	const QByteArray sample = "int x = 1; // Привет <tag> & {braces}\n";
	setDocBytes(editor, sample);
	editor->send(SCI_STARTSTYLING, 0, 0);
	editor->send(SCI_SETSTYLING, 3, 1);

	// 1. Copy HTML to clipboard.
	findAction(exp, "Copy HTML to clipboard")->trigger();
	const QMimeData *htmlMime = QApplication::clipboard()->mimeData();
	check(htmlMime && htmlMime->hasHtml() && htmlMime->hasText(), "Copy HTML populates HTML and plain text");
	check(htmlMime->text() == QString::fromUtf8(sample), "plain text matches document");
	check(htmlMime->html().contains("#332211") && htmlMime->html().contains("font-weight:bold")
		&& htmlMime->html().contains("&lt;tag&gt; &amp;"),
		"HTML converts Scintilla BGR color to RGB, keeps bold, and escapes HTML entities");

	// 2. Copy RTF to clipboard.
	findAction(exp, "Copy RTF to clipboard")->trigger();
	const QMimeData *rtfMime = QApplication::clipboard()->mimeData();
	check(rtfMime && rtfMime->hasFormat("text/rtf") && rtfMime->hasText(), "Copy RTF populates text/rtf and plain text");
	const QByteArray rtfBytes = rtfMime->data("text/rtf");
	check(rtfBytes.startsWith("{\\rtf1\\ansi")
		&& rtfBytes.contains("\\red51\\green34\\blue17;")
		&& rtfBytes.contains("\\b ")
		&& rtfBytes.contains("\\u1055?")
		&& rtfBytes.contains("\\{braces\\}")
		&& rtfBytes.contains("\\par"),
		"RTF encodes color table, bold, Cyrillic Unicode escapes, braces, and line breaks");

	// 3. Copy all formats to clipboard (selection scope).
	editor->send(SCI_SETSEL, 0, 10); // "int x = 1;"
	findAction(exp, "Copy all formats to clipboard")->trigger();
	const QMimeData *allMime = QApplication::clipboard()->mimeData();
	check(allMime && allMime->hasHtml() && allMime->hasFormat("text/rtf") && allMime->hasText(),
		"Copy all formats populates HTML, RTF, and plain text");
	check(allMime->text() == "int x = 1;", "Copy all formats scopes to active selection");
	check(!allMime->html().contains("braces"), "selection export excludes unselected tail");

	setDocBytes(editor, {});
	editor->send(SCI_SETSAVEPOINT);
	check(window.close(), "clean close after NppExport checks");
}

void schedule()
{
	QTimer::singleShot(0, [] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready] {
			for (auto *widget : QApplication::topLevelWidgets()) {
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible()) {
					ready->stop();
					verify(*window);
					return;
				}
			}
		});
		ready->start(30);
	});
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(schedule)
