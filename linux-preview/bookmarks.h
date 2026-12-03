#pragma once

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QImage>
#include <QMenu>
#include <QMimeData>
#include <QPointer>

#include "ScintillaEditBase.h"
#include "../PowerEditor/src/menuCmdID.h"

namespace NppBookmarks
{
namespace Images
{
#include "../PowerEditor/src/rgba_icons.h"
}

inline constexpr int margin = 1;
inline constexpr int marker = 20;
inline constexpr int mask = 1 << marker;
inline constexpr int commandIds[] = {
	IDM_SEARCH_TOGGLE_BOOKMARK, IDM_SEARCH_NEXT_BOOKMARK, IDM_SEARCH_PREV_BOOKMARK, IDM_SEARCH_CLEAR_BOOKMARKS,
	IDM_SEARCH_CUTMARKEDLINES, IDM_SEARCH_COPYMARKEDLINES, IDM_SEARCH_PASTEMARKEDLINES,
	IDM_SEARCH_DELETEMARKEDLINES, IDM_SEARCH_DELETEUNMARKEDLINES, IDM_SEARCH_INVERSEMARKS
};

inline bool has(ScintillaEditBase &editor, sptr_t line)
{
	return line >= 0 && line < editor.send(SCI_GETLINECOUNT) && (editor.send(SCI_MARKERGET, line) & mask);
}

inline void set(ScintillaEditBase &editor, sptr_t line, bool enabled = true)
{
	if (line < 0 || line >= editor.send(SCI_GETLINECOUNT))
		return;
	if (enabled)
	{
		if (!has(editor, line))
			editor.send(SCI_MARKERADD, line, marker);
	}
	else
	{
		// Joining marked lines can leave multiple marker handles on the same line.
		while (has(editor, line))
			editor.send(SCI_MARKERDELETE, line, marker);
	}
}

inline qreal coordinateScale(ScintillaEditBase &editor)
{
	return editor.send(SCI_GETSCALETECHNIQUE) == SCALE_TECHNIQUE_PIXEL_ALIGNED ? editor.devicePixelRatioF() : 1.0;
}

class MarginMenu final : public QObject
{
public:
	MarginMenu(ScintillaEditBase &editor, QMenu *menu) : QObject(&editor), _editor(editor), _menu(menu)
	{
		editor.viewport()->installEventFilter(this);
	}

protected:
	bool eventFilter(QObject *, QEvent *event) override
	{
		if (event->type() != QEvent::ContextMenu || !_menu)
			return false;
		const auto *context = static_cast<QContextMenuEvent *>(event);
		const auto left = _editor.send(SCI_GETMARGINWIDTHN, 0);
		const auto x = context->pos().x() * coordinateScale(_editor);
		if (context->reason() != QContextMenuEvent::Mouse || context->modifiers() != Qt::NoModifier ||
			x < left || x >= left + _editor.send(SCI_GETMARGINWIDTHN, margin))
			return false;
		_menu->popup(context->globalPos());
		return true;
	}

private:
	ScintillaEditBase &_editor;
	QPointer<QMenu> _menu;
};

inline void install(ScintillaEditBase &editor, QMenu *menu)
{
	const qreal dpr = editor.devicePixelRatioF();
	const qreal scale = coordinateScale(editor);
	const int source = dpr >= 1.5 ? 18 : 14;
	const auto *pixels = source == 18 ? Images::bookmark18 : Images::bookmark14;
	const QImage image(pixels, source, source, QImage::Format_RGBA8888);
	const int size = qMax(1, qRound(source * scale / dpr));
	const QImage markerImage = image.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
		.convertToFormat(QImage::Format_RGBA8888);
	editor.send(SCI_RGBAIMAGESETWIDTH, size);
	editor.send(SCI_RGBAIMAGESETHEIGHT, size);
	editor.send(SCI_MARKERDEFINERGBAIMAGE, marker, reinterpret_cast<sptr_t>(markerImage.constBits()));
	editor.send(SCI_MARKERSETALPHA, marker, 70);
	editor.send(SCI_SETMARGINTYPEN, margin, SC_MARGIN_COLOUR);
	const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
	editor.send(SCI_SETMARGINBACKN, margin, dark ? 0x0c0c0c : 0xe0e0e0);
	editor.send(SCI_SETMARGINMASKN, margin, mask);
	editor.send(SCI_SETMARGINWIDTHN, margin, qRound(16 * scale));
	editor.send(SCI_SETMARGINSENSITIVEN, margin, true);
	QObject::connect(&editor, &ScintillaEditBase::marginClicked, &editor,
		[&editor](Scintilla::Position position, Scintilla::KeyMod modifiers, int clickedMargin) {
			if (clickedMargin == margin && modifiers == Scintilla::KeyMod::Norm)
			{
				const auto line = editor.send(SCI_LINEFROMPOSITION, position);
				// Hidden-line markers (18/19) belong to the view-modes module:
				// clicking them reveals the section instead of toggling a bookmark.
				if (editor.send(SCI_MARKERGET, line) & ((1 << 18) | (1 << 19)))
					return;
				set(editor, line, !has(editor, line));
			}
		});
	if (menu)
		new MarginMenu(editor, menu);
}

inline void goTo(ScintillaEditBase &editor, sptr_t current, bool forward)
{
	const auto search = forward ? SCI_MARKERNEXT : SCI_MARKERPREVIOUS;
	auto line = editor.send(search, forward ? current + 1 : current - 1, mask);
	if (line < 0)
		line = editor.send(search, forward ? 0 : editor.send(SCI_GETLINECOUNT) - 1, mask);
	if (line >= 0)
	{
		editor.send(SCI_ENSUREVISIBLEENFORCEPOLICY, line);
		editor.send(SCI_GOTOLINE, line);
		editor.send(SCI_CHOOSECARETX);
	}
}

inline void copyLines(ScintillaEditBase &editor)
{
	QByteArray contents;
	auto line = editor.send(SCI_MARKERNEXT, 0, mask);
	while (line >= 0)
	{
		const auto start = editor.send(SCI_POSITIONFROMLINE, line);
		const auto length = editor.send(SCI_LINELENGTH, line);
		// A final line without a terminator contributes only its own bytes.
		if (length)
		{
			const auto *data = reinterpret_cast<const char *>(editor.send(SCI_GETRANGEPOINTER, start, length));
			contents.append(data, length);
		}
		line = editor.send(SCI_MARKERNEXT, line + 1, mask);
	}
	QApplication::clipboard()->setText(QString::fromUtf8(contents));
}

inline void replaceLines(ScintillaEditBase &editor, const QByteArray &text, bool paste, bool marked)
{
	editor.send(SCI_BEGINUNDOACTION);
	for (auto line = editor.send(SCI_GETLINECOUNT) - 1; line >= 0; --line)
	{
		if (has(editor, line) != marked)
			continue;
		const auto start = editor.send(SCI_POSITIONFROMLINE, line);
		auto end = editor.send(SCI_GETLINEENDPOSITION, line);
		if (!paste)
		{
			set(editor, line, false);
			end = start + editor.send(SCI_LINELENGTH, line);
		}
		editor.send(SCI_SETTARGETRANGE, start, end);
		editor.sends(SCI_REPLACETARGET, text.size(), text.constData());
	}
	editor.send(SCI_ENDUNDOACTION);
}

inline void execute(ScintillaEditBase &editor, int id)
{
	const auto current = editor.send(SCI_LINEFROMPOSITION, editor.send(SCI_GETCURRENTPOS));
	switch (id)
	{
		case IDM_SEARCH_TOGGLE_BOOKMARK:
			set(editor, current, !has(editor, current));
			break;
		case IDM_SEARCH_NEXT_BOOKMARK:
		case IDM_SEARCH_PREV_BOOKMARK:
			goTo(editor, current, id == IDM_SEARCH_NEXT_BOOKMARK);
			break;
		case IDM_SEARCH_CLEAR_BOOKMARKS:
			editor.send(SCI_MARKERDELETEALL, marker);
			break;
		case IDM_SEARCH_INVERSEMARKS:
			for (sptr_t line = 0, count = editor.send(SCI_GETLINECOUNT); line < count; ++line)
				set(editor, line, !has(editor, line));
			break;
		case IDM_SEARCH_COPYMARKEDLINES:
			copyLines(editor);
			break;
		case IDM_SEARCH_CUTMARKEDLINES:
		case IDM_SEARCH_DELETEMARKEDLINES:
		case IDM_SEARCH_DELETEUNMARKEDLINES:
			if (!editor.send(SCI_GETREADONLY))
			{
				if (id == IDM_SEARCH_CUTMARKEDLINES)
					copyLines(editor);
				replaceLines(editor, {}, false, id != IDM_SEARCH_DELETEUNMARKEDLINES);
			}
			break;
		case IDM_SEARCH_PASTEMARKEDLINES:
		{
			const auto *contents = QApplication::clipboard()->mimeData();
			if (!editor.send(SCI_GETREADONLY) && contents && contents->hasText())
				replaceLines(editor, contents->text().toUtf8(), true, true);
			break;
		}
	}
}
}
