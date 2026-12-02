#pragma once

#include <vector>

#include <QByteArray>

#include "ScintillaEditBase.h"
#include "../PowerEditor/src/menuCmdID.h"

// Linux port of the Edit > Blank Operations submenu: the upstream handlers doTrim, eol2ws and
// wsTabConvert from PowerEditor/src/Notepad_plus.cpp, dispatched in NppCommands.cpp.
namespace NppBlankOps
{
inline constexpr int commandIds[] = {
	IDM_EDIT_TRIMTRAILING, IDM_EDIT_TRIMLINEHEAD, IDM_EDIT_TRIM_BOTH,
	IDM_EDIT_EOL2WS, IDM_EDIT_TRIMALL,
	IDM_EDIT_TAB2SW, IDM_EDIT_SW2TAB_ALL, IDM_EDIT_SW2TAB_LEADING
};

inline bool blockSelection(ScintillaEditBase &editor)
{
	const auto mode = editor.send(SCI_GETSELECTIONMODE);
	return mode == SC_SEL_RECTANGLE || mode == SC_SEL_THIN;
}

inline QByteArray rangeBytes(ScintillaEditBase &editor, sptr_t start, sptr_t end)
{
	QByteArray bytes(end - start + 1, Qt::Uninitialized);
	Sci_TextRangeFull range{{start, end}, bytes.data()};
	editor.send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
	bytes.chop(1);
	return bytes;
}

enum TrimOp { lineHeader, lineTail, lineBoth };

// Upstream doTrim replaces the regex ^[\t ]+ / [\t ]+$ / both inside the document or the
// auto-expanded selection. Expanding to whole lines makes per-line trimming exactly equivalent.
inline void doTrim(ScintillaEditBase &editor, TrimOp whichPart)
{
	const auto anchor = editor.send(SCI_GETANCHOR);
	const auto caret = editor.send(SCI_GETCURRENTPOS);
	const bool entire = anchor == caret;
	const auto docLength = editor.send(SCI_GETLENGTH);
	const auto firstVisibleLine = editor.send(SCI_GETFIRSTVISIBLELINE);
	if (blockSelection(editor))
		return;

	sptr_t start = 0, end = docLength;
	if (!entire)
	{
		start = editor.send(SCI_GETSELECTIONSTART);
		const auto startLine = editor.send(SCI_LINEFROMPOSITION, start);
		end = editor.send(SCI_GETSELECTIONEND);
		const auto endLine = editor.send(SCI_LINEFROMPOSITION, end);
		if (start != editor.send(SCI_POSITIONFROMLINE, startLine))
			start = editor.send(SCI_POSITIONFROMLINE, startLine);
		if (end != editor.send(SCI_POSITIONFROMLINE, endLine) && end < editor.send(SCI_GETLINEENDPOSITION, endLine))
			end = editor.send(SCI_GETLINEENDPOSITION, endLine);
		editor.send(SCI_SETSEL, start, end);
	}

	// Iterate backwards so removals do not shift the remaining line positions.
	const auto firstLine = editor.send(SCI_LINEFROMPOSITION, start);
	auto lastLine = editor.send(SCI_LINEFROMPOSITION, end);
	if (!entire && end == editor.send(SCI_POSITIONFROMLINE, lastLine) && lastLine > firstLine)
		--lastLine; // A selection ending exactly at a line start does not include that line.
	for (auto line = lastLine; line >= firstLine; --line)
	{
		const auto lineStart = editor.send(SCI_POSITIONFROMLINE, line);
		const auto lineEnd = editor.send(SCI_GETLINEENDPOSITION, line);
		if (lineEnd <= lineStart)
			continue;
		const auto body = rangeBytes(editor, lineStart, lineEnd);
		qsizetype lead = 0;
		if (whichPart != lineTail)
			while (lead < body.size() && (body[lead] == ' ' || body[lead] == '\t'))
				++lead;
		qsizetype trail = 0;
		if (whichPart != lineHeader)
			while (trail < body.size() - lead && (body[body.size() - 1 - trail] == ' ' || body[body.size() - 1 - trail] == '\t'))
				++trail;
		if (trail)
			editor.send(SCI_DELETERANGE, lineEnd - trail, trail);
		if (lead)
			editor.send(SCI_DELETERANGE, lineStart, lead);
	}
	editor.send(SCI_SETFIRSTVISIBLELINE, firstVisibleLine);
	if (!entire && docLength == editor.send(SCI_GETLENGTH))
	{
		editor.send(SCI_SETANCHOR, anchor);
		editor.send(SCI_SETCURRENTPOS, caret);
	}
}

// Upstream eol2ws: SCI_LINESJOIN replaces every line ending inside the target with a single
// space, unless the line already ends in one.
inline void eol2ws(ScintillaEditBase &editor)
{
	const bool entire = editor.send(SCI_GETANCHOR) == editor.send(SCI_GETCURRENTPOS);
	if (blockSelection(editor))
		return;
	editor.send(entire ? SCI_TARGETWHOLEDOCUMENT : SCI_TARGETFROMSELECTION);
	editor.send(SCI_LINESJOIN);
}

inline void trimAll(ScintillaEditBase &editor)
{
	const bool entire = editor.send(SCI_GETANCHOR) == editor.send(SCI_GETCURRENTPOS);
	doTrim(editor, lineBoth);
	if (entire || editor.send(SCI_GETANCHOR) != editor.send(SCI_GETCURRENTPOS))
		eol2ws(editor);
}

enum SpaceTab { tab2Space, space2TabLeading, space2TabAll };

// Verbatim port of the upstream wsTabConvert algorithm, including its caret bookkeeping quirks.
inline void wsTabConvert(ScintillaEditBase &editor, SpaceTab whichWay)
{
	if (blockSelection(editor))
		return;
	const auto tabWidth = editor.send(SCI_GETTABWIDTH);
	const auto currentPos = editor.send(SCI_GETCURRENTPOS);
	const auto currentLine = editor.send(SCI_LINEFROMPOSITION, currentPos);
	const auto currentPosInLine = currentPos - editor.send(SCI_POSITIONFROMLINE, currentLine);

	sptr_t startLine = 0;
	sptr_t endLine = editor.send(SCI_GETLINECOUNT) - 1;
	sptr_t endLineCorrect = endLine;
	sptr_t dataLength = editor.send(SCI_GETLENGTH) + 1;
	const auto anchor = editor.send(SCI_GETANCHOR);
	const bool entire = anchor == currentPos;

	auto restoreSelection = [&] {
		if (!entire)
		{
			editor.send(SCI_SETANCHOR, anchor);
			editor.send(SCI_SETCURRENTPOS, currentPos);
		}
	};

	if (!entire)
	{
		auto startPos = editor.send(SCI_GETSELECTIONSTART);
		startLine = editor.send(SCI_LINEFROMPOSITION, startPos);
		auto endPos = editor.send(SCI_GETSELECTIONEND);
		endLine = endLineCorrect = editor.send(SCI_LINEFROMPOSITION, endPos);

		if (startPos != editor.send(SCI_POSITIONFROMLINE, startLine))
			startPos = editor.send(SCI_POSITIONFROMLINE, startLine);
		if (endPos == editor.send(SCI_POSITIONFROMLINE, endLine))
			endLineCorrect = endLine - 1;
		else if (endPos < editor.send(SCI_GETLINEENDPOSITION, endLine))
			endPos = editor.send(SCI_GETLINEENDPOSITION, endLine);
		dataLength = endPos - startPos + 1;
		editor.send(SCI_SETSEL, startPos, endPos);
	}

	if (dataLength < 2)
	{
		restoreSelection();
		return;
	}

	sptr_t changeDataCount = 0;
	sptr_t newCurrentPos = 0;
	std::vector<sptr_t> folding;

	editor.send(SCI_BEGINUNDOACTION);

	for (sptr_t idx = startLine; idx < endLineCorrect + 1; ++idx)
	{
		const auto lineStart = editor.send(SCI_POSITIONFROMLINE, idx);
		const auto lineEnd = editor.send(SCI_GETLINEENDPOSITION, idx);
		const QByteArray body = rangeBytes(editor, lineStart, lineEnd);

		sptr_t count = 0;
		sptr_t column = 0;
		sptr_t tabStop = tabWidth - 1; // remember, counting from zero!
		bool onlyLeading = false;

		if (whichWay == tab2Space)
		{
			for (char ch : body)
				if (ch == '\t')
					++count;
			if (count == 0)
				continue;
		}

		QByteArray destination;
		destination.reserve(body.size() + count * (tabWidth - 1) + 1);
		sptr_t changeDataLineCount = 0;

		if (whichWay == tab2Space)
		{
			for (int i = 0; i < body.size(); ++i)
			{
				if (body[i] == '\t')
				{
					const auto insertTabs = tabWidth - (column % tabWidth);
					for (int j = 0; j < insertTabs; ++j)
					{
						destination += ' ';
						changeDataCount++;
						changeDataLineCount++;
						if (idx == currentLine && i < currentPosInLine)
							++newCurrentPos;
					}
					column += insertTabs;
				}
				else
				{
					destination += body[i];
					if (idx == currentLine && i < currentPosInLine)
						++newCurrentPos;
					if (body[i] == '\n' || body[i] == '\r')
						column = 0;
					else if ((body[i] & 0xC0) != 0x80) // UTF-8 support: count only bytes that don't start with 10......
						++column;
				}
			}
		}
		else
		{
			onlyLeading = whichWay == space2TabLeading;
			bool nextChar = false;
			int counter = 0;
			bool nonSpaceFound = false;
			for (int i = 0; i < body.size(); ++i)
			{
				if (!nonSpaceFound)
				{
					while (i + counter < body.size() && body[i + counter] == ' ')
					{
						if ((column + counter) == tabStop)
						{
							tabStop += tabWidth;
							if (counter >= 1) // counter is counted from 0, so counter >= max-1
							{
								destination += '\t';
								changeDataCount++;
								changeDataLineCount++;
								i += counter;
								column += counter + 1;
								counter = 0;
								nextChar = true;
								if (idx == currentLine && i <= currentPosInLine)
									++newCurrentPos;
								break;
							}
							else if (i + 1 < body.size() && (body[i + 1] == ' ' || body[i + 1] == '\t')) // if followed by space or TAB, convert even a single space to TAB
							{
								destination += '\t';
								changeDataCount++;
								changeDataLineCount++;
								i++;
								column += 1;
								counter = 0;
								if (idx == currentLine && i <= currentPosInLine)
									++newCurrentPos;
							}
							else // single space, don't convert it to TAB
							{
								destination += body[i];
								column += 1;
								counter = 0;
								nextChar = true;
								if (idx == currentLine && i <= currentPosInLine)
									++newCurrentPos;
								break;
							}
						}
						else
							++counter;
					}

					if (nextChar)
					{
						nextChar = false;
						continue;
					}

					if (i < body.size() && body[i] == ' ' && i + counter < body.size() && body[i + counter] == '\t') // spaces "absorbed" by a TAB on the right
					{
						destination += '\t';
						changeDataCount++;
						changeDataLineCount++;
						i += counter;
						column = tabStop + 1;
						tabStop += tabWidth;
						counter = 0;
						if (idx == currentLine && i <= currentPosInLine)
							++newCurrentPos;
						continue;
					}
				}

				if (onlyLeading && !nonSpaceFound)
					nonSpaceFound = true;

				if (i >= body.size())
					break;

				if (body[i] == '\n' || body[i] == '\r')
				{
					destination += body[i];
					column = 0;
					tabStop = tabWidth - 1;
					nonSpaceFound = false;
				}
				else if (body[i] == '\t')
				{
					destination += body[i];
					column = tabStop + 1;
					tabStop += tabWidth;
					counter = 0;
				}
				else
				{
					destination += body[i];
					counter = 0;
					if ((body[i] & 0xC0) != 0x80) // UTF-8 support: count only bytes that don't start with 10......
					{
						++column;
						if (column > 0 && column % tabWidth == 0)
							tabStop += tabWidth;
					}
				}

				if (idx == currentLine && i < currentPosInLine)
					++newCurrentPos;
			}
		}

		if ((editor.send(SCI_GETFOLDLEVEL, idx) & SC_FOLDLEVELHEADERFLAG) && !editor.send(SCI_GETFOLDEXPANDED, idx))
			folding.push_back(idx);

		if (changeDataLineCount)
		{
			// The conversion only rewrites whitespace: every other byte must keep its exact
			// original spelling (NUL bytes, ambiguous multibyte characters of CP932/CP950).
			// Aligning both lines on their non-whitespace anchors yields the minimal edit
			// spans, so unchanged characters are never deleted and re-entered.
			struct Span { sptr_t offset, length; QByteArray replacement; };
			std::vector<Span> spans;
			auto whitespace = [](char ch) { return ch == ' ' || ch == '\t'; };
			QByteArray bodyAnchors, destAnchors;
			for (char ch : body)
				if (!whitespace(ch))
					bodyAnchors += ch;
			for (char ch : destination)
				if (!whitespace(ch))
					destAnchors += ch;
			if (bodyAnchors == destAnchors)
			{
				sptr_t bodyPos = 0, destPos = 0, bodyAt = 0, destAt = 0;
				auto region = [&](sptr_t bodyEnd, sptr_t destEnd) {
					const auto replacement = destination.mid(destPos, destEnd - destPos);
					if (body.mid(bodyPos, bodyEnd - bodyPos) != replacement)
						spans.push_back({bodyPos, bodyEnd - bodyPos, replacement});
					bodyPos = bodyEnd;
					destPos = destEnd;
				};
				while (bodyAt < body.size() && destAt < destination.size())
				{
					while (bodyAt < body.size() && whitespace(body[bodyAt]))
						++bodyAt;
					while (destAt < destination.size() && whitespace(destination[destAt]))
						++destAt;
					if (bodyAt >= body.size() || destAt >= destination.size())
						break;
					region(bodyAt, destAt);
					++bodyAt;
					++destAt;
					++bodyPos;
					++destPos;
				}
				region(body.size(), destination.size());
			}
			else // cannot happen by construction: fall back to the upstream whole-line replace
				spans.push_back({0, body.size(), destination});

			// Apply backwards inside the line so the earlier offsets stay valid.
			for (auto span = spans.rbegin(); span != spans.rend(); ++span)
			{
				editor.send(SCI_SETTARGETRANGE, lineStart + span->offset, lineStart + span->offset + span->length);
				editor.sends(SCI_REPLACETARGET, span->replacement.size(), span->replacement.constData());
			}
		}
	}

	editor.send(SCI_ENDUNDOACTION);

	if (changeDataCount)
	{
		if (!entire)
			editor.send(SCI_SETSEL, editor.send(SCI_POSITIONFROMLINE, startLine),
				endLineCorrect != endLine ? editor.send(SCI_POSITIONFROMLINE, endLine) : editor.send(SCI_GETLINEENDPOSITION, endLine));
		else
			editor.send(SCI_GOTOPOS, editor.send(SCI_POSITIONFROMLINE, currentLine) + newCurrentPos);
		for (sptr_t line : folding)
			editor.send(SCI_FOLDLINE, line, SC_FOLDACTION_CONTRACT);
	}
	else
		restoreSelection();
}

inline void execute(ScintillaEditBase &editor, int id)
{
	if (editor.send(SCI_GETREADONLY))
		return;
	// Upstream groups every command in a single undo action; wsTabConvert groups internally.
	switch (id)
	{
		case IDM_EDIT_TRIMTRAILING:
		case IDM_EDIT_TRIMLINEHEAD:
		case IDM_EDIT_TRIM_BOTH:
		{
			editor.send(SCI_BEGINUNDOACTION);
			doTrim(editor, id == IDM_EDIT_TRIMTRAILING ? lineTail : id == IDM_EDIT_TRIMLINEHEAD ? lineHeader : lineBoth);
			editor.send(SCI_ENDUNDOACTION);
			break;
		}
		case IDM_EDIT_EOL2WS:
			editor.send(SCI_BEGINUNDOACTION);
			eol2ws(editor);
			editor.send(SCI_ENDUNDOACTION);
			break;
		case IDM_EDIT_TRIMALL:
			editor.send(SCI_BEGINUNDOACTION);
			trimAll(editor);
			editor.send(SCI_ENDUNDOACTION);
			break;
		case IDM_EDIT_TAB2SW:
			wsTabConvert(editor, tab2Space);
			break;
		case IDM_EDIT_SW2TAB_LEADING:
			wsTabConvert(editor, space2TabLeading);
			break;
		case IDM_EDIT_SW2TAB_ALL:
			wsTabConvert(editor, space2TabAll);
			break;
	}
}
}
