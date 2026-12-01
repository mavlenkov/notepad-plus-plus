#pragma once

// Based on PowerEditor/src/WinControls/WindowsDlg/WindowsDlg.cpp.
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <functional>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialog>
#include <QHash>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "../PowerEditor/src/menuCmdID.h"
#include "ui-language.h"
#include "window-order.h"

class WindowsDialog final : public QDialog
{
public:
	using Entries = std::function<QList<NppWindowOrder::Entry>()>;
	using PageAction = std::function<void(QWidget *)>;
	using Close = std::function<bool(QWidget *)>;
	using ApplyOrder = std::function<bool(const QList<QWidget *> &)>;

	WindowsDialog(QWidget *parent, Entries entries, QWidget *active, PageAction activate, PageAction save, Close closePage, ApplyOrder applyOrder) :
		QDialog(parent), _entries(std::move(entries)), _activate(std::move(activate)), _save(std::move(save)),
		_closePage(std::move(closePage)), _applyOrder(std::move(applyOrder))
	{
		setObjectName("windowsDialog");
		setWindowFlag(Qt::WindowContextHelpButtonHint, false);
		setWindowModality(Qt::WindowModal);
		const auto title = NppUiLanguage::attribute("Window", "title");
		_list = new QTreeWidget(this);
		_list->setObjectName("windowsList");
		_list->setAccessibleName(title);
		_list->setRootIsDecorated(false);
		_list->setIndentation(0);
		_list->setUniformRowHeights(true);
		_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
		_list->setSelectionBehavior(QAbstractItemView::SelectRows);
		_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
		_list->setColumnCount(5);
		_list->installEventFilter(this);
		_list->viewport()->installEventFilter(this);
		auto *header = _list->header();
		header->setSectionsClickable(true);
		header->setSectionsMovable(true);
		header->setFirstSectionMovable(true);
		header->setStretchLastSection(false);
		header->setMinimumSectionSize(24);
		const QFontMetrics metrics(_list->font());
		_list->setColumnWidth(0, qMax(metrics.horizontalAdvance(caption("ColumnName")) + 32, metrics.averageCharWidth() * 18));
		_list->setColumnWidth(2, qMax(metrics.horizontalAdvance(caption("ColumnType")) + 32, 76));
		_list->setColumnWidth(3, qMax(metrics.horizontalAdvance(caption("ColumnSize")) + 32, 66));
		_list->setColumnWidth(4, qMax(metrics.horizontalAdvance(caption("ColumnDateTime")) + 32,
			metrics.horizontalAdvance(QStringLiteral("2026-12-31 23:59:59")) + 16));

		auto *layout = new QHBoxLayout(this);
		layout->addWidget(_list, 1);
		auto *buttons = new QVBoxLayout;
		layout->addLayout(buttons);
		auto button = [&](int id, const char *name) {
			auto *control = new QPushButton(NppUiLanguage::dialog("Window", id), this);
			control->setObjectName(QString::fromLatin1(name));
			buttons->addWidget(control);
			return control;
		};
		_open = button(1, "windowsActivate");
		_open->setDefault(true);
		_saveButton = button(7002, "windowsSave");
		_closeButton = button(7003, "windowsClose");
		auto *sort = button(7004, "windowsSort");
		buttons->addStretch();
		auto *ok = button(2, "windowsOk");
		connect(_open, &QPushButton::clicked, this, [this] { openSelected(); });
		connect(_saveButton, &QPushButton::clicked, this, [this] { saveSelected(); });
		connect(_closeButton, &QPushButton::clicked, this, [this] { closeSelected(); });
		connect(sort, &QPushButton::clicked, this, [this] { apply(); });
		connect(ok, &QPushButton::clicked, this, &QDialog::reject);
		connect(_list, &QTreeWidget::itemDoubleClicked, this, [this] { openSelected(); });
		connect(_list, &QTreeWidget::itemSelectionChanged, this, [this] { updateButtons(); });
		connect(header, &QHeaderView::sectionClicked, this, [this](int column) {
			_descending = _column == column && !_descending;
			_column = column;
			sortRows();
		});

		_menu = new QMenu(_list);
		_menu->setObjectName("windowsContextMenu");
		for (int id : {IDM_WINDOW_COPY_NAME, IDM_WINDOW_COPY_PATH})
		{
			const bool paths = id == IDM_WINDOW_COPY_PATH;
			auto *item = _menu->addAction(caption(paths ? "MenuCopyPath" : "MenuCopyName"));
			item->setData(id);
			connect(item, &QAction::triggered, this, [this, paths] { copySelected(paths); });
		}

		_rows = _entries();
		redraw({active}, active);
		_list->setFocus();
		const int content = _list->columnWidth(0) + _list->columnWidth(2) + _list->columnWidth(3) + _list->columnWidth(4);
		const auto available = screen()->availableGeometry().size() - QSize(24, 48);
		resize(QSize(content + buttons->sizeHint().width() + metrics.averageCharWidth() * 29 + 40, metrics.height() * 24).boundedTo(available));
		if (!_lastGeometry.isEmpty())
			restoreGeometry(_lastGeometry);
	}

protected:
	void done(int result) override
	{
		_lastGeometry = saveGeometry();
		QDialog::done(result);
	}

	bool eventFilter(QObject *source, QEvent *event) override
	{
		if (source == _list && event->type() == QEvent::Resize)
		{
			// Fit the remaining width on window resize. Between resizes every column is draggable.
			int available = _list->contentsRect().width() - _list->verticalScrollBar()->sizeHint().width();
			for (int column : {0, 2, 3, 4})
				available -= _list->columnWidth(column);
			_list->setColumnWidth(1, qMax(_list->header()->minimumSectionSize(), available));
		}
		if ((source == _list || source == _list->viewport()) && event->type() == QEvent::ContextMenu)
		{
			const auto *request = static_cast<QContextMenuEvent *>(event);
			const bool keyboard = request->reason() == QContextMenuEvent::Keyboard;
			const QPoint global = keyboard ? menuPosition() : request->globalPos();
			if (!keyboard)
			{
				auto *it = _list->itemAt(_list->viewport()->mapFromGlobal(global));
				if (!it)
					_list->clearSelection();
				else if (!it->isSelected())
					_list->setCurrentItem(it, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
			}
			showMenu(global);
			return true;
		}
		if (source == _list && event->type() == QEvent::KeyPress)
		{
			const auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
				openSelected();
			else if (key->key() == Qt::Key_Menu || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier))
				showMenu(menuPosition());
			else if (key->key() == Qt::Key_A && key->modifiers() == Qt::ControlModifier)
				_list->selectAll();
			else if (key->key() == Qt::Key_C && key->modifiers().testFlag(Qt::ControlModifier))
				copySelected(true);
			else if (!(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
				!key->text().isEmpty() && key->text().front().isPrint())
				selectInitial(key->text().front());
			else
				return QDialog::eventFilter(source, event);
			return true;
		}
		return QDialog::eventFilter(source, event);
	}

private:
	using Entry = NppWindowOrder::Entry;
	using Pages = QList<QPointer<QWidget>>;
	struct Row final : QTreeWidgetItem
	{
		explicit Row(QWidget *document) : page(document) {}
		QPointer<QWidget> page;
	};

	Entries _entries;
	PageAction _activate, _save;
	Close _closePage;
	ApplyOrder _applyOrder;
	QList<Entry> _rows;
	QTreeWidget *_list;
	QPushButton *_open, *_saveButton, *_closeButton;
	QMenu *_menu;
	int _column = -1;
	bool _descending = false;
	inline static QByteArray _lastGeometry;

	static QString caption(const char *key) { return NppUiLanguage::panel("WindowsDlg", key); }
	Row *rowAt(int index) const { return static_cast<Row *>(_list->topLevelItem(index)); }

	Pages selection() const
	{
		Pages pages;
		for (int i = 0; i < _list->topLevelItemCount(); ++i)
			if (const auto *row = rowAt(i); row->isSelected() && row->page)
				pages.append(row->page);
		return pages;
	}

	void redraw(const Pages &chosen, QWidget *current)
	{
		const int top = _list->verticalScrollBar()->value();
		QSet<QWidget *> selected;
		for (const auto &page : chosen)
			if (page)
				selected.insert(page);
		const QSignalBlocker block(_list);
		_list->setUpdatesEnabled(false);
		_list->clear();
		constexpr const char *columns[]{"ColumnName", "ColumnPath", "ColumnType", "ColumnSize", "ColumnDateTime"};
		for (int i = 0; i < 5; ++i)
		{
			const auto arrow = _column != i ? u'⇵' : _descending ? u'△' : u'▽';
			_list->headerItem()->setText(i, arrow + QStringLiteral(" ") + caption(columns[i]));
			const bool centered = i >= 2 && (i <= 3 || _column < 0);
			_list->headerItem()->setTextAlignment(i, (centered ? Qt::AlignHCenter : Qt::AlignLeading) | Qt::AlignVCenter);
		}
		for (const auto &entry : _rows)
		{
			auto *row = new Row(entry.page);
			row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemNeverHasChildren);
			row->setData(0, Qt::UserRole, QVariant::fromValue(entry.page));
			auto name = entry.name;
			if (entry.dirty)
				name += '*';
			else if (entry.readOnly)
				name += QStringLiteral(" [") + NppUiLanguage::port("document.read-only") + ']';
			row->setText(0, name);
			row->setText(1, entry.path.left(entry.path.lastIndexOf('/') + 1));
			row->setText(2, entry.type);
			row->setText(3, QString::number(entry.size));
			if (entry.modified.isValid())
				row->setText(4, entry.modified.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
			for (int c = 2; c <= (_column < 0 ? 4 : 3); ++c)
				row->setTextAlignment(c, Qt::AlignCenter);
			_list->addTopLevelItem(row);
			if (row->page == current)
				_list->setCurrentItem(row, 0, QItemSelectionModel::NoUpdate);
			row->setSelected(selected.contains(row->page));
		}
		_list->verticalScrollBar()->setValue(top);
		if (current && _list->currentItem())
			_list->scrollToItem(_list->currentItem());
		_list->setUpdatesEnabled(true);
		setWindowTitle(NppUiLanguage::attribute("Window", "title") + QStringLiteral(" - ") + caption("NbDocsTotal") + ' ' + QString::number(_rows.size()));
		updateButtons();
	}

	void updateButtons()
	{
		const auto count = _list->selectedItems().size();
		_open->setEnabled(count == 1);
		_saveButton->setEnabled(count > 0);
		_closeButton->setEnabled(count > 0);
	}

	void sortRows()
	{
		const auto pages = selection();
		const int focusRow = _list->indexOfTopLevelItem(_list->currentItem());
		readDisplayedOrder();
		sortAndRedraw(pages, focusRow);
	}

	void sortAndRedraw(const Pages &chosen, int focusRow)
	{
		NppWindowOrder::sort(_rows, _column, _descending);
		redraw(chosen, focusRow >= 0 && focusRow < _rows.size() ? _rows[focusRow].page : nullptr);
	}

	void openSelected()
	{
		const auto pages = selection();
		if (pages.size() == 1)
		{
			_activate(pages.front());
			accept();
		}
	}

	// Saving may rename a document. Keep the displayed order until the user sorts again.
	void readDisplayedOrder()
	{
		const auto fresh = _entries();
		QHash<QWidget *, int> positions;
		for (int i = 0; i < fresh.size(); ++i)
			positions.insert(fresh[i].page, i);
		QList<Entry> result;
		result.reserve(fresh.size());
		for (int i = 0; i < _list->topLevelItemCount(); ++i)
			if (auto pos = positions.find(rowAt(i)->page); pos != positions.end())
			{
				result.append(fresh[pos.value()]);
				positions.erase(pos);
			}
		for (const auto &entry : fresh)
			if (positions.contains(entry.page))
				result.append(entry);
		_rows = std::move(result);
	}

	void saveSelected()
	{
		const auto pages = selection();
		const auto *row = static_cast<Row *>(_list->currentItem());
		const QPointer<QWidget> current = row ? row->page : nullptr;
		for (const auto &page : pages)
			if (page)
				_save(page);
		readDisplayedOrder();
		redraw(pages, current);
	}

	void closeSelected()
	{
		const auto pages = selection();
		if (pages.isEmpty())
			return;
		int first = 0;
		while (!rowAt(first)->isSelected())
			++first;
		int closed = 0;
		for (const auto &page : pages)
			if (page && _closePage(page))
				++closed;
		if (closed == _rows.size())
		{
			reject();
			return;
		}
		readDisplayedOrder();
		if (_rows.isEmpty())
		{
			reject();
			return;
		}
		QWidget *next = _rows[qMin(qsizetype(first), _rows.size() - 1)].page;
		redraw({next}, next);
		_closeButton->setFocus();
	}

	void apply()
	{
		if (_column < 0)
		{
			_column = 0;
			_descending = false;
			sortRows();
		}
		const int focusRow = _list->indexOfTopLevelItem(_list->currentItem());
		const auto before = _entries();
		QList<QWidget *> order;
		QHash<QWidget *, int> displayRow;
		for (int i = 0; i < _list->topLevelItemCount(); ++i)
			if (auto page = rowAt(i)->page)
			{
				displayRow.insert(page, i);
				order.append(page);
			}
		if (!_applyOrder(order))
			return;
		const auto after = _entries();
		Pages chosen;
		// WindowsDlg keeps row selections on their physical tab indices as tabs change places.
		for (int i = 0; i < qMin(before.size(), after.size()); ++i)
		{
			const int row = displayRow.value(before[i].page, -1);
			if (row >= 0)
			{
				_rows[row] = after[i];
				if (rowAt(row)->isSelected())
					chosen.append(after[i].page);
			}
		}
		sortAndRedraw(chosen, focusRow);
	}

	void copySelected(bool paths) const
	{
		QString text;
		for (int i = 0; i < _rows.size(); ++i)
			if (const auto *row = rowAt(i); row->isSelected() && row->page)
			{
				const auto &entry = _rows.at(i);
				text += paths && !entry.path.isEmpty() ? entry.path : entry.name;
				if (!text.endsWith(QStringLiteral("\r\n")))
					text += QStringLiteral("\r\n");
			}
		if (!text.isEmpty())
			QApplication::clipboard()->setText(text);
	}

	QPoint menuPosition() const
	{
		const auto rect = _list->currentItem() ? _list->visualItemRect(_list->currentItem()) : _list->viewport()->rect();
		return _list->viewport()->mapToGlobal(rect.center());
	}

	void showMenu(const QPoint &point)
	{
		const bool selected = !_list->selectedItems().isEmpty();
		for (auto *action : _menu->actions())
			action->setEnabled(selected);
		_menu->popup(point);
	}

	void selectInitial(QChar letter)
	{
		int first = -1;
		int next = -1;
		bool pastSelection = false;
		for (int i = 0; i < _rows.size(); ++i)
		{
			const QString &name = _rows.at(i).name;
			if (name.isEmpty() || name.front().toLower() != letter.toLower())
				continue;
			if (first < 0)
				first = i;
			if (rowAt(i)->isSelected())
				pastSelection = true;
			else if (pastSelection)
			{
				next = i;
				break;
			}
		}
		if (first < 0)
			QApplication::beep();
		else
		{
			auto *row = rowAt(next < 0 ? first : next);
			_list->setCurrentItem(row, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
			_list->scrollToItem(row);
		}
	}
};
