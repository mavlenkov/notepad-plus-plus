#include "ScintillaEditBase.h"
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QMainWindow>
#include <QMenu>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <cassert>
#include <cstdio>

namespace {
QAction *named(QMenu *menu, const QString &text)
{
	for (auto *item : menu->actions())
		if (item->text() == text)
			return item;
	return nullptr;
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *w : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(w))
			window = main;
	assert(window);
	auto *tabs = window->findChild<QTabWidget *>();
	auto *bar = tabs->tabBar();
	auto *menu = tabs->findChild<QMenu *>("tabContext");
	assert(menu && tabs->currentIndex() == 1 && menu->actions().size() == 17);
	auto openMenu = [&](int index) {
		const auto point = bar->tabRect(index).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, point, bar->mapToGlobal(point));
		QApplication::sendEvent(bar, &event);
		assert(menu->isVisible() && tabs->currentIndex() == index);
	};
	openMenu(0);
	auto *readOnly = named(menu, "\"Только Чтение\" Текущего Документа");
	assert(readOnly && readOnly->isEnabled() && !readOnly->isChecked());
	readOnly->trigger();
	menu->hide();
	assert(static_cast<ScintillaEditBase *>(tabs->currentWidget())->send(SCI_GETREADONLY));
	openMenu(0);
	assert(readOnly->isChecked());
	auto *copy = named(menu, "Копировать в Буфер")->menu();
	named(copy, "Имя файла")->trigger();
	assert(QApplication::clipboard()->text() == "second.txt");
	tabs->setCurrentIndex(1);
	assert(!menu->isVisible() && !readOnly->isChecked());
	openMenu(0);
	named(menu, "Закрыть")->trigger();
	assert(tabs->count() == 1 && window->windowFilePath().endsWith("/unicode.txt"));
	QContextMenuEvent keyboard(QContextMenuEvent::Keyboard, {}, {});
	QApplication::sendEvent(bar, &keyboard);
	assert(menu->isVisible());
	menu->hide();
	std::puts("PASS right-click selects the target tab, localized menu order, read-only, copy, close and keyboard context menu");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
