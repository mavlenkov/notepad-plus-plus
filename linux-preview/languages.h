#pragma once

#include <array>
#include <cstdint>
#include <numeric>

#include <QByteArray>
#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QPalette>
#include <QString>
#include <QStringList>

#include "ScintillaEditBase.h"
#include "ILexer.h"
#include "Lexilla.h"
#include "SciLexer.h"
#include "../PowerEditor/src/menuCmdID.h"
#include "user-defined-languages.h"

namespace Languages
{
namespace Detail
{
template <typename T> struct Rows
{
	const T *first;
	const T *last;
	const T *begin() const { return first; }
	const T *end() const { return last; }
};

struct Range
{
	int start;
	int count;
	template <typename T> Rows<T> in(const T *table) const { return {table + start, table + start + count}; }
};

struct Style { int id, foreground, background, fontStyle; };
struct WordList { int slot; const char *words; };
struct Substyle { int base, first, count; };
struct Property { const char *name, *value; };
struct Detection { const char *pattern; int command; };

struct Definition
{
	int command, langType;
	const char *label, *name, *description, *lexer, *extensions, *wordChars;
	const char *commentLine, *commentStart, *commentEnd;
	Range lightStyles, darkStyles, keywords, substyles, settings, eol;
};

#include "language-data.inc"

inline const Definition *definition(int command)
{
	for (const auto &language : definitions)
		if (language.command == command)
			return &language;
	return nullptr;
}

inline const QHash<QString, int> &extensions()
{
	static const auto index = [] {
		QHash<QString, int> result;
		for (const auto &language : definitions)
		{
			for (const auto &extension : QString::fromLatin1(language.extensions).split(' ', Qt::SkipEmptyParts))
				result.insert(extension.toLower(), language.command);
		}
		return result;
	}();
	return index;
}

inline void setStyle(ScintillaEditBase &editor, int id, int fg, int bg, int font)
{
	if (fg >= 0)
		editor.send(SCI_STYLESETFORE, id, fg);
	if (bg >= 0)
		editor.send(SCI_STYLESETBACK, id, bg);
	editor.send(SCI_STYLESETBOLD, id, font & 1);
	editor.send(SCI_STYLESETITALIC, id, (font & 2) != 0);
	editor.send(SCI_STYLESETUNDERLINE, id, (font & 4) != 0);
}
}

inline const QList<int> &commands()
{
	static const auto list = [] {
		QList<int> result;
		for (const auto &language : Detail::definitions)
			result.append(language.command);
		return result;
	}();
	return list;
}

inline int fromLangType(int type)
{
	for (const auto &entry : Detail::definitions)
		if (entry.langType == type)
			return entry.command;
	return IDM_LANG_TEXT;
}

inline int langType(int command)
{
	if (NppUdl::isCommand(command))
		return NppUdl::langTypeUser;
	const auto *entry = Detail::definition(command);
	return entry ? entry->langType : 0;
}

// The xml base name of the language exactly as the first field of the
// original _langNameInfoArray: functionList/<name>.xml resolves through it.
inline QString nameForLangType(int type)
{
	for (const auto &entry : Detail::definitions)
		if (entry.langType == type)
			return QString::fromLatin1(entry.name);
	return {};
}

inline QString defaultExtension(int command)
{
	if (NppUdl::isCommand(command))
	{
		if (const auto *def = NppUdl::Store::instance().at(command - IDM_LANG_USER - 1))
			return def->extensions.section(u' ', 0, 0, QString::SectionSkipEmpty);
		return {};
	}
	const auto *entry = Detail::definition(command);
	return entry ? QString::fromLatin1(entry->extensions).section(' ', 0, 0, QString::SectionSkipEmpty) : QString();
}

inline QString fileFilters(int command)
{
	const auto *entry = Detail::definition(command);
	QStringList patterns;
	if (entry)
		for (const auto &extension : QString::fromLatin1(entry->extensions).split(' ', Qt::SkipEmptyParts))
			patterns.append("*." + extension);
	return patterns.isEmpty() ? QStringLiteral("*.*") : patterns.join(' ');
}

inline QString label(int command)
{
	if (NppUdl::isCommand(command))
		return NppUdl::Store::instance().nameForCommand(command);
	const auto *language = Detail::definition(command);
	return language ? QString::fromUtf8(language->label) : QString();
}

inline QString internalName(int command)
{
	if (NppUdl::isCommand(command))
		return QStringLiteral("udf");
	const auto *language = Detail::definition(command);
	return language ? QString::fromUtf8(language->name) : QString();
}

inline int fromSessionName(const QString &name)
{
	if (const int udl = NppUdl::Store::instance().commandForName(name))
		return udl;
	const auto utf8 = name.toUtf8();
	for (const auto &entry : Detail::sessionNames)
		if (utf8 == entry.pattern)
			return entry.command;
	return 0;
}

inline QString description(int command)
{
	if (NppUdl::isCommand(command))
		return NppUdl::Store::instance().nameForCommand(command);
	const auto *language = Detail::definition(command);
	return language ? QString::fromUtf8(language->description) : QString();
}

inline QStringList fileDialogFilters()
{
	QStringList filters{QCoreApplication::translate("QFileDialog", "All Files (*)")};
	for (const auto &language : Detail::definitions)
	{
		auto extensions = QString::fromLatin1(language.extensions).split(' ', Qt::SkipEmptyParts);
		if (extensions.isEmpty())
			continue;
		for (auto &ext : extensions)
			ext.prepend("*.");
		filters.append(QString::fromUtf8(language.description) + " (" + extensions.join(' ') + ')');
	}
	return filters;
}

inline int detect(const QString &path, const QByteArray &firstLine = {})
{
	const QString name = QFileInfo(path).fileName().toLower();
	const auto dot = name.lastIndexOf('.');
	if (dot >= 0)
	{
		if (const QString udl = NppUdl::Store::instance().detect(path); !udl.isEmpty())
			return NppUdl::Store::instance().commandForName(udl);
		const auto command = Detail::extensions().value(name.mid(dot + 1), IDM_LANG_TEXT);
		if (command != IDM_LANG_TEXT)
			return command;
	}
	for (const auto &rule : Detail::fileNames)
		if (name == QLatin1String(rule.pattern))
			return rule.command;

	if (firstLine.size() <= 3)
		return IDM_LANG_TEXT;
	qsizetype start = firstLine.startsWith("\xEF\xBB\xBF") ? 3 : 0;
	while (start < firstLine.size() && QByteArray(" \t\r\n").contains(firstLine[start]))
		++start;
	QByteArray line = firstLine.mid(start, 40);
	const auto cr = line.indexOf('\r');
	if (cr >= 0)
		line.truncate(cr);
	const auto lf = line.indexOf('\n');
	if (lf >= 0)
		line.truncate(lf);
	if (line.startsWith("#!"))
	{
		for (const auto &rule : Detail::interpreters)
			if (line.contains(rule.pattern))
				return rule.command;
	}
	else
	{
		for (const auto &rule : Detail::prefixes)
			if (line.startsWith(rule.pattern))
				return rule.command;
	}
	return IDM_LANG_TEXT;
}

inline bool apply(ScintillaEditBase &editor, int command, bool sharedLexer = false)
{
	using namespace Detail;
	if (NppUdl::isCommand(command))
		return NppUdl::apply(editor, NppUdl::Store::instance().nameForCommand(command), sharedLexer);
	const auto *lang = definition(command);
	if (!lang)
		return false;
	if (!sharedLexer)
	{
		auto *lexer = CreateLexer(lang->lexer);
		if (!lexer)
			return false;
		editor.send(SCI_SETILEXER, 0, reinterpret_cast<intptr_t>(lexer));
		for (const auto &item : lang->settings.in(properties))
			editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>(item.name), item.value);
	}

	editor.send(SCI_SETCHARSDEFAULT);
	if (*lang->wordChars)
		editor.sends(SCI_SETWORDCHARS, 0, lang->wordChars);

	std::array<int, STYLE_MAX + 1> styleIds;
	std::iota(styleIds.begin(), styleIds.end(), 0);
	for (const auto &group : lang->substyles.in(groups))
	{
		const auto actual = sharedLexer ? editor.send(SCI_GETSUBSTYLESSTART, group.base) :
			editor.send(SCI_ALLOCATESUBSTYLES, group.base, group.count);
		if (actual >= 0)
			for (int i = 0; i < group.count; ++i)
				styleIds[group.first + i] = static_cast<int>(actual) + i;
	}
	if (!sharedLexer)
	{
		for (const auto &list : lang->keywords.in(wordLists))
		{
			if (list.slot >= 128)
				editor.sends(SCI_SETIDENTIFIERS, styleIds[list.slot], list.words);
			else
				editor.sends(SCI_SETKEYWORDS, list.slot, list.words);
		}
	}

	const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
	const auto &base = baseColours[dark];
	editor.send(SCI_STYLESETFORE, STYLE_DEFAULT, base[0]);
	editor.send(SCI_STYLESETBACK, STYLE_DEFAULT, base[1]);
	// Preserve the view's predefined styles (line numbers, brace matching and call tips).
	for (int id = 0; id <= STYLE_MAX; ++id)
	{
		if (id < STYLE_DEFAULT || id > STYLE_LASTPREDEFINED)
		{
			setStyle(editor, id, base[0], base[1], 0);
			editor.send(SCI_STYLESETEOLFILLED, id, false);
		}
	}
	for (const auto &style : (dark ? lang->darkStyles : lang->lightStyles).in(styles))
		setStyle(editor, styleIds[style.id], style.foreground, style.background, style.fontStyle);
	for (const int id : lang->eol.in(filled))
		editor.send(SCI_STYLESETEOLFILLED, id, true);

	if (!sharedLexer)
	{
		editor.send(SCI_CLEARDOCUMENTSTYLE);
		editor.send(SCI_COLOURISE, 0, -1);
	}
	return true;
}
}
