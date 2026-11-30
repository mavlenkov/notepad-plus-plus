#pragma once

#include <utility>

#include <QApplication>
#include <QKeyEvent>
#include <QListWidget>
#include <QMouseEvent>
#include <QTabBar>
#include <QTabWidget>

class DocumentTabs : public QTabWidget
{
public:
	explicit DocumentTabs(QWidget *parent = nullptr) : QTabWidget(parent), _switcher(new QListWidget(this))
	{
		_switcher->hide();
		_switcher->setAccessibleName(tr("Последние посещённые вкладки"));
		_switcher->setFocusPolicy(Qt::NoFocus);
		_switcher->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		_switcher->setTextElideMode(Qt::ElideMiddle);
		connect(this, &QTabWidget::currentChanged, this, [this](int index) {
			_switcher->hide();
			if (auto *page = widget(index))
			{
				_history.removeOne(page);
				_history.prepend(page);
			}
		});
		connect(_switcher, &QListWidget::itemClicked, this, [this] { acceptSelection(); });
		qApp->installEventFilter(this);
	}

	~DocumentTabs() override
	{
		qApp->removeEventFilter(this);
	}

	void removeDocument(QWidget *page)
	{
		if (!page || indexOf(page) < 0)
			return;
		_switcher->hide();
		_history.removeOne(page);
		if (page == currentWidget() && !_history.isEmpty())
			setCurrentWidget(_history.first());
		removeTab(indexOf(page));
	}

protected:
	bool eventFilter(QObject *receiver, QEvent *event) override
	{
		const auto type = event->type();
		if (type == QEvent::WindowDeactivate && receiver == window())
			_switcher->hide();
		if (type == QEvent::MouseButtonPress && _switcher->isVisible())
		{
			auto *target = qobject_cast<QWidget *>(receiver);
			if (target && target != _switcher && !_switcher->isAncestorOf(target))
				_switcher->hide();
		}
		if (type == QEvent::MouseButtonRelease && receiver == tabBar())
		{
			const auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() == Qt::MiddleButton)
			{
				const int index = tabBar()->tabAt(mouse->position().toPoint());
				if (index >= 0)
					emit tabCloseRequested(index);
				return true;
			}
		}
		if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress && type != QEvent::KeyRelease)
			return false;
		const auto *target = qobject_cast<QWidget *>(receiver);
		if (!target || target->window() != window())
			return false;

		auto *key = static_cast<QKeyEvent *>(event);
		const auto modifiers = key->modifiers();
		const bool ctrlTab = (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab)
			&& (modifiers == Qt::ControlModifier || modifiers == (Qt::ControlModifier | Qt::ShiftModifier));
		if (ctrlTab)
		{
			if (type == QEvent::ShortcutOverride)
				key->accept();
			if (type == QEvent::KeyPress && count() > 1)
				cycle(modifiers.testFlag(Qt::ShiftModifier) || key->key() == Qt::Key_Backtab ? -1 : 1);
			return true;
		}
		if (_switcher->isVisible())
		{
			if (type == QEvent::KeyRelease && key->key() == Qt::Key_Control && !key->isAutoRepeat())
			{
				acceptSelection();
				return true;
			}
			if (key->key() == Qt::Key_Escape)
			{
				key->accept();
				if (type == QEvent::KeyPress)
					_switcher->hide();
				return true;
			}
			if (type == QEvent::KeyPress && key->key() != Qt::Key_Shift && key->key() != Qt::Key_Control)
				_switcher->hide();
		}
		return false;
	}

private:
	// The active document stays first until Ctrl is released and the selection is committed.
	QList<QWidget *> _history;
	QListWidget *_switcher;

	void cycle(int step)
	{
		if (!_switcher->isVisible())
		{
			for (int index = 0; index < count(); ++index)
			{
				if (!_history.contains(widget(index)))
					_history.append(widget(index));
			}
			_switcher->clear();
			for (const auto *page : std::as_const(_history))
			{
				const int index = indexOf(page);
				auto *item = new QListWidgetItem(tabIcon(index), tabText(index).replace("&&", "&"), _switcher);
				item->setToolTip(tabToolTip(index));
			}
			const int frame = 2 * _switcher->frameWidth();
			const int w = qMin(width(), qMax(240, _switcher->sizeHintForColumn(0) + frame + 24));
			const int h = qMin(height(), qMin(count(), 12) * _switcher->sizeHintForRow(0) + frame);
			_switcher->setGeometry((width() - w) / 2, (height() - h) / 2, w, h);
			_switcher->setCurrentRow(0);
			_switcher->show();
			_switcher->raise();
		}
		const int size = _switcher->count();
		_switcher->setCurrentRow((_switcher->currentRow() + step + size) % size);
	}

	void acceptSelection()
	{
		const int row = _switcher->currentRow();
		_switcher->hide();
		if (row >= 0 && row < _history.size())
			setCurrentWidget(_history.at(row));
	}
};
