#pragma once

// Macro recording and playback, based on PowerEditor/src/NppCommands.cpp,
// NppNotification.cpp (SCN_MACRORECORD), WinControls/shortcut/shortcut.cpp
// (recordedMacroStep) and Parameters.cpp (getActions).
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QByteArray>
#include <QList>

#include "ScintillaEditBase.h"

namespace NppMacro
{

// recordedMacroStep of the original: mtUseLParameter=0, mtUseSParameter=1,
// mtMenuCommand=2, mtSavedSnR=3.
struct Step
{
	int message = 0;
	uptr_t wParam = 0;
	sptr_t lParam = 0;
	QByteArray sParam;
	int type = 0;
	bool isScintillaMacro() const { return type <= 2; }
};
using Macro = QList<Step>;

// The Scintilla messages the original accepts for playback (isMacroable).
// Menu commands are filtered by the recordable-command list instead.
inline bool isMacroable(int message, int type)
{
	switch (message)
	{
		case SCI_REPLACESEL:
		case SCI_ADDTEXT:
		case SCI_INSERTTEXT:
		case SCI_APPENDTEXT:
		case SCI_SEARCHNEXT:
		case SCI_SEARCHPREV:
			return type == 1;
		case SCI_GOTOLINE: case SCI_GOTOPOS: case SCI_SETSELECTIONMODE:
		case SCI_CUT: case SCI_COPY: case SCI_PASTE: case SCI_CLEAR: case SCI_CLEARALL:
		case SCI_SELECTALL: case SCI_SEARCHANCHOR:
		case SCI_LINEDOWN: case SCI_LINEDOWNEXTEND: case SCI_PARADOWN: case SCI_PARADOWNEXTEND:
		case SCI_LINEUP: case SCI_LINEUPEXTEND: case SCI_PARAUP: case SCI_PARAUPEXTEND:
		case SCI_CHARLEFT: case SCI_CHARLEFTEXTEND: case SCI_CHARRIGHT: case SCI_CHARRIGHTEXTEND:
		case SCI_WORDLEFT: case SCI_WORDLEFTEXTEND: case SCI_WORDRIGHT: case SCI_WORDRIGHTEXTEND:
		case SCI_WORDPARTLEFT: case SCI_WORDPARTLEFTEXTEND: case SCI_WORDPARTRIGHT: case SCI_WORDPARTRIGHTEXTEND:
		case SCI_WORDLEFTEND: case SCI_WORDLEFTENDEXTEND: case SCI_WORDRIGHTEND: case SCI_WORDRIGHTENDEXTEND:
		case SCI_HOME: case SCI_HOMEEXTEND: case SCI_LINEEND: case SCI_LINEENDEXTEND:
		case SCI_HOMEWRAP: case SCI_HOMEWRAPEXTEND: case SCI_LINEENDWRAP: case SCI_LINEENDWRAPEXTEND:
		case SCI_DOCUMENTSTART: case SCI_DOCUMENTSTARTEXTEND: case SCI_DOCUMENTEND: case SCI_DOCUMENTENDEXTEND:
		case SCI_STUTTEREDPAGEUP: case SCI_STUTTEREDPAGEUPEXTEND: case SCI_STUTTEREDPAGEDOWN: case SCI_STUTTEREDPAGEDOWNEXTEND:
		case SCI_PAGEUP: case SCI_PAGEUPEXTEND: case SCI_PAGEDOWN: case SCI_PAGEDOWNEXTEND:
		case SCI_EDITTOGGLEOVERTYPE: case SCI_CANCEL: case SCI_DELETEBACK: case SCI_TAB: case SCI_BACKTAB:
		case SCI_FORMFEED: case SCI_VCHOME: case SCI_VCHOMEEXTEND: case SCI_VCHOMEWRAP: case SCI_VCHOMEWRAPEXTEND:
		case SCI_VCHOMEDISPLAY: case SCI_VCHOMEDISPLAYEXTEND:
		case SCI_DELWORDLEFT: case SCI_DELWORDRIGHT: case SCI_DELWORDRIGHTEND:
		case SCI_DELLINELEFT: case SCI_DELLINERIGHT:
		case SCI_LINECOPY: case SCI_LINECUT: case SCI_LINEDELETE: case SCI_LINETRANSPOSE: case SCI_LINEDUPLICATE:
		case SCI_LOWERCASE: case SCI_UPPERCASE:
		case SCI_LINESCROLLDOWN: case SCI_LINESCROLLUP: case SCI_DELETEBACKNOTLINE:
		case SCI_HOMEDISPLAY: case SCI_HOMEDISPLAYEXTEND: case SCI_LINEENDDISPLAY: case SCI_LINEENDDISPLAYEXTEND:
		case SCI_LINEDOWNRECTEXTEND: case SCI_LINEUPRECTEXTEND: case SCI_CHARLEFTRECTEXTEND: case SCI_CHARRIGHTRECTEXTEND:
		case SCI_HOMERECTEXTEND: case SCI_VCHOMERECTEXTEND: case SCI_LINEENDRECTEXTEND:
		case SCI_PAGEUPRECTEXTEND: case SCI_PAGEDOWNRECTEXTEND:
		case SCI_SELECTIONDUPLICATE: case SCI_COPYALLOWLINE: case SCI_VERTICALCENTRECARET:
		case SCI_MOVESELECTEDLINESUP: case SCI_MOVESELECTEDLINESDOWN:
		case SCI_SCROLLTOSTART: case SCI_SCROLLTOEND:
		case SCI_SETVIRTUALSPACEOPTIONS: case SCI_SETCARETLINEBACKALPHA:
		case SCI_NEWLINE:
			return type == 0;
		default:
			return false;
	}
}

// The constructor of recordedMacroStep: messages whose lParam is a text pointer
// become string steps, everything else stays numeric.
inline bool isStringMessage(int message)
{
	switch (message)
	{
		case SCI_SETTEXT: case SCI_REPLACESEL: case SCI_REPLACETARGET: case SCI_REPLACETARGETRE:
		case SCI_SEARCHINTARGET: case SCI_ADDTEXT: case SCI_ADDSTYLEDTEXT: case SCI_INSERTTEXT:
		case SCI_APPENDTEXT: case SCI_SETWORDCHARS: case SCI_SETWHITESPACECHARS: case SCI_SETSTYLINGEX:
		case SCI_TEXTWIDTH: case SCI_STYLESETFONT: case SCI_SEARCHNEXT: case SCI_SEARCHPREV:
			return true;
		default:
			return false;
	}
}

// Appends one freshly recorded Scintilla notification to the macro, applying
// the CR/LF normalization of NppNotification.cpp: a one-character EOL inserted
// through SCI_REPLACESEL becomes the document-aware SCI_NEWLINE, and the LF
// half of a CRLF pair in a Windows-EOL document does not produce a second step.
// Returns false when the step is swallowed by that rule.
inline bool recordStep(Macro &macro, int message, uptr_t wParam, sptr_t lParam, bool windowsEol)
{
	Step step;
	step.message = message;
	step.wParam = wParam;
	step.lParam = lParam;
	if (lParam && isStringMessage(message))
	{
		step.sParam = reinterpret_cast<const char *>(lParam);
		step.type = 1;
	}
	if (message == SCI_REPLACESEL && step.type == 1
		&& step.sParam.size() == 1 && (step.sParam[0] == '\n' || step.sParam[0] == '\r'))
	{
		if (windowsEol && step.sParam[0] == '\n' && !macro.isEmpty()
			&& macro.last().message == SCI_NEWLINE)
			macro.removeLast(); // LF half of CRLF: the CR already became SCI_NEWLINE
		step = Step{};
		step.message = SCI_NEWLINE;
		step.type = 0;
		macro.append(step);
		return true;
	}
	macro.append(step);
	return true;
}


// The accumulated environment of a type-3 (mtSavedSnR) sequence — the
// FindOption the original builds across IDC_FRCOMMAND_INIT/BOOLEANS and the
// string/id steps before IDC_FRCOMMAND_EXEC consumes it. Field names follow
// FindReplaceDlg_rc.h; booleans use the upstream IDF bit values so the file
// numbers are interpreted exactly once, here.
struct SavedSnR
{
	bool active = false;
	QByteArray find;
	QByteArray replace;
	// IDD_FINDINFILES_DIR_COMBO/IDD_FINDINFILES_FILTERS_COMBO of the original:
	// the file-operation fields accumulate exactly like the dialog inputs.
	QByteArray directory;
	QByteArray filters;
	int searchType = 0; // 0 normal, 1 extended, 2 regex — the IDNORMAL value
	unsigned booleans = 0;
	void reset()
	{
		active = true;
		find.clear();
		replace.clear();
		directory.clear();
		filters.clear();
		searchType = 0;
		booleans = 0;
	}
};

// Boundary validation of steps decoded from a file, closing the input-checking
// part of PlayBack of the original: the type must be one of the four literal
// encodings, numeric parameters must have been parsed successfully, and for
// the length-dependent string messages (ADDTEXT/APPENDTEXT pass the byte count
// in wParam) the recorded length must fit inside the actual sParam bytes —
// anything else never reaches Scintilla.
inline bool isLengthEncoded(int message)
{
	return message == SCI_ADDTEXT || message == SCI_APPENDTEXT;
}

// Returns false when the step is malformed and must be skipped entirely.
inline bool validateStep(const Step &step)
{
	// Literal types only: a type-2 step is a menu command and type 3 a saved
	// search sequence — neither is a Scintilla message, so the macroable list
	// applies strictly to types 0 and 1, each against its own parameter kind.
	if (step.type == 0)
		return isMacroable(step.message, 0);
	if (step.type == 1)
	{
		if (!isMacroable(step.message, 1))
			return false;
		if (isLengthEncoded(step.message)
			&& step.wParam > static_cast<uptr_t>(step.sParam.size()))
			return false;
		return true;
	}
	return step.type == 2 || step.type == 3;
}

// The menu commands recorded by the second switch of Notepad_plus::command.
// Commands that merely forward to Scintilla (cut/copy/paste, line up/down) are
// excluded there because Scintilla itself reports them — same here.
inline bool isRecordableMenuCommand(int id);
}
#include "macro-menu-ids.inc"
namespace NppMacro
{
inline bool isRecordableMenuCommand(int id)
{
	for (const int command : recordableMenuCommands)
		if (command == id)
			return true;
	return false;
}

// The loading normalization of Parameters.cpp getActions() for old saved
// macros: SCI_REPLACESEL with "\r\n" or "\n" becomes SCI_NEWLINE; a lone "\r"
// is kept for inspection of the following step, and a following EOL step
// either upgrades it or removes it — never two consecutive newlines.
inline void appendLoadedStep(Macro &macro, const Step &step)
{
	const bool prevCR = !macro.isEmpty() && macro.last().message == SCI_REPLACESEL
		&& macro.last().sParam == QByteArray("\r", 1);
	const bool isCR = step.sParam == QByteArray("\r", 1);
	if (step.message == SCI_REPLACESEL && !step.sParam.isEmpty()
		&& (isCR || step.sParam == QByteArray("\r\n", 2) || step.sParam == QByteArray("\n", 1)))
	{
		if (prevCR)
		{
			if (isCR)
			{
				Step newline;
				newline.message = SCI_NEWLINE;
				newline.type = 0;
				macro.last() = newline;
			}
			else
				macro.removeLast(); // CRLF pair: the CR half is absorbed
		}
		if (isCR)
			macro.append(step); // lone CR: kept for the next-step check
		else
		{
			Step newline;
			newline.message = SCI_NEWLINE;
			newline.type = 0;
			macro.append(newline);
		}
		return;
	}
	macro.append(step);
}
}
