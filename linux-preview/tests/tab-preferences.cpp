#include "menuCmdID.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <cassert>
#include <cstdio>

namespace
{
QCheckBox *checkbox(QDialog *dialog, const QString &name)
{
	for (auto *box : dialog->findChildren<QCheckBox *>())
		if (box->text() == name && box->isVisible())
			return box;
	qFatal("Missing checkbox: %s", qPrintable(name));
}

QAbstractButton *tabButton(QTabBar *bar, int index, const char *name)
{
	auto *buttons = bar->tabButton(index, QTabBar::RightSide);
	return buttons ? buttons->findChild<QAbstractButton *>(name) : nullptr;
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	assert(window);
	QAction *preferences = nullptr;
	for (auto *top : window->menuBar()->actions())
		if (top->text().remove('&') == "Опции")
			for (auto *action : top->menu()->actions())
				if (action->data().toInt() == IDM_SETTING_PREFERENCE)
					preferences = action;
	assert(preferences && preferences->isEnabled());
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	assert(tabs && tabs->count() == 2 && tabs->currentIndex() == 1);
	auto *bar = tabs->tabBar();
	auto *active = tabs->currentWidget();
	const bool restart = qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART");
	assert(tabs->isMovable() == !restart);
	assert(bar->property("nppDrawTabTopBar").toBool() == !restart);
	assert(bar->property("nppDrawInactiveTab").toBool() == !restart);
	if (!restart)
	{
		auto *pin = tabButton(bar, 0, "tabPinButton");
		assert(pin && pin->isEnabled());
		pin->click();
		assert(pin->accessibleName() == "Открепить Вкладку");
	}
	else
		assert(!bar->tabButton(0, QTabBar::RightSide));

	QTimer::singleShot(0, [&] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		assert(dialog && dialog->windowTitle() == "Настройки");
		auto *list = dialog->findChild<QListWidget *>();
		assert(list);
		const auto category = list->findItems("Панель Вкладок", Qt::MatchExactly);
		assert(category.size() == 1);
		list->setCurrentItem(category.first());
		auto *lock = checkbox(dialog, "Запретить перетаскивание");
		auto *inactiveColor = checkbox(dialog, "Сменить цвет неактивной вкладки");
		auto *line = checkbox(dialog, "Оранжевая линия над активной");
		auto *close = checkbox(dialog, "Кнопка закрытия");
		auto *pin = checkbox(dialog, "Возможность закрепления вкладки");
		auto *only = checkbox(dialog, "Отображать только закрепленные кнопки");
		auto *inactive = checkbox(dialog, "Отображать кнопки неактивных вкладок");
		assert(lock->isChecked() == restart && line->isChecked() == !restart && inactiveColor->isChecked() == !restart);
		assert(close->isChecked() == !restart && pin->isChecked() == !restart);
		assert(only->isChecked() == restart && only->isEnabled() == !restart);
		assert(!inactive->isChecked() && inactive->isEnabled() == !restart);
		if (!restart)
		{
			lock->click();
			line->click();
			inactiveColor->click();
			assert(!tabs->isMovable() && !bar->property("nppDrawTabTopBar").toBool() && !bar->property("nppDrawInactiveTab").toBool());
			inactive->click();
			only->click();
			assert(tabButton(bar, 0, "tabPinButton")->isEnabled() && !tabButton(bar, 1, "tabPinButton")->isEnabled());
			close->click();
			assert(inactive->isEnabled() && inactive->isChecked() && only->isEnabled());
			pin->click();
			assert(!bar->tabButton(0, QTabBar::RightSide) && !bar->tabButton(1, QTabBar::RightSide));
			assert(!only->isEnabled() && only->isChecked() && !inactive->isEnabled() && !inactive->isChecked());
			pin->click();
			assert(only->isEnabled() && only->isChecked() && inactive->isEnabled() && !inactive->isChecked());
			assert(!tabButton(bar, 0, "tabPinButton")->isEnabled());
			pin->click();
		}
		else
		{
			close->click();
			assert(!only->isEnabled() && only->isChecked() && inactive->isEnabled() && !inactive->isChecked());
			assert(tabButton(bar, 0, "tabCloseButton") && !tabButton(bar, 0, "tabPinButton"));
		}
		dialog->accept();
	});
	preferences->trigger();
	assert(!tabs->isMovable() && tabs->currentWidget() == active);
	window->activateWindow();
	active->setFocus();
	QApplication::processEvents();
	QTest::keyClick(active, Qt::Key_PageUp, Qt::ControlModifier | Qt::ShiftModifier);
	assert(tabs->currentWidget() == active && tabs->currentIndex() == 0);
	QTest::keyClick(active, Qt::Key_PageDown, Qt::ControlModifier | Qt::ShiftModifier);
	assert(tabs->currentWidget() == active && tabs->currentIndex() == 1);
	assert(window->close());
	std::puts(restart
		? "PASS tab settings applied on restart, dependent checkboxes and keyboard reordering with drag disabled"
		: "PASS live tab appearance and buttons, pin removal, retained pinned-only choice and cleared inactive buttons");
}

void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
