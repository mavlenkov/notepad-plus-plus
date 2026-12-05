#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QHeaderView>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTimer>
#include <QtTest/QTest>
#include <cstdio>

namespace {
void check(bool passed, const char *message)
{
	if (!passed)
		qFatal("Character panel: %s", message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *candidate : window.findChildren<QAction *>())
		if (candidate->data().toInt() == id && qobject_cast<QMenu *>(candidate->parent()))
			return *candidate;
	qFatal("Character panel: missing command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	check(item.isEnabled(), "menu command is enabled");
	item.trigger();
	QApplication::processEvents();
}

QByteArray text(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

QByteArray disk(const QString &path)
{
	QFile file(path);
	check(file.open(QIODevice::ReadOnly), "fixture can be read");
	return file.readAll();
}

QString cell(QTreeWidget &table, int row, int column)
{
	auto *item = table.topLevelItem(row);
	check(item, "table row exists");
	return item->text(column);
}

void choose(QTreeWidget &table, int row)
{
	table.setCurrentItem(table.topLevelItem(row));
	QApplication::processEvents();
}

void doubleClick(QTreeWidget &table, int row, int column)
{
	auto *item = table.topLevelItem(row);
	check(item, "double-click row exists");
	const auto index = table.indexFromItem(item, column);
	table.scrollTo(index, QAbstractItemView::PositionAtCenter);
	QApplication::processEvents();
	const auto rect = table.visualRect(index);
	check(rect.isValid(), "double-click cell is visible");
	for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease})
	{
		const auto pos = rect.center();
		QMouseEvent click(type, pos, table.viewport()->mapToGlobal(pos), Qt::LeftButton,
			type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(table.viewport(), &click);
	}
	QApplication::processEvents();
}

void saveAs(QMainWindow &window, const QString &path)
{
	QTimer::singleShot(0, [path] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(dialog, "Save As dialog appears");
		dialog->selectFile(QDir::current().filePath(path));
		QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
	});
	command(window, IDM_FILE_SAVEAS);
	QApplication::processEvents();
}

void saveExpectingFailure(QMainWindow &window, bool &seen)
{
	seen = false;
	QTimer::singleShot(0, [&seen] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		check(box && !box->text().isEmpty(), "unrepresentable save shows the explicit error");
		seen = true;
		box->accept();
	});
	command(window, IDM_FILE_SAVE);
	QApplication::processEvents();
}

void verify(QMainWindow &window)
{
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *dock = window.findChild<QDockWidget *>("characterPanel");
	auto *table = window.findChild<QTreeWidget *>("characterPanelTable");
	auto &toggle = action(window, IDM_EDIT_CHAR_PANEL);
	check(tabs && tabs->count() >= 2 && dock && table, "panel and two documents exist");
	check(toggle.isEnabled() && toggle.isCheckable() && !toggle.isChecked() && !dock->isVisible(), "Edit command is enabled with documents");
	check(toggle.text() == (ru ? "Табл&ица символов ASCII" : "Character &Panel"), "localized menu command differs from panel caption");
	check(dock->windowTitle() == (ru ? "Таблица символов ASCII" : "ASCII Codes Insertion Panel"), "localized panel caption");
	check(window.dockWidgetArea(dock) == Qt::RightDockWidgetArea, "original default right docking area");

	toggle.trigger();
	QApplication::processEvents();
	check(dock->isVisible() && toggle.isChecked() && table->hasFocus(), "command opens and focuses the panel");
	const QStringList headers = ru
		? QStringList{"Dec", "Hex", "Символ", "HTML Имя", "HTML Десятичная", "HTML Шестнадцат."}
		: QStringList{"Value", "Hex", "Character", "HTML Name", "HTML Decimal", "HTML Hexadecimal"};
	QStringList actualHeaders;
	for (int column = 0; column < table->columnCount(); ++column)
		actualHeaders.append(table->headerItem()->text(column));
	check(table->columnCount() == 6 && table->topLevelItemCount() == 256 && actualHeaders == headers, "six nativeLang columns and bytes 0..255");
	check(cell(*table, 0, 0) == "0" && cell(*table, 0, 1) == "00" && cell(*table, 0, 2) == "NULL", "control row zero uses the original NULL name");
	check(cell(*table, 9, 2) == "TAB" && cell(*table, 13, 2) == "CR" && cell(*table, 32, 2) == "Space" && cell(*table, 127, 2) == "DEL", "ASCII control names");
	check(cell(*table, 38, 3) == "&amp;" && cell(*table, 38, 4) == "&#38;" && cell(*table, 38, 5) == "&#x26;", "HTML ampersand name/decimal/hex");
	check(cell(*table, 45, 4) == "&#8722;" && cell(*table, 45, 5) == "&#x2212;", "minus uses the original Unicode HTML number");
	check(cell(*table, 128, 2) == QString::fromUtf8("€") && cell(*table, 128, 3) == "&euro;"
		&& cell(*table, 128, 4) == "&#8364;" && cell(*table, 128, 5) == "&#x20ac;", "byte 128 uses the original euro entity and Unicode HTML number");

	auto *target = static_cast<ScintillaEditBase *>(tabs->widget(1));
	check(target && tabs->currentWidget() == target && text(*target) == "TARGET\r\n", "UTF-8 BOM target is initially active");
	target->send(SCI_SETSEL, 0, 1);
	choose(*table, 0);
	QTest::keyClick(table, Qt::Key_Return);
	QApplication::processEvents();
	check(text(*target) == QByteArray("\0ARGET\r\n", 8) && target->hasFocus(), "Enter on NULL replaces the selection and restores editor focus");
	command(window, IDM_FILE_SAVE);
	check(disk("target.txt") == QByteArray::fromHex("efbbbf") + QByteArray("\0ARGET\r\n", 8), "save writes BOM, NUL and CRLF exactly");
	command(window, IDM_EDIT_UNDO);
	check(text(*target) == "ARGET\r\n", "first Undo removes only the inserted NUL");
	command(window, IDM_FILE_SAVE);
	check(disk("target.txt") == QByteArray::fromHex("efbbbf") + "ARGET\r\n", "the deletion-only intermediate state is independently savable");
	command(window, IDM_EDIT_UNDO);
	check(text(*target) == "TARGET\r\n", "second Undo restores the removed selection");
	command(window, IDM_FILE_SAVE);
	check(disk("target.txt") == QByteArray::fromHex("efbbbf") + "TARGET\r\n", "second Undo plus Save restores the original bytes");

	target->send(SCI_SETSEL, 0, 1);
	doubleClick(*table, 38, 3);
	if (text(*target) != "&amp;ARGET\r\n" || !target->hasFocus())
		qFatal("Character panel: html-cell insertion produced [%s] focus=%d", text(*target).toHex().constData(), int(target->hasFocus()));
	command(window, IDM_EDIT_UNDO);
	command(window, IDM_EDIT_UNDO);
	check(text(*target) == "TARGET\r\n", "cell-text insertion also keeps the original two Undo steps");
	target->send(SCI_SETSEL, 0, 1);
	doubleClick(*table, 65, 2);
	check(text(*target) == "AARGET\r\n", "double-click on Character inserts the byte character");
	command(window, IDM_EDIT_UNDO);
	command(window, IDM_EDIT_UNDO);
	check(text(*target) == "TARGET\r\n", "character insertion undone cleanly");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	target->send(SCI_SETSEL, 0, 1);
	doubleClick(*table, 65, 2);
	check(text(*target) == "TARGET\r\n" && target->hasFocus(), "read-only editor refuses the pair and still receives focus");
	command(window, IDM_EDIT_TOGGLEREADONLY);

	// A fresh empty document can choose the explicit regional page directly;
	// the first Save As then proves the declared byte encoding.
	command(window, IDM_FILE_NEW);
	auto *legacy = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(legacy && legacy != target, "regional document is active");
	command(window, IDM_FORMAT_WIN_1251);
	check(cell(*table, 192, 2) == QString::fromUtf8("А") && cell(*table, 192, 3).isEmpty()
		&& cell(*table, 192, 4).isEmpty() && cell(*table, 192, 5).isEmpty(), "Windows-1251 row decodes Cyrillic and suppresses HTML entity columns");
	choose(*table, 192);
	QTest::keyClick(table, Qt::Key_Return);
	check(text(*legacy) == QString::fromUtf8("А").toUtf8(), "regional byte is inserted as its Unicode character");
	saveAs(window, "legacy.txt");
	check(disk("legacy.txt") == QByteArray::fromHex("c0") && !window.isWindowModified(), "save returns the exact Windows-1251 byte without a BOM");
	legacy->sends(SCI_APPENDTEXT, 4, "\xf0\x9f\x8c\x8d");
	bool failureSeen = false;
	saveExpectingFailure(window, failureSeen);
	check(failureSeen && disk("legacy.txt") == QByteArray::fromHex("c0") && window.isWindowModified()
		&& text(*legacy).endsWith("\xf0\x9f\x8c\x8d"), "unrepresentable save preserves source bytes and the editable buffer");
	command(window, IDM_EDIT_UNDO);
	check(text(*legacy) == QString::fromUtf8("А").toUtf8(), "the unrepresentable edit remains undoable after the refused save");

	// Returning to the UTF-8 document restores the entity table in place.
	tabs->setCurrentIndex(1);
	QApplication::processEvents();
	check(cell(*table, 38, 3) == "&amp;" && cell(*table, 192, 2) != QString::fromUtf8("А"), "switching the active document refreshes the codepage rows");
	toggle.trigger();
	QApplication::processEvents();
	check(!dock->isVisible() && !toggle.isChecked(), "the same Edit command closes the panel");
	std::printf("PASS %s character panel insertion, encoding refresh, exact saves and read-only refusal\n", ru ? "Russian" : "English");
	qApp->quit();
}

void schedule()
{
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
			{
				verify(*window);
				return;
			}
		qFatal("Character panel: missing main window");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
