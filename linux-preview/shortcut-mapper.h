#pragma once

#include <algorithm>
#include <functional>
#include <optional>

#include <QCheckBox>
#include <QSignalBlocker>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "../PowerEditor/src/menuCmdID.h"
#include "Scintilla.h"
#include "ui-language.h"

namespace NppShortcutMapper
{
// Windows virtual-key values used by shortcuts.xml. Keeping the numeric values
// here makes the Linux port independent of Win32 headers while preserving the
// upstream file format byte for byte.
inline constexpr int VK_BACK_ = 0x08;
inline constexpr int VK_TAB_ = 0x09;
inline constexpr int VK_RETURN_ = 0x0d;
inline constexpr int VK_ESCAPE_ = 0x1b;
inline constexpr int VK_SPACE_ = 0x20;
inline constexpr int VK_PRIOR_ = 0x21;
inline constexpr int VK_NEXT_ = 0x22;
inline constexpr int VK_END_ = 0x23;
inline constexpr int VK_HOME_ = 0x24;
inline constexpr int VK_LEFT_ = 0x25;
inline constexpr int VK_UP_ = 0x26;
inline constexpr int VK_RIGHT_ = 0x27;
inline constexpr int VK_DOWN_ = 0x28;
inline constexpr int VK_INSERT_ = 0x2d;
inline constexpr int VK_DELETE_ = 0x2e;
inline constexpr int VK_MULTIPLY_ = 0x6a;
inline constexpr int VK_ADD_ = 0x6b;
inline constexpr int VK_SUBTRACT_ = 0x6d;
inline constexpr int VK_DECIMAL_ = 0x6e;
inline constexpr int VK_DIVIDE_ = 0x6f;
inline constexpr int VK_OEM_1_ = 0xba;
inline constexpr int VK_OEM_PLUS_ = 0xbb;
inline constexpr int VK_OEM_COMMA_ = 0xbc;
inline constexpr int VK_OEM_MINUS_ = 0xbd;
inline constexpr int VK_OEM_PERIOD_ = 0xbe;
inline constexpr int VK_OEM_2_ = 0xbf;
inline constexpr int VK_OEM_3_ = 0xc0;
inline constexpr int VK_OEM_4_ = 0xdb;
inline constexpr int VK_OEM_5_ = 0xdc;
inline constexpr int VK_OEM_6_ = 0xdd;
inline constexpr int VK_OEM_7_ = 0xde;
inline constexpr int VK_OEM_102_ = 0xe2;

struct KeyOption
{
	int vk;
	const char *label;
	int qtKey;
	bool keypad = false;
};

inline constexpr KeyOption keyOptions[] = {
	{0, "None", 0},
	{VK_BACK_, "Backspace", Qt::Key_Backspace},
	{VK_TAB_, "Tab", Qt::Key_Tab},
	{VK_RETURN_, "Enter", Qt::Key_Return},
	{VK_ESCAPE_, "Esc", Qt::Key_Escape},
	{VK_SPACE_, "Spacebar", Qt::Key_Space},
	{VK_PRIOR_, "Page up", Qt::Key_PageUp},
	{VK_NEXT_, "Page down", Qt::Key_PageDown},
	{VK_END_, "End", Qt::Key_End},
	{VK_HOME_, "Home", Qt::Key_Home},
	{VK_LEFT_, "Left", Qt::Key_Left},
	{VK_UP_, "Up", Qt::Key_Up},
	{VK_RIGHT_, "Right", Qt::Key_Right},
	{VK_DOWN_, "Down", Qt::Key_Down},
	{VK_INSERT_, "INS", Qt::Key_Insert},
	{VK_DELETE_, "DEL", Qt::Key_Delete},
	{0x30, "0", Qt::Key_0}, {0x31, "1", Qt::Key_1}, {0x32, "2", Qt::Key_2},
	{0x33, "3", Qt::Key_3}, {0x34, "4", Qt::Key_4}, {0x35, "5", Qt::Key_5},
	{0x36, "6", Qt::Key_6}, {0x37, "7", Qt::Key_7}, {0x38, "8", Qt::Key_8},
	{0x39, "9", Qt::Key_9},
	{0x41, "A", Qt::Key_A}, {0x42, "B", Qt::Key_B}, {0x43, "C", Qt::Key_C},
	{0x44, "D", Qt::Key_D}, {0x45, "E", Qt::Key_E}, {0x46, "F", Qt::Key_F},
	{0x47, "G", Qt::Key_G}, {0x48, "H", Qt::Key_H}, {0x49, "I", Qt::Key_I},
	{0x4a, "J", Qt::Key_J}, {0x4b, "K", Qt::Key_K}, {0x4c, "L", Qt::Key_L},
	{0x4d, "M", Qt::Key_M}, {0x4e, "N", Qt::Key_N}, {0x4f, "O", Qt::Key_O},
	{0x50, "P", Qt::Key_P}, {0x51, "Q", Qt::Key_Q}, {0x52, "R", Qt::Key_R},
	{0x53, "S", Qt::Key_S}, {0x54, "T", Qt::Key_T}, {0x55, "U", Qt::Key_U},
	{0x56, "V", Qt::Key_V}, {0x57, "W", Qt::Key_W}, {0x58, "X", Qt::Key_X},
	{0x59, "Y", Qt::Key_Y}, {0x5a, "Z", Qt::Key_Z},
	{0x60, "Numpad 0", Qt::Key_0, true}, {0x61, "Numpad 1", Qt::Key_1, true},
	{0x62, "Numpad 2", Qt::Key_2, true}, {0x63, "Numpad 3", Qt::Key_3, true},
	{0x64, "Numpad 4", Qt::Key_4, true}, {0x65, "Numpad 5", Qt::Key_5, true},
	{0x66, "Numpad 6", Qt::Key_6, true}, {0x67, "Numpad 7", Qt::Key_7, true},
	{0x68, "Numpad 8", Qt::Key_8, true}, {0x69, "Numpad 9", Qt::Key_9, true},
	{VK_MULTIPLY_, "Num *", Qt::Key_Asterisk, true},
	{VK_ADD_, "Num +", Qt::Key_Plus, true},
	{VK_SUBTRACT_, "Num -", Qt::Key_Minus, true},
	{VK_DECIMAL_, "Num .", Qt::Key_Period, true},
	{VK_DIVIDE_, "Num /", Qt::Key_Slash, true},
	{0x70, "F1", Qt::Key_F1}, {0x71, "F2", Qt::Key_F2}, {0x72, "F3", Qt::Key_F3},
	{0x73, "F4", Qt::Key_F4}, {0x74, "F5", Qt::Key_F5}, {0x75, "F6", Qt::Key_F6},
	{0x76, "F7", Qt::Key_F7}, {0x77, "F8", Qt::Key_F8}, {0x78, "F9", Qt::Key_F9},
	{0x79, "F10", Qt::Key_F10}, {0x7a, "F11", Qt::Key_F11}, {0x7b, "F12", Qt::Key_F12},
	{0x7c, "F13", Qt::Key_F13}, {0x7d, "F14", Qt::Key_F14}, {0x7e, "F15", Qt::Key_F15},
	{0x7f, "F16", Qt::Key_F16}, {0x80, "F17", Qt::Key_F17}, {0x81, "F18", Qt::Key_F18},
	{0x82, "F19", Qt::Key_F19}, {0x83, "F20", Qt::Key_F20}, {0x84, "F21", Qt::Key_F21},
	{0x85, "F22", Qt::Key_F22}, {0x86, "F23", Qt::Key_F23}, {0x87, "F24", Qt::Key_F24},
	{VK_OEM_3_, "~", Qt::Key_QuoteLeft},
	{VK_OEM_MINUS_, "-", Qt::Key_Minus},
	{VK_OEM_PLUS_, "=", Qt::Key_Equal},
	{VK_OEM_4_, "[", Qt::Key_BracketLeft},
	{VK_OEM_6_, "]", Qt::Key_BracketRight},
	{VK_OEM_1_, ";", Qt::Key_Semicolon},
	{VK_OEM_7_, "'", Qt::Key_Apostrophe},
	{VK_OEM_5_, "\\", Qt::Key_Backslash},
	{VK_OEM_COMMA_, ",", Qt::Key_Comma},
	{VK_OEM_PERIOD_, ".", Qt::Key_Period},
	{VK_OEM_2_, "/", Qt::Key_Slash},
	{VK_OEM_102_, "<>", Qt::Key_Less},
};

inline int qtKeyForVk(int vk, bool *keypad = nullptr)
{
	for (const auto &option : keyOptions)
		if (option.vk == vk)
		{
			if (keypad)
				*keypad = option.keypad;
			return option.qtKey;
		}
	if (keypad)
		*keypad = false;
	return 0;
}

inline int vkForQtKey(int qtKey, bool keypad = false)
{
	for (const auto &option : keyOptions)
		if (option.qtKey == qtKey && option.keypad == keypad)
			return option.vk;
	// Qt cannot represent the keypad bit of every key in all shortcut paths;
	// prefer the normal-key mapping rather than dropping the key altogether.
	for (const auto &option : keyOptions)
		if (option.qtKey == qtKey && !option.keypad)
			return option.vk;
	return 0;
}

inline QString keyName(int vk)
{
	for (const auto &option : keyOptions)
		if (option.vk == vk)
			return QString::fromLatin1(option.label);
	return QStringLiteral("Unlisted");
}

struct KeyStroke
{
	bool ctrl = false;
	bool alt = false;
	bool shift = false;
	int key = 0; // Windows VK code as persisted in shortcuts.xml; zero means none.

	bool operator==(const KeyStroke &other) const
	{
		return ctrl == other.ctrl && alt == other.alt && shift == other.shift && key == other.key;
	}
	bool operator!=(const KeyStroke &other) const { return !(*this == other); }

	QKeySequence sequence() const
	{
		bool keypad = false;
		int qt = qtKeyForVk(key, &keypad);
		if (!qt)
			return {};
		if (ctrl)
			qt |= int(Qt::ControlModifier);
		if (alt)
			qt |= int(Qt::AltModifier);
		if (shift)
			qt |= int(Qt::ShiftModifier);
		if (keypad)
			qt |= int(Qt::KeypadModifier);
		return QKeySequence(qt);
	}

	QString text() const
	{
		if (!key)
			return QStringLiteral("None");
		QString result;
		if (ctrl)
			result += QStringLiteral("Ctrl+");
		if (alt)
			result += QStringLiteral("Alt+");
		if (shift)
			result += QStringLiteral("Shift+");
		result += keyName(key);
		return result;
	}
};

inline KeyStroke strokeFromSequence(const QKeySequence &sequence)
{
	KeyStroke result;
	if (sequence.isEmpty())
		return result;
	const int combined = sequence[0].toCombined();
	result.ctrl = (combined & int(Qt::ControlModifier)) != 0;
	result.alt = (combined & int(Qt::AltModifier)) != 0;
	result.shift = (combined & int(Qt::ShiftModifier)) != 0;
	const bool keypad = (combined & int(Qt::KeypadModifier)) != 0;
	const int qtKey = combined & ~int(Qt::KeyboardModifierMask);
	result.key = vkForQtKey(qtKey, keypad);
	return result;
}

inline QString keysText(const QVector<KeyStroke> &keys)
{
	QStringList parts;
	for (const KeyStroke &key : keys)
		if (key.key)
			parts.append(key.text());
	return parts.join(QStringLiteral(" / "));
}

struct ScintillaCommandData
{
	int scintillaId = 0;
	int menuCmdId = 0;
	QString name;
	QVector<KeyStroke> defaultKeys;
};

struct ScintillaDefaultRow
{
	const char *name;
	int scintillaId;
	bool ctrl;
	bool alt;
	bool shift;
	int key;
	int menuCmdId;
};

// ScintillaKeyDefinition scintKeyDefs[] of the upstream parameters. Rows with
// an empty name are additional bindings of the preceding Scintilla command.
inline constexpr ScintillaDefaultRow scintillaDefaultRows[] = {
	{"SCI_SELECTALL", SCI_SELECTALL, true, false, false, 'A', IDM_EDIT_SELECTALL},
	{"SCI_CLEAR", SCI_CLEAR, false, false, false, VK_DELETE_, IDM_EDIT_DELETE},
	{"SCI_CLEARALL", SCI_CLEARALL, false, false, false, 0, 0},
	{"SCI_UNDO", SCI_UNDO, true, false, false, 'Z', IDM_EDIT_UNDO},
	{"", SCI_UNDO, false, true, false, VK_BACK_, 0},
	{"SCI_REDO", SCI_REDO, true, false, false, 'Y', IDM_EDIT_REDO},
	{"", SCI_REDO, true, false, true, 'Z', 0},
	{"SCI_NEWLINE", SCI_NEWLINE, false, false, false, VK_RETURN_, 0},
	{"", SCI_NEWLINE, false, false, true, VK_RETURN_, 0},
	{"SCI_TAB", SCI_TAB, false, false, false, VK_TAB_, 0},
	{"SCI_BACKTAB", SCI_BACKTAB, false, false, true, VK_TAB_, 0},
	{"SCI_FORMFEED", SCI_FORMFEED, false, false, false, 0, 0},
	{"SCI_ZOOMIN", SCI_ZOOMIN, true, false, false, VK_ADD_, IDM_VIEW_ZOOMIN},
	{"SCI_ZOOMOUT", SCI_ZOOMOUT, true, false, false, VK_SUBTRACT_, IDM_VIEW_ZOOMOUT},
	{"SCI_SETZOOM", SCI_SETZOOM, true, false, false, VK_DIVIDE_, IDM_VIEW_ZOOMRESTORE},
	{"SCI_SELECTIONDUPLICATE", SCI_SELECTIONDUPLICATE, true, false, false, 'D', 0},
	{"SCI_LINESJOIN", SCI_LINESJOIN, false, false, false, 0, 0},
	{"SCI_SCROLLCARET", SCI_SCROLLCARET, false, false, false, 0, 0},
	{"SCI_EDITTOGGLEOVERTYPE", SCI_EDITTOGGLEOVERTYPE, false, false, false, VK_INSERT_, 0},
	{"SCI_MOVECARETINSIDEVIEW", SCI_MOVECARETINSIDEVIEW, false, false, false, 0, 0},
	{"SCI_LINEDOWN", SCI_LINEDOWN, false, false, false, VK_DOWN_, 0},
	{"SCI_LINEDOWNEXTEND", SCI_LINEDOWNEXTEND, false, false, true, VK_DOWN_, 0},
	{"SCI_LINEDOWNRECTEXTEND", SCI_LINEDOWNRECTEXTEND, false, true, true, VK_DOWN_, 0},
	{"SCI_LINESCROLLDOWN", SCI_LINESCROLLDOWN, true, false, false, VK_DOWN_, 0},
	{"SCI_LINEUP", SCI_LINEUP, false, false, false, VK_UP_, 0},
	{"SCI_LINEUPEXTEND", SCI_LINEUPEXTEND, false, false, true, VK_UP_, 0},
	{"SCI_LINEUPRECTEXTEND", SCI_LINEUPRECTEXTEND, false, true, true, VK_UP_, 0},
	{"SCI_LINESCROLLUP", SCI_LINESCROLLUP, true, false, false, VK_UP_, 0},
	{"SCI_PARADOWN", SCI_PARADOWN, true, false, false, VK_OEM_6_, 0},
	{"SCI_PARADOWNEXTEND", SCI_PARADOWNEXTEND, true, false, true, VK_OEM_6_, 0},
	{"SCI_PARAUP", SCI_PARAUP, true, false, false, VK_OEM_4_, 0},
	{"SCI_PARAUPEXTEND", SCI_PARAUPEXTEND, true, false, true, VK_OEM_4_, 0},
	{"SCI_CHARLEFT", SCI_CHARLEFT, false, false, false, VK_LEFT_, 0},
	{"SCI_CHARLEFTEXTEND", SCI_CHARLEFTEXTEND, false, false, true, VK_LEFT_, 0},
	{"SCI_CHARLEFTRECTEXTEND", SCI_CHARLEFTRECTEXTEND, false, true, true, VK_LEFT_, 0},
	{"SCI_CHARRIGHT", SCI_CHARRIGHT, false, false, false, VK_RIGHT_, 0},
	{"SCI_CHARRIGHTEXTEND", SCI_CHARRIGHTEXTEND, false, false, true, VK_RIGHT_, 0},
	{"SCI_CHARRIGHTRECTEXTEND", SCI_CHARRIGHTRECTEXTEND, false, true, true, VK_RIGHT_, 0},
	{"SCI_WORDLEFT", SCI_WORDLEFT, true, false, false, VK_LEFT_, 0},
	{"SCI_WORDLEFTEXTEND", SCI_WORDLEFTEXTEND, true, false, true, VK_LEFT_, 0},
	{"SCI_WORDRIGHT", SCI_WORDRIGHT, true, false, false, VK_RIGHT_, 0},
	{"SCI_WORDRIGHTEXTEND", SCI_WORDRIGHTEXTEND, false, false, false, 0, 0},
	{"SCI_WORDLEFTEND", SCI_WORDLEFTEND, false, false, false, 0, 0},
	{"SCI_WORDLEFTENDEXTEND", SCI_WORDLEFTENDEXTEND, false, false, false, 0, 0},
	{"SCI_WORDRIGHTEND", SCI_WORDRIGHTEND, false, false, false, 0, 0},
	{"SCI_WORDRIGHTENDEXTEND", SCI_WORDRIGHTENDEXTEND, true, false, true, VK_RIGHT_, 0},
	{"SCI_WORDPARTLEFT", SCI_WORDPARTLEFT, true, false, false, VK_OEM_2_, 0},
	{"SCI_WORDPARTLEFTEXTEND", SCI_WORDPARTLEFTEXTEND, true, false, true, VK_OEM_2_, 0},
	{"SCI_WORDPARTRIGHT", SCI_WORDPARTRIGHT, true, false, false, VK_OEM_5_, 0},
	{"SCI_WORDPARTRIGHTEXTEND", SCI_WORDPARTRIGHTEXTEND, true, false, true, VK_OEM_5_, 0},
	{"SCI_HOME", SCI_HOME, false, false, false, 0, 0},
	{"SCI_HOMEEXTEND", SCI_HOMEEXTEND, false, false, false, 0, 0},
	{"SCI_HOMERECTEXTEND", SCI_HOMERECTEXTEND, false, false, false, 0, 0},
	{"SCI_HOMEDISPLAY", SCI_HOMEDISPLAY, false, true, false, VK_HOME_, 0},
	{"SCI_HOMEDISPLAYEXTEND", SCI_HOMEDISPLAYEXTEND, false, false, false, 0, 0},
	{"SCI_HOMEWRAP", SCI_HOMEWRAP, false, false, false, 0, 0},
	{"SCI_HOMEWRAPEXTEND", SCI_HOMEWRAPEXTEND, false, false, false, 0, 0},
	{"SCI_VCHOME", SCI_VCHOME, false, false, false, 0, 0},
	{"SCI_VCHOMEEXTEND", SCI_VCHOMEEXTEND, false, false, false, 0, 0},
	{"SCI_VCHOMERECTEXTEND", SCI_VCHOMERECTEXTEND, false, true, true, VK_HOME_, 0},
	{"SCI_VCHOMEDISPLAY", SCI_VCHOMEDISPLAY, false, false, false, 0, 0},
	{"SCI_VCHOMEDISPLAYEXTEND", SCI_VCHOMEDISPLAYEXTEND, false, false, false, 0, 0},
	{"SCI_VCHOMEWRAP", SCI_VCHOMEWRAP, false, false, false, VK_HOME_, 0},
	{"SCI_VCHOMEWRAPEXTEND", SCI_VCHOMEWRAPEXTEND, false, false, true, VK_HOME_, 0},
	{"SCI_LINEEND", SCI_LINEEND, false, false, false, 0, 0},
	{"SCI_LINEENDWRAPEXTEND", SCI_LINEENDWRAPEXTEND, false, false, true, VK_END_, 0},
	{"SCI_LINEENDRECTEXTEND", SCI_LINEENDRECTEXTEND, false, true, true, VK_END_, 0},
	{"SCI_LINEENDDISPLAY", SCI_LINEENDDISPLAY, false, true, false, VK_END_, 0},
	{"SCI_LINEENDDISPLAYEXTEND", SCI_LINEENDDISPLAYEXTEND, false, false, false, 0, 0},
	{"SCI_LINEENDWRAP", SCI_LINEENDWRAP, false, false, false, VK_END_, 0},
	{"SCI_LINEENDEXTEND", SCI_LINEENDEXTEND, false, false, false, 0, 0},
	{"SCI_DOCUMENTSTART", SCI_DOCUMENTSTART, true, false, false, VK_HOME_, 0},
	{"SCI_DOCUMENTSTARTEXTEND", SCI_DOCUMENTSTARTEXTEND, true, false, true, VK_HOME_, 0},
	{"SCI_DOCUMENTEND", SCI_DOCUMENTEND, true, false, false, VK_END_, 0},
	{"SCI_DOCUMENTENDEXTEND", SCI_DOCUMENTENDEXTEND, true, false, true, VK_END_, 0},
	{"SCI_PAGEUP", SCI_PAGEUP, false, false, false, VK_PRIOR_, 0},
	{"SCI_PAGEUPEXTEND", SCI_PAGEUPEXTEND, false, false, true, VK_PRIOR_, 0},
	{"SCI_PAGEUPRECTEXTEND", SCI_PAGEUPRECTEXTEND, false, true, true, VK_PRIOR_, 0},
	{"SCI_PAGEDOWN", SCI_PAGEDOWN, false, false, false, VK_NEXT_, 0},
	{"SCI_PAGEDOWNEXTEND", SCI_PAGEDOWNEXTEND, false, false, true, VK_NEXT_, 0},
	{"SCI_PAGEDOWNRECTEXTEND", SCI_PAGEDOWNRECTEXTEND, false, true, true, VK_NEXT_, 0},
	{"SCI_STUTTEREDPAGEUP", SCI_STUTTEREDPAGEUP, false, false, false, 0, 0},
	{"SCI_STUTTEREDPAGEUPEXTEND", SCI_STUTTEREDPAGEUPEXTEND, false, false, false, 0, 0},
	{"SCI_STUTTEREDPAGEDOWN", SCI_STUTTEREDPAGEDOWN, false, false, false, 0, 0},
	{"SCI_STUTTEREDPAGEDOWNEXTEND", SCI_STUTTEREDPAGEDOWNEXTEND, false, false, false, 0, 0},
	{"SCI_DELETEBACK", SCI_DELETEBACK, false, false, false, VK_BACK_, 0},
	{"", SCI_DELETEBACK, false, false, true, VK_BACK_, 0},
	{"SCI_DELETEBACKNOTLINE", SCI_DELETEBACKNOTLINE, false, false, false, 0, 0},
	{"SCI_DELWORDLEFT", SCI_DELWORDLEFT, true, false, false, VK_BACK_, 0},
	{"SCI_DELWORDRIGHT", SCI_DELWORDRIGHT, true, false, false, VK_DELETE_, 0},
	{"SCI_DELLINELEFT", SCI_DELLINELEFT, true, false, true, VK_BACK_, 0},
	{"SCI_DELLINERIGHT", SCI_DELLINERIGHT, true, false, true, VK_DELETE_, 0},
	{"SCI_LINEDELETE", SCI_LINEDELETE, true, false, true, 'L', 0},
	{"SCI_LINECUT", SCI_LINECUT, true, false, false, 'L', 0},
	{"SCI_LINECOPY", SCI_LINECOPY, true, false, true, 'X', 0},
	{"SCI_LINETRANSPOSE", SCI_LINETRANSPOSE, true, false, false, 'T', 0},
	{"SCI_LINEDUPLICATE", SCI_LINEDUPLICATE, false, false, false, 0, IDM_EDIT_DUP_LINE},
	{"SCI_CANCEL", SCI_CANCEL, false, false, false, VK_ESCAPE_, 0},
	{"SCI_SWAPMAINANCHORCARET", SCI_SWAPMAINANCHORCARET, false, false, false, 0, 0},
	{"SCI_ROTATESELECTION", SCI_ROTATESELECTION, false, false, false, 0, 0},
};

inline QVector<ScintillaCommandData> defaultScintillaCommands()
{
	QVector<ScintillaCommandData> commands;
	for (const auto &row : scintillaDefaultRows)
	{
		if (*row.name)
		{
			ScintillaCommandData command;
			command.scintillaId = row.scintillaId;
			command.menuCmdId = row.menuCmdId;
			command.name = QString::fromLatin1(row.name);
			commands.append(command);
		}
		if (!commands.isEmpty() && row.key)
			commands.last().defaultKeys.append({row.ctrl, row.alt, row.shift, row.key});
	}
	return commands;
}

inline int scintillaKeyCode(int vk)
{
	switch (vk)
	{
		case VK_DOWN_: return SCK_DOWN;
		case VK_UP_: return SCK_UP;
		case VK_LEFT_: return SCK_LEFT;
		case VK_RIGHT_: return SCK_RIGHT;
		case VK_HOME_: return SCK_HOME;
		case VK_END_: return SCK_END;
		case VK_PRIOR_: return SCK_PRIOR;
		case VK_NEXT_: return SCK_NEXT;
		case VK_DELETE_: return SCK_DELETE;
		case VK_INSERT_: return SCK_INSERT;
		case VK_ESCAPE_: return SCK_ESCAPE;
		case VK_BACK_: return SCK_BACK;
		case VK_TAB_: return SCK_TAB;
		case VK_RETURN_: return SCK_RETURN;
		case VK_ADD_: return SCK_ADD;
		case VK_SUBTRACT_: return SCK_SUBTRACT;
		case VK_DIVIDE_: return SCK_DIVIDE;
		case VK_OEM_2_: return '/';
		case VK_OEM_3_: return '`';
		case VK_OEM_4_: return '[';
		case VK_OEM_5_: return '\\';
		case VK_OEM_6_: return ']';
		default: return vk;
	}
}

inline int scintillaKeyDefinition(const KeyStroke &stroke)
{
	int modifiers = 0;
	if (stroke.ctrl)
		modifiers |= SCMOD_CTRL;
	if (stroke.alt)
		modifiers |= SCMOD_ALT;
	if (stroke.shift)
		modifiers |= SCMOD_SHIFT;
	return scintillaKeyCode(stroke.key) + (modifiers << 16);
}

enum class Kind { MainMenu, Macro, RunCommand, PluginCommand, ScintillaCommand };

struct Item
{
	Kind kind = Kind::MainMenu;
	int id = 0;       // menu command id, macro/run index, plugin internalID, or Scintilla message id
	int subId = 0;    // Scintilla menuCmdID; zero elsewhere
	int index = 0;    // presentation order inside its own tab
	QString name;
	QString category; // Main menu category, or the plugin module for plugin rows
	QString moduleName;
	QVector<KeyStroke> keys;
};

inline bool sameIdentity(const Item &a, const Item &b)
{
	if (a.kind != b.kind)
		return false;
	if (a.kind == Kind::PluginCommand)
		return a.moduleName.compare(b.moduleName, Qt::CaseInsensitive) == 0 && a.id == b.id;
	return a.id == b.id && a.subId == b.subId;
}

inline bool sameShortcutSet(const QVector<KeyStroke> &a, const QVector<KeyStroke> &b)
{
	if (a.size() != b.size())
		return false;
	for (int i = 0; i < a.size(); ++i)
		if (a[i] != b[i])
			return false;
	return true;
}

struct Hooks
{
	std::function<QVector<Item>()> items;
	// The callback must apply the live binding and persist it atomically. It
	// returns false with a localized error when the trusted XML update refuses.
	std::function<bool(const Item &original, const Item &edited, QString *error)> apply;
	std::function<bool(const Item &item, QString *error)> remove;
};

inline QString mapperElement(const char *element, const QString &fallback)
{
	return NppUiLanguage::attribute((QStringLiteral("ShortcutMapper/") + QString::fromLatin1(element)).toUtf8().constData(), "name", fallback);
}

class ShortcutEditDialog final : public QDialog
{
public:
	using ConflictProbe = std::function<QStringList(const Item &, const KeyStroke &)>;

	ShortcutEditDialog(const Item &item, ConflictProbe probe, QWidget *parent) :
		QDialog(parent), _item(item), _probe(std::move(probe)), _scintilla(item.kind == Kind::ScintillaCommand)
	{
		setModal(true);
		setObjectName(QStringLiteral("shortcutEditDialog"));
		setWindowTitle(NppUiLanguage::attribute("ShortcutMapperSubDialg", "title", tr("Shortcut")));
		_keys = item.keys;
		if (_scintilla && _keys.isEmpty())
			_keys.append(KeyStroke{});
		_candidate = _scintilla ? _keys.value(0) : item.keys.value(0);

		auto *layout = new QVBoxLayout(this);
		auto *form = new QFormLayout;
		_name = new QLineEdit(item.name, this);
		_name->setObjectName(QStringLiteral("shortcutEditName"));
		const bool editableName = item.kind == Kind::Macro || item.kind == Kind::RunCommand;
		_name->setReadOnly(!editableName);
		form->addRow(NppUiLanguage::dialog("ShortcutMapperSubDialg", 5006, tr("Name")) + ':', _name);
		layout->addLayout(form);

		if (_scintilla)
		{
			_keyList = new QListWidget(this);
			_keyList->setObjectName(QStringLiteral("shortcutEditKeyList"));
			layout->addWidget(_keyList);
			rebuildKeyList();
		}

		auto *grid = new QHBoxLayout;
		_ctrl = new QCheckBox(QStringLiteral("Ctrl"), this);
		_ctrl->setObjectName(QStringLiteral("shortcutEditCtrl"));
		_alt = new QCheckBox(QStringLiteral("Alt"), this);
		_alt->setObjectName(QStringLiteral("shortcutEditAlt"));
		_shift = new QCheckBox(QStringLiteral("Shift"), this);
		_shift->setObjectName(QStringLiteral("shortcutEditShift"));
		_key = new QComboBox(this);
		_key->setObjectName(QStringLiteral("shortcutEditKey"));
		for (const auto &option : keyOptions)
			_key->addItem(QString::fromLatin1(option.label), option.vk);
		grid->addWidget(_ctrl);
		grid->addWidget(_alt);
		grid->addWidget(_shift);
		grid->addWidget(_key, 1);
		layout->addLayout(grid);

		auto *scintillaButtons = new QHBoxLayout;
		_add = new QPushButton(NppUiLanguage::dialog("ShortcutMapperSubDialg", 5008, tr("Add")), this);
		_remove = new QPushButton(NppUiLanguage::dialog("ShortcutMapperSubDialg", 5009, tr("Remove")), this);
		_apply = new QPushButton(NppUiLanguage::dialog("ShortcutMapperSubDialg", 5010, tr("Apply")), this);
		_apply->setObjectName(QStringLiteral("shortcutEditApply"));
		scintillaButtons->addWidget(_add);
		scintillaButtons->addWidget(_remove);
		scintillaButtons->addWidget(_apply);
		scintillaButtons->addStretch(1);
		layout->addLayout(scintillaButtons);
		_add->setVisible(_scintilla);
		_remove->setVisible(_scintilla);
		_apply->setVisible(_scintilla);

		_warning = new QLabel(NppUiLanguage::dialog("ShortcutMapperSubDialg", 5007,
			tr("This will remove shortcut from this command")), this);
		_warning->setObjectName(QStringLiteral("shortcutEditRemoveWarning"));
		_warning->setWordWrap(true);
		layout->addWidget(_warning);
		_conflict = new QLabel(NppUiLanguage::dialog("ShortcutMapperSubDialg", 5012,
			tr("CONFLICT FOUND!")), this);
		_conflict->setObjectName(QStringLiteral("shortcutEditConflict"));
		_conflict->setStyleSheet(QStringLiteral("color: #c00000; font-weight: bold;"));
		layout->addWidget(_conflict);

		auto *buttons = new QDialogButtonBox(this);
		_ok = buttons->addButton(NppUiLanguage::dialog("ShortcutMapperSubDialg", 1, tr("OK")), QDialogButtonBox::AcceptRole);
		buttons->addButton(NppUiLanguage::dialog("ShortcutMapperSubDialg", 2, tr("Cancel")), QDialogButtonBox::RejectRole);
		connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
		layout->addWidget(buttons);

		setControls(_candidate);
		connect(_ctrl, &QCheckBox::toggled, this, [this] { readControls(); });
		connect(_alt, &QCheckBox::toggled, this, [this] { readControls(); });
		connect(_shift, &QCheckBox::toggled, this, [this] { readControls(); });
		connect(_key, &QComboBox::currentIndexChanged, this, [this](int) { readControls(); });
		connect(_name, &QLineEdit::textChanged, this, [this] { validate(); });
		if (_keyList)
		{
			connect(_keyList, &QListWidget::currentRowChanged, this, [this](int row) {
				if (row >= 0 && row < _keys.size())
				{
					_currentKey = row;
					setControls(_keys[row]);
					validate();
				}
			});
			connect(_add, &QPushButton::clicked, this, [this] { addCurrentKey(); });
			connect(_remove, &QPushButton::clicked, this, [this] { removeCurrentKey(); });
			connect(_apply, &QPushButton::clicked, this, [this] { applyCurrentKey(); });
		}
		validate();
	}

	Item result() const
	{
		Item edited = _item;
		edited.name = _name->text().trimmed();
		if (_scintilla)
		{
			edited.keys.clear();
			for (const KeyStroke &key : _keys)
			{
				if (!key.key)
					continue;
				bool duplicate = false;
				for (const KeyStroke &existing : edited.keys)
					if (existing == key)
					{
						duplicate = true;
						break;
					}
				if (!duplicate)
					edited.keys.append(key);
			}
		}
		else
		{
			edited.keys.clear();
			if (_candidate.key)
				edited.keys.append(_candidate);
		}
		return edited;
	}

private:
	void rebuildKeyList()
	{
		if (!_keyList)
			return;
		_keyList->clear();
		for (const KeyStroke &key : _keys)
			_keyList->addItem(key.text());
		if (!_keys.isEmpty())
			_keyList->setCurrentRow(qBound(0, _currentKey, int(_keys.size() - 1)));
	}

	void setControls(const KeyStroke &key)
	{
		_candidate = key;
		const QSignalBlocker ctrlBlock(_ctrl), altBlock(_alt), shiftBlock(_shift), keyBlock(_key);
		_ctrl->setChecked(key.ctrl);
		_alt->setChecked(key.alt);
		_shift->setChecked(key.shift);
		const int index = _key->findData(key.key);
		_key->setCurrentIndex(index >= 0 ? index : 0);
	}

	void readControls()
	{
		_candidate.ctrl = _ctrl->isChecked();
		_candidate.alt = _alt->isChecked();
		_candidate.shift = _shift->isChecked();
		_candidate.key = _key->currentData().toInt();
		if (!_candidate.key)
			_candidate.ctrl = _candidate.alt = _candidate.shift = false;
		validate();
	}

	bool duplicateInList(const KeyStroke &key, int except = -1) const
	{
		for (int i = 0; i < _keys.size(); ++i)
			if (i != except && _keys[i] == key)
				return true;
		return false;
	}

	void validate()
	{
		const bool editableName = _item.kind == Kind::Macro || _item.kind == Kind::RunCommand;
		const bool nameOk = !editableName || !_name->text().trimmed().isEmpty();
		_ok->setEnabled(nameOk);
		_warning->setVisible(!_candidate.key);
		const QStringList conflicts = _candidate.key && _probe ? _probe(_item, _candidate) : QStringList();
		_conflict->setVisible(!conflicts.isEmpty() || (_scintilla && duplicateInList(_candidate, _currentKey) && _candidate.key));
		if (_scintilla)
		{
			_add->setEnabled(_candidate.key && !duplicateInList(_candidate));
			_apply->setEnabled((_candidate.key || _keys.size() == 1) && !duplicateInList(_candidate, _currentKey));
			_remove->setEnabled(_keys.size() > 1);
		}
	}

	void applyCurrentKey()
	{
		if (!_scintilla || _keys.isEmpty())
			return;
		if (!_candidate.key && _keys.size() > 1)
		{
			_keys.removeAt(_currentKey);
			_currentKey = qMax(0, _currentKey - 1);
		}
		else
			_keys[_currentKey] = _candidate;
		rebuildKeyList();
		validate();
	}

	void addCurrentKey()
	{
		if (!_scintilla || !_candidate.key || duplicateInList(_candidate))
			return;
		if (_keys.size() == 1 && !_keys[0].key)
			_keys[0] = _candidate;
		else
			_keys.append(_candidate);
		_currentKey = int(_keys.size() - 1);
		rebuildKeyList();
		validate();
	}

	void removeCurrentKey()
	{
		if (!_scintilla || _keys.size() <= 1)
			return;
		_keys.removeAt(_currentKey);
		_currentKey = qMin(_currentKey, int(_keys.size() - 1));
		rebuildKeyList();
		if (_currentKey >= 0 && _currentKey < _keys.size())
			setControls(_keys[_currentKey]);
		validate();
	}

	Item _item;
	ConflictProbe _probe;
	bool _scintilla = false;
	QVector<KeyStroke> _keys;
	KeyStroke _candidate;
	int _currentKey = 0;
	QLineEdit *_name = nullptr;
	QCheckBox *_ctrl = nullptr;
	QCheckBox *_alt = nullptr;
	QCheckBox *_shift = nullptr;
	QComboBox *_key = nullptr;
	QLabel *_warning = nullptr;
	QLabel *_conflict = nullptr;
	QListWidget *_keyList = nullptr;
	QPushButton *_add = nullptr;
	QPushButton *_remove = nullptr;
	QPushButton *_apply = nullptr;
	QPushButton *_ok = nullptr;
};

class ShortcutMapperDialog final : public QDialog
{
public:
	explicit ShortcutMapperDialog(Hooks hooks, QWidget *parent = nullptr) : QDialog(parent), _hooks(std::move(hooks))
	{
		setModal(true);
		setObjectName(QStringLiteral("shortcutMapperDialog"));
		setWindowTitle(NppUiLanguage::attribute("ShortcutMapper", "title", tr("Shortcut Mapper")));
		resize(760, 520);
		auto *layout = new QVBoxLayout(this);
		_tabs = new QTabWidget(this);
		_tabs->setObjectName(QStringLiteral("shortcutMapperTabs"));
		layout->addWidget(_tabs, 1);

		const struct
		{
			Kind kind;
			const char *element;
			const char *fallback;
		} tabDefs[] = {
			{Kind::MainMenu, "MainMenuTab", "Main menu"},
			{Kind::Macro, "MacrosTab", "Macros"},
			{Kind::RunCommand, "RunCommandsTab", "Run commands"},
			{Kind::PluginCommand, "PluginCommandsTab", "Plugin commands"},
			{Kind::ScintillaCommand, "ScintillaCommandsTab", "Scintilla commands"},
		};
		for (const auto &def : tabDefs)
		{
			TabState state;
			state.kind = def.kind;
			state.page = new QWidget(_tabs);
			auto *pageLayout = new QVBoxLayout(state.page);
			pageLayout->setContentsMargins(0, 0, 0, 0);
			state.table = new QTableWidget(state.page);
			state.table->setEditTriggers(QAbstractItemView::NoEditTriggers);
			state.table->setSelectionBehavior(QAbstractItemView::SelectRows);
			state.table->setSelectionMode(QAbstractItemView::SingleSelection);
			state.table->setContextMenuPolicy(Qt::CustomContextMenu);
			state.table->verticalHeader()->setVisible(false);
			state.table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
			state.table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
			pageLayout->addWidget(state.table);
			const int tabIndex = _tabs->addTab(state.page, mapperElement(def.element, QString::fromLatin1(def.fallback)));
			state.table->setProperty("mapperTab", tabIndex);
			connect(state.table, &QTableWidget::cellDoubleClicked, this, [this](int, int) { modifyCurrent(); });
			connect(state.table, &QTableWidget::itemSelectionChanged, this, [this] { updateState(); });
			connect(state.table, &QTableWidget::customContextMenuRequested, this, [this, table = state.table](const QPoint &at) {
				showContextMenu(table, table->viewport()->mapToGlobal(at));
			});
			_states.append(state);
		}

		auto *filterRow = new QHBoxLayout;
		filterRow->addWidget(new QLabel(NppUiLanguage::dialog("ShortcutMapper", 2607, tr("Filter: ")), this));
		_filter = new QLineEdit(this);
		_filter->setObjectName(QStringLiteral("shortcutMapperFilter"));
		auto *clearFilter = new QToolButton(this);
		clearFilter->setObjectName(QStringLiteral("shortcutMapperFilterClear"));
		clearFilter->setText(QStringLiteral("✕"));
		clearFilter->setAutoRaise(true);
		filterRow->addWidget(_filter, 1);
		filterRow->addWidget(clearFilter);
		layout->addLayout(filterRow);

		_info = new QLabel(this);
		_info->setObjectName(QStringLiteral("shortcutMapperInfo"));
		_info->setWordWrap(true);
		_info->setMinimumHeight(38);
		_info->setFrameShape(QFrame::StyledPanel);
		layout->addWidget(_info);

		auto *buttons = new QHBoxLayout;
		_modify = new QPushButton(NppUiLanguage::dialog("ShortcutMapper", 2602, tr("Modify")), this);
		_modify->setObjectName(QStringLiteral("shortcutMapperModify"));
		_clear = new QPushButton(NppUiLanguage::dialog("ShortcutMapper", 2606, tr("Clear")), this);
		_clear->setObjectName(QStringLiteral("shortcutMapperClear"));
		_delete = new QPushButton(NppUiLanguage::dialog("ShortcutMapper", 2603, tr("Delete")), this);
		_delete->setObjectName(QStringLiteral("shortcutMapperDelete"));
		auto *close = new QPushButton(NppUiLanguage::dialog("ShortcutMapper", 1, tr("Close")), this);
		close->setObjectName(QStringLiteral("shortcutMapperClose"));
		buttons->addWidget(_modify);
		buttons->addWidget(_clear);
		buttons->addWidget(_delete);
		buttons->addStretch(1);
		buttons->addWidget(close);
		layout->addLayout(buttons);

		connect(close, &QPushButton::clicked, this, &QDialog::accept);
		connect(_modify, &QPushButton::clicked, this, [this] { modifyCurrent(); });
		connect(_clear, &QPushButton::clicked, this, [this] { clearCurrent(); });
		connect(_delete, &QPushButton::clicked, this, [this] { deleteCurrent(); });
		connect(_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
			if (_tabs->currentIndex() >= 0)
			{
				_states[_tabs->currentIndex()].filter = text;
				populate(_tabs->currentIndex());
			}
		});
		connect(clearFilter, &QToolButton::clicked, this, [this] {
			_filter->clear();
			_filter->setFocus();
		});
		connect(_tabs, &QTabWidget::currentChanged, this, [this](int index) {
			if (index < 0)
				return;
			const QSignalBlocker blocker(_filter);
			_filter->setText(_states[index].filter);
			populate(index);
		});
		reload();
	}

private:
	struct TabState
	{
		Kind kind = Kind::MainMenu;
		QWidget *page = nullptr;
		QTableWidget *table = nullptr;
		QString filter;
	};

	QString tabTitle(Kind kind) const
	{
		for (int i = 0; i < _states.size(); ++i)
			if (_states[i].kind == kind)
				return _tabs->tabText(i);
		return {};
	}

	QStringList conflictsFor(const Item &owner, const KeyStroke &key) const
	{
		QStringList result;
		if (!key.key)
			return result;
		for (const Item &other : _items)
		{
			if (sameIdentity(owner, other))
				continue;
			for (const KeyStroke &candidate : other.keys)
			{
				if (!candidate.key || candidate != key)
					continue;
				QString line = tabTitle(other.kind) + QStringLiteral("  |  ") + QString::number(other.index + 1)
					+ QStringLiteral("   ") + other.name + QStringLiteral("  ( ") + candidate.text() + QStringLiteral(" )");
				if (!result.contains(line))
					result.append(line);
			}
		}
		return result;
	}

	bool matchesFilter(const Item &item, const QString &filter) const
	{
		if (filter.trimmed().isEmpty())
			return true;
		const QString needle = filter.trimmed().toLower();
		const QString shortcut = keysText(item.keys).toLower();
		return item.name.toLower().contains(needle) || item.category.toLower().contains(needle)
			|| item.moduleName.toLower().contains(needle) || shortcut.contains(needle);
	}

	void reload()
	{
		_items = _hooks.items ? _hooks.items() : QVector<Item>();
		for (int i = 0; i < _states.size(); ++i)
			populate(i);
		updateState();
	}

	void populate(int tabIndex)
	{
		if (tabIndex < 0 || tabIndex >= _states.size())
			return;
		TabState &state = _states[tabIndex];
		const bool threeColumns = state.kind == Kind::MainMenu || state.kind == Kind::PluginCommand;
		state.table->clear();
		state.table->setColumnCount(threeColumns ? 3 : 2);
		QStringList headers{
			mapperElement("ColumnName", tr("Name")),
			mapperElement("ColumnShortcut", tr("Shortcut")),
		};
		if (threeColumns)
			headers.append(mapperElement(state.kind == Kind::MainMenu ? "ColumnCategory" : "ColumnPlugin",
				state.kind == Kind::MainMenu ? tr("Category") : tr("Plugin")));
		state.table->setHorizontalHeaderLabels(headers);
		int row = 0;
		for (int itemIndex = 0; itemIndex < _items.size(); ++itemIndex)
		{
			const Item &item = _items[itemIndex];
			if (item.kind != state.kind || !matchesFilter(item, state.filter))
				continue;
			state.table->insertRow(row);
			const bool conflict = std::any_of(item.keys.begin(), item.keys.end(), [this, &item](const KeyStroke &key) {
				return !conflictsFor(item, key).isEmpty();
			});
			const QColor conflictColor(255, 218, 218);
			auto put = [&](int column, const QString &text) {
				auto *cell = new QTableWidgetItem(text);
				cell->setData(Qt::UserRole, itemIndex);
				if (conflict)
					cell->setBackground(conflictColor);
				state.table->setItem(row, column, cell);
			};
			put(0, item.name);
			put(1, keysText(item.keys));
			if (threeColumns)
				put(2, item.kind == Kind::PluginCommand ? item.moduleName : item.category);
			++row;
		}
		state.table->setRowCount(row);
		if (row)
			state.table->selectRow(0);
		else
			_info->clear();
	}

	std::optional<Item> currentItem(QTableWidget *table = nullptr) const
	{
		if (!table && _tabs->currentIndex() >= 0)
			table = _states[_tabs->currentIndex()].table;
		if (!table || !table->currentItem())
			return std::nullopt;
		const int index = table->currentItem()->data(Qt::UserRole).toInt();
		if (index < 0 || index >= _items.size())
			return std::nullopt;
		return _items[index];
	}

	void updateState()
	{
		const auto selected = currentItem();
		const bool has = selected.has_value();
		const bool deletable = has && (selected->kind == Kind::Macro || selected->kind == Kind::RunCommand);
		_modify->setEnabled(has);
		_clear->setEnabled(has);
		_delete->setEnabled(deletable);
		if (!has)
		{
			_info->clear();
			return;
		}
		QStringList conflicts;
		for (const KeyStroke &key : selected->keys)
			conflicts += conflictsFor(*selected, key);
		_info->setText(conflicts.isEmpty()
			? mapperElement("ConflictInfoOk", tr("No shortcut conflicts for this item."))
			: conflicts.join(u'\n'));
	}

	void showContextMenu(QTableWidget *table, const QPoint &global)
	{
		const auto selected = currentItem(table);
		QMenu menu(this);
		QAction *modify = menu.addAction(mapperElement("ModifyContextMenu", tr("Modify")));
		QAction *remove = menu.addAction(mapperElement("DeleteContextMenu", tr("Delete")));
		QAction *clear = menu.addAction(mapperElement("ClearContextMenu", tr("Clear")));
		const bool has = selected.has_value();
		modify->setEnabled(has);
		remove->setEnabled(has && (selected->kind == Kind::Macro || selected->kind == Kind::RunCommand));
		clear->setEnabled(has);
		QAction *chosen = menu.exec(global);
		if (!chosen || !has)
			return;
		if (chosen == modify)
			modifyCurrent();
		else if (chosen == remove)
			deleteCurrent();
		else if (chosen == clear)
			clearCurrent();
	}

	void finishMutation(bool ok, const QString &error)
	{
		if (!ok)
		{
			QMessageBox::warning(this, windowTitle(), error);
			return;
		}
		reload();
	}

	void modifyCurrent()
	{
		const auto selected = currentItem();
		if (!selected)
			return;
		_info->setText(mapperElement("ConflictInfoEditing", tr("No conflicts . . .")));
		ShortcutEditDialog editor(*selected, [this](const Item &owner, const KeyStroke &key) {
			return conflictsFor(owner, key);
		}, this);
		if (editor.exec() != QDialog::Accepted)
		{
			updateState();
			return;
		}
		const Item edited = editor.result();
		if (edited.name == selected->name && sameShortcutSet(edited.keys, selected->keys))
		{
			updateState();
			return;
		}
		QString error;
		const bool ok = _hooks.apply && _hooks.apply(*selected, edited, &error);
		finishMutation(ok, error);
	}

	void clearCurrent()
	{
		const auto selected = currentItem();
		if (!selected)
			return;
		Item edited = *selected;
		edited.keys.clear();
		QString error;
		const bool ok = _hooks.apply && _hooks.apply(*selected, edited, &error);
		finishMutation(ok, error);
	}

	void deleteCurrent()
	{
		const auto selected = currentItem();
		if (!selected || (selected->kind != Kind::Macro && selected->kind != Kind::RunCommand))
			return;
		const QString title = NppUiLanguage::message("SCMapperDoDeleteOrNot", "title", tr("Are you sure?"));
		const QString text = NppUiLanguage::message("SCMapperDoDeleteOrNot", "message", tr("Are you sure you want to delete this shortcut?"));
		const int answer = QMessageBox::question(this, title, text);
		if (answer != QMessageBox::Yes)
			return;
		QString error;
		const bool ok = _hooks.remove && _hooks.remove(*selected, &error);
		finishMutation(ok, error);
	}

	Hooks _hooks;
	QVector<Item> _items;
	QVector<TabState> _states;
	QTabWidget *_tabs = nullptr;
	QLineEdit *_filter = nullptr;
	QLabel *_info = nullptr;
	QPushButton *_modify = nullptr;
	QPushButton *_clear = nullptr;
	QPushButton *_delete = nullptr;
};

} // namespace NppShortcutMapper
