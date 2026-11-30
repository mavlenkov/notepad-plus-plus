#pragma once

#include <algorithm>
#include <QVariant>

#include "bookmarks.h"
#include "session-file.h"

namespace SessionView
{
struct WrappedPosition
{
	qint64 line, offset, wrapCount;
};
inline constexpr char pendingPosition[] = "nppSessionWrappedPosition";

inline void capture(const ScintillaEditBase &page, NppSession::File &file)
{
	file.startPos = page.send(SCI_GETANCHOR);
	file.endPos = page.send(SCI_GETCURRENTPOS);
	file.selMode = page.send(SCI_GETSELECTIONMODE);
	const auto top = page.send(SCI_GETFIRSTVISIBLELINE);
	file.firstVisibleLine = page.send(SCI_DOCLINEFROMVISIBLE, top);
	file.wrapCount = page.send(SCI_WRAPCOUNT, file.firstVisibleLine);
	file.offset = top - page.send(SCI_VISIBLEFROMDOCLINE, file.firstVisibleLine);
	file.scrollWidth = page.send(SCI_GETSCROLLWIDTH);
	file.xOffset = page.send(SCI_GETXOFFSET);
	file.userReadOnly = page.send(SCI_GETREADONLY);
	file.wordWrap = page.send(SCI_GETWRAPMODE) != SC_WRAP_NONE;
	const auto pending = page.property(pendingPosition);
	if (file.wordWrap && file.offset == 0 && pending.isValid())
	{
		const auto saved = pending.value<WrappedPosition>();
		if (file.firstVisibleLine == saved.line)
		{
			file.offset = saved.offset;
			file.wrapCount = saved.wrapCount;
		}
	}
	for (sptr_t line = page.send(SCI_MARKERNEXT, 0, NppBookmarks::mask); line >= 0;
		line = page.send(SCI_MARKERNEXT, line + 1, NppBookmarks::mask))
		file.marks.append(line);
	if (!page.send(SCI_GETALLLINESVISIBLE))
		for (sptr_t line = page.send(SCI_CONTRACTEDFOLDNEXT, 0); line >= 0; line = page.send(SCI_CONTRACTEDFOLDNEXT, line + 1))
			file.folds.append(line);
}

inline void restore(ScintillaEditBase &page, const NppSession::File &file, bool restoreDocument = true)
{
	const auto lines = page.send(SCI_GETLINECOUNT);
	page.send(SCI_SETWRAPMODE, file.wordWrap ? SC_WRAP_WORD : SC_WRAP_NONE);
	if (restoreDocument)
	{
		page.send(SCI_MARKERDELETEALL, NppBookmarks::marker);
		for (auto line : file.marks)
			if (line >= 0 && line < lines)
				NppBookmarks::set(page, line);
		page.send(SCI_SETREADONLY, file.userReadOnly);
	}
	if (!page.send(SCI_GETALLLINESVISIBLE))
		page.send(SCI_FOLDALL, SC_FOLDACTION_EXPAND);
	if (!file.folds.isEmpty())
	{
		page.send(SCI_COLOURISE, 0, -1);
		for (auto line : file.folds)
			if (line >= 0 && line < lines && (page.send(SCI_GETFOLDLEVEL, line) & SC_FOLDLEVELHEADERFLAG))
				page.send(SCI_FOLDLINE, line, SC_FOLDACTION_CONTRACT);
	}
	const auto length = page.send(SCI_GETLENGTH);
	const auto anchor = std::clamp<sptr_t>(file.startPos, 0, length);
	const auto caret = std::clamp<sptr_t>(file.endPos, 0, length);
	page.send(SCI_CLEARSELECTIONS);
	page.send(SCI_SETSELECTIONMODE, file.selMode);
	page.send(SCI_SETANCHOR, anchor);
	page.send(SCI_SETCURRENTPOS, caret);
	page.send(SCI_CANCEL);
	page.send(SCI_CHOOSECARETX);
	if (!file.wordWrap)
	{
		if (file.scrollWidth > 0)
			page.send(SCI_SETSCROLLWIDTH, file.scrollWidth);
		page.send(SCI_SETXOFFSET, file.xOffset);
	}
	const auto top = std::clamp<sptr_t>(file.firstVisibleLine, 0, lines - 1);
	page.send(SCI_SETFIRSTVISIBLELINE, page.send(SCI_VISIBLEFROMDOCLINE, top));
	page.setProperty(pendingPosition, {});
	if (file.wordWrap && file.offset > 0)
	{
		// Scintilla applies the subline as wrapping advances. A hidden tab may be saved again before its first paint.
		page.setProperty(pendingPosition, QVariant::fromValue(WrappedPosition{top, file.offset, file.wrapCount}));
		QObject::connect(&page, &ScintillaEditBase::painted, &page, [&page] {
			page.setProperty(pendingPosition, {});
		}, Qt::SingleShotConnection);
		page.send(SCI_SCROLLVERTICAL, top, file.offset);
	}
}
}
