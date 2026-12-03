#pragma once

// View display modes ported from the Windows original:
//  - Hide Lines (IDM_VIEW_HIDELINES): ScintillaEditView::hideLines,
//    hideMarkedLines and hidelineMarkerClicked. Hidden-line ranges are
//    delimited by markers 19 (begin) / 18 (end) in the symbol margin next to
//    the section; clicking a marker reveals the section. Hiding never touches
//    document bytes, the undo history or the save state — it is a pure
//    display operation over SCI_HIDELINES.
//  - Text direction RTL/LTR (IDM_EDIT_RTL/IDM_EDIT_LTR): the direction is a
//    per-document property exactly like the Buffer of the original, applied
//    to the editor widget whenever its tab is activated; the commands are
//    one-way (Right/Left), re-selecting the active direction does nothing.

#include <QEvent>
#include <QObject>
#include <QMenu>
#include <QAbstractScrollArea>
#include <QWidget>

#include "ScintillaEditBase.h"
#include "SciLexer.h"
#include "../PowerEditor/src/menuCmdID.h"

namespace NppHiddenLines
{
inline constexpr int markerBegin = 19; // MARK_HIDELINESBEGIN of the original
inline constexpr int markerEnd = 18;   // MARK_HIDELINESEND
inline constexpr int margin = 1;       // the symbol margin shared with bookmarks
inline constexpr sptr_t mask = (1 << markerBegin) | (1 << markerEnd);

inline bool hasMarker(ScintillaEditBase &editor, sptr_t line)
{
	return line >= 0 && (editor.send(SCI_MARKERGET, line) & mask);
}

// Port of ScintillaEditView::hideMarkedLines: hide every marked section.
inline void hideMarked(ScintillaEditBase &editor, sptr_t searchStart = 0, bool toEndOfDoc = true)
{
	const sptr_t maxLines = editor.send(SCI_GETLINECOUNT);
	sptr_t startHiding = searchStart;
	bool isInSection = false;
	for (sptr_t i = searchStart; i < maxLines; ++i)
	{
		const auto state = editor.send(SCI_MARKERGET, i);
		if (state & (1 << markerEnd))
		{
			if (isInSection)
			{
				editor.send(SCI_HIDELINES, startHiding, i - 1);
				if (!toEndOfDoc)
					return;
			}
			isInSection = false;
		}
		if (state & (1 << markerBegin))
		{
			isInSection = true;
			startHiding = i + 1;
		}
	}
}

// Port of ScintillaEditView::hideLines, including the edge protection (the
// very first and very last line always stay visible) and the merging of
// adjacent hidden sections.
inline void hide(ScintillaEditBase &editor)
{
	sptr_t startLine = editor.send(SCI_LINEFROMPOSITION, editor.send(SCI_GETSELECTIONSTART));
	sptr_t endLine = editor.send(SCI_LINEFROMPOSITION, editor.send(SCI_GETSELECTIONEND));
	const sptr_t nbLines = editor.send(SCI_GETLINECOUNT);
	if (nbLines < 3)
		return;
	if (!startLine)
		++startLine;
	if (endLine == nbLines - 1)
		--endLine;
	if (startLine > endLine)
		return;

	int scope = 0;
	bool recentMarkerWasOpen = false;
	auto removeMarker = [&editor, &scope, &recentMarkerWasOpen](sptr_t line, sptr_t markerMask) {
		const auto state = editor.send(SCI_MARKERGET, line) & markerMask;
		const bool closePresent = (state & (1 << markerEnd)) != 0;
		const bool openPresent = (state & (1 << markerBegin)) != 0;
		if (closePresent)
		{
			editor.send(SCI_MARKERDELETE, line, markerEnd);
			recentMarkerWasOpen = false;
			--scope;
		}
		if (openPresent)
		{
			editor.send(SCI_MARKERDELETE, line, markerBegin);
			recentMarkerWasOpen = true;
			++scope;
		}
	};

	sptr_t startMarker = startLine - 1;
	sptr_t endMarker = endLine + 1;
	removeMarker(startMarker, 1 << markerBegin);
	for (sptr_t i = startLine; i <= endLine; ++i)
		removeMarker(i, (1 << markerBegin) | (1 << markerEnd));
	removeMarker(endMarker, 1 << markerEnd);

	if (scope == 0 && recentMarkerWasOpen)
	{
		while (scope == 0 && startMarker >= 0)
			removeMarker(--startMarker, 1 << markerBegin);
		while (scope != 0 && endMarker < nbLines)
			removeMarker(++endMarker, 1 << markerEnd);
	}
	else
	{
		while (scope < 0 && startMarker >= 0)
			removeMarker(--startMarker, 1 << markerBegin);
		while (scope > 0 && endMarker < nbLines)
			removeMarker(++endMarker, 1 << markerEnd);
	}

	editor.send(SCI_MARKERADD, startMarker, markerBegin);
	editor.send(SCI_MARKERADD, endMarker, markerEnd);
	hideMarked(editor, startMarker, false);
}

// Port of ScintillaEditView::hidelineMarkerClicked: clicking either marker of
// a hidden section reveals it — both markers are deleted and the lines show
// again. Returns true when the click landed on a hidden-line marker.
inline bool revealClicked(ScintillaEditBase &editor, sptr_t lineNumber)
{
	auto state = editor.send(SCI_MARKERGET, lineNumber);
	bool openPresent = (state & (1 << markerBegin)) != 0;
	bool closePresent = (state & (1 << markerEnd)) != 0;
	if (!openPresent && !closePresent)
		return false;

	sptr_t begin = -1, end = -1;
	if (openPresent)
	{
		begin = lineNumber;
		for (sptr_t i = lineNumber + 1, lines = editor.send(SCI_GETLINECOUNT); i < lines && end < 0; ++i)
			if (editor.send(SCI_MARKERGET, i) & (1 << markerEnd))
				end = i;
	}
	else
	{
		end = lineNumber;
		for (sptr_t i = lineNumber - 1; i >= 0 && begin < 0; --i)
			if (editor.send(SCI_MARKERGET, i) & (1 << markerBegin))
				begin = i;
		if (begin < 0)
		{
			// A close marker without its open is erroneous: remove it, like the original.
			editor.send(SCI_MARKERDELETE, lineNumber, markerEnd);
			return true;
		}
	}
	if (begin < 0 || end < 0)
		return false;
	editor.send(SCI_MARKERDELETE, begin, markerBegin);
	editor.send(SCI_MARKERDELETE, end, markerEnd);
	editor.send(SCI_SHOWLINES, begin + 1, end - 1);
	return true;
}

inline void style(ScintillaEditBase &editor)
{
	const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
	const int colour = dark ? 0x8f9fff : 0x2040c0;
	for (auto [marker, shape] : {std::pair{markerBegin, SC_MARK_ARROWDOWN}, std::pair{markerEnd, SC_MARK_ARROW}})
	{
		editor.send(SCI_MARKERDEFINE, marker, shape);
		editor.send(SCI_MARKERSETFORE, marker, colour);
		editor.send(SCI_MARKERSETBACK, marker, colour);
	}
}

class MarginEvents final : public QObject
{
public:
	explicit MarginEvents(ScintillaEditBase &editor) : QObject(&editor) { editor.installEventFilter(this); }

protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		if (event->type() == QEvent::PaletteChange)
			style(*static_cast<ScintillaEditBase *>(object));
		return QObject::eventFilter(object, event);
	}
};

// Widen the symbol-margin mask (kept by the bookmarks module) with the two
// hidden-line markers and install the reveal click priority: a click on a
// hidden-line marker reveals the section instead of toggling a bookmark.
inline void install(ScintillaEditBase &editor)
{
	const auto current = editor.send(SCI_GETMARGINMASKN, margin);
	editor.send(SCI_SETMARGINMASKN, margin, current | mask);
	style(editor);
	new MarginEvents(editor);
	QObject::connect(&editor, &ScintillaEditBase::marginClicked, &editor,
		[&editor](Scintilla::Position position, Scintilla::KeyMod modifiers, int clickedMargin) {
			if (clickedMargin == margin && modifiers == Scintilla::KeyMod::Norm)
				revealClicked(editor, editor.send(SCI_LINEFROMPOSITION, position));
		});
}

// Reapply after operations that reset line visibility (folding changes,
// document reload) and on tab activation: the markers are the source of truth.
inline void reapply(ScintillaEditBase &editor)
{
	hideMarked(editor, 0, true);
}
}

namespace NppTextDirection
{
// Per-document direction, mirroring Buffer::isRTL of the original. Stored as
// a dynamic property of the document page so it survives tab switches and is
// independent per document, including a document cloned into the other view.
inline constexpr const char *property = "nppTextDirectionRTL";

inline bool isRTL(QObject &page)
{
	return page.property(property).toBool();
}

// Mirror a horizontal mouse coordinate the same way the painting mirror does:
// the axis is the viewport width, exactly like the OS mirroring the original
// relies on. Input transformation lives in the DocumentPage overrides.
inline int mirrorX(int x, int viewportWidth)
{
	return viewportWidth - x;
}

// Apply the direction to the visible editor widget. Three real mechanisms,
// faithful to the original Windows implementation:
//  - the painting mirror: the patched Qt backend reads the nppRTL property of
//    the viewport and mirrors every coordinate while keeping glyph shapes
//    correct — the exact equivalent of WS_EX_LAYOUTRTL;
//  - keyboard remapping: the exact Scintilla command assignments the original
//    performs in changeTextDirection — Right becomes CHARLEFT and vice versa,
//    including the Shift/Ctrl/Alt variants;
//  - chrome layout direction: the outer scrollbars follow the layout direction
//    like the mirrored window frame of the original.
inline void apply(QWidget &page, bool rtl)
{
	page.setLayoutDirection(rtl ? Qt::RightToLeft : Qt::LeftToRight);
	page.setProperty(property, rtl);
	if (auto *area = qobject_cast<QAbstractScrollArea *>(&page))
		if (auto *vp = area->viewport())
			vp->setProperty("nppRTL", rtl);
	for (auto *child : page.findChildren<QWidget *>())
		child->setLayoutDirection(rtl ? Qt::RightToLeft : Qt::LeftToRight);

	auto *editor = dynamic_cast<ScintillaEditBase *>(&page);
	if (!editor)
		return;
	// The exact assignments of ScintillaEditView::changeTextDirection. The
	// command-key map belongs to the widget, so clones get their own.
	const auto assign = [editor](int keyWithModifiers, int command) {
		editor->send(SCI_ASSIGNCMDKEY, keyWithModifiers, command);
	};
	if (rtl)
	{
		assign(SCK_RIGHT, SCI_CHARLEFT);
		assign(SCK_RIGHT + (SCMOD_SHIFT << 16), SCI_CHARLEFTEXTEND);
		assign(SCK_RIGHT + ((SCMOD_SHIFT + SCMOD_ALT) << 16), SCI_CHARLEFTRECTEXTEND);
		assign(SCK_RIGHT + (SCMOD_CTRL << 16), SCI_WORDLEFT);
		assign(SCK_RIGHT + ((SCMOD_SHIFT + SCMOD_CTRL) << 16), SCI_WORDLEFTEXTEND);
		assign(SCK_LEFT, SCI_CHARRIGHT);
		assign(SCK_LEFT + (SCMOD_SHIFT << 16), SCI_CHARRIGHTEXTEND);
		assign(SCK_LEFT + ((SCMOD_SHIFT + SCMOD_ALT) << 16), SCI_CHARRIGHTRECTEXTEND);
		assign(SCK_LEFT + (SCMOD_CTRL << 16), SCI_WORDRIGHT);
		assign(SCK_LEFT + ((SCMOD_SHIFT + SCMOD_CTRL) << 16), SCI_WORDRIGHTEXTEND);
	}
	else
	{
		assign(SCK_RIGHT, SCI_CHARRIGHT);
		assign(SCK_RIGHT + (SCMOD_SHIFT << 16), SCI_CHARRIGHTEXTEND);
		assign(SCK_RIGHT + ((SCMOD_SHIFT + SCMOD_ALT) << 16), SCI_CHARRIGHTRECTEXTEND);
		assign(SCK_RIGHT + (SCMOD_CTRL << 16), SCI_WORDRIGHT);
		assign(SCK_RIGHT + ((SCMOD_SHIFT + SCMOD_CTRL) << 16), SCI_WORDRIGHTEXTEND);
		assign(SCK_LEFT, SCI_CHARLEFT);
		assign(SCK_LEFT + (SCMOD_SHIFT << 16), SCI_CHARLEFTEXTEND);
		assign(SCK_LEFT + ((SCMOD_SHIFT + SCMOD_ALT) << 16), SCI_CHARLEFTRECTEXTEND);
		assign(SCK_LEFT + (SCMOD_CTRL << 16), SCI_WORDLEFT);
		assign(SCK_LEFT + ((SCMOD_SHIFT + SCMOD_CTRL) << 16), SCI_WORDLEFTEXTEND);
	}
}
}
