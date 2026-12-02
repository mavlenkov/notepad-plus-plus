#pragma once

#include <QByteArray>

#include "ScintillaEditBase.h"
#include "../PowerEditor/src/menuCmdID.h"

// Linux port of the Edit > Comment/Uncomment submenu: the upstream doBlockComment, doStreamComment
// and undoStreamComment from PowerEditor/src/Notepad_plus.cpp, dispatched in NppCommands.cpp.
// Language comment symbols come from langs.model.xml through the generated language tables.
namespace NppComments
{
inline constexpr int commandIds[] = {
	IDM_EDIT_BLOCK_COMMENT, IDM_EDIT_BLOCK_COMMENT_SET, IDM_EDIT_BLOCK_UNCOMMENT,
	IDM_EDIT_STREAM_COMMENT, IDM_EDIT_STREAM_UNCOMMENT
};

enum Mode { cm_comment, cm_uncomment, cm_toggle };

struct Symbols
{
	QByteArray line;   // commentLine, may be empty
	QByteArray start;  // commentStart, may be empty
	QByteArray end;    // commentEnd, may be empty
	bool baanc = false;
	bool fortran77 = false;
};

inline bool has(const QByteArray &symbol)
{
	return !symbol.isEmpty();
}

// _strnicmp over bytes: ASCII case-insensitive prefix comparison, needed e.g. for REM/rem in batch files.
inline bool nocasePrefix(const QByteArray &text, sptr_t pos, const QByteArray &prefix)
{
	if (pos + prefix.size() > text.size())
		return false;
	for (int i = 0; i < prefix.size(); ++i)
	{
		char a = text[pos + i], b = prefix[i];
		if (a >= 'A' && a <= 'Z')
			a += 'a' - 'A';
		if (b >= 'A' && b <= 'Z')
			b += 'a' - 'A';
		if (a != b)
			return false;
	}
	return true;
}

inline QByteArray rangeBytes(ScintillaEditBase &editor, sptr_t start, sptr_t end)
{
	QByteArray bytes(end - start + 1, Qt::Uninitialized);
	Sci_TextRangeFull range{{start, end}, bytes.data()};
	editor.send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
	bytes.chop(1);
	return bytes;
}

inline void insert(ScintillaEditBase &editor, sptr_t pos, const QByteArray &text)
{
	editor.sends(SCI_INSERTTEXT, pos, text.constData());
}

inline sptr_t search(ScintillaEditBase &editor, const QByteArray &needle, sptr_t from, sptr_t to)
{
	editor.send(SCI_SETSEARCHFLAGS, SCFIND_WORDSTART);
	editor.send(SCI_SETTARGETRANGE, from, to);
	return editor.sends(SCI_SEARCHINTARGET, needle.size(), needle.constData());
}

inline void caretOrSelection(ScintillaEditBase &editor, bool moveCaret, sptr_t selectionStart, sptr_t selectionEnd)
{
	if (moveCaret)
	{
		// moving caret to the beginning of selected block
		editor.send(SCI_GOTOPOS, selectionEnd);
		editor.send(SCI_SETCURRENTPOS, selectionStart);
	}
	else
		editor.send(SCI_SETSEL, selectionStart, selectionEnd);
}

inline bool undoStreamComment(ScintillaEditBase &editor, const Symbols &symbols, bool tryBlockComment);

inline bool doBlockComment(ScintillaEditBase &editor, const Symbols &symbols, Mode mode)
{
	if (editor.send(SCI_GETREADONLY))
		return false;

	const QByteArray commentLineSymbol = symbols.line;
	const QByteArray commentStart = symbols.start;
	const QByteArray commentEnd = symbols.end;

	bool advanced = false;
	if (!has(commentLineSymbol))
	{
		// If there is no block-comment symbol, try the stream comment:
		if (has(commentStart) && has(commentEnd))
		{
			if (mode == cm_uncomment)
				return undoStreamComment(editor, symbols, false);
			advanced = true; // comment/toggle use the stream symbols per line
		}
		else
			return false;
	}

	QByteArray comment;
	sptr_t commentLength = 0;
	QByteArray advCommentStart, advCommentEnd;
	sptr_t advStartLength = 0, advEndLength = 0;
	if (!advanced)
	{
		comment = commentLineSymbol;
		if (!symbols.baanc) // BaanC standardization - no space.
			comment += ' ';
		commentLength = comment.size();
	}
	else
	{
		advCommentStart = commentStart + ' ';
		advCommentEnd = ' ' + commentEnd;
		advStartLength = advCommentStart.size();
		advEndLength = advCommentEnd.size();
	}

	sptr_t selectionStart = editor.send(SCI_GETSELECTIONSTART);
	sptr_t selectionEnd = editor.send(SCI_GETSELECTIONEND);
	const auto caretPosition = editor.send(SCI_GETCURRENTPOS);
	const bool moveCaret = caretPosition < selectionEnd;
	const auto selStartLine = editor.send(SCI_LINEFROMPOSITION, selectionStart);
	auto selEndLine = editor.send(SCI_LINEFROMPOSITION, selectionEnd);
	const auto lines = selEndLine - selStartLine;
	// "caret return" is part of the last selected line
	if (lines > 0 && selectionEnd == editor.send(SCI_POSITIONFROMLINE, selEndLine))
		--selEndLine;
	int uncomments = 0;
	const bool avoidIndent = symbols.fortran77 || symbols.baanc;
	const bool commentEmptyLines = symbols.baanc;

	editor.send(SCI_BEGINUNDOACTION);

	for (auto i = selStartLine; i <= selEndLine; ++i)
	{
		const auto lineStart = editor.send(SCI_POSITIONFROMLINE, i);
		auto lineIndent = editor.send(SCI_GETLINEINDENTPOSITION, i);
		const auto lineEnd = editor.send(SCI_GETLINEENDPOSITION, i);

		// empty lines are not commented, unless required by the language.
		if (lineIndent == lineEnd && !commentEmptyLines)
			continue;
		if (avoidIndent)
			lineIndent = lineStart;

		const QByteArray lineText = rangeBytes(editor, lineIndent, lineEnd);

		if (mode != cm_comment) // uncomment/toggle
		{
			if (!advanced)
			{
				const auto compareLength = symbols.baanc ? commentLength : commentLength - 1;
				if (nocasePrefix(lineText, 0, comment.left(compareLength)))
				{
					// Upstream deletes the trailing space together with the symbol, except in BaanC
					// where no space is ever appended or removed.
					sptr_t len;
					if (!symbols.baanc && lineText.size() > compareLength && lineText[compareLength] == ' ')
						len = compareLength + 1;
					else
						len = symbols.baanc ? commentLength : commentLength - 1;
					len = std::min<sptr_t>(len, lineText.size());

					editor.send(SCI_DELETERANGE, lineIndent, len);

					// SELECTION RANGE ADJUSTMENT
					if (i == selStartLine) // first selected line
					{
						if (selectionStart > lineIndent + len)
							selectionStart -= len;
						else if (selectionStart > lineIndent)
							selectionStart = lineIndent;
					}
					if (i == selEndLine) // last selected line
					{
						if (selectionEnd > lineIndent + len)
							selectionEnd -= len;
						else if (selectionEnd > lineIndent)
						{
							selectionEnd = lineIndent;
							if (lineIndent == lineStart && i != selStartLine)
								++selectionEnd; // avoid caret return in this case
						}
					}
					else // every iteration except the last selected line
						selectionEnd -= len;

					++uncomments;
					continue;
				}
			}
			else // advanced
			{
				const QByteArray startSymbol = advCommentStart.left(advStartLength - 1);
				const QByteArray endSymbol = advCommentEnd.mid(1);
				if (nocasePrefix(lineText, 0, startSymbol)
					&& lineText.size() >= startSymbol.size() + endSymbol.size()
					&& nocasePrefix(lineText, lineText.size() - endSymbol.size(), endSymbol))
				{
					// The interior is the content strictly between the delimiters. Each side eats at most
					// one interior space and a single shared space is eaten once, so the two deletion
					// ranges never overlap nor reach outside the delimiters.
					const auto startSymbolLength = advStartLength - 1;
					const auto endSymbolLength = advEndLength - 1;
					const auto interiorLength = lineText.size() - startSymbolLength - endSymbolLength;
					sptr_t startLen = startSymbolLength;
					sptr_t startEat = 0;
					if (interiorLength > 0 && lineText[startSymbolLength] == ' ')
					{
						startEat = 1;
						startLen += 1;
					}
					sptr_t endLen = endSymbolLength;
					if (interiorLength - startEat > 0 && lineText[lineText.size() - endSymbolLength - 1] == ' ')
						endLen += 1;

					editor.send(SCI_DELETERANGE, lineIndent, startLen);
					editor.send(SCI_DELETERANGE, lineEnd - startLen - endLen, endLen);

					// SELECTION RANGE ADJUSTMENT
					if (i == selStartLine) // first selected line
					{
						if (selectionStart > lineEnd - endLen)
							selectionStart = lineEnd - startLen - endLen;
						else if (selectionStart > lineIndent + startLen)
							selectionStart -= startLen;
						else if (selectionStart > lineIndent)
							selectionStart = lineIndent;
					}
					if (i == selEndLine) // last selected line
					{
						if (selectionEnd > lineEnd)
							selectionEnd -= (startLen + endLen);
						else if (selectionEnd > lineEnd - endLen)
							selectionEnd = lineEnd - startLen - endLen;
						else if (selectionEnd > lineIndent + startLen)
							selectionEnd -= startLen;
						else if (selectionEnd > lineIndent)
						{
							selectionEnd = lineIndent;
							if (lineIndent == lineStart && i != selStartLine)
								++selectionEnd; // avoid caret return in this case
						}
					}
					else // every iteration except the last selected line
						selectionEnd -= (startLen + endLen);

					++uncomments;
					continue;
				}
			}
		} // uncomment/toggle

		if (mode != cm_uncomment) // comment/toggle
		{
			if (!advanced)
			{
				insert(editor, lineIndent, comment);

				// SELECTION RANGE ADJUSTMENT
				if (i == selStartLine) // first selected line
				{
					if (selectionStart >= lineIndent)
						selectionStart += commentLength;
				}
				if (i == selEndLine) // last selected line
				{
					if (selectionEnd >= lineIndent)
						selectionEnd += commentLength;
				}
				else // every iteration except the last selected line
					selectionEnd += commentLength;
			}
			else // advanced
			{
				insert(editor, lineIndent, advCommentStart);
				insert(editor, lineEnd + advStartLength, advCommentEnd);

				// SELECTION RANGE ADJUSTMENT
				if (i == selStartLine) // first selected line
				{
					if (selectionStart >= lineIndent)
						selectionStart += advStartLength;
				}
				if (i == selEndLine) // last selected line
				{
					if (selectionEnd > lineEnd)
						selectionEnd += (advStartLength + advEndLength);
					else if (selectionEnd >= lineIndent)
						selectionEnd += advStartLength;
				}
				else // every iteration except the last selected line
					selectionEnd += (advStartLength + advEndLength);
			}
		} // comment/toggle
	}

	caretOrSelection(editor, moveCaret, selectionStart, selectionEnd);
	editor.send(SCI_ENDUNDOACTION);

	// undoStreamComment: If there were no block-comments to un-comment try uncommenting of stream-comment.
	if (mode == cm_uncomment && uncomments == 0)
		return undoStreamComment(editor, symbols, false);
	return true;
}

inline bool doStreamComment(ScintillaEditBase &editor, const Symbols &symbols)
{
	if (editor.send(SCI_GETREADONLY))
		return false;

	const QByteArray commentStart = symbols.start;
	const QByteArray commentEnd = symbols.end;

	// If there is no stream-comment symbol, try the block comment:
	if (!has(commentStart) || !has(commentEnd))
	{
		if (has(symbols.line))
			return doBlockComment(editor, symbols, cm_comment);
		return false;
	}

	const QByteArray startComment = commentStart + ' ';
	const QByteArray endComment = ' ' + commentEnd;
	const auto startLength = startComment.size();
	sptr_t selectionStart = editor.send(SCI_GETSELECTIONSTART);
	sptr_t selectionEnd = editor.send(SCI_GETSELECTIONEND);
	const auto caretPosition = editor.send(SCI_GETCURRENTPOS);
	const bool moveCaret = caretPosition < selectionEnd;

	// if there is no selection?
	if (selectionEnd <= selectionStart)
	{
		const auto line = editor.send(SCI_LINEFROMPOSITION, selectionStart);
		selectionStart = editor.send(SCI_GETLINEINDENTPOSITION, line);
		selectionEnd = editor.send(SCI_GETLINEENDPOSITION, line);
	}

	editor.send(SCI_BEGINUNDOACTION);
	insert(editor, selectionStart, startComment);
	selectionEnd += startLength;
	selectionStart += startLength;
	insert(editor, selectionEnd, endComment);
	caretOrSelection(editor, moveCaret, selectionStart, selectionEnd);
	editor.send(SCI_ENDUNDOACTION);
	return true;
}

inline bool undoStreamComment(ScintillaEditBase &editor, const Symbols &symbols, bool tryBlockComment)
{
	if (editor.send(SCI_GETREADONLY))
		return false;

	const QByteArray startComment = symbols.start;
	const QByteArray endComment = symbols.end;

	// If there is no stream-comment symbol and we came not from doBlockComment, try the block comment:
	if (!has(startComment) || !has(endComment))
	{
		if (has(symbols.line) && tryBlockComment)
			return doBlockComment(editor, symbols, cm_uncomment);
		return false;
	}

	const auto startLength = startComment.size();
	const auto endLength = endComment.size();
	bool result = false;

	editor.send(SCI_BEGINUNDOACTION);

	// do as long as stream-comments are within selection
	while (true)
	{
		const sptr_t selectionStart = editor.send(SCI_GETSELECTIONSTART);
		const sptr_t selectionEnd = editor.send(SCI_GETSELECTIONEND);
		const auto caretPosition = editor.send(SCI_GETCURRENTPOS);
		const auto docLength = editor.send(SCI_GETLENGTH);
		const bool moveCaret = caretPosition < selectionEnd;

		// Find all start- and end-comments before and after the selection boundary positions.
		auto around = [&](sptr_t pos, sptr_t &startBefore, sptr_t &endBefore, sptr_t &startAfter, sptr_t &endAfter) {
			startBefore = search(editor, startComment, pos, 0);
			endBefore = search(editor, endComment, pos, 0);
			startAfter = search(editor, startComment, pos, docLength);
			endAfter = search(editor, endComment, pos, docLength);
		};
		sptr_t startBeforeS, endBeforeS, startAfterS, endAfterS;
		around(selectionStart, startBeforeS, endBeforeS, startAfterS, endAfterS);

		sptr_t posStartComment, posEndComment;
		// First, check if there is a stream-comment around the selectionStart position:
		if ((startBeforeS != -1 && endAfterS != -1)
			&& (endBeforeS == -1 || startBeforeS >= endBeforeS)
			&& (startAfterS == -1 || endAfterS <= startAfterS))
		{
			posStartComment = startBeforeS;
			posEndComment = endAfterS;
		}
		else
		{
			// Second, check if there is a stream-comment around the selectionEnd position:
			sptr_t startBeforeE, endBeforeE, startAfterE, endAfterE;
			around(selectionEnd, startBeforeE, endBeforeE, startAfterE, endAfterE);

			if ((startBeforeE != -1 && endAfterE != -1)
				&& (endBeforeE == -1 || startBeforeE >= endBeforeE)
				&& (startAfterE == -1 || endAfterE <= startAfterE))
			{
				posStartComment = startBeforeE;
				posEndComment = endAfterE;
			}
			// Third, check if there is a stream-comment within the selected area:
			else if ((startAfterS != -1 && startAfterS < selectionEnd)
				&& (endBeforeE != -1 && endBeforeE > selectionStart))
			{
				// If there are more than one stream-comment within the selection, take the first one after selectionStart!
				// endAfterS is only the first end delimiter after selectionStart and may sit before
				// this start (crossed or lone markers); the closing delimiter must follow the opening
				// one, so look it up again strictly after it.
				posStartComment = startAfterS;
				posEndComment = search(editor, endComment, posStartComment + startLength, docLength);
			}
			// Finally, if there is no stream-comment, return
			else
			{
				editor.send(SCI_ENDUNDOACTION);
				return result;
			}
		}

		// Only a real pair in forward order, non-overlapping, within the document, whose bytes
		// still are the two chosen markers, may be removed; anything else is left untouched.
		// The comparison ignores ASCII case exactly like the SCFIND_WORDSTART search above
		// (no SCFIND_MATCHCASE), e.g. AutoIt #CS/#CE matches any mixed-case spelling.
		if (posEndComment < posStartComment + startLength
			|| posEndComment + endLength > docLength
			|| !nocasePrefix(rangeBytes(editor, posStartComment, posStartComment + startLength), 0, startComment)
			|| !nocasePrefix(rangeBytes(editor, posEndComment, posEndComment + endLength), 0, endComment))
		{
			editor.send(SCI_ENDUNDOACTION);
			return result;
		}

		// Ok, there are valid start-comment and valid end-comment around the caret-position.
		result = true;
		sptr_t startCommentLength = startLength;
		sptr_t endCommentLength = endLength;

		// Decide both removals on the original coordinates: each side eats at most one interior
		// space and a single shared interior space is eaten once, so the ranges never overlap
		// nor reach outside the delimiters.
		const auto interiorStart = posStartComment + startCommentLength;
		const auto interiorLength = posEndComment - interiorStart;
		sptr_t startEat = 0;
		if (interiorLength > 0 && rangeBytes(editor, interiorStart, interiorStart + 1) == " ")
			startEat = 1;
		sptr_t endEat = 0;
		if (interiorLength - startEat > 0 && posEndComment > 0 && rangeBytes(editor, posEndComment - 1, posEndComment) == " ")
			endEat = 1;
		startCommentLength += startEat;
		endCommentLength += endEat;
		posEndComment -= endEat;

		// First delete end-comment, so that posStartCommentBefore does not change!
		editor.send(SCI_DELETERANGE, posEndComment, endCommentLength);
		editor.send(SCI_DELETERANGE, posStartComment, startCommentLength);

		// Determine selection movement
		sptr_t selectionStartMove;
		if (selectionStart > posStartComment)
		{
			if (selectionStart >= posStartComment + startCommentLength)
				selectionStartMove = -startCommentLength;
			else
				selectionStartMove = -(selectionStart - posStartComment);
		}
		else
			selectionStartMove = 0;

		sptr_t selectionEndMove;
		if (selectionEnd >= posEndComment + endCommentLength)
			selectionEndMove = -(startCommentLength + endCommentLength);
		else if (selectionEnd <= posEndComment)
			selectionEndMove = -startCommentLength;
		else
			selectionEndMove = -(startCommentLength + (selectionEnd - posEndComment));

		// Reset selection of text without deleted stream-comment-string
		caretOrSelection(editor, moveCaret, selectionStart + selectionStartMove, selectionEnd + selectionEndMove);
	}
}

inline Symbols symbols(const char *line, const char *start, const char *end, const char *name)
{
	Symbols result;
	if (line)
		result.line = QByteArray(line);
	if (start)
		result.start = QByteArray(start);
	if (end)
		result.end = QByteArray(end);
	if (name)
	{
		result.baanc = !std::strcmp(name, "baanc");
		result.fortran77 = !std::strcmp(name, "fortran77");
	}
	return result;
}

inline bool execute(ScintillaEditBase &editor, int id, const Symbols &symbols)
{
	if (editor.send(SCI_GETREADONLY))
		return false;
	switch (id)
	{
		case IDM_EDIT_BLOCK_COMMENT: return doBlockComment(editor, symbols, cm_toggle);
		case IDM_EDIT_BLOCK_COMMENT_SET: return doBlockComment(editor, symbols, cm_comment);
		case IDM_EDIT_BLOCK_UNCOMMENT: return doBlockComment(editor, symbols, cm_uncomment);
		case IDM_EDIT_STREAM_COMMENT: return doStreamComment(editor, symbols);
		case IDM_EDIT_STREAM_UNCOMMENT: return undoStreamComment(editor, symbols, true);
	}
	return false;
}
}
