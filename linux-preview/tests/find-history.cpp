#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace {
const QByteArray body("needle Needlework Needle\nRED BLUE REMOVE\n");

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Find history %s: %s", qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART") ? "restart" : "setup", message);
}

void command(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id && item->isEnabled())
		{
			item->trigger();
			QCoreApplication::processEvents();
			return;
		}
	qFatal("Missing enabled command %d", id);
}

QDialog &open(QMainWindow &window, bool replace)
{
	command(window, replace ? IDM_SEARCH_REPLACE : IDM_SEARCH_FIND);
	for (auto *widget : QApplication::topLevelWidgets())
		if (widget->isVisible() && widget->windowTitle() == (replace ? QStringLiteral("Замена") : QStringLiteral("Найти")))
			if (auto *dialog = qobject_cast<QDialog *>(widget))
				return *dialog;
	qFatal("Expected the modeless search dialog");
}

QComboBox &field(QDialog &dialog, const QString &title)
{
	for (auto *item : dialog.findChildren<QComboBox *>())
		if (item->accessibleName() == title)
			return *item;
	qFatal("No history field %s", qPrintable(title));
}

QAbstractButton &button(QDialog &dialog, const QString &label)
{
	for (auto *item : dialog.findChildren<QAbstractButton *>())
		if (item->text().remove('&') == label || item->accessibleName() == label)
			return *item;
	qFatal("No search control %s", qPrintable(label));
}

void click(QDialog &dialog, const QString &label)
{
	auto &item = button(dialog, label);
	check(item.isEnabled() && item.isVisible(), "requested control is available to the user");
	item.click();
	QCoreApplication::processEvents();
}

void escape(QDialog &dialog, ScintillaEditBase &editor)
{
	auto &input = field(dialog, QStringLiteral("Найти"));
	input.lineEdit()->setFocus();
	QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier), release(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
	QApplication::sendEvent(input.lineEdit(), &press);
	QApplication::sendEvent(input.lineEdit(), &release);
	QCoreApplication::processEvents();
	check(!dialog.isVisible() && (editor.hasFocus() || editor.isAncestorOf(QApplication::focusWidget())),
		"Escape hides the dialog and returns focus to the editor");
}

QStringList items(const QComboBox &box)
{
	QStringList result;
	for (int i = 0; i < box.count(); ++i)
		result.append(box.itemText(i));
	return result;
}

QString older(int i) { return QStringLiteral("запрос %1").arg(i); }

QByteArray text(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void repeatLast(QMainWindow &window, ScintillaEditBase &page)
{
	page.send(SCI_SETSEL, 0, 0);
	command(window, IDM_SEARCH_FINDNEXT);
	const int at = text(page).indexOf(" Needle\n") + 1;
	check(at > 0 && page.send(SCI_GETSELECTIONSTART) == at && page.send(SCI_GETSELECTIONEND) == at + 6,
		"F3 in the editor repeats the executed whole-word, case-sensitive pattern");
}

const QString whole = QStringLiteral("Только целые слова"), matchCase = QStringLiteral("Учитывать регистр");
const QString wrap = QStringLiteral("Зациклить поиск"), backwards = QStringLiteral("Обратное направление поиска");
const QString split = QStringLiteral("2 направления поиска"), dot = QStringLiteral(". - новая строка");
const QString extended = QStringLiteral("Расширенный (\\n, \\r, \\t, \\0, \\x...)");
const QString confirm = QStringLiteral("Подтвердите действие «Заменить всё во всех открытых документах»");
const QString inSelection = QStringLiteral("В выделенном");

void prepare(QMainWindow &window, ScintillaEditBase &page)
{
	auto &find = open(window, false);
	auto &needle = field(find, QStringLiteral("Найти"));
	auto &replacement = field(find, QStringLiteral("Заменить на"));
	check(needle.currentText().isEmpty() && !needle.count() && !replacement.count(), "clean profile starts with empty fields");
	click(find, QStringLiteral("Подсчитать"));
	check(!needle.count(), "an empty query is never a dropdown item");
	for (int i = 0; i < 12; ++i)
	{
		needle.setEditText(older(i));
		click(find, QStringLiteral("Подсчитать"));
	}
	escape(find, page);
	auto &replace = open(window, true);
	auto runReplace = [&](const QString &pattern, const QString &value) {
		needle.setEditText(pattern);
		replacement.setEditText(value);
		click(replace, QStringLiteral("Заменить все"));
	};
	runReplace("RED", QStringLiteral("Первый"));
	runReplace("BLUE", QStringLiteral("Второй"));
	runReplace("ReD", QStringLiteral("пЕРВЫЙ"));
	runReplace("REMOVE", {});
	check(text(page) == QByteArray("needle Needlework Needle\nПервый Второй \n"), "replace and delete affected the editor");
	check(items(replacement) == QStringList({QStringLiteral("пЕРВЫЙ"), QStringLiteral("Второй")}),
		"case-insensitive replacement history keeps the latest spelling and excludes the empty deletion");
	escape(replace, page);
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	open(window, false);
	needle.setEditText(QString::fromUtf8("🌍").repeated(1024)); // 2048 UTF-16 code units.
	click(find, QStringLiteral("Подсчитать"));
	needle.setEditText("Needle");
	click(find, QStringLiteral("Подсчитать"));

	click(find, QStringLiteral("Регуляр. выражен."));
	click(find, dot);
	click(find, extended);
	for (const auto &option : {whole, matchCase, backwards, wrap, split})
		click(find, option);
	click(find, QStringLiteral("Всегда"));
	find.findChild<QSlider *>()->setValue(97);
	escape(find, page);
	auto &dialog = open(window, true);
	click(dialog, confirm);
	needle.setEditText(QStringLiteral("запрос без запуска"));
	replacement.setEditText(QStringLiteral("замена без запуска"));
	escape(dialog, page);
	repeatLast(window, page);
	open(window, true);
	check(!items(needle).contains(QStringLiteral("запрос без запуска")) && !items(replacement).contains(QStringLiteral("замена без запуска")),
		"closing unexecuted edits and pressing F3 leaves the unused strings out of both lists");
	click(dialog, inSelection);
	needle.setEditText(QStringLiteral("оставленное в поле"));
	replacement.setEditText({});
	escape(dialog, page);
	command(window, IDM_FILE_SAVE);
	check(window.close(), "first process uses normal application exit");
}

void restored(QMainWindow &window, ScintillaEditBase &page)
{
	auto &dialog = open(window, true);
	auto &needle = field(dialog, QStringLiteral("Найти"));
	auto &replacement = field(dialog, QStringLiteral("Заменить на"));
	QStringList expected{"Needle", "REMOVE", "ReD", "BLUE"};
	for (int i = 11; i >= 7; --i)
		expected.append(older(i));
	const auto actual = items(needle);
	if (actual != expected)
		qFatal("Restored Find list %s, expected %s", qPrintable(actual.join(" | ")), qPrintable(expected.join(" | ")));
	check(needle.currentText() == "Needle" && replacement.currentText().isEmpty(), "restore last executed Find and an explicitly empty Replace field");
	check(items(replacement) == QStringList({QStringLiteral("пЕРВЫЙ"), QStringLiteral("Второй")}),
		"the separate Replace dropdown survives an empty current replacement");
	for (const auto &option : {whole, matchCase, backwards, split, extended, dot})
		check(button(dialog, option).isChecked(), "saved search options restored");
	check(!button(dialog, wrap).isChecked() && !button(dialog, confirm).isChecked() && !button(dialog, inSelection).isChecked(),
		"wrap and replace confirmation stay off, and selection-only scope is local to a document");
	check(button(dialog, QStringLiteral("Всегда")).isChecked() && dialog.findChild<QSlider *>()->value() == 97,
		"transparency mode and percentage restored");
	check(!button(dialog, dot).isEnabled(), "dot-newline choice is retained while Extended mode is active");
	escape(dialog, page);
	page.send(SCI_SETSEL, 0, 0);
	command(window, IDM_SEARCH_FINDNEXT);
	check(page.send(SCI_GETSELECTIONEMPTY) && page.send(SCI_GETCURRENTPOS) == 0,
		"a restored field does not start a search until the user executes it in this process");
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	open(window, false);
	check(needle.currentText() == "Needle", "blank line leaves the restored search field untouched");
	click(dialog, QStringLiteral("Подсчитать"));
	escape(dialog, page);
	repeatLast(window, page);
	open(window, true);
	needle.setEditText(QStringLiteral("ещё не запускали"));
	escape(dialog, page);
	repeatLast(window, page);
	check(window.close(), "restored profile closes through the normal window");
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real main window");
	if (qEnvironmentVariableIsSet("PREVIEW_FIND_HISTORY_LIMIT"))
	{
		auto &dialog = open(*window, true);
		check(!field(dialog, QStringLiteral("Найти")).count() && !field(dialog, QStringLiteral("Заменить на")).count(),
			"zero history limit clears both lists across restarts without a search");
		check(window->close(), "history limit change survives normal exit");
		std::puts("PASS saved Find and Replace history stays empty after disabling or re-enabling history");
		return;
	}
	for (auto *item : window->findChildren<QAction *>())
	{
		const auto id = item->data().toInt();
		if (id == IDM_SEARCH_FINDNEXT || id == IDM_SEARCH_FINDPREV)
			check(!item->isEnabled() && item->shortcut() == QKeySequence(id == IDM_SEARCH_FINDNEXT ? "F3" : "Shift+F3"),
				"repeat shortcuts are assigned and inactive before the first search dialog opens");
	}
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count(), "an editor tab exists");
	tabs->setCurrentIndex(0);
	auto *page = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(page, "a real Scintilla editor");
	page->setFocus();
	page->sends(SCI_SETTEXT, 0, body.constData());
	page->send(SCI_GOTOPOS, page->send(SCI_GETLENGTH)); // Empty last line cannot seed the Find field.
	page->send(SCI_SETSAVEPOINT);
	if (qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART"))
	{
		restored(*window, *page);
		std::puts("PASS normal restart restores bounded separate field histories, saved settings, empty replacement and last executed F3");
	}
	else
	{
		prepare(*window, *page);
		std::puts("PASS genuine Find/Replace commands, case-insensitive MRU, empty deletion, Escape and untouched drafts");
	}
}
void schedule()
{
	if (qEnvironmentVariableIsSet("PREVIEW_FIND_HISTORY_LIMIT"))
	{
		const int limit = qEnvironmentVariableIntValue("PREVIEW_FIND_HISTORY_LIMIT");
		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		if (!limit)
			check(!prefs.value("Search/Finds").toStringList().isEmpty()
				&& prefs.value("Search/Replacements").toStringList().size() > 1, "both histories exist before setting the limit to zero");
		prefs.setValue("Search/nbMaxFindHistoryFind", limit);
		prefs.setValue("Search/nbMaxFindHistoryReplace", limit);
		prefs.sync();
	}
	QTimer::singleShot(20, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
