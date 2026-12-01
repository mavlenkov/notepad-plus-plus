#pragma once

#include <QContextMenuEvent>
#include <QTabBar>

#include "document-tabs.h"
#include "upstream-menu.h"

class TabContext final : public QMenu
{
public:
	TabContext(DocumentTabs &tabs, UpstreamMenu &menus) : QMenu(&tabs), _tabs(tabs)
	{
		setObjectName("tabContext");
		struct Entry { int command; const char *label; int group; const char *groupLabel; };
		static constexpr Entry entries[]{
#include "tab-context.inc"
		};
		QHash<int, QMenu *> groups;
		for (const auto &entry : entries)
		{
			QMenu *parent = this;
			if (entry.group >= 0)
			{
				parent = groups.value(entry.group);
				if (!parent)
				{
					parent = addMenu(NppUiLanguage::menu("TabBar", QString::number(entry.group), QString::fromUtf8(entry.groupLabel)));
					groups.insert(entry.group, parent);
				}
			}
			if (!entry.command)
			{
				parent->addSeparator();
				continue;
			}
			const auto key = QString::number(entry.command);
			const auto label = NppUiLanguage::menu("TabBar", key, QString::fromUtf8(entry.label));
			auto *item = parent->addAction(label);
			if (entry.command == IDM_PINTAB)
			{
				item->setData(entry.command);
				const auto unpin = NppUiLanguage::menu("TabBar", key + "/alternativeName", QStringLiteral("Unpin Tab"));
				connect(this, &QMenu::aboutToShow, item, [this, item, label, unpin] {
					const bool enabled = _tabs.pinEnabled();
					item->setEnabled(enabled);
					item->setText(enabled && _tabs.isPinned(_tabs.currentWidget()) ? unpin : label);
				});
				connect(item, &QAction::triggered, &_tabs, [this] {
					auto *page = _tabs.currentWidget();
					_tabs.setPinned(page, !_tabs.isPinned(page));
				});
				continue;
			}
			auto *source = menus.command(entry.command);
			item->setEnabled(source && source->isEnabled());
			if (source)
			{
				auto sync = [source, item] {
					item->setEnabled(source->isEnabled());
					item->setCheckable(source->isCheckable());
					item->setChecked(source->isChecked());
					item->setIcon(source->icon());
					item->setIconVisibleInMenu(source->isIconVisibleInMenu());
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
	DocumentTabs &_tabs;
};
