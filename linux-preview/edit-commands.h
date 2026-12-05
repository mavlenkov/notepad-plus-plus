#pragma once

#include "regex-unicode.h"
#include <algorithm>
#include <cstring>
#include <vector>

#include <QByteArray>
#include <QRandomGenerator>
#include <QSet>
#include <QString>

#include "ScintillaEditBase.h"
#include "../PowerEditor/src/menuCmdID.h"

namespace NppEdit
{
inline constexpr int commandIds[] = {
	IDM_EDIT_INS_TAB, IDM_EDIT_RMV_TAB,
	IDM_EDIT_UPPERCASE, IDM_EDIT_LOWERCASE, IDM_EDIT_PROPERCASE_FORCE, IDM_EDIT_PROPERCASE_BLEND,
	IDM_EDIT_SENTENCECASE_FORCE, IDM_EDIT_SENTENCECASE_BLEND, IDM_EDIT_INVERTCASE, IDM_EDIT_RANDOMCASE,
	IDM_EDIT_DUP_LINE, IDM_EDIT_REMOVE_ANY_DUP_LINES, IDM_EDIT_REMOVE_CONSECUTIVE_DUP_LINES,
	IDM_EDIT_SPLIT_LINES, IDM_EDIT_JOIN_LINES, IDM_EDIT_LINE_UP, IDM_EDIT_LINE_DOWN,
	IDM_EDIT_REMOVEEMPTYLINES, IDM_EDIT_REMOVEEMPTYLINESWITHBLANK,
	IDM_EDIT_BLANKLINEABOVECURRENT, IDM_EDIT_BLANKLINEBELOWCURRENT
};

struct Range
{
	sptr_t start;
	sptr_t end;
};

inline Range selectionOrWord(ScintillaEditBase &editor, bool selectWord)
{
	auto start = editor.send(SCI_GETSELECTIONSTART);
	auto end = editor.send(SCI_GETSELECTIONEND);
	if (start == end)
	{
		const auto caret = editor.send(SCI_GETCURRENTPOS);
		start = editor.send(SCI_WORDSTARTPOSITION, caret, true);
		end = editor.send(SCI_WORDENDPOSITION, caret, true);
		if (selectWord && start < end)
		{
			editor.send(SCI_SETSELECTIONSTART, start);
			editor.send(SCI_SETSELECTIONEND, end);
			// A rectangular selection keeps its original corners when these stream bounds are set.
			return {editor.send(SCI_GETSELECTIONSTART), editor.send(SCI_GETSELECTIONEND)};
		}
	}
	return {start, end};
}

struct BeginEndSelection
{
	int command = 0;
	sptr_t anchor = 0;

	void toggle(ScintillaEditBase &editor, int id)
	{
		const auto caret = editor.send(SCI_GETCURRENTPOS);
		if (!command)
		{
			anchor = caret;
			command = id;
			return;
		}
		const bool rectangle = id == IDM_EDIT_BEGINENDSELECT_COLUMNMODE;
		editor.send(SCI_CHANGESELECTIONMODE, rectangle ? SC_SEL_RECTANGLE : SC_SEL_STREAM);
		editor.send(rectangle ? SCI_SETANCHOR : SCI_SETSEL, std::min(anchor, editor.send(SCI_GETLENGTH)), caret);
		command = 0;
	}

	void modified(bool inserted, sptr_t position, sptr_t length)
	{
		// The upstream view leaves the marker fixed for edits immediately before it.
		if (command && position < anchor - 1)
			anchor = inserted ? anchor + length : std::max(position, anchor - length);
	}
};

// Scintilla normally protects line endings when there are multiple carets.
// Notepad++ permits Delete to join lines at stream carets and protects column blocks.
inline bool deleteAtLineEnds(ScintillaEditBase &editor, bool rectangle)
{
	const auto count = editor.send(SCI_GETSELECTIONS);
	if (count < 2 || editor.send(SCI_GETREADONLY))
		return false;
	const auto length = editor.send(SCI_GETLENGTH);
	std::vector<sptr_t> atEnd;
	for (sptr_t i = 0; i < count; ++i)
	{
		const auto pos = editor.send(SCI_GETSELECTIONNSTART, i);
		if (pos == editor.send(SCI_GETSELECTIONNEND, i) && pos < length &&
			pos == editor.send(SCI_GETLINEENDPOSITION, editor.send(SCI_LINEFROMPOSITION, pos)))
			atEnd.push_back(i);
	}
	if (atEnd.empty())
		return false;
	if (static_cast<sptr_t>(atEnd.size()) < count)
		editor.send(SCI_CLEAR);
	if (!rectangle)
	{
		editor.send(SCI_BEGINUNDOACTION);
		for (auto i : atEnd)
		{
			if (i >= editor.send(SCI_GETSELECTIONS))
				continue;
			const auto pos = editor.send(SCI_GETSELECTIONNSTART, i);
			const auto line = editor.send(SCI_LINEFROMPOSITION, pos);
			if (pos == editor.send(SCI_GETSELECTIONNEND, i) && line + 1 < editor.send(SCI_GETLINECOUNT) &&
				pos == editor.send(SCI_GETLINEENDPOSITION, line))
			{
				editor.send(SCI_SETTARGETRANGE, pos, editor.send(SCI_POSITIONFROMLINE, line + 1));
				editor.sends(SCI_REPLACETARGET, 0, "");
				editor.send(SCI_SETSELECTIONNSTART, i, pos);
				editor.send(SCI_SETSELECTIONNEND, i, pos);
			}
		}
		editor.send(SCI_ENDUNDOACTION);
	}
	return true;
}

inline Range selectedLines(ScintillaEditBase &editor)
{
	const auto start = editor.send(SCI_GETSELECTIONSTART);
	const auto end = editor.send(SCI_GETSELECTIONEND);
	const auto first = editor.send(SCI_LINEFROMPOSITION, start);
	auto last = editor.send(SCI_LINEFROMPOSITION, end);
	if (first < last && end == editor.send(SCI_POSITIONFROMLINE, last))
		--last;
	return {first, last};
}

inline QByteArray textRange(ScintillaEditBase &editor, sptr_t start, sptr_t end)
{
	QByteArray bytes(end - start + 1, Qt::Uninitialized);
	Sci_TextRangeFull range{{start, end}, bytes.data()};
	editor.send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
	bytes.chop(1);
	return bytes;
}

inline void indent(ScintillaEditBase &editor, bool increase)
{
	const auto start = editor.send(SCI_GETSELECTIONSTART);
	const auto end = editor.send(SCI_GETSELECTIONEND);
	const auto line = editor.send(SCI_LINEFROMPOSITION, start);
	if (editor.send(SCI_GETSELECTIONS) > 1 || line != editor.send(SCI_LINEFROMPOSITION, end))
	{
		editor.send(increase ? SCI_TAB : SCI_BACKTAB);
		return;
	}

	// The menu indents the whole line even with the caret in its middle.
	const auto columns = editor.send(SCI_GETLINEINDENTATION, line);
	const auto tab = editor.send(SCI_GETTABWIDTH);
	const auto before = editor.send(SCI_GETLINEINDENTPOSITION, line);
	editor.send(SCI_SETLINEINDENTATION, line, increase ? columns + tab : std::max<sptr_t>(0, columns - tab));
	const auto after = editor.send(SCI_GETLINEINDENTPOSITION, line);
	auto shifted = [before, after](sptr_t pos) {
		return pos >= before ? pos + (after - before) : std::min(pos, after);
	};
	editor.send(SCI_SETSEL, shifted(start), shifted(end));
}

inline void convertCase(QString &text, int id)
{
	// ScintillaEditView::changeCase applies simple casing to individual UTF-16 units.
	bool sentenceStart = true;
	bool sawCr = false;
	bool sawLf = false;
	for (qsizetype i = 0; i < text.size(); ++i)
	{
		const QChar ch = text.at(i);
		const QChar prev = i ? text.at(i - 1) : QChar();
		const QChar next = i + 1 < text.size() ? text.at(i + 1) : QChar();
		switch (id)
		{
			case IDM_EDIT_UPPERCASE: text[i] = ch.toUpper(); break;
			case IDM_EDIT_LOWERCASE: text[i] = ch.toLower(); break;
			case IDM_EDIT_INVERTCASE: text[i] = ch.isLower() ? ch.toUpper() : ch.toLower(); break;
			case IDM_EDIT_RANDOMCASE:
				if (ch.isLetter())
					text[i] = (QRandomGenerator::global()->generate() & 1U) ? ch.toUpper() : ch.toLower();
				break;
			case IDM_EDIT_PROPERCASE_FORCE:
			case IDM_EDIT_PROPERCASE_BLEND:
				if (ch.isLetter())
				{
					const bool apostrophe = prev == u'\'' || prev == u'\u2018' || prev == u'\u2019';
					if (!prev.isLetterOrNumber() && !(apostrophe && i >= 2 && text.at(i - 2).isLetterOrNumber()))
						text[i] = ch.toUpper();
					else if (id == IDM_EDIT_PROPERCASE_FORCE)
						text[i] = ch.toLower();
				}
				break;
			case IDM_EDIT_SENTENCECASE_FORCE:
			case IDM_EDIT_SENTENCECASE_BLEND:
				if (ch.isLetter())
				{
					if (sentenceStart)
						text[i] = ch.toUpper();
					else if (id == IDM_EDIT_SENTENCECASE_FORCE)
						text[i] = ch.toLower();
					if (text.at(i) == u'i' && (prev.isSpace() || prev == u'(' || prev == u'"') &&
						(next.isSpace() || next == u'\''))
						text[i] = u'I';
					sentenceStart = sawCr = sawLf = false;
				}
				else if (ch == u'.' || ch == u'!' || ch == u'?')
					sentenceStart = i + 1 < text.size() && !next.isLetterOrNumber();
				else if (ch == u'\r' || ch == u'\n')
				{
					bool &sawBreak = ch == u'\r' ? sawCr : sawLf;
					if (sawBreak)
						sentenceStart = true;
					sawBreak = true;
				}
				break;
		}
	}
}

inline void convertSelections(ScintillaEditBase &editor, int id)
{
	if (editor.send(SCI_GETSELECTIONEMPTY))
		return;
	struct Selection
	{
		sptr_t index, anchor, caret, virtualAnchor, virtualCaret;
	};
	std::vector<Selection> selections;
	const auto count = editor.send(SCI_GETSELECTIONS);
	for (sptr_t i = 0; i < count; ++i)
		selections.push_back({i, editor.send(SCI_GETSELECTIONNANCHOR, i), editor.send(SCI_GETSELECTIONNCARET, i),
			editor.send(SCI_GETSELECTIONNANCHORVIRTUALSPACE, i), editor.send(SCI_GETSELECTIONNCARETVIRTUALSPACE, i)});
	std::sort(selections.begin(), selections.end(), [](const Selection &a, const Selection &b) {
		return std::min(a.anchor, a.caret) < std::min(b.anchor, b.caret);
	});

	editor.send(SCI_BEGINUNDOACTION);
	sptr_t delta = 0;
	for (auto &selection : selections)
	{
		const bool forward = selection.anchor <= selection.caret || count == 1;
		const auto start = std::min(selection.anchor, selection.caret) + delta;
		const auto end = std::max(selection.anchor, selection.caret) + delta;
		const auto bytes = textRange(editor, start, end);
		auto text = QString::fromUtf8(bytes);
		convertCase(text, id);
		const auto changed = text.toUtf8();
		if (changed != bytes)
		{
			editor.send(SCI_SETTARGETRANGE, start, end);
			editor.sends(SCI_REPLACETARGET, changed.size(), changed.constData());
			delta += changed.size() - bytes.size();
		}
		selection.anchor = forward ? start : start + changed.size();
		selection.caret = forward ? start + changed.size() : start;
	}
	for (const auto &selection : selections)
	{
		editor.send(SCI_SETSELECTIONNANCHOR, selection.index, selection.anchor);
		editor.send(SCI_SETSELECTIONNCARET, selection.index, selection.caret);
		editor.send(SCI_SETSELECTIONNANCHORVIRTUALSPACE, selection.index, selection.virtualAnchor);
		editor.send(SCI_SETSELECTIONNCARETVIRTUALSPACE, selection.index, selection.virtualCaret);
	}
	editor.send(SCI_ENDUNDOACTION);
}

inline void splitOrJoin(ScintillaEditBase &editor, bool split)
{
	const auto [first, last] = selectedLines(editor);
	if ((split && editor.send(SCI_GETSELECTIONS) != 1) || (!split && first == last))
		return;
	editor.send(SCI_SETSEL, editor.send(SCI_POSITIONFROMLINE, first), editor.send(SCI_GETLINEENDPOSITION, last));
	editor.send(SCI_TARGETFROMSELECTION);
	if (!split)
	{
		editor.send(SCI_LINESJOIN);
		return;
	}
	const auto edge = editor.send(SCI_GETEDGEMODE);
	sptr_t width = 0;
	if (edge != EDGE_NONE)
	{
		auto column = editor.send(SCI_GETEDGECOLUMN);
		if (edge == EDGE_MULTILINE)
		{
			for (sptr_t i = 0, pos; (pos = editor.send(SCI_GETMULTIEDGECOLUMN, i)) >= 0; ++i)
				column = pos;
		}
		width = (column + 1) * editor.sends(SCI_TEXTWIDTH, STYLE_DEFAULT, "P");
	}
	editor.send(SCI_LINESSPLIT, width);
}

inline void insertBlankLine(ScintillaEditBase &editor, bool below)
{
	const auto line = editor.send(SCI_LINEFROMPOSITION, editor.send(SCI_GETCURRENTPOS));
	const auto targetLine = below ? line + 1 : line;
	const auto mode = editor.send(SCI_GETEOLMODE);
	const char *eol = mode == SC_EOL_CRLF ? "\r\n" : mode == SC_EOL_CR ? "\r" : "\n";
	// Line boundaries keep a neighbouring CRLF intact even in a mixed-EOL document.
	const auto position = editor.send(SCI_POSITIONFROMLINE, targetLine);
	editor.sends(SCI_INSERTTEXT, position, eol);
	editor.send(SCI_SETEMPTYSELECTION, editor.send(SCI_POSITIONFROMLINE, targetLine));
}

inline void removeDuplicates(ScintillaEditBase &editor, bool consecutive)
{
	auto [first, last] = selectedLines(editor);
	if (editor.send(SCI_GETSELECTIONSTART) == editor.send(SCI_GETSELECTIONEND))
	{
		first = 0;
		last = editor.send(SCI_GETLINECOUNT) - 1;
	}
	if (first == last)
		return;

	QSet<QByteArray> seen;
	QByteArray previous;
	QByteArray previousEol;
	editor.send(SCI_BEGINUNDOACTION);
	for (auto line = first; line <= last;)
	{
		const auto start = editor.send(SCI_POSITIONFROMLINE, line);
		const auto end = editor.send(SCI_GETLINEENDPOSITION, line);
		const auto next = start + editor.send(SCI_LINELENGTH, line);
		const auto body = textRange(editor, start, end);
		const auto eol = textRange(editor, end, next);
		const bool final = eol.isEmpty();
		const bool duplicate = consecutive
			? line > first && body == previous && (eol == previousEol || (final && !body.isEmpty()))
			: seen.contains(body);
		if (duplicate)
		{
			const auto from = final ? editor.send(SCI_GETLINEENDPOSITION, line - 1) : start;
			editor.send(SCI_DELETERANGE, from, next - from);
			--last;
		}
		else
		{
			if (consecutive)
			{
				previous = body;
				previousEol = eol;
			}
			else
				seen.insert(body);
			++line;
		}
	}
	editor.send(SCI_ENDUNDOACTION);
}

inline void removeEmptyLines(ScintillaEditBase &editor, bool blanks)
{
	const auto start = editor.send(SCI_GETSELECTIONSTART);
	const auto end = editor.send(SCI_GETSELECTIONEND);
	const bool whole = start == end;
	auto from = whole ? 0 : start;
	auto to = whole ? editor.send(SCI_GETLENGTH) : end;
	const auto flags = editor.send(SCI_GETSEARCHFLAGS);
	editor.send(SCI_SETSEARCHFLAGS, SCFIND_REGEXP | SCFIND_POSIX);
	editor.send(SCI_BEGINUNDOACTION);
	auto erase = [&](const char *pattern, bool repeat) {
		do
		{
			editor.send(SCI_SETTARGETRANGE, from, to);
			const auto pos = NppRegexUnicode::send(&editor, SCI_SEARCHINTARGET, std::strlen(pattern), reinterpret_cast<sptr_t>(pattern));
			if (pos < 0)
				break;
			const auto length = editor.send(SCI_GETTARGETEND) - pos;
			if (!length)
				break;
			editor.send(SCI_DELETERANGE, pos, length);
			from = pos;
			to -= length;
		} while (repeat && from < to);
	};
	erase(blanks ? R"(^(?>[\t ]*[\r\n]+)+)" : R"(^[\r\n]+)", true);
	// The last (possibly empty) line has no following EOL to include in its match.
	if (to == editor.send(SCI_GETLENGTH))
	{
		from = whole ? editor.send(SCI_POSITIONFROMLINE, std::max<sptr_t>(0, editor.send(SCI_GETLINECOUNT) - 2)) : start;
		erase(blanks ? R"([\r\n]+^[\t ]*$|^[\t ]+$)" : R"([\r\n]+^$)", false);
	}
	editor.send(SCI_ENDUNDOACTION);
	editor.send(SCI_SETSEARCHFLAGS, flags);
}

inline void execute(ScintillaEditBase &editor, int id)
{
	if (editor.send(SCI_GETREADONLY))
		return;
	switch (id)
	{
		case IDM_EDIT_INS_TAB:
		case IDM_EDIT_RMV_TAB:
			indent(editor, id == IDM_EDIT_INS_TAB);
			break;
		case IDM_EDIT_UPPERCASE:
		case IDM_EDIT_LOWERCASE:
		case IDM_EDIT_PROPERCASE_FORCE:
		case IDM_EDIT_PROPERCASE_BLEND:
		case IDM_EDIT_SENTENCECASE_FORCE:
		case IDM_EDIT_SENTENCECASE_BLEND:
		case IDM_EDIT_INVERTCASE:
		case IDM_EDIT_RANDOMCASE:
			convertSelections(editor, id);
			break;
		case IDM_EDIT_DUP_LINE: editor.send(SCI_LINEDUPLICATE); break;
		case IDM_EDIT_LINE_UP: editor.send(SCI_MOVESELECTEDLINESUP); break;
		case IDM_EDIT_LINE_DOWN:
			editor.send(SCI_MOVESELECTEDLINESDOWN);
			editor.send(SCI_SCROLLRANGE, editor.send(SCI_GETSELECTIONEND), editor.send(SCI_GETSELECTIONSTART));
			break;
		case IDM_EDIT_BLANKLINEABOVECURRENT:
		case IDM_EDIT_BLANKLINEBELOWCURRENT:
			insertBlankLine(editor, id == IDM_EDIT_BLANKLINEBELOWCURRENT);
			break;
		case IDM_EDIT_SPLIT_LINES:
		case IDM_EDIT_JOIN_LINES:
			splitOrJoin(editor, id == IDM_EDIT_SPLIT_LINES);
			break;
		case IDM_EDIT_REMOVE_CONSECUTIVE_DUP_LINES:
		case IDM_EDIT_REMOVE_ANY_DUP_LINES:
			removeDuplicates(editor, id == IDM_EDIT_REMOVE_CONSECUTIVE_DUP_LINES);
			break;
		case IDM_EDIT_REMOVEEMPTYLINES:
		case IDM_EDIT_REMOVEEMPTYLINESWITHBLANK:
			removeEmptyLines(editor, id == IDM_EDIT_REMOVEEMPTYLINESWITHBLANK);
			break;
	}
}
}
