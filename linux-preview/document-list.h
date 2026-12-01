#pragma once

#include <algorithm>
#include <functional>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QCollator>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QTreeWidget>

#include "../PowerEditor/src/menuCmdID.h"
#include "ui-language.h"

class DocumentList final : public QDockWidget
{
public:
	struct Entry
	{
		QPointer<QWidget> page;
		int view;
		QString name, path;
		QIcon icon;
		QColor colour;

		bool operator==(const Entry &other) const
		{
			return page == other.page && view == other.view && name == other.name && path == other.path &&
				icon.cacheKey() == other.icon.cacheKey() && colour == other.colour;
		}
	};

	using Activate = std::function<void(QWidget *)>;
	using Close = std::function<void(const QList<QWidget *> &)>;
	using Context = std::function<void(QWidget *, const QPoint &)>;

	DocumentList(QWidget *parent, QSettings &settings, Activate activate, Close closePages, Context context, std::function<void()> newFile) :
		QDockWidget(NppUiLanguage::panel("DocList", "PanelTitle"), parent), _settings(settings),
		_activate(std::move(activate)), _close(std::move(closePages)), _context(std::move(context)), _newFile(std::move(newFile))
	{
		setObjectName(QStringLiteral("documentList"));
		_tree = new QTreeWidget(this);
		_tree->setObjectName(QStringLiteral("documentListView"));
		_tree->setAccessibleName(windowTitle());
		_tree->setHeaderLabels({caption("ColumnName"), caption("ColumnExt"), caption("ColumnPath")});
		_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
		_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
		_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
		_tree->setUniformRowHeights(true);
		_tree->setRootIsDecorated(false);
		_tree->setIndentation(0);
		_tree->setExpandsOnDoubleClick(false);
		_tree->setItemDelegate(new Delegate(_tree));
		_tree->setIconSize(QSize(16, 16));
		setWidget(_tree);
		setFocusProxy(_tree);

		_options = new QMenu(this);
		_options->setObjectName(QStringLiteral("documentListOptions"));
		_extension = option("documentListExtension", "ColumnExt", "DocumentList/ShowExtension", true);
		_directory = option("documentListPath", "ColumnPath", "DocumentList/ShowPath", false);
		_options->addSeparator();
		_grouped = option("documentListGroups", "ListGroups", "DocumentList/GroupByView", true);

		auto *header = _tree->header();
		header->setSectionsClickable(true);
		header->setSectionsMovable(false);
		header->setStretchLastSection(false);
		header->setSectionResizeMode(Name, QHeaderView::Stretch);
		header->setMinimumSectionSize(16);
		header->resizeSection(Extension, settings.value("DocumentList/ExtensionWidth", 50).toInt());
		header->resizeSection(Directory, settings.value("DocumentList/PathWidth", 50).toInt());
		applyColumns();
		connect(header, &QHeaderView::sectionResized, this, [this](int column, int, int width) {
			if (column != Name && width > 0 && !_tree->isColumnHidden(column))
				_settings.setValue(column == Extension ? "DocumentList/ExtensionWidth" : "DocumentList/PathWidth", width);
		});
		connect(header, &QHeaderView::sectionClicked, this, [this](int column) {
			if (_sortColumn != column)
			{
				_sortColumn = column;
				_descending = false;
			}
			else if (!_descending)
				_descending = true;
			else
				_sortColumn = -1;
			_flatFirstView = activeView();
			rebuild(true);
		});
		header->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(header, &QWidget::customContextMenuRequested, this,
			[this, header](const QPoint &point) { _options->popup(header->viewport()->mapToGlobal(point)); });

		_selectionMenu = new QMenu(this);
		_selectionMenu->setObjectName(QStringLiteral("documentListSelectionMenu"));
		for (int id : {IDM_DOCLIST_FILESCLOSE, IDM_DOCLIST_FILESCLOSEOTHERS, IDM_DOCLIST_COPYNAMES, IDM_DOCLIST_COPYPATHS})
		{
			auto *item = _selectionMenu->addAction(NppUiLanguage::menu("Commands", QString::number(id)));
			item->setData(id);
			connect(item, &QAction::triggered, this, [this, id] { selectionCommand(id); });
		}

		_tree->installEventFilter(this);
		_tree->viewport()->installEventFilter(this);
		connect(_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
			if (!document(item))
				item->setExpanded(!item->isExpanded());
		});
	}

	void refresh(const QList<Entry> &entries, QWidget *active)
	{
		const bool switched = _active != active;
		_active = active;
		if (entries != _entries)
		{
			_entries = entries;
			if (_flatFirstView < 0)
				_flatFirstView = activeView();
			rebuild(switched);
		}
		else if (switched)
			selectActive();
	}

	void focusList()
	{
		show();
		raise();
		window()->activateWindow();
		selectActive();
		_tree->setFocus(Qt::ShortcutFocusReason);
	}

protected:
	bool eventFilter(QObject *source, QEvent *event) override
	{
		if (source == _tree && event->type() == QEvent::KeyPress)
		{
			const auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
			{
				if (auto *row = document(_tree->currentItem()))
					visit(row);
				return true;
			}
			if (key->key() == Qt::Key_Menu || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier))
			{
				keyboardContext();
				return true;
			}
		}
		if (source == _tree->viewport())
		{
			if (event->type() == QEvent::ContextMenu)
			{
				const auto *request = static_cast<QContextMenuEvent *>(event);
				if (request->reason() == QContextMenuEvent::Keyboard)
					keyboardContext();
				else
					contextMenu(document(_tree->itemAt(request->pos())), request->globalPos());
				return true;
			}
			if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease ||
				event->type() == QEvent::MouseButtonDblClick)
			{
				const auto *mouse = static_cast<QMouseEvent *>(event);
				auto *item = _tree->itemAt(mouse->position().toPoint());
				if (mouse->button() == Qt::MiddleButton)
				{
					if (auto *row = document(item); row && row->entry.page && event->type() == QEvent::MouseButtonRelease)
						_close({row->entry.page.data()});
					return true;
				}
				if (mouse->button() == Qt::RightButton)
					return true; // Preserve an existing multi-selection until the context menu opens.
				if (event->type() == QEvent::MouseButtonDblClick && mouse->button() == Qt::LeftButton && !item)
				{
					_newFile();
					return true;
				}
				if (mouse->button() == Qt::LeftButton)
				{
					auto *row = document(item);
					if (event->type() == QEvent::MouseButtonRelease && _pressed)
					{
						const bool activate = row && row->entry.page == _pressed && _activateOnRelease;
						_pressed.clear();
						if (activate)
							visit(row);
						return true;
					}
					if (event->type() == QEvent::MouseButtonPress && row && row->entry.page)
					{
						_pressed = row->entry.page;
						_activateOnRelease = !(mouse->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier));
						selectRow(row, mouse->modifiers());
						return true;
					}
				}
			}
		}
		return QDockWidget::eventFilter(source, event);
	}

private:
	enum Column { Name, Extension, Directory };
	struct Row final : QTreeWidgetItem
	{
		explicit Row(const Entry &value) : QTreeWidgetItem(UserType), entry(value) {}
		Entry entry;
	};
	class Delegate final : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;
		void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
		{
			if (index.data(Qt::UserRole).isValid())
			{
				auto opt = option;
				const auto colour = index.data(Qt::BackgroundRole).value<QBrush>();
				if (colour.style() != Qt::NoBrush)
				{
					opt.palette.setBrush(QPalette::Highlight, colour);
					opt.palette.setBrush(QPalette::HighlightedText, opt.palette.brush(QPalette::Text));
				}
				QStyledItemDelegate::paint(painter, opt, index);
				return;
			}
			// Win32 list groups use an untitled horizontal rule and a collapse button.
			const auto *tree = static_cast<const QTreeWidget *>(parent());
			const QRect area = option.rect.adjusted(5, 0, -5, 0);
			QStyleOption arrow;
			arrow.initFrom(tree);
			const int size = qMin(12, area.height());
			arrow.rect = QStyle::visualRect(option.direction, area, QRect(area.right() - size + 1, area.center().y() - size / 2, size, size));
			painter->save();
			painter->setPen(option.palette.color(QPalette::Midlight));
			const auto line = QStyle::visualRect(option.direction, area, area.adjusted(0, 0, -size - 4, 0));
			painter->drawLine(line.left(), line.center().y(), line.right(), line.center().y());
			tree->style()->drawPrimitive(tree->isExpanded(index) ? QStyle::PE_IndicatorArrowUp : QStyle::PE_IndicatorArrowDown,
				&arrow, painter, tree);
			painter->restore();
		}
	};

	QSettings &_settings;
	Activate _activate;
	Close _close;
	Context _context;
	std::function<void()> _newFile;
	QTreeWidget *_tree;
	QMenu *_options, *_selectionMenu;
	QAction *_extension, *_directory, *_grouped;
	QList<Entry> _entries;
	QList<Row *> _ordered;
	QTreeWidgetItem *_groups[2]{};
	QPointer<QWidget> _active, _anchor, _pressed;
	int _sortColumn = -1, _flatFirstView = -1;
	bool _descending = false, _activateOnRelease = false;

	static QString caption(const char *key) { return NppUiLanguage::panel("DocList", key); }
	static Row *document(QTreeWidgetItem *item) { return item && item->type() == QTreeWidgetItem::UserType ? static_cast<Row *>(item) : nullptr; }

	QAction *option(const char *name, const char *label, const char *setting, bool initial)
	{
		auto *action = _options->addAction(caption(label));
		action->setObjectName(QString::fromLatin1(name));
		action->setCheckable(true);
		action->setChecked(_settings.value(setting, initial).toBool());
		connect(action, &QAction::toggled, this, [this, setting](bool checked) {
			_settings.setValue(setting, checked);
			_flatFirstView = activeView();
			applyColumns();
			rebuild(true);
		});
		return action;
	}

	void applyColumns()
	{
		_tree->setColumnHidden(Extension, !_extension->isChecked());
		_tree->setColumnHidden(Directory, !_directory->isChecked());
		if (_sortColumn >= 0 && _tree->isColumnHidden(_sortColumn))
			_sortColumn = -1;
	}

	int activeView() const
	{
		for (const auto &entry : _entries)
			if (entry.page == _active)
				return entry.view;
		return 0;
	}

	void selectActive()
	{
		for (auto *row : _ordered)
			if (row->entry.page && row->entry.page == _active)
			{
				_anchor = _active;
				_tree->setCurrentItem(row, Name, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
				_tree->scrollToItem(row);
				return;
			}
	}

	void visit(Row *row)
	{
		if (row->entry.page && row->entry.page != _active)
			_activate(row->entry.page);
	}

	void selectRow(Row *row, Qt::KeyboardModifiers modifiers)
	{
		// Switching documents moves focus into the editor. Keep the list's range anchor across that transfer.
		_tree->setFocus(Qt::MouseFocusReason);
		const bool ctrl = modifiers.testFlag(Qt::ControlModifier);
		if (modifiers.testFlag(Qt::ShiftModifier) && _anchor)
		{
			auto first = std::find_if(_ordered.begin(), _ordered.end(), [this](Row *r) { return r->entry.page == _anchor; });
			auto last = std::find(_ordered.begin(), _ordered.end(), row);
			if (first != _ordered.end())
			{
				if (first > last)
					std::swap(first, last);
				QItemSelection range;
				for (auto it = first; it <= last; ++it)
					if (!(*it)->parent() || (*it)->parent()->isExpanded())
						range.select(_tree->indexFromItem(*it), _tree->indexFromItem(*it, Directory));
				_tree->setCurrentItem(row, Name, QItemSelectionModel::NoUpdate);
				_tree->selectionModel()->select(range, ctrl ? QItemSelectionModel::Select : QItemSelectionModel::ClearAndSelect);
				return;
			}
		}
		_anchor = row->entry.page;
		_tree->setCurrentItem(row, Name, (ctrl ? QItemSelectionModel::Toggle : QItemSelectionModel::ClearAndSelect) | QItemSelectionModel::Rows);
	}

	Row *makeRow(const Entry &entry) const
	{
		auto *row = new Row(entry);
		row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemNeverHasChildren);
		auto name = entry.name;
		if (_extension->isChecked())
		{
			const auto dot = name.lastIndexOf('.');
			if (dot >= 0 && dot > name.lastIndexOf(' '))
			{
				row->setText(Extension, name.mid(dot));
				name.truncate(dot);
			}
		}
		row->setText(Name, name);
		row->setText(Directory, entry.path.left(entry.path.lastIndexOf('/') + 1));
		row->setIcon(Name, entry.icon);
		for (int col = Name; col <= Directory; ++col)
		{
			row->setData(col, Qt::UserRole, QVariant::fromValue(entry.page.data()));
			row->setData(col, Qt::UserRole + 1, entry.view);
			row->setToolTip(col, entry.path.isEmpty() ? entry.name : entry.path);
			if (entry.colour.isValid())
				row->setBackground(col, entry.colour);
		}
		return row;
	}

	void rebuild(bool activate)
	{
		QSet<QWidget *> selected;
		for (auto *item : _tree->selectedItems())
			if (const auto *row = document(item))
				selected.insert(row->entry.page);
		const auto *current = document(_tree->currentItem());
		QPointer<QWidget> cursor = current ? current->entry.page : nullptr;
		const int scroll = _tree->verticalScrollBar()->value();
		const bool expanded[]{!_groups[0] || _groups[0]->isExpanded(), !_groups[1] || _groups[1]->isExpanded()};
		_tree->setUpdatesEnabled(false);
		_tree->clear();
		_groups[0] = _groups[1] = nullptr;
		_ordered.clear();
		const bool grouped = _grouped->isChecked();
		for (const auto &entry : _entries)
			if (entry.page && (entry.view == 0 || entry.view == 1))
				_ordered.append(makeRow(entry));
		QCollator collator;
		std::stable_sort(_ordered.begin(), _ordered.end(), [&](const Row *a, const Row *b) {
			if (a->entry.view != b->entry.view)
			{
				if (grouped)
					return a->entry.view < b->entry.view;
				if (_sortColumn < 0)
					return a->entry.view == _flatFirstView;
			}
			if (_sortColumn < 0)
				return false;
			const int compare = collator.compare(a->text(_sortColumn), b->text(_sortColumn));
			return _descending ? compare > 0 : compare < 0;
		});
		for (auto *row : _ordered)
		{
			const int view = row->entry.view;
			if (grouped)
			{
				auto *&group = _groups[view];
				if (!group)
				{
					group = new QTreeWidgetItem(_tree);
					group->setFlags(Qt::ItemIsEnabled);
					group->setFirstColumnSpanned(true);
					group->setData(Name, Qt::AccessibleTextRole, caption("ListGroups") + ' ' + QString::number(view + 1));
				}
				group->addChild(row);
				group->setExpanded(expanded[view]);
			}
			else
				_tree->addTopLevelItem(row);
			if (!activate && row->entry.page == cursor)
				_tree->setCurrentItem(row, Name, QItemSelectionModel::NoUpdate);
			if (!activate && selected.contains(row->entry.page))
				row->setSelected(true);
		}
		auto *header = _tree->header();
		header->setSortIndicatorShown(_sortColumn >= 0);
		header->setSortIndicator(_sortColumn, _descending ? Qt::DescendingOrder : Qt::AscendingOrder);
		_tree->verticalScrollBar()->setValue(scroll);
		if (activate)
			selectActive();
		_tree->setUpdatesEnabled(true);
	}

	void keyboardContext()
	{
		auto *row = document(_tree->currentItem());
		const auto area = row ? _tree->visualItemRect(row) : _tree->viewport()->rect();
		contextMenu(row, _tree->viewport()->mapToGlobal(area.center()));
	}

	void contextMenu(Row *row, const QPoint &global)
	{
		if (!row || !row->entry.page)
		{
			_tree->clearSelection();
			_options->popup(global);
			return;
		}
		if (!row->isSelected())
			_tree->setCurrentItem(row, Name, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
		if (_tree->selectedItems().size() > 1)
			_selectionMenu->popup(global);
		else
		{
			const auto page = row->entry.page;
			visit(row);
			if (page)
				_context(page, global);
		}
	}

	void selectionCommand(int id)
	{
		const bool close = id == IDM_DOCLIST_FILESCLOSE || id == IDM_DOCLIST_FILESCLOSEOTHERS;
		const bool others = id == IDM_DOCLIST_FILESCLOSEOTHERS;
		QList<QWidget *> pages;
		QStringList names;
		for (const auto *row : _ordered)
		{
			if (!row->entry.page || row->isSelected() == others)
				continue;
			if (close)
				pages.append(row->entry.page);
			else
				names.append(id == IDM_DOCLIST_COPYPATHS && !row->entry.path.isEmpty() ? row->entry.path : row->entry.name);
		}
		if (close)
			_close(pages);
		else if (!names.isEmpty())
			QApplication::clipboard()->setText(names.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n"));
	}
};
