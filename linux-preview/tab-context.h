#pragma once

#include <QContextMenuEvent>
#include <QTabBar>
#include <QTabWidget>

#include "upstream-menu.h"

class TabContext final : public QMenu
{
public:
	TabContext(QTabWidget &tabs, UpstreamMenu &menus) : QMenu(&tabs), _tabs(tabs)
	{
		setObjectName("tabContext");
		struct Entry { int command; const char *label, *group; };
		static constexpr Entry entries[]{
#include "tab-context.inc"
		};
		QHash<QString, QMenu *> groups;
		for (const auto &entry : entries)
		{
			QMenu *parent = this;
			if (*entry.group)
			{
				const auto title = QString::fromUtf8(entry.group);
				if (!groups.contains(title))
					groups.insert(title, addMenu(title));
				parent = groups.value(title);
			}
			if (!entry.command)
			{
				parent->addSeparator();
				continue;
			}
			auto *item = parent->addAction(QString::fromUtf8(entry.label));
			auto *source = menus.command(entry.command);
			item->setEnabled(source && source->isEnabled());
			if (source)
			{
				auto sync = [source, item] {
					item->setEnabled(source->isEnabled());
					item->setCheckable(source->isCheckable());
					item->setChecked(source->isChecked());
				};
				sync();
				connect(source, &QAction::changed, item, sync);
				connect(item, &QAction::triggered, source, &QAction::trigger);
			}
		}
		tabs.tabBar()->installEventFilter(this);
		connect(&tabs, &QTabWidget::currentChanged, this, &QMenu::hide);
	}

protected:
	bool eventFilter(QObject *receiver, QEvent *event) override
	{
		if (receiver != _tabs.tabBar() || event->type() != QEvent::ContextMenu)
			return QMenu::eventFilter(receiver, event);
		const auto *request = static_cast<QContextMenuEvent *>(event);
		auto *bar = _tabs.tabBar();
		const bool keyboard = request->reason() == QContextMenuEvent::Keyboard;
		const int index = keyboard ? _tabs.currentIndex() : bar->tabAt(request->pos());
		if (index >= 0)
		{
			_tabs.setCurrentIndex(index);
			popup(keyboard ? bar->mapToGlobal(bar->tabRect(index).center()) : request->globalPos());
		}
		return true;
	}

private:
	QTabWidget &_tabs;
};
