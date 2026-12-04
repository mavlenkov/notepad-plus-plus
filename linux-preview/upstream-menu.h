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

private:
	QMenuBar *_bar = nullptr;
	QHash<int, QAction *> _commands;
	QHash<int, QList<QKeySequence>> _bindings;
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
	for (const auto &entry : entries)
	{
		parents.resize(entry.depth);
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
				_commands.insert(entry.id, action);
				if (*entry.keys)
				{
					// Show unavailable bindings in the menu without reserving them in the editor.
					action->setText(label + '\t' + QString::fromUtf8(entry.keyLabel));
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

inline QAction *UpstreamMenu::activate(int id)
{
	auto *action = command(id);
	if (action)
	{
		action->setShortcuts(_bindings.value(id));
		// Menu-owned shortcuts alone do not reach the shortcut map reliably
		// (and never while the menu bar is hidden in fullscreen/post-it):
		// the action must belong to the window widget itself. The object is
		// shared with the menu, so nothing is duplicated or ambiguous.
		if (_bar && _bar->parentWidget())
			_bar->parentWidget()->addAction(action);
		// Qt displays its primary binding automatically. Preserve the upstream
		// legend when it spells the key differently or lists multiple bindings.
		const auto label = action->text();
		if (label.section('\t', 1) == action->shortcut().toString(QKeySequence::NativeText))
			action->setText(label.section('\t', 0, 0));
		action->setEnabled(true);
	}
	return action;
}
