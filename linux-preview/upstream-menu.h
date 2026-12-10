#pragma once

#include <QAction>
#include <QHash>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>

#include "../PowerEditor/src/menuCmdID.h"
#include "ui-language.h"

class UpstreamMenu : public QObject
{
public:
	explicit UpstreamMenu(QMenuBar *bar);
	QAction *command(int id) const { return _commands.value(id); }
	QAction *activate(int id);
	QMenu *windowMenu() const { return _windowMenu; }
	QMenu *pluginsMenu() const { return _pluginsMenu; }
	QMenu *documentListMenu() const { return _documentListMenu; }
	QMenu *macroMenu() const { return _macroMenu; }

	struct CommandInfo
	{
		int id = 0;
		QString name;
		QString category;
		QList<QKeySequence> defaultBindings;
		QList<QKeySequence> bindings;
	};
	QVector<CommandInfo> commandInfos() const;
	QList<QKeySequence> defaultBindings(int id) const { return _bindings.value(id); }
	bool hasShortcutOverride(int id) const { return _shortcutOverrides.contains(id); }
	void setShortcutOverride(int id, const QList<QKeySequence> &bindings);
	void clearShortcutOverride(int id);

private:
	void applyShortcut(int id);
	QMenuBar *_bar = nullptr;
	QHash<int, QAction *> _commands;
	QHash<int, QList<QKeySequence>> _bindings;
	QHash<int, QList<QKeySequence>> _shortcutOverrides;
	QHash<int, QString> _baseLabels;
	QHash<int, QString> _defaultLegends;
	QHash<int, QString> _categories;
	QVector<int> _commandOrder;
	QMenu *_windowMenu = nullptr;
	QMenu *_pluginsMenu = nullptr;
	QMenu *_documentListMenu = nullptr;
	QMenu *_macroMenu = nullptr;
};

inline UpstreamMenu::UpstreamMenu(QMenuBar *bar) : QObject(bar), _bar(bar)
{
	enum class Kind { Menu, Window, DropList, Command, RecentCommand, QuickCommand, Separator };
	struct Entry
	{
		int depth;
		Kind kind;
		int id;
		const char *label;
		const char *folderKey;
		const char *keyLabel;
		const char *keys;
	};
	static constexpr Entry entries[]{
#include "menu-data.inc"
	};

	bar->setNativeMenuBar(false);
	auto *right = new QMenuBar(bar);
	right->setNativeMenuBar(false);
	bar->setCornerWidget(right, Qt::TopRightCorner);
	QList<QMenu *> parents;
	QStringList menuLabels;
	for (const auto &entry : entries)
	{
		parents.resize(entry.depth);
		menuLabels.resize(entry.depth);
		auto label = QString::fromUtf8(entry.label);
		if (entry.kind == Kind::Command || entry.kind == Kind::RecentCommand)
			label = NppUiLanguage::menu("Commands", QString::number(entry.id), label);
		else if (*entry.folderKey)
			label = NppUiLanguage::menu(entry.depth ? "SubEntries" : "Entries", QString::fromLatin1(entry.folderKey), label);
		auto *parent = parents.isEmpty() ? nullptr : parents.last();
		switch (entry.kind)
		{
			case Kind::Menu:
			case Kind::Window:
			case Kind::DropList:
			{
				auto *menubar = entry.kind == Kind::DropList ? right : bar;
				auto *menu = parent ? parent->addMenu(label) : menubar->addMenu(label);
				menu->setSeparatorsCollapsible(false);
				parents.append(menu);
				menuLabels.append(label);
				if (entry.kind == Kind::Window)
					_windowMenu = menu;
				if (entry.depth == 0 && std::string_view(entry.folderKey) == "Plugins")
					_pluginsMenu = menu;
				if (entry.depth == 0 && std::string_view(entry.folderKey) == "macro")
					_macroMenu = menu;
				if (entry.kind == Kind::DropList)
					_documentListMenu = menu;
				break;
			}
			case Kind::Separator:
				parent->addSeparator();
				break;
			case Kind::Command:
			case Kind::RecentCommand:
			{
				auto *action = parent->addAction(label);
				action->setEnabled(false);
				if (entry.kind == Kind::RecentCommand)
					action->setVisible(false);
				action->setData(entry.id);
				if (!_commands.contains(entry.id))
					_commandOrder.append(entry.id);
				_commands.insert(entry.id, action);
				_baseLabels.insert(entry.id, label);
				_categories.insert(entry.id, menuLabels.isEmpty() ? QString() : NppUiLanguage::plainCaption(menuLabels.first()));
				if (*entry.keys)
				{
					// Show unavailable bindings in the menu without reserving them in the editor.
					action->setText(label + '\t' + QString::fromUtf8(entry.keyLabel));
					_defaultLegends.insert(entry.id, QString::fromUtf8(entry.keyLabel));
					_bindings.insert(entry.id, QKeySequence::listFromString(
						QString::fromLatin1(entry.keys), QKeySequence::PortableText));
				}
				break;
			}
			case Kind::QuickCommand:
			{
				auto *source = command(entry.id);
				auto *quick = right->addAction(label);
				quick->setEnabled(source->isEnabled());
				connect(source, &QAction::changed, quick, [quick, source] { quick->setEnabled(source->isEnabled()); });
				connect(quick, &QAction::triggered, source, &QAction::trigger);
				break;
			}
		}
	}
}

inline QVector<UpstreamMenu::CommandInfo> UpstreamMenu::commandInfos() const
{
	QVector<CommandInfo> result;
	for (const int id : _commandOrder)
	{
		auto *action = _commands.value(id);
		if (!action)
			continue;
		CommandInfo info;
		info.id = id;
		info.name = NppUiLanguage::plainCaption(_baseLabels.value(id));
		info.category = _categories.value(id);
		info.defaultBindings = _bindings.value(id);
		info.bindings = _shortcutOverrides.contains(id) ? _shortcutOverrides.value(id) : info.defaultBindings;
		result.append(info);
	}
	return result;
}

inline void UpstreamMenu::setShortcutOverride(int id, const QList<QKeySequence> &bindings)
{
	if (!_commands.contains(id))
		return;
	_shortcutOverrides.insert(id, bindings);
	applyShortcut(id);
}

inline void UpstreamMenu::clearShortcutOverride(int id)
{
	if (!_commands.contains(id))
		return;
	_shortcutOverrides.remove(id);
	applyShortcut(id);
}

inline void UpstreamMenu::applyShortcut(int id)
{
	auto *action = command(id);
	if (!action)
		return;
	action->setShortcuts(_shortcutOverrides.contains(id) ? _shortcutOverrides.value(id) : _bindings.value(id));
	QString label = _baseLabels.value(id, action->text().section('\t', 0, 0));
	if (!_shortcutOverrides.contains(id))
	{
		// Qt displays its primary binding automatically. Preserve the upstream
		// legend when it spells the key differently or lists multiple bindings.
		const QString legend = _defaultLegends.value(id);
		if (!legend.isEmpty() && legend != action->shortcut().toString(QKeySequence::NativeText))
			label += '\t' + legend;
	}
	action->setText(label);
}

inline QAction *UpstreamMenu::activate(int id)
{
	auto *action = command(id);
	if (action)
	{
		applyShortcut(id);
		// Menu-owned shortcuts alone do not reach the shortcut map reliably
		// (and never while the menu bar is hidden in fullscreen/post-it):
		// the action must belong to the window widget itself. The object is
		// shared with the menu, so nothing is duplicated or ambiguous.
		if (_bar && _bar->parentWidget())
			_bar->parentWidget()->addAction(action);
		action->setEnabled(true);
	}
	return action;
}
