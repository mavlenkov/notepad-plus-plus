#pragma once

#include <algorithm>
#include <functional>
#include <utility>

#include <QAbstractButton>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDialog>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

#include "../PowerEditor/src/menuCmdID.h"
#include "ui-language.h"

class DocumentTabs : public QTabWidget
{
public:
	explicit DocumentTabs(QWidget *parent = nullptr) : QTabWidget(parent), _switcher(new QListWidget(this))
	{
		_switcher->hide();
		_switcher->setAccessibleName(NppUiLanguage::plainCaption(NppUiLanguage::dialog("Preference/MISC", 6324)));
		_switcher->setFocusPolicy(Qt::NoFocus);
		_switcher->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		_switcher->setTextElideMode(Qt::ElideMiddle);
		tabBar()->setAttribute(Qt::WA_Hover);
		tabBar()->setMouseTracking(true);
		connect(this, &QTabWidget::currentChanged, this, [this](int index) {
			_switcher->hide();
			repaintButtons(_history.value(0));
			if (auto *page = widget(index))
			{
				_history.removeOne(page);
				_history.prepend(page);
				repaintButtons(page);
			}
		});
		connect(_switcher, &QListWidget::itemClicked, this, [this] { acceptSelection(); });
		qApp->installEventFilter(this);
	}

	~DocumentTabs() override
	{
		qApp->removeEventFilter(this);
	}

	std::function<void(QWidget *, bool)> pinnedChanged;
	std::function<void()> activated;
	std::function<bool(QWidget *)> canTransfer;
	std::function<void(QWidget *, bool)> transferRequested;

	void setPeer(DocumentTabs *peer) { _peer = peer; }

	void setCommandsActive(bool active)
	{
		_commandsActive = active;
		tabBar()->setProperty("nppInactiveView", !active);
		tabBar()->update();
		if (!active)
			_switcher->hide();
	}

	bool isPinned(const QWidget *page) const
	{
		return page && indexOf(page) >= 0 && page->property(pinnedProperty).toBool();
	}

	int pinnedCount() const
	{
		int end = 0;
		while (end < count() && widget(end)->property(pinnedProperty).toBool())
			++end;
		return end;
	}

	void setPinned(QWidget *page, bool pinned)
	{
		const int from = indexOf(page);
		if (from < 0 || isPinned(page) == pinned)
			return;
		const int boundary = pinnedCount();
		page->setProperty(pinnedProperty, pinned);
		moveTab(from, pinned ? boundary : boundary - 1);
		refreshPin(page);
		if (pinnedChanged)
			pinnedChanged(page, pinned);
	}

	void moveCurrentWithinGroup(int target)
	{
		const int from = currentIndex();
		if (from < 0)
			return;
		const int boundary = pinnedCount();
		const bool pinned = isPinned(currentWidget());
		moveTab(from, std::clamp(target, pinned ? 0 : boundary, pinned ? boundary - 1 : count() - 1));
	}

	void reorder(const QList<QWidget *> &pages)
	{
		for (int to = 0; to < pages.size(); ++to)
			moveTab(indexOf(pages[to]), to);
	}

	bool pinEnabled() const { return _pinEnabled; }

	void setButtonOptions(bool close, bool pin, bool onlyPinned, bool inactive)
	{
		if (_closeEnabled == close && _pinEnabled == pin && _onlyPinned == onlyPinned && _showInactive == inactive)
			return;
		const bool clearPins = _pinEnabled && !pin;
		_closeEnabled = close;
		_pinEnabled = pin;
		_onlyPinned = onlyPinned;
		_showInactive = inactive;
		QList<QWidget *> unpinned;
		for (int i = 0; i < count(); ++i)
		{
			auto *page = widget(i);
			if (clearPins && isPinned(page))
			{
				page->setProperty(pinnedProperty, false);
				unpinned.append(page);
			}
			installButtons(i);
		}
		// Observers see the complete, unchanged tab order even when several flags were cleared.
		if (pinnedChanged)
			for (auto *page : std::as_const(unpinned))
				pinnedChanged(page, false);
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
	void tabInserted(int index) override
	{
		QTabWidget::tabInserted(index);
		installButtons(index);
	}

	void changeEvent(QEvent *event) override
	{
		QTabWidget::changeEvent(event);
		if (event->type() == QEvent::PaletteChange)
			for (int i = 0; i < count(); ++i)
				installButtons(i);
	}

	bool eventFilter(QObject *receiver, QEvent *event) override
	{
		const auto type = event->type();
		const bool focusChanged = type == QEvent::FocusIn && !_reordering && (!_peer || !_peer->_reordering);
		if (!_commandsActive && activated && (focusChanged || type == QEvent::MouseButtonPress || type == QEvent::ContextMenu))
		{
			auto *target = qobject_cast<QWidget *>(receiver);
			if (target && target->window() == window() && (target == this || isAncestorOf(target)))
			{
				activated();
				// A right click on the already selected tab does not change the
				// index. Give this view focus before its context menu saves it.
				if (type != QEvent::FocusIn && currentWidget() && (target == tabBar() || tabBar()->isAncestorOf(target)))
					currentWidget()->setFocus(Qt::MouseFocusReason);
			}
		}
		if (receiver == tabBar())
		{
			if (type == QEvent::ContextMenu)
			{
				const auto *request = static_cast<QContextMenuEvent *>(event);
				if (currentWidget() && (request->reason() == QContextMenuEvent::Keyboard || visibleTabAt(request->pos()) >= 0))
					currentWidget()->setFocus(Qt::MouseFocusReason);
			}
			else if (type == QEvent::HoverMove || type == QEvent::HoverEnter)
				updateHover(visibleTabAt(static_cast<QHoverEvent *>(event)->position().toPoint()));
			else if (type == QEvent::Leave)
				updateHover(-1);
			else if (type == QEvent::MouseButtonPress || type == QEvent::MouseMove || type == QEvent::MouseButtonRelease)
			{
				if (handleTabMouse(static_cast<QMouseEvent *>(event)))
					return true;
			}
		}
		if (type == QEvent::WindowDeactivate && receiver == window())
			_switcher->hide();
		if (type == QEvent::MouseButtonPress && _switcher->isVisible())
		{
			auto *target = qobject_cast<QWidget *>(receiver);
			if (target && target != _switcher && !_switcher->isAncestorOf(target))
				_switcher->hide();
		}
		if (!_commandsActive || !isVisible() || (type != QEvent::ShortcutOverride && type != QEvent::KeyPress && type != QEvent::KeyRelease))
			return false;
		const auto *target = qobject_cast<QWidget *>(receiver);
		if (!target)
			return false;
		if (target->window() != window())
		{
			// The Find dialog has its own Ctrl+Tab cycle through search modes.
			const auto *dialog = qobject_cast<QDialog *>(target->window());
			if (!dialog || dialog->objectName() == "findDialog" || dialog->isModal() ||
				!dialog->parentWidget() || dialog->parentWidget()->window() != window())
				return false;
		}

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
	static constexpr auto pinnedProperty = "nppTabPinned";
	// The active document stays first until Ctrl is released and the selection is committed.
	QList<QWidget *> _history;
	QListWidget *_switcher;
	QPointer<DocumentTabs> _peer;
	QPointer<QWidget> _hovered, _pressed;
	QPoint _pressPoint;
	int _previousSwap = -1;
	bool _dragging = false;
	bool _commandsActive = true;
	bool _reordering = false;
	bool _closeEnabled = true, _pinEnabled = true, _onlyPinned = false, _showInactive = false;

	class TabButton final : public QAbstractButton
	{
	public:
		TabButton(DocumentTabs &tabs, QWidget *page, bool pin, QWidget *parent) :
			QAbstractButton(parent), _tabs(tabs), _page(page), _pin(pin)
		{
			setFocusPolicy(Qt::NoFocus);
			setObjectName(pin ? "tabPinButton" : "tabCloseButton");
			const int dimension = dark() ? 16 : 11;
			setFixedSize(dimension, dimension);
			refresh();
		}

		void refresh()
		{
			const bool pinned = _tabs.isPinned(_page);
			QString label;
			if (!_pin)
				label = NppUiLanguage::menu("TabBar", QString::number(IDM_FILE_CLOSE), QStringLiteral("Close"));
			else if (pinned)
				label = NppUiLanguage::menu("TabBar", QString::number(IDM_PINTAB) + "/alternativeName", QStringLiteral("Unpin Tab"));
			else
				label = NppUiLanguage::menu("TabBar", QString::number(IDM_PINTAB), QStringLiteral("Pin Tab"));
			const auto caption = NppUiLanguage::plainCaption(label);
			setAccessibleName(caption);
			setToolTip(caption);
			const bool available = !_pin || !_tabs._onlyPinned || pinned;
			setEnabled(available);
			setAttribute(Qt::WA_TransparentForMouseEvents, !available);
			update();
		}

	protected:
		void enterEvent(QEnterEvent *event) override { QAbstractButton::enterEvent(event); update(); }
		void leaveEvent(QEvent *event) override { QAbstractButton::leaveEvent(event); update(); }
		void paintEvent(QPaintEvent *) override
		{
			const bool pinned = _pin && _tabs.isPinned(_page);
			const bool selected = _tabs.currentWidget() == _page;
			const bool hovered = _tabs._hovered == _page || underMouse();
			if (!isEnabled() || (!pinned && !selected && !hovered && !_tabs._showInactive))
				return;
			// These pairs mirror the light and dark IDR_PINTAB/IDR_CLOSETAB resources.
			enum Icon { Pin, Pinned, Close, CloseOnTab, CloseHover, ClosePressed };
			static const QIcon light[]{QIcon(":/tabs/pin.ico"), QIcon(":/tabs/pinned.ico"), QIcon(":/tabs/close.ico"),
				QIcon(":/tabs/close-on-tab.ico"), QIcon(":/tabs/close-hover.ico"), QIcon(":/tabs/close-pressed.ico")};
			static const QIcon night[]{QIcon(":/tabs/dark-pin.ico"), QIcon(":/tabs/dark-pinned.ico"), QIcon(":/tabs/dark-close.ico"),
				QIcon(":/tabs/dark-close-on-tab.ico"), QIcon(":/tabs/dark-close-hover.ico"), QIcon(":/tabs/dark-close-pressed.ico")};
			const bool darkPalette = dark();
			Icon img = Close;
			if (_pin)
				img = (pinned != underMouse()) ? Pinned : Pin;
			else if (isDown())
				img = ClosePressed;
			else if (underMouse())
				img = CloseHover;
			else if (!selected && (hovered || !darkPalette))
				img = CloseOnTab;
			QPainter painter(this);
			(darkPalette ? night : light)[img].paint(&painter, rect());
		}

	private:
		bool dark() const { return _tabs.palette().color(QPalette::Base).lightness() < 128; }
		DocumentTabs &_tabs;
		QPointer<QWidget> _page;
		bool _pin;
	};

	void installButtons(int index)
	{
		auto *bar = tabBar();
		auto *page = widget(index);
		auto *old = bar->tabButton(index, QTabBar::RightSide);
		QWidget *buttons = nullptr;
		if (_pinEnabled || _closeEnabled)
		{
			buttons = new QWidget(bar);
			buttons->setObjectName("tabButtons");
			auto *pin = _pinEnabled ? new TabButton(*this, page, true, buttons) : nullptr;
			auto *close = _closeEnabled ? new TabButton(*this, page, false, buttons) : nullptr;
			const int gap = palette().color(QPalette::Base).lightness() < 128 ? 4 : 8;
			const int closeX = pin && close ? pin->width() + gap : 0;
			if (pin)
				connect(pin, &QAbstractButton::clicked, this, [this, page] {
					const bool wasPinned = isPinned(page);
					const bool activate = wasPinned || indexOf(page) > 0;
					setPinned(page, !wasPinned);
					if (activate)
						setCurrentWidget(page);
				});
			if (close)
			{
				close->move(closeX, 0);
				connect(close, &QAbstractButton::clicked, this, [this, page] { emit tabCloseRequested(indexOf(page)); });
			}
			const auto size = (pin ? pin : close)->size();
			buttons->setFixedSize(closeX + size.width(), size.height());
		}
		bar->setTabButton(index, QTabBar::RightSide, buttons);
		if (old)
			old->deleteLater();
	}

	void refreshPin(QWidget *page)
	{
		auto *buttons = tabBar()->tabButton(indexOf(page), QTabBar::RightSide);
		if (buttons)
			if (auto *pin = buttons->findChild<QAbstractButton *>("tabPinButton"))
				static_cast<TabButton *>(pin)->refresh();
	}

	void repaintButtons(QWidget *page)
	{
		const int index = indexOf(page);
		auto *buttons = index >= 0 ? tabBar()->tabButton(index, QTabBar::RightSide) : nullptr;
		if (buttons)
			for (auto *button : buttons->findChildren<QAbstractButton *>(Qt::FindDirectChildrenOnly))
				button->update();
	}

	void updateHover(int index)
	{
		auto *page = widget(index);
		if (_hovered == page)
			return;
		repaintButtons(_hovered);
		_hovered = page;
		repaintButtons(page);
	}

	void moveTab(int from, int to)
	{
		if (from == to)
			return;
		// QTabWidget removes and reinserts the page. Qt can focus a widget in
		// the other view during that interval, even when moving a background tab.
		const QScopedValueRollback<bool> guard(_reordering, true);
		const QPointer<QWidget> focused = QApplication::focusWidget();
		tabBar()->moveTab(from, to);
		if (focused && focused->isVisible() && QApplication::focusWidget() != focused)
			focused->setFocus(Qt::OtherFocusReason);
	}

	int visibleTabAt(const QPoint &pos) const
	{
		auto *bar = tabBar();
		// During a drag Qt keeps sending moves outside the bar. tabAt() alone
		// also finds virtual tab rectangles beyond the viewport and under its scroll arrows.
		if (!bar->rect().contains(pos) || qobject_cast<QToolButton *>(bar->childAt(pos)))
			return -1;
		return bar->tabAt(pos);
	}

	// The source bar holds the mouse grab. Look up the actual widget under the
	// release so a floating dialog over either editor cannot receive a tab.
	enum class DropTarget { None, OwnEditor, OtherView };

	DropTarget dropTarget(const QPoint &global) const
	{
		if (!_peer || !transferRequested)
			return DropTarget::None;
		auto *hit = QApplication::widgetAt(global);
		if (!hit || hit->window() != window())
			return DropTarget::None;
		if (currentWidget() && (hit == currentWidget() || currentWidget()->isAncestorOf(hit)))
			return DropTarget::OwnEditor;
		if (hit == _peer->tabBar() || _peer->tabBar()->isAncestorOf(hit) ||
			(_peer->currentWidget() && (hit == _peer->currentWidget() || _peer->currentWidget()->isAncestorOf(hit))))
			return DropTarget::OtherView;
		return DropTarget::None;
	}

	void dropOutside(QPointer<QWidget> page, const QPoint &global, bool clone)
	{
		const auto where = dropTarget(global);
		if (where == DropTarget::None)
			return;
		// Let QTabBar finish the native release before reparenting its selected page.
		QTimer::singleShot(0, this, [this, page, global, clone, where] {
			if (!page || indexOf(page) < 0 || !transferRequested || (canTransfer && !canTransfer(page)))
				return;
			if (where == DropTarget::OtherView)
			{
				transferRequested(page, clone);
				return;
			}
			auto *menu = new QMenu(this);
			menu->setAttribute(Qt::WA_DeleteOnClose);
			menu->setObjectName("tabDropMenu");
			auto *move = menu->addAction(NppUiLanguage::menu("TabBar", QString::number(IDM_VIEW_GOTO_ANOTHER_VIEW), QStringLiteral("Move to Other View")));
			menu->addAction(NppUiLanguage::menu("TabBar", QString::number(IDM_VIEW_CLONE_TO_ANOTHER_VIEW), QStringLiteral("Clone to Other View")));
			connect(menu, &QMenu::triggered, this, [this, page, move](QAction *chosen) {
				if (page && indexOf(page) >= 0 && transferRequested && (!canTransfer || canTransfer(page)))
					transferRequested(page, chosen != move);
			});
			menu->popup(global);
		});
	}

	bool handleTabMouse(QMouseEvent *mouse)
	{
		const auto pos = mouse->position().toPoint();
		const int over = visibleTabAt(pos);
		if (mouse->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton)
		{
			_pressed = widget(over);
			_pressPoint = pos;
			_previousSwap = -1;
			_dragging = false;
		}
		else if (mouse->type() == QEvent::MouseMove && mouse->buttons().testFlag(Qt::LeftButton) && _pressed && isMovable())
		{
			if (!_dragging && (pos - _pressPoint).manhattanLength() < QApplication::startDragDistance())
				return true;
			_dragging = true;
			setCurrentWidget(_pressed);
			if (_peer && transferRequested)
			{
				const auto where = dropTarget(mouse->globalPosition().toPoint());
				const auto shape = where != DropTarget::None
					? (mouse->modifiers().testFlag(Qt::ControlModifier) ? Qt::DragCopyCursor : Qt::DragMoveCursor)
					: (tabBar()->rect().contains(pos) ? Qt::ArrowCursor : Qt::ForbiddenCursor);
				tabBar()->setCursor(shape);
			}
			const int from = indexOf(_pressed);
			if (over == from || over < 0)
				_previousSwap = -1;
			else if (over != _previousSwap && isPinned(_pressed) == isPinned(widget(over)))
			{
				moveTab(from, over);
				_previousSwap = from;
			}
			return true;
		}
		else if (mouse->type() == QEvent::MouseButtonRelease)
		{
			if (mouse->button() == Qt::MiddleButton && over >= 0)
			{
				emit tabCloseRequested(over);
				return true;
			}
			if (mouse->button() == Qt::LeftButton)
			{
				if (_dragging && _pressed)
					dropOutside(_pressed, mouse->globalPosition().toPoint(), mouse->modifiers().testFlag(Qt::ControlModifier));
				_dragging = false;
				_pressed.clear();
				tabBar()->unsetCursor();
			}
		}
		return false;
	}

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
