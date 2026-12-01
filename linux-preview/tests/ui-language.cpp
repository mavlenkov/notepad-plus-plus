#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QPushButton>
#include <QTabBar>
#include <QTimer>
#include <cstdio>

namespace {
struct Labels
{
	const char *language, *file, *replace, *projects, *count, *result;
};

constexpr Labels cases[] = {
	{"german", "&Datei", "Ersetzen", "In Projekten suchen", "Z&ählen", "Zähler: 2 Treffer"},
	{"russian", "&Файл", "Замена", "Найти в Проектах", "&Подсчитать", "Подсчёт: 2 совпадений"},
	{"english", "&File", "Replace", "Find in Projects", "Coun&t", "Count: 2 matches"},
	{"welsh", "&Ffeil", "Newid", "Find in Projects", "Cyfrif", "Count: 2 matches"},
	{"arabic", "&ملف", "استبدال", "Find in Projects", "مجمو&ع", "المجموع: 2 تطابق."}
};

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Interface language: %s", message);
}

void command(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id && item->isEnabled())
		{
			item->trigger();
			return;
		}
	qFatal("Missing command %d", id);
}

void verify(QMainWindow &window, const Labels &labels)
{
	check(window.menuBar()->actions().first()->text() == labels.file, "main menu follows selected language");
	check(qApp->isRightToLeft() == (QByteArray(labels.language) == "arabic"), "interface layout direction");
	command(window, IDM_SEARCH_REPLACE);
	auto *dialog = window.findChild<QDialog *>("findDialog");
	check(dialog && dialog->isVisible() && dialog->windowTitle() == labels.replace, "Replace dialog title");
	check(dialog->findChild<QTabBar *>()->tabText(3) == labels.projects, "missing translated tab falls back to English");
	command(window, IDM_SEARCH_FIND);
	auto *field = dialog->findChild<QComboBox *>("findWhat");
	check(field, "language-independent Find field");
	field->setEditText("fn");
	QPushButton *count = nullptr;
	for (auto *button : dialog->findChildren<QPushButton *>())
		if (button->text() == labels.count && button->isVisible())
			count = button;
	check(count, "localized Count button");
	count->click();
	const auto message = dialog->findChild<QLabel *>("findStatus")->text();
	if (!message.startsWith(labels.result))
		qFatal("Expected '%s', received '%s'", labels.result, qPrintable(message));
	dialog->reject();

	if (qEnvironmentVariableIsSet("PREVIEW_SELECT_LANGUAGE"))
	{
		const QString select = qEnvironmentVariable("PREVIEW_SELECT_LANGUAGE");
		QTimer::singleShot(0, [select] {
			auto *preferences = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			check(preferences, "Preferences opens from the translated Settings menu");
			preferences->findChild<QListWidget *>()->setCurrentRow(0);
			auto *list = preferences->findChild<QComboBox *>("uiLanguage");
			check(list && list->isVisible(), "the General page has a language selector");
			const int index = list->findData(select);
			check(index >= 0, "the catalog or system language is selectable");
			list->setCurrentIndex(index);
			preferences->accept();
		});
		command(window, IDM_SETTING_PREFERENCE);
	}
	std::printf("PASS %s menus, Replace tabs, counted search and language preference\n", labels.language);
	qApp->quit();
}

void schedule()
{
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
				for (const auto &labels : cases)
					if (qEnvironmentVariable("PREVIEW_EXPECT_LANGUAGE") == labels.language)
					{
						verify(*window, labels);
						return;
					}
		qFatal("Missing editor or unknown language case");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
