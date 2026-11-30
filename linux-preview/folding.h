#pragma once

#include <QEvent>
#include <QList>

#include "ScintillaEditBase.h"
#include "SciLexer.h"
#include "../PowerEditor/src/menuCmdID.h"

namespace NppFolding
{
inline constexpr int margin = 3;
inline constexpr int commandIds[]{
	IDM_VIEW_FOLDALL, IDM_VIEW_UNFOLDALL, IDM_VIEW_FOLD_CURRENT, IDM_VIEW_UNFOLD_CURRENT,
	IDM_VIEW_FOLD_1, IDM_VIEW_FOLD_2, IDM_VIEW_FOLD_3, IDM_VIEW_FOLD_4,
	IDM_VIEW_FOLD_5, IDM_VIEW_FOLD_6, IDM_VIEW_FOLD_7, IDM_VIEW_FOLD_8,
	IDM_VIEW_UNFOLD_1, IDM_VIEW_UNFOLD_2, IDM_VIEW_UNFOLD_3, IDM_VIEW_UNFOLD_4,
	IDM_VIEW_UNFOLD_5, IDM_VIEW_UNFOLD_6, IDM_VIEW_UNFOLD_7, IDM_VIEW_UNFOLD_8
};

inline int marginWidth(ScintillaEditBase &editor)
{
	const auto scale = editor.send(SCI_GETSCALETECHNIQUE) == SCALE_TECHNIQUE_PIXEL_ALIGNED ? editor.devicePixelRatioF() : 1.0;
	return qRound(14 * scale);
}

inline void style(ScintillaEditBase &editor)
{
	// The Fold, Fold active and Fold margin colours from stylers.model.xml and DarkModeDefault.xml.
	const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
	const int foreground = dark ? 0x101010 : 0xf3f3f3;
	const int background = dark ? 0x707070 : 0x808080;
	const int active = dark ? 0x7f9f7f : 0x0000ff;
	editor.send(SCI_SETFOLDMARGINCOLOUR, true, dark ? 0x101010 : 0xe9e9e9);
	editor.send(SCI_SETFOLDMARGINHICOLOUR, true, dark ? 0x181818 : 0xffffff);
	constexpr int markers[][2]{
		{SC_MARKNUM_FOLDEROPEN, SC_MARK_BOXMINUS}, {SC_MARKNUM_FOLDER, SC_MARK_BOXPLUS},
		{SC_MARKNUM_FOLDERSUB, SC_MARK_VLINE}, {SC_MARKNUM_FOLDERTAIL, SC_MARK_LCORNER},
		{SC_MARKNUM_FOLDEREND, SC_MARK_BOXPLUSCONNECTED}, {SC_MARKNUM_FOLDEROPENMID, SC_MARK_BOXMINUSCONNECTED},
		{SC_MARKNUM_FOLDERMIDTAIL, SC_MARK_TCORNER}
	};
	for (const auto &entry : markers)
	{
		editor.send(SCI_MARKERDEFINE, entry[0], entry[1]);
		editor.send(SCI_MARKERSETFORE, entry[0], foreground);
		editor.send(SCI_MARKERSETBACK, entry[0], background);
		editor.send(SCI_MARKERSETBACKSELECTED, entry[0], active);
	}
	editor.send(SCI_MARKERENABLEHIGHLIGHT, true);
}

class MarginEvents final : public QObject
{
public:
	explicit MarginEvents(ScintillaEditBase &editor) : QObject(&editor) { editor.installEventFilter(this); }

protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		auto &editor = *static_cast<ScintillaEditBase *>(object);
		if (event->type() == QEvent::PaletteChange)
			style(editor);
		if (event->type() == QEvent::ScreenChangeInternal && editor.send(SCI_GETMARGINWIDTHN, margin))
			editor.send(SCI_SETMARGINWIDTHN, margin, marginWidth(editor));
		return QObject::eventFilter(object, event);
	}
};

inline void install(ScintillaEditBase &editor)
{
	editor.send(SCI_SETMARGINTYPEN, margin, SC_MARGIN_SYMBOL);
	editor.send(SCI_SETMARGINMASKN, margin, SC_MASK_FOLDERS);
	editor.send(SCI_SETMARGINSENSITIVEN, margin, true);
	editor.send(SCI_SETFOLDFLAGS, SC_FOLDFLAG_LINEAFTER_CONTRACTED);
	editor.send(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CHANGE);
	style(editor);
	new MarginEvents(editor);
	QObject::connect(&editor, &ScintillaEditBase::marginClicked, &editor,
		[&editor](Scintilla::Position position, Scintilla::KeyMod keys, int clicked) {
			if (clicked != margin)
				return;
			const auto line = editor.send(SCI_LINEFROMPOSITION, position);
			if (!(editor.send(SCI_GETFOLDLEVEL, line) & SC_FOLDLEVELHEADERFLAG))
				return;
			const auto modifiers = static_cast<int>(keys);
			if (modifiers & SCMOD_SHIFT)
				editor.send(SCI_FOLDCHILDREN, line, SC_FOLDACTION_EXPAND);
			else if (modifiers & SCMOD_CTRL)
				editor.send(SCI_FOLDCHILDREN, line, SC_FOLDACTION_TOGGLE);
			else
				editor.send(SCI_TOGGLEFOLD, line);
		});
}

inline void languageChanged(ScintillaEditBase &editor, int language)
{
	switch (language)
	{
		case IDM_LANG_ASCII: case IDM_LANG_BATCH: case IDM_LANG_TEXT: case IDM_LANG_MAKEFILE:
		case IDM_LANG_HASKELL: case IDM_LANG_SMALLTALK: case IDM_LANG_KIX: case IDM_LANG_ADA:
			editor.send(SCI_SETMARGINWIDTHN, margin, 0);
			break;
		default:
			editor.send(SCI_SETMARGINWIDTHN, margin, marginWidth(editor));
	}
	// A new lexer can have entirely different headers. Reveal the previous lexer's contracted lines.
	if (!editor.send(SCI_GETALLLINESVISIBLE))
		editor.send(SCI_FOLDALL, SC_FOLDACTION_EXPAND);
}

inline bool indentationBased(sptr_t lexer)
{
	return lexer == SCLEX_PYTHON || lexer == SCLEX_COFFEESCRIPT || lexer == SCLEX_HASKELL
		|| lexer == SCLEX_NIMROD || lexer == SCLEX_VB || lexer == SCLEX_YAML;
}

inline void setHeader(ScintillaEditBase &editor, sptr_t header, bool expand)
{
	if (header >= 0 && static_cast<bool>(editor.send(SCI_GETFOLDEXPANDED, header)) != expand)
		editor.send(SCI_TOGGLEFOLD, header);
}

inline void setLevel(ScintillaEditBase &editor, int depth, bool expand)
{
	const auto count = editor.send(SCI_GETLINECOUNT);
	const bool suspend = count > 99 && editor.updatesEnabled();
	if (suspend)
		editor.setUpdatesEnabled(false);
	const bool indentation = indentationBased(editor.send(SCI_GETLEXER));
	QList<sptr_t> parents;
	for (sptr_t line = 0; line < count; ++line)
	{
		const auto flags = editor.send(SCI_GETFOLDLEVEL, line);
		if (!(flags & SC_FOLDLEVELHEADERFLAG))
			continue;
		const auto level = flags & SC_FOLDLEVELNUMBERMASK;
		if (indentation)
		{
			// Python and similar lexers report indentation columns, which may jump by any amount.
			while (!parents.isEmpty() && parents.last() >= level)
				parents.removeLast();
			parents.append(level);
			if (parents.size() == depth)
			{
				setHeader(editor, line, expand);
				line = editor.send(SCI_GETLASTCHILD, line, -1);
			}
		}
		else if (level - SC_FOLDLEVELBASE + 1 == depth)
			setHeader(editor, line, expand);
	}
	if (suspend)
	{
		editor.setUpdatesEnabled(true);
		editor.send(SCI_SCROLLCARET);
	}
}

inline void execute(ScintillaEditBase &editor, int id)
{
	if (editor.send(SCI_GETENDSTYLED) < editor.send(SCI_GETLENGTH))
		editor.send(SCI_COLOURISE, 0, -1);
	switch (id)
	{
		case IDM_VIEW_FOLDALL:
			editor.send(SCI_FOLDALL, SC_FOLDACTION_CONTRACT | SC_FOLDACTION_CONTRACT_EVERY_LEVEL);
			return;
		case IDM_VIEW_UNFOLDALL:
			editor.send(SCI_FOLDALL, SC_FOLDACTION_EXPAND);
			editor.send(SCI_SCROLLCARET);
			return;
		case IDM_VIEW_FOLD_CURRENT:
		case IDM_VIEW_UNFOLD_CURRENT:
		{
			const auto line = editor.send(SCI_LINEFROMPOSITION, editor.send(SCI_GETCURRENTPOS));
			const auto header = editor.send(SCI_GETFOLDLEVEL, line) & SC_FOLDLEVELHEADERFLAG
				? line : editor.send(SCI_GETFOLDPARENT, line);
			setHeader(editor, header, id == IDM_VIEW_UNFOLD_CURRENT);
			return;
		}
	}
	if (id >= IDM_VIEW_FOLD_1 && id <= IDM_VIEW_FOLD_8)
		setLevel(editor, id - IDM_VIEW_FOLD, false);
	else if (id >= IDM_VIEW_UNFOLD_1 && id <= IDM_VIEW_UNFOLD_8)
		setLevel(editor, id - IDM_VIEW_UNFOLD, true);
}
}
