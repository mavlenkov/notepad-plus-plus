#pragma once

// Port of PowerEditor/src/WinControls/DocumentMap/documentMap.cpp: a docked
// miniature of the active document sharing its Scintilla document pointer,
// with a translucent zone overlay marking the editor's visible range. The
// overlay swallows every input event before the map's Scintilla widget can
// see it, so the panel can never modify the shared document, its undo history
// or its savepoint; navigation is a pure SCI_LINESCROLL of the active editor,
// exactly like the upstream DOCUMENTMAP_MOUSECLICKED handler.
//
// Sharing the document pointer does NOT share presentation in this Scintilla:
// the contraction state lives in the view's EditModel (hidden lines of a
// folded block stay visible in a freshly attached view) and the style table
// is per-view as well (every colour reads zero until the view is configured).
// The panel therefore mirrors the upstream reloadMap/setSyntaxHiliting pair:
// on a full reload it reapplies the active document's language styles with
// the shared lexer and replays the editor's contracted fold headers into the
// map view (getCurrentFoldStates/syncFoldStateWith of the original), while
// scroll synchronisation stays a handful of position lookups and never walks
// the document.

#include "ScintillaEditBase.h"
#include "languages.h"
#include "ui-language.h"

#include <QDockWidget>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <functional>
#include <vector>

class DocumentMapPanel final : public QDockWidget
{
public:
	using ActiveEditor = std::function<ScintillaEditBase *()>;
	using ActiveLanguage = std::function<int()>;

	// The translucent canvas of the upstream ViewZoneDlg: it covers the whole
	// map viewport, paints the frosted sheet and the focus zone, and converts
	// clicks, drags, wheel rotations and navigation keys into editor scrolls.
	class Overlay final : public QWidget
	{
	public:
		explicit Overlay(DocumentMapPanel *panel, QWidget *parent) : QWidget(parent), _panel(panel)
		{
			setAttribute(Qt::WA_TranslucentBackground);
			setFocusPolicy(Qt::ClickFocus);
			setMouseTracking(false);
		}

		void setZone(int higher, int lower)
		{
			if (higher == _higher && lower == _lower)
				return;
			_higher = higher;
			_lower = lower;
			update();
		}

		int center() const { return (_higher + _lower) / 2; }

	protected:
		void paintEvent(QPaintEvent *) override
		{
			QPainter painter(this);
			// Upstream frosts the whole canvas and fills the zone with the
			// focus colour; the window itself is 50/256 opaque there.
			painter.fillRect(rect(), QColor(255, 255, 255, 190));
			if (_lower > _higher)
			{
				painter.fillRect(QRect(0, _higher, width(), _lower - _higher), QColor(255, 128, 0, 120));
				painter.setPen(QColor(255, 128, 0, 220));
				painter.drawLine(0, _higher, width(), _higher);
				painter.drawLine(0, _lower - 1, width(), _lower - 1);
			}
		}

		void mousePressEvent(QMouseEvent *event) override;
		void mouseMoveEvent(QMouseEvent *event) override;
		void wheelEvent(QWheelEvent *event) override;
		void keyPressEvent(QKeyEvent *event) override;

	private:
		DocumentMapPanel *_panel;
		int _higher = 0, _lower = 0;

		friend class DocumentMapPanel;
	};

	DocumentMapPanel(QWidget *parent, ActiveEditor active, ActiveLanguage language) :
		QDockWidget(NppUiLanguage::panel("DocumentMap", "PanelTitle"), parent), _active(std::move(active)), _languageOf(std::move(language))
	{
		setObjectName(QStringLiteral("documentMap"));
		_body = new QWidget(this);
		_body->setObjectName(QStringLiteral("documentMapBody"));
		auto *layout = new QVBoxLayout(_body);
		layout->setContentsMargins(0, 0, 0, 0);
		_map = new ScintillaEditBase(_body);
		_map->send(SCI_SETZOOM, -10);
		_map->send(SCI_SETVSCROLLBAR, 0);
		_map->send(SCI_SETHSCROLLBAR, 0);
		_map->send(SCI_SETMODEVENTMASK, 0);
		_map->send(SCI_SETCARETWIDTH, 0);
		_map->send(SCI_SETINDENTATIONGUIDES, SC_IV_NONE);
		_map->send(SCI_SETMARGINS, 0);
		_map->setFocusPolicy(Qt::NoFocus);
		layout->addWidget(_map);
		setWidget(_body);
		// Input reaches Scintilla through its scroll-area viewport, so the
		// overlay lives there; the panel's own filter on the viewport is the
		// second line of defence keeping every edit gesture away from the
		// shared document even if the overlay geometry ever lags a resize.
		_overlay = new Overlay(this, _map->viewport());
		_overlay->show();
		_overlay->raise();
		_map->viewport()->installEventFilter(this);
		_map->installEventFilter(this);
	}

	ScintillaEditBase *map() const { return _map; }

	// reloadMap + setSyntaxHiliting of the original: reattach the active
	// document, mirror its wrap mode, reapply the language styles when the
	// language changed, replay the fold state and recompute the focus zone.
	void reload()
	{
		auto *editor = currentEditor();
		if (!editor)
			return;
		const auto document = editor->send(SCI_GETDOCPOINTER);
		if (_map->send(SCI_GETDOCPOINTER) != document)
		{
			_map->send(SCI_SETDOCPOINTER, 0, document);
			_language = -1; // styles of the previous document do not apply here
		}
		const auto wrap = editor->send(SCI_GETWRAPMODE);
		if (_map->send(SCI_GETWRAPMODE) != wrap)
			_map->send(SCI_SETWRAPMODE, wrap);
		const int language = _languageOf ? _languageOf() : -1;
		if (language >= 0 && language != _language && Languages::apply(*_map, language, true))
			_language = language;
		syncFolds(editor);
		syncZone();
	}

	// getCurrentFoldStates + syncFoldStateWith of the original, in both
	// directions: contract exactly the headers the editor has contracted and
	// expand whatever the map still hides from an earlier state. Both walks
	// use SCI_CONTRACTEDFOLDNEXT, so their cost follows the number of folded
	// headers, never the line count of the document.
	void syncFolds(ScintillaEditBase *editor)
	{
		auto collect = [](ScintillaEditBase *view) {
			std::vector<sptr_t> contracted;
			sptr_t line = 0;
			while ((line = view->send(SCI_CONTRACTEDFOLDNEXT, line)) != -1)
			{
				contracted.push_back(line);
				++line;
			}
			return contracted;
		};
		const auto want = collect(editor);
		const auto have = collect(_map);
		if (want == have)
			return;
		auto missing = [](const std::vector<sptr_t> &inside, const std::vector<sptr_t> &outside) {
			std::vector<sptr_t> difference;
			std::set_difference(inside.begin(), inside.end(), outside.begin(), outside.end(), std::back_inserter(difference));
			return difference;
		};
		// Parents sort before their nested headers in both walks; expanding
		// outer-to-inner keeps each child's own contracted state intact.
		for (const sptr_t line : missing(have, want))
			_map->send(SCI_FOLDLINE, line, SC_FOLDACTION_EXPAND);
		for (const sptr_t line : missing(want, have))
			_map->send(SCI_FOLDLINE, line, SC_FOLDACTION_CONTRACT);
	}

	// scrollMap of the original: translate the editor's visible span into map
	// coordinates and redraw the zone. Nothing here touches the document.
	void syncZone()
	{
		auto *editor = currentEditor();
		if (!editor || isHidden())
			return;
		const auto document = editor->send(SCI_GETDOCPOINTER);
		if (_map->send(SCI_GETDOCPOINTER) != document)
			return reload();
		const sptr_t higherPos = editor->send(SCI_POSITIONFROMPOINT, 0, 0);
		const sptr_t lowerPos = editor->send(SCI_POSITIONFROMPOINT, editor->width(), editor->height());
		_map->send(SCI_GOTOPOS, higherPos);
		_map->send(SCI_GOTOPOS, lowerPos);
		const sptr_t higherY = _map->send(SCI_POINTYFROMPOSITION, 0, higherPos);
		const sptr_t lineHeight = qMax<sptr_t>(_map->send(SCI_TEXTHEIGHT, 0), 1);
		sptr_t lowerY;
		if (!editor->send(SCI_GETWRAPMODE))
		{
			const sptr_t editorLineHeight = qMax<sptr_t>(editor->send(SCI_TEXTHEIGHT, 0), 1);
			lowerY = higherY + lineHeight * editor->height() / editorLineHeight;
		}
		else
			lowerY = _map->send(SCI_POINTYFROMPOSITION, 0, lowerPos) + lineHeight;
		_overlay->setZone(static_cast<int>(higherY), static_cast<int>(lowerY));
	}

	// Two constant-time lookups: whether the hidden-line situation of the two
	// views diverged (automatic folding on edits does not raise any event).
	bool contractionDiffers()
	{
		auto *editor = currentEditor();
		return editor && !isHidden()
			&& editor->send(SCI_GETALLLINESVISIBLE) != _map->send(SCI_GETALLLINESVISIBLE);
	}

	// DOCUMENTMAP_MOUSECLICKED of the original, but converted through document
	// positions instead of miniature line counts: the upstream line arithmetic
	// is only valid because its wrapMap resizes the map widget to the editor
	// width divided by the zoom ratio, making the wrapped sublines correspond
	// one-to-one. Counting display lines in the miniature breaks down as soon
	// as the two widths differ — the same logical line then wraps into a
	// different number of sublines in each view, and with one long logical
	// line even the first-visible-line check passes while the clicked fragment
	// stays screens away. Document positions are view-independent, so the
	// click is first translated into the exact position under the cursor in
	// the map, then the editor is scrolled by the pixel delta of that position
	// against its own viewport centre in its OWN layout — SCI_POINTYFROMPOSITION
	// is exact for off-screen positions in this Scintilla (display-line
	// arithmetic plus on-demand layout of the queried line), so the fragment
	// lands in the visible area at any width, zoom or wrap combination. The
	// scroll itself is a pure SCI_LINESCROLL: caret, selection, undo and the
	// savepoint are untouched.
	void navigateTo(QPoint at)
	{
		auto *editor = currentEditor();
		if (!editor)
			return;
		const sptr_t pos = _map->send(SCI_POSITIONFROMPOINT, at.x(), at.y());
		const sptr_t centerPos = editor->send(SCI_POSITIONFROMPOINT, editor->width() / 2, editor->height() / 2);
		const sptr_t yPos = editor->send(SCI_POINTYFROMPOSITION, 0, pos);
		const sptr_t yCenter = editor->send(SCI_POINTYFROMPOSITION, 0, centerPos);
		const sptr_t lineHeight = qMax<sptr_t>(editor->send(SCI_TEXTHEIGHT, 0), 1);
		const sptr_t jump = (yPos - yCenter) / lineHeight;
		if (jump)
			editor->send(SCI_LINESCROLL, 0, jump);
		syncZone();
	}

	void scrollLines(sptr_t lines, bool page)
	{
		auto *editor = currentEditor();
		if (!editor)
			return;
		if (page)
		{
			const auto first = editor->send(SCI_GETFIRSTVISIBLELINE);
			lines *= qMax<sptr_t>(editor->send(SCI_LINESONSCREEN, first), 1);
		}
		editor->send(SCI_LINESCROLL, 0, lines);
		syncZone();
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		// The viewport sits under the overlay only geometrically; any input
		// event that still reaches it (or the frame) is consumed here so the
		// map widget can never gain focus, move a caret or edit the document.
		if ((watched == _map->viewport() || watched == _map) && watched != _overlay)
		{
			if (watched == _map->viewport() && event->type() == QEvent::Resize)
				_overlay->setGeometry(_map->viewport()->rect());
			switch (event->type())
			{
				case QEvent::MouseButtonPress:
				case QEvent::MouseButtonDblClick:
				{
					navigateTo(static_cast<QMouseEvent *>(event)->position().toPoint());
					return true;
				}
				case QEvent::MouseMove:
					if (static_cast<QMouseEvent *>(event)->buttons() & Qt::LeftButton)
					{
						navigateTo(static_cast<QMouseEvent *>(event)->position().toPoint());
						return true;
					}
					break;
				case QEvent::Wheel:
				{
					const auto delta = static_cast<QWheelEvent *>(event)->angleDelta().y();
					if (delta)
						scrollLines(-delta / 40, false);
					return true;
				}
				case QEvent::KeyPress:
					return true;
				default:
					break;
			}
		}
		return QDockWidget::eventFilter(watched, event);
	}

	void resizeEvent(QResizeEvent *event) override
	{
		QDockWidget::resizeEvent(event);
		if (_map)
		{
			_overlay->setGeometry(_map->viewport()->rect());
			syncZone();
		}
	}

	void showEvent(QShowEvent *event) override
	{
		QDockWidget::showEvent(event);
		_overlay->setGeometry(_map->viewport()->rect());
		reload();
	}

private:
	ScintillaEditBase *currentEditor() const { return _active ? _active() : nullptr; }

	ActiveEditor _active;
	ActiveLanguage _languageOf;
	int _language = -1;
	QWidget *_body = nullptr;
	ScintillaEditBase *_map = nullptr;
	Overlay *_overlay = nullptr;
};

inline void DocumentMapPanel::Overlay::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
		_panel->navigateTo(event->position().toPoint());
	event->accept();
}

inline void DocumentMapPanel::Overlay::mouseMoveEvent(QMouseEvent *event)
{
	if (event->buttons() & Qt::LeftButton)
		_panel->navigateTo(event->position().toPoint());
	event->accept();
}

inline void DocumentMapPanel::Overlay::wheelEvent(QWheelEvent *event)
{
	const auto delta = event->angleDelta().y();
	if (delta)
		_panel->scrollLines(-delta / 40, false);
	event->accept();
}

inline void DocumentMapPanel::Overlay::keyPressEvent(QKeyEvent *event)
{
	switch (event->key())
	{
		case Qt::Key_Up: _panel->scrollLines(-1, false); break;
		case Qt::Key_Down: _panel->scrollLines(1, false); break;
		case Qt::Key_PageUp: _panel->scrollLines(-1, true); break;
		case Qt::Key_PageDown: _panel->scrollLines(1, true); break;
		default: QWidget::keyPressEvent(event); return;
	}
	event->accept();
}
