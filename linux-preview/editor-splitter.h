#pragma once

#include "document-tabs.h"
#include "ScintillaEditBase.h"

#include <limits>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QScopedValueRollback>
#include <QSettings>
#include <QSplitter>
#include <QStyleOption>
#include <QStyleHints>

class EditorSplitter final : public QSplitter
{
public:
	EditorSplitter(QSettings &settings, DocumentTabs &main, DocumentTabs &sub, QWidget *parent = nullptr) :
		QSplitter(settings.value(setting, "vertical").toString() == "horizontal" ? Qt::Vertical : Qt::Horizontal, parent),
		_settings(settings), _main(main), _sub(sub)
	{
		setObjectName("editorSplitter");
		main.setObjectName("mainDocumentTabs");
		sub.setObjectName("subDocumentTabs");
		main.setPeer(&sub);
		sub.setPeer(&main);
		sub.setCommandsActive(false);
		setHandleWidth(8);
		setChildrenCollapsible(false);
		for (auto *view : {&main, &sub})
		{
			view->setMinimumSize(1, 1);
			addWidget(view);
			setStretchFactor(indexOf(view), 1);
		}
		connect(this, &QSplitter::splitterMoved, this, [this] {
			const auto widths = sizes();
			if (showingBoth() && widths.size() == 2 && widths[0] + widths[1] > 0)
				_fraction = static_cast<double>(widths[0]) / (widths[0] + widths[1]);
		});
		showViews(true, false);
	}

	void showViews(bool mainVisible, bool subVisible)
	{
		const bool wasSplit = showingBoth();
		_main.setVisible(mainVisible);
		_sub.setVisible(subVisible);
		if (!showingBoth())
		{
			_vertical = false;
			_horizontal = false;
		}
		else if (!wasSplit)
			applyFraction();
	}

	bool scrollSync(Qt::Orientation axis) const { return axis == Qt::Vertical ? _vertical : _horizontal; }

	void setScrollSync(Qt::Orientation axis, bool enabled)
	{
		auto *main = qobject_cast<ScintillaEditBase *>(_main.currentWidget());
		auto *sub = qobject_cast<ScintillaEditBase *>(_sub.currentWidget());
		auto &flag = axis == Qt::Vertical ? _vertical : _horizontal;
		enabled = enabled && showingBoth() && main && sub;
		if (flag == enabled)
			return;
		flag = enabled;
		if (enabled)
		{
			auto member = axis == Qt::Vertical ? &Position::line : &Position::column;
			_mainPosition.*member = position(*main).*member;
			_subPosition.*member = position(*sub).*member;
			_difference.*member = _mainPosition.*member - _subPosition.*member;
		}
	}

	void editorUpdated(ScintillaEditBase &source)
	{
		if ((!_vertical && !_horizontal) || _scrolling)
			return;
		const bool fromMain = _main.currentWidget() == &source;
		if (!fromMain && _sub.currentWidget() != &source)
			return;
		auto *other = qobject_cast<ScintillaEditBase *>((fromMain ? _sub : _main).currentWidget());
		if (!other)
			return;
		const auto here = position(source);
		auto &lastHere = fromMain ? _mainPosition : _subPosition;
		const bool vertically = _vertical && here.line != lastHere.line;
		const bool horizontally = _horizontal && here.column != lastHere.column;
		lastHere = here;
		if (!vertically && !horizontally)
			return;
		const auto there = position(*other);
		const int sign = fromMain ? -1 : 1;
		const auto rows = vertically ? here.line + sign * _difference.line - there.line : 0;
		const auto columns = horizontally ? here.column + sign * _difference.column - there.column : 0;
		if (rows || columns)
		{
			const QScopedValueRollback<bool> guard(_scrolling, true);
			if (rows)
				other->send(SCI_LINESCROLL, 0, rows);
			if (columns && other->send(SCI_GETWRAPMODE) == SC_WRAP_NONE)
			{
				// The original measures columns with 'P'. On Qt a space may
				// be narrower, so SCI_LINESCROLL would gradually lose alignment.
				const auto x = other->send(SCI_GETXOFFSET) + columns * columnWidth(*other);
				other->send(SCI_SETXOFFSET, std::clamp<sptr_t>(x, 0, std::numeric_limits<int>::max()));
			}
			// The Qt port delivers further updateUi notifications after painting.
			// Record the actual result, including clamping at either end of a file.
			(fromMain ? _subPosition : _mainPosition) = position(*other);
		}
	}

protected:
	QSplitterHandle *createHandle() override { return new Handle(*this); }

	void resizeEvent(QResizeEvent *event) override
	{
		QSplitter::resizeEvent(event);
		if (showingBoth())
			applyFraction();
	}

private:
	// Upstream stores the direction of the separator. Qt names the axis along which the children are laid out.
	static constexpr auto setting = "View/ScintillaViewsSplitter";
	QSettings &_settings;
	DocumentTabs &_main, &_sub;
	QMenu *_rotationMenu = nullptr;
	double _fraction = 0.5;
	bool _horizontal = false, _vertical = false, _scrolling = false;
	struct Position { sptr_t line = 0, column = 0; };
	Position _mainPosition, _subPosition, _difference;

	static sptr_t columnWidth(const ScintillaEditBase &editor)
	{
		return std::max<sptr_t>(1, editor.sends(SCI_TEXTWIDTH, STYLE_DEFAULT, "P"));
	}

	static Position position(const ScintillaEditBase &editor)
	{
		return {editor.send(SCI_GETFIRSTVISIBLELINE), editor.send(SCI_GETXOFFSET) / columnWidth(editor)};
	}

	bool showingBoth() const { return !_main.isHidden() && !_sub.isHidden(); }
	int span() const { return std::max(2, (orientation() == Qt::Horizontal ? width() : height()) - handleWidth()); }

	void applyFraction()
	{
		const int length = span();
		const int first = qRound(_fraction * length);
		setSizes({first, length - first});
	}

	void rotate(bool clockwise)
	{
		const bool beside = orientation() == Qt::Horizontal;
		if (beside != clockwise)
			insertWidget(0, widget(1));
		setOrientation(beside ? Qt::Vertical : Qt::Horizontal);
		applyFraction();
		_settings.setValue(setting, beside ? "horizontal" : "vertical");
	}

	void openRotationMenu(const QPoint &global)
	{
		if (!_rotationMenu)
		{
			_rotationMenu = new QMenu(this);
			_rotationMenu->setObjectName("splitterContext");
			_rotationMenu->addAction(NppUiLanguage::misc("splitter-rotate-right"), this, [this] { rotate(true); });
			_rotationMenu->addAction(NppUiLanguage::misc("splitter-rotate-left"), this, [this] { rotate(false); });
		}
		// Both a KDE splitter overlay and Qt can deliver context events for
		// one click. A single menu must own the mouse grab across rotations.
		if (!_rotationMenu->isVisible())
			_rotationMenu->popup(global);
	}

	class Handle final : public QSplitterHandle
	{
	public:
		explicit Handle(EditorSplitter &splitter) : QSplitterHandle(splitter.orientation(), &splitter), _splitter(splitter)
		{
			setMouseTracking(true);
		}

	protected:
		void contextMenuEvent(QContextMenuEvent *event) override
		{
			_splitter.openRotationMenu(event->globalPos());
			event->accept();
		}

		void mouseDoubleClickEvent(QMouseEvent *event) override
		{
			if (event->button() != Qt::LeftButton)
				return QSplitterHandle::mouseDoubleClickEvent(event);
			_nativeDoubleClick = true;
			resetPosition();
			event->accept();
		}

		void mousePressEvent(QMouseEvent *event) override
		{
			if (event->button() == Qt::LeftButton)
			{
				_pressedAt = event->globalPosition().toPoint();
				_dragMoved = false;
			}
			const int side = edge(event->position().toPoint());
			if (!side || event->button() != Qt::LeftButton || event->modifiers() != Qt::NoModifier)
				return QSplitterHandle::mousePressEvent(event);
			const int rest = _splitter.span() - 1;
			_splitter.setSizes(side < 0 ? QList<int>{1, rest} : QList<int>{rest, 1});
			_splitter._fraction = side < 0 ? 0.01 : 0.99;
			event->accept();
		}

		void mouseReleaseEvent(QMouseEvent *event) override
		{
			QSplitterHandle::mouseReleaseEvent(event);
			const auto pos = event->globalPosition().toPoint();
			if (event->button() == Qt::RightButton)
			{
				// Breeze forwards mouse releases from its enlarged drag target
				// and releases its own grab after this handler returns.
				QTimer::singleShot(0, &_splitter, [split = &_splitter, pos] { split->openRotationMenu(pos); });
			}
			else if (event->button() == Qt::LeftButton)
			{
				// The same overlay forwards both releases of a double click,
				// but its native double-click event can stay on the overlay.
				if (_nativeDoubleClick || _dragMoved)
					_lastClick.invalidate();
				else if (_lastClick.isValid() && _lastClick.elapsed() <= QApplication::doubleClickInterval()
					&& (pos - _lastClickPos).manhattanLength() <= qApp->styleHints()->mouseDoubleClickDistance())
				{
					resetPosition();
					_lastClick.invalidate();
				}
				else
				{
					_lastClick.start();
					_lastClickPos = pos;
				}
				_nativeDoubleClick = false;
			}
		}

		void mouseMoveEvent(QMouseEvent *event) override
		{
			if (event->buttons().testFlag(Qt::LeftButton) &&
				(event->globalPosition().toPoint() - _pressedAt).manhattanLength() >= QApplication::startDragDistance())
				_dragMoved = true;
			if (!event->buttons())
				setCursor(edge(event->position().toPoint()) ? Qt::PointingHandCursor
					: orientation() == Qt::Horizontal ? Qt::SplitHCursor : Qt::SplitVCursor);
			QSplitterHandle::mouseMoveEvent(event);
		}

		void paintEvent(QPaintEvent *) override
		{
			const bool beside = orientation() == Qt::Horizontal;
			const int length = beside ? height() : width();
			QPainter p(this);
			p.fillRect(rect(), palette().window());
			for (int u = 1; u + 2 < _splitter.handleWidth(); u += 4)
				for (int v = edgeLength; v + 2 < length - edgeLength; v += 4)
				{
					const QPoint dot = beside ? QPoint(u, v) : QPoint(v, u);
					p.fillRect(QRect(dot + QPoint(1, 1), QSize(2, 2)), palette().light());
					p.fillRect(QRect(dot, QSize(2, 2)), palette().mid());
				}
			QStyleOption arrow;
			arrow.initFrom(this);
			arrow.rect = beside ? QRect(0, 0, width(), edgeLength) : QRect(0, 0, edgeLength, height());
			style()->drawPrimitive(beside ? QStyle::PE_IndicatorArrowLeft : QStyle::PE_IndicatorArrowUp, &arrow, &p, this);
			arrow.rect.moveBottomRight(rect().bottomRight());
			style()->drawPrimitive(beside ? QStyle::PE_IndicatorArrowRight : QStyle::PE_IndicatorArrowDown, &arrow, &p, this);
		}

	private:
		static constexpr int edgeLength = 15;
		EditorSplitter &_splitter;
		QElapsedTimer _lastClick;
		QPoint _pressedAt, _lastClickPos;
		bool _dragMoved = false, _nativeDoubleClick = false;

		void resetPosition()
		{
			_splitter._fraction = 0.5;
			_splitter.applyFraction();
		}

		int edge(const QPoint &pos) const
		{
			const bool beside = orientation() == Qt::Horizontal;
			const int distance = beside ? pos.y() : pos.x();
			return distance < edgeLength ? -1 : (distance >= (beside ? height() : width()) - edgeLength ? 1 : 0);
		}
	};
};
