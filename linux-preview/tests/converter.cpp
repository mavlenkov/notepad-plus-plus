#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QDialog>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>

namespace {

void check(bool condition, const char *reason)
{
	if (!condition)
		qFatal("Converter test: %s", reason);
}

QByteArray docBytes(ScintillaEditBase *editor)
{
	const auto len = editor->send(SCI_GETLENGTH);
	QByteArray out(static_cast<qsizetype>(len + 1), '\0');
	editor->send(SCI_GETTEXT, static_cast<uptr_t>(len + 1), reinterpret_cast<sptr_t>(out.data()));
	out.truncate(static_cast<qsizetype>(len));
	return out;
}

void setDocBytes(ScintillaEditBase *editor, const QByteArray &data)
{
	editor->send(SCI_SETREADONLY, 0);
	editor->send(SCI_SETTARGETSTART, 0);
	editor->send(SCI_SETTARGETEND, editor->send(SCI_GETLENGTH));
	editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(data.size()), reinterpret_cast<sptr_t>(data.constData()));
	editor->send(SCI_SETSEL, 0, 0);
}

QMenu *findConverterMenu(QMainWindow &window)
{
	for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
		if (menu->title() == QLatin1String("Converter"))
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

QString triggerExpectingDialog(QMainWindow &window, QAction *action)
{
	for (auto *old : window.findChildren<QMessageBox *>(QStringLiteral("pluginMessage")))
		old->close();
	QApplication::processEvents();
	action->trigger();
	QApplication::processEvents();
	QString dialogText;
	if (auto *box = window.findChild<QMessageBox *>(QStringLiteral("pluginMessage"))) {
		dialogText = box->text();
		box->close();
		QApplication::processEvents();
	}
	return dialogText;
}

void editField(QLineEdit *field, const QString &text)
{
	field->setText(text);
	QMetaObject::invokeMethod(field, "textEdited", Qt::DirectConnection, Q_ARG(QString, text));
}

void verify(QMainWindow &window)
{
	QMenu *conv = findConverterMenu(window);
	check(conv != nullptr, "Converter submenu registered under Plugins");

	const QList<const char *> expectedOrder = {
		"ASCII -> HEX",
		"HEX -> ASCII",
		"Conversion Panel",
	};
	check(conv->actions().size() == expectedOrder.size(), "exact 3 Converter commands");
	for (int i = 0; i < expectedOrder.size(); ++i)
		check(conv->actions().at(i)->text() == QLatin1String(expectedOrder.at(i)), "command title and order");

	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 1, "main document tab exists");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(editor != nullptr, "active Scintilla editor");

	// 1. ASCII -> HEX and HEX -> ASCII on selection (including UTF-8 bytes) + single-step Undo.
	const QByteArray sample = "pre [Hi!] post";
	setDocBytes(editor, sample);
	editor->send(SCI_SETSEL, 5, 8);
	findAction(conv, "ASCII -> HEX")->trigger();
	const QByteArray hexed = docBytes(editor);
	check(hexed == "pre [486921] post", "ASCII -> HEX scopes to selection");
	findAction(conv, "HEX -> ASCII")->trigger();
	check(docBytes(editor) == sample, "HEX -> ASCII round-trips selection");
	editor->send(SCI_UNDO);
	check(docBytes(editor) == hexed, "single Undo reverts HEX -> ASCII");

	// 2. Whole document UTF-8 Cyrillic round-trip + whitespace tolerance in HEX -> ASCII.
	const QByteArray cyrillic = "Привет!";
	setDocBytes(editor, cyrillic);
	findAction(conv, "ASCII -> HEX")->trigger();
	check(docBytes(editor) == "D09FD180D0B8D0B2D0B5D18221", "UTF-8 bytes encoded to uppercase HEX");
	setDocBytes(editor, "d0 9f d1 80\nd0 b8 d0 b2\r\nd0 b5 d1 82 21");
	findAction(conv, "HEX -> ASCII")->trigger();
	check(docBytes(editor) == cyrillic, "HEX -> ASCII ignores whitespace and handles lowercase");

	// 3. Invalid HEX & odd length show warning and keep buffer intact.
	setDocBytes(editor, "48692");
	const QString oddErr = triggerExpectingDialog(window, findAction(conv, "HEX -> ASCII"));
	check(!oddErr.isEmpty() && docBytes(editor) == "48692", "odd-length hex rejected without modifying text");
	setDocBytes(editor, "48ZZ");
	const QString badErr = triggerExpectingDialog(window, findAction(conv, "HEX -> ASCII"));
	check(!badErr.isEmpty() && docBytes(editor) == "48ZZ", "non-hex character rejected without modifying text");

	// 4. Read-only protection.
	setDocBytes(editor, "ro");
	editor->send(SCI_SETREADONLY, 1);
	const QString roErr = triggerExpectingDialog(window, findAction(conv, "ASCII -> HEX"));
	check(!roErr.isEmpty() && docBytes(editor) == "ro", "read-only document is untouched");
	editor->send(SCI_SETREADONLY, 0);

	// 5. Conversion Panel live sync across all 5 bases + singleton reuse.
	findAction(conv, "Conversion Panel")->trigger();
	QApplication::processEvents();
	QDialog *panel = nullptr;
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (auto *d = qobject_cast<QDialog *>(w); d && d->objectName() == QLatin1String("converterPanelDialog"))
			panel = d;
	}
	check(panel != nullptr && panel->isVisible(), "Conversion Panel dialog opens");

	auto *ascii = panel->findChild<QLineEdit *>("converterAscii");
	auto *dec = panel->findChild<QLineEdit *>("converterDec");
	auto *hex = panel->findChild<QLineEdit *>("converterHex");
	auto *bin = panel->findChild<QLineEdit *>("converterBin");
	auto *oct = panel->findChild<QLineEdit *>("converterOct");
	check(ascii && dec && hex && bin && oct, "all 5 conversion fields exist");

	editField(dec, QStringLiteral("65"));
	check(ascii->text() == "A" && hex->text() == "41" && bin->text() == "01000001" && oct->text() == "101",
		"Decimal 65 updates ASCII/Hex/Bin/Oct");

	editField(hex, QStringLiteral("7a"));
	check(ascii->text() == "z" && dec->text() == "122" && bin->text() == "01111010" && oct->text() == "172",
		"Hex 7a updates ASCII/Dec/Bin/Oct");

	editField(bin, QStringLiteral("00101010"));
	check(ascii->text() == "*" && dec->text() == "42" && hex->text() == "2A" && oct->text() == "052",
		"Binary 00101010 updates ASCII/Dec/Hex/Oct");

	editField(oct, QStringLiteral("100"));
	check(ascii->text() == "@" && dec->text() == "64" && hex->text() == "40" && bin->text() == "01000000",
		"Octal 100 updates ASCII/Dec/Hex/Bin");

	editField(ascii, QStringLiteral("0"));
	check(dec->text() == "48" && hex->text() == "30" && bin->text() == "00110000" && oct->text() == "060",
		"ASCII '0' updates Dec/Hex/Bin/Oct");

	// Re-triggering reuses the existing panel instead of creating a second one.
	findAction(conv, "Conversion Panel")->trigger();
	QApplication::processEvents();
	int panelCount = 0;
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (auto *d = qobject_cast<QDialog *>(w); d && d->objectName() == QLatin1String("converterPanelDialog"))
			++panelCount;
	}
	check(panelCount == 1, "Conversion Panel is a single non-modal instance");
	panel->close();
	QApplication::processEvents();

	setDocBytes(editor, {});
	editor->send(SCI_SETSAVEPOINT);
	check(window.close(), "clean close after Converter checks");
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
