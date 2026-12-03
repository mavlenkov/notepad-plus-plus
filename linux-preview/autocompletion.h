#pragma once

// Port of ScintillaComponent/AutoCompletion.cpp and FunctionCallTip.cpp: word,
// function and path completion plus function parameter calltips with overload
// navigation, reading the real upstream API dictionaries of PowerEditor/installer/APIs.
// Deviations are documented in PORTING.md. SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QResource>
#include <QSettings>
#include <QStringList>
#include <QXmlStreamReader>

#include <ScintillaEditBase.h>

#include "languages.h"

namespace NppAutoCompletion
{
// The original keeps the dictionaries next to the executable in autoCompletion/;
// the port ships the same validated XML inside a binary Qt resource next to the
// program, registered exactly like the ui-languages pack.
inline bool registerDictionaries(const QString &executable)
{
	static bool registered = [](const QString &exe) {
		auto path = qEnvironmentVariable("NPP_API_DICTIONARIES");
		if (path.isEmpty())
		{
			const auto directory = exe.isEmpty() ? QCoreApplication::applicationDirPath()
				: QFileInfo(exe.contains('/') ? exe : QStandardPaths::findExecutable(exe)).canonicalPath();
			path = QDir(directory).filePath(QStringLiteral("api-dictionaries.rcc"));
		}
		return QResource::registerResource(path);
	}(executable);
	return registered;
}

struct Environment
{
	bool ignoreCase = true;
	QChar start = u'(', stop = u')', param = u',', terminal = u';';
	QString additionalWordChar;
};

struct Overload
{
	QString retVal, descr;
	QStringList params;
};

struct FunctionDef
{
	QList<Overload> overloads;
};

struct Dictionary
{
	bool loaded = false;
	Environment env;
	QStringList words; // every KeyWord name, API order (kept for function completion)
	QHash<QString, bool> wordIsFunction;
	QHash<QString, FunctionDef> functions; // key: name lowercased when ignoreCase
};

inline QString functionKey(const QString &name, bool ignoreCase)
{
	return ignoreCase ? name.toLower() : name;
}

// Maps the port language name (langs.model.xml identifier) to the upstream API
// file stem where they differ, like the curated langNameInfoArray upstream.
inline QString apiFileStem(const QString &languageName)
{
	static const QHash<QString, QString> aliases = {
		{QStringLiteral("javascript.js"), QStringLiteral("javascript")},
		{QStringLiteral("coffeescript"), QStringLiteral("coffee")},
		{QStringLiteral("latex"), QStringLiteral("tex")},
	};
	return aliases.value(languageName, languageName);
}

inline Dictionary parseDictionary(const QString &stem)
{
	Dictionary dict;
	QFile file(QStringLiteral(":/npp/apis/") + stem + QStringLiteral(".xml"));
	if (!file.open(QIODevice::ReadOnly))
		return dict;
	QXmlStreamReader xml(&file);
	QString currentFunction;
	while (!xml.atEnd())
	{
		const auto token = xml.readNext();
		if (token == QXmlStreamReader::StartElement)
		{
			if (xml.name() == QLatin1String("Environment"))
			{
				const auto attrs = xml.attributes();
				dict.env.ignoreCase = attrs.value(QLatin1String("ignoreCase")) != QLatin1String("no");
				const auto one = [&](const char *name, QChar fallback) {
					const auto value = attrs.value(QLatin1String(name));
					return value.isEmpty() ? fallback : value.at(0);
				};
				dict.env.start = one("startFunc", u'(');
				dict.env.stop = one("stopFunc", u')');
				dict.env.param = one("paramSeparator", u',');
				dict.env.terminal = one("terminal", u';');
				dict.env.additionalWordChar = attrs.value(QLatin1String("additionalWordChar")).toString();
			}
			else if (xml.name() == QLatin1String("KeyWord"))
			{
				const auto attrs = xml.attributes();
				const QString name = attrs.value(QLatin1String("name")).toString();
				if (!name.isEmpty())
				{
					dict.words.append(name);
					const bool func = attrs.value(QLatin1String("func")) == QLatin1String("yes");
					dict.wordIsFunction.insert(name, func);
					if (func)
					{
						currentFunction = name;
						dict.functions.insert(functionKey(name, dict.env.ignoreCase), FunctionDef{});
					}
					else
						currentFunction.clear();
				}
			}
			else if (xml.name() == QLatin1String("Overload") && !currentFunction.isEmpty())
			{
				const auto attrs = xml.attributes();
				Overload overload;
				overload.retVal = attrs.value(QLatin1String("retVal")).toString();
				overload.descr = attrs.value(QLatin1String("descr")).toString();
				dict.functions[functionKey(currentFunction, dict.env.ignoreCase)].overloads.append(overload);
			}
			else if (xml.name() == QLatin1String("Param") && !currentFunction.isEmpty())
			{
				auto &function = dict.functions[functionKey(currentFunction, dict.env.ignoreCase)];
				if (!function.overloads.isEmpty())
					function.overloads.last().params.append(xml.attributes().value(QLatin1String("name")).toString());
			}
		}
		else if (token == QXmlStreamReader::EndElement && xml.name() == QLatin1String("KeyWord"))
			currentFunction.clear();
	}
	dict.loaded = !dict.words.isEmpty();
	return dict;
}

// Dictionary for the document language, cached per language command. Languages
// without an API file simply have no dictionary, like upstream without the xml.
inline const Dictionary &dictionary(int languageCommand)
{
	static QHash<int, Dictionary> cache;
	auto it = cache.find(languageCommand);
	if (it != cache.end())
		return it.value();
	const auto *definition = Languages::Detail::definition(languageCommand);
	Dictionary dict;
	if (definition)
	{
		// Case-sensitive Linux lookup first, then a case-insensitive match like
		// the Windows file system upstream relies on (BaanC.xml vs baanc).
		const QString stem = apiFileStem(QString::fromLatin1(definition->name));
		dict = parseDictionary(stem);
		if (!dict.loaded)
		{
			QDir apis(QStringLiteral(":/npp/apis"));
			for (const QString &entry : apis.entryList(QStringList(QStringLiteral("*.xml"))))
				if (entry.compare(stem + QStringLiteral(".xml"), Qt::CaseInsensitive) == 0)
				{
					dict = parseDictionary(entry.left(entry.size() - 4));
					break;
				}
		}
	}
	it = cache.insert(languageCommand, dict);
	return it.value();
}

inline QByteArray editorBytes(ScintillaEditBase &editor, qint64 start, qint64 end)
{
	const qint64 length = editor.send(SCI_GETLENGTH);
	start = std::clamp<qint64>(start, 0, length);
	end = std::clamp<qint64>(end, 0, length);
	if (end <= start)
		return {};
	QByteArray bytes(int(end - start) + 1, '\0');
	Sci_TextRangeFull range{};
	range.chrg.cpMin = start;
	range.chrg.cpMax = end;
	range.lpstrText = bytes.data();
	editor.send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
	bytes.resize(qstrlen(bytes.constData()));
	return bytes;
}

// The upstream delimiter set of the word-collection regex: a word is a maximal
// run of bytes outside these characters.
inline bool isWordDelimiter(char ch)
{
	switch (ch)
	{
		case ' ': case '\t': case '\n': case '\r': case '.': case ',': case ';':
		case ':': case '"': case '(': case ')': case '{': case '}': case '=':
		case '<': case '>': case '\'': case '+': case '!': case '?': case '[': case ']':
			return true;
	}
	return false;
}

// Settings of Preferences > Auto-Completion, read from the same ini group the
// port uses everywhere, with the upstream defaults of Parameters.cpp
// (_autocStatus = autoc_both, from length 1, ignore numbers, function parameters).
struct Settings
{
	int action = 3; // autoc_none = 0, autoc_func = 1, autoc_word = 2, autoc_both = 3; default both
	int fromLen = 1;
	bool ignoreNumbers = true;
	bool funcParams = true;
	bool brief = false;
	bool useEnter = true;
	bool useTab = true;

	static Settings load()
	{
		Settings settings;
		const QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		const bool enabled = prefs.value(QStringLiteral("AutoCompletion/enabled"), true).toBool();
		settings.action = enabled ? prefs.value(QStringLiteral("AutoCompletion/autoCAction"), 3).toInt() : 0;
		settings.fromLen = std::clamp(prefs.value(QStringLiteral("AutoCompletion/triggerFromNbChar"), 1).toInt(), 1, 9);
		settings.ignoreNumbers = prefs.value(QStringLiteral("AutoCompletion/autoCIgnoreNumbers"), true).toBool();
		settings.funcParams = prefs.value(QStringLiteral("AutoCompletion/funcParams"), true).toBool();
		settings.brief = prefs.value(QStringLiteral("AutoCompletion/autoCBrief"), false).toBool();
		settings.useEnter = prefs.value(QStringLiteral("AutoCompletion/insertSelectedItemUseENTER"), true).toBool();
		settings.useTab = prefs.value(QStringLiteral("AutoCompletion/insertSelectedItemUseTAB"), true).toBool();
		return settings;
	}
};


// Words of the current document beginning with the typed prefix, excluding the
// word under completion itself — the upstream regex search of getWordArray.
inline QStringList collectWords(ScintillaEditBase &editor, const QByteArray &prefix, const QByteArray &exclude, bool ignoreCase, bool ignoreNumbers)
{
	if (ignoreNumbers && !prefix.isEmpty() && std::all_of(prefix.begin(), prefix.end(), [](char c) { return c >= '0' && c <= '9'; }))
		return {};
	QStringList result;
	QSet<QByteArray> seen;
	const qint64 length = editor.send(SCI_GETLENGTH);
	const auto ptr = reinterpret_cast<const char *>(editor.send(SCI_GETRANGEPOINTER, 0, length));
	const QByteArray text = QByteArray::fromRawData(ptr, int(length));
	const auto matches = [&](const QByteArray &word) {
		if (word.size() <= prefix.size() || !word.startsWith(prefix))
			return false;
		return true;
	};
	const auto less = [](char a, char b) { return char(::tolower((unsigned char)a)) == char(::tolower((unsigned char)b)); };
	int index = 0;
	while (index < text.size())
	{
		if (isWordDelimiter(text[index]))
		{
			++index;
			continue;
		}
		int end = index;
		while (end < text.size() && !isWordDelimiter(text[end]))
			++end;
		const QByteArray word = text.mid(index, end - index);
		bool starts = false;
		if (word.size() > prefix.size())
		{
			if (ignoreCase)
			{
				starts = true;
				for (int k = 0; k < prefix.size() && starts; ++k)
					starts = less(word[k], prefix[k]);
			}
			else
				starts = word.startsWith(prefix);
		}
		if (starts && word != exclude && !seen.contains(word)
			&& !(ignoreNumbers && std::all_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; })))
		{
			seen.insert(word);
			result.append(QString::fromUtf8(word));
		}
		index = end;
	}
	return result;
}

inline bool readOnlyOrEmpty(ScintillaEditBase &editor)
{
	return editor.send(SCI_GETREADONLY) != 0;
}

// Insensitive or sensitive ordering exactly like sortInsensitive upstream.
inline void sortWords(QStringList &words, bool insensitive)
{
	if (insensitive)
		std::stable_sort(words.begin(), words.end(), [](const QString &a, const QString &b) {
			return a.compare(b, Qt::CaseInsensitive) < 0;
		});
	else
		std::stable_sort(words.begin(), words.end());
}

// autocFunc/autocWord/autocFuncAndWord of the original showAutoComplete.
inline bool showCompletion(ScintillaEditBase &editor, const Dictionary &dict, bool functions, bool words, bool autoInsertSingle)
{
	const qint64 curPos = editor.send(SCI_GETCURRENTPOS);
	const qint64 startPos = editor.send(SCI_WORDSTARTPOSITION, curPos, 1);
	if (curPos == startPos)
		return false;
	if (functions && !words && !dict.loaded)
		return false;
	const auto length = curPos - startPos;
	if (length >= 256)
		return false;
	const QByteArray begin = editorBytes(editor, startPos, curPos);

	QStringList list;
	// Without a dictionary the function part is simply absent; in combined mode
	// the document words are still offered, like upstream with a missing API file.
	const bool haveFunctions = functions && dict.loaded;
	if (haveFunctions)
	{
		for (const QString &word : dict.words)
		{
			const bool match = dict.env.ignoreCase ? word.startsWith(QString::fromUtf8(begin), Qt::CaseInsensitive)
				: word.startsWith(QString::fromUtf8(begin), Qt::CaseSensitive);
			if (match && !list.contains(word))
				list.append(word);
		}
		if (list.isEmpty() && !words)
			return false;
	}
	if (words)
	{
		const qint64 endPos = editor.send(SCI_WORDENDPOSITION, curPos, 1);
		const QByteArray exclude = editorBytes(editor, startPos, endPos);
		QStringList found = collectWords(editor, begin, exclude, dict.env.ignoreCase,
			Settings::load().ignoreNumbers);
		for (const QString &word : found)
			if (!list.contains(word))
				list.append(word);
		if (!haveFunctions)
		{
			if (list.isEmpty())
				return false;
			sortWords(list, dict.env.ignoreCase);
		}
		else
		{
			// funcAndWord: document words appended after the API keywords in sorted order of their own.
			QStringList docWords;
			for (const QString &word : found)
				docWords.append(word);
			sortWords(docWords, dict.env.ignoreCase);
			list.clear();
			for (const QString &word : dict.words)
			{
				const bool match = dict.env.ignoreCase ? word.startsWith(QString::fromUtf8(begin), Qt::CaseInsensitive)
					: word.startsWith(QString::fromUtf8(begin), Qt::CaseSensitive);
				if (match && !list.contains(word))
					list.append(word);
			}
			for (const QString &word : docWords)
				if (!list.contains(word))
					list.append(word);
		}
	}
	if (list.isEmpty())
		return false;

	// Single-match word completion auto-inserts like the upstream autoInsert path.
	if (words && !functions && autoInsertSingle && list.size() == 1)
	{
		editor.send(SCI_SETTARGETSTART, startPos);
		editor.send(SCI_SETTARGETEND, curPos);
		const QByteArray replacement = list.first().toUtf8();
		editor.send(SCI_REPLACETARGET, replacement.size(), reinterpret_cast<sptr_t>(replacement.constData()));
		editor.send(SCI_GOTOPOS, startPos + replacement.size());
		return true;
	}

	// Scintilla's binary search compares bytes as signed char (CharacterType.cxx),
	// which is inconsistent with any correct UTF-8 ordering for non-ASCII text.
	// Ordering::Custom builds the lookup table with that same comparator, so
	// cyrillic words and paths are found reliably; display order stays ours.
	editor.send(SCI_AUTOCSETORDER, SC_ORDER_CUSTOM);
	editor.send(SCI_AUTOCSETTYPESEPARATOR, 0x1E);
	editor.send(SCI_AUTOCSETSEPARATOR, 32);
	editor.send(SCI_AUTOCSETIGNORECASE, dict.env.ignoreCase ? 1 : 0);
	editor.send(SCI_AUTOCSETCASEINSENSITIVEBEHAVIOUR, dict.env.ignoreCase ? 1 : 0);
	const QByteArray joined = list.join(u' ').toUtf8();
	editor.send(SCI_AUTOCSHOW, length, reinterpret_cast<sptr_t>(joined.constData()));
	return editor.send(SCI_AUTOCACTIVE) != 0;
}

// Linux adaptation of the upstream path completion. Windows anchors the raw path
// at the drive letter and keeps everything after it, spaces included; the port
// anchors at the start of an absolute path, ./, ../, ~/, or a quote that opens a
// string containing a slash. Anchors are valid only at line start or after
// whitespace/quote — the upstream isAllowedBeforeDriveLetter rule. Everything
// from the anchor to the caret is the raw path, so components with spaces complete
// exactly like the drive-letter form upstream.
inline bool showPathCompletion(ScintillaEditBase &editor, const QString &documentDir)
{
	const qint64 curPos = editor.send(SCI_GETCURRENTPOS);
	const qint64 line = editor.send(SCI_LINEFROMPOSITION, curPos);
	const qint64 lineStart = editor.send(SCI_POSITIONFROMLINE, line);
	QString before = QString::fromUtf8(editorBytes(editor, qMax<qint64>(lineStart, curPos - 4096), curPos));
	if (before.isEmpty())
		return false;

	// 1. Quoted form: the innermost unclosed quote whose content contains a slash.
	//    The quote itself is not part of the raw path, so the completion never
	//    touches the typed quotes, the preceding text or the suffix after the caret.
	QString raw;
	for (int q = before.size() - 1; q >= 0 && raw.isEmpty(); --q)
	{
		const QChar ch = before.at(q);
		if (ch != u'"' && ch != u'\'')
			continue;
		const QString inner = before.mid(q + 1);
		if (inner.contains(u'/') && !inner.contains(u'"') && !inner.contains(u'\''))
			raw = inner;
	}
	// 2. Unquoted form: rightmost valid anchor wins, like shell word splitting;
	//    once anchored, spaces are ordinary component characters.
	if (raw.isEmpty())
	{
		const auto validBoundary = [&](int i) {
			if (i == 0)
				return true;
			const QChar prev = before.at(i - 1);
			return prev.isSpace() || prev == u'"' || prev == u'\'';
		};
		for (int i = before.size() - 1; i >= 0; --i)
		{
			if (!validBoundary(i))
				continue;
			const QString rest = before.mid(i);
			if (rest.startsWith(u'/') || rest.startsWith(QStringLiteral("./"))
				|| rest.startsWith(QStringLiteral("../")) || rest.startsWith(QStringLiteral("~/")))
			{
				raw = rest;
				break;
			}
		}
	}
	if (raw.isEmpty() || !raw.contains(u'/'))
		return false;

	// Expand only for the listing; the typed form is the completion basis.
	QString expanded = raw;
	if (expanded.startsWith(QLatin1String("~/")))
		expanded = QDir::homePath() + expanded.mid(1);
	else if (!expanded.startsWith(u'/'))
		expanded = documentDir + u'/' + expanded;
	QString dirPart, typedDirPart;
	if (QFileInfo(expanded).isDir() && !expanded.endsWith(u'/'))
	{
		// The raw path is already an existing directory: list its content, the
		// entries carry the added trailing slash like upstream addTrailingSlash.
		dirPart = expanded;
		typedDirPart = raw + u'/';
	}
	else if (QFileInfo(expanded).isFile())
		return false; // an existing complete file offers nothing, like upstream
	else
	{
		const int slash = expanded.lastIndexOf(u'/');
		if (slash < 0)
			return false;
		dirPart = expanded.left(slash + 1);
		const int typedSlash = raw.lastIndexOf(u'/');
		if (typedSlash < 0)
			return false;
		typedDirPart = raw.left(typedSlash + 1);
	}
	const QDir dir(dirPart);
	if (!dir.exists())
		return false;
	QStringList entries;
	for (const QFileInfo &entry : dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name))
	{
		QString item = typedDirPart + entry.fileName();
		if (entry.isDir())
			item += u'/';
		entries.append(item);
		if (entries.size() >= 2000) // upstream cap for huge directories
			break;
	}
	if (entries.isEmpty())
		return false;
	editor.send(SCI_AUTOCSETORDER, SC_ORDER_CUSTOM);
	editor.send(SCI_AUTOCSETSEPARATOR, 10);
	editor.send(SCI_AUTOCSETIGNORECASE, 1);
	editor.send(SCI_AUTOCSETCASEINSENSITIVEBEHAVIOUR, 1);
	const QByteArray joined = entries.join(u'\n').toUtf8();
	editor.send(SCI_AUTOCSHOW, raw.toUtf8().size(), reinterpret_cast<sptr_t>(joined.constData()));
	editor.send(SCI_AUTOCSETSEPARATOR, 32);
	return editor.send(SCI_AUTOCACTIVE) != 0;
}

// ---- Function parameter calltips, the port of FunctionCallTip.cpp ----

struct CallTipState
{
	QString funcName;
	QList<Overload> overloads;
	int currentOverload = 0;
	int currentParam = 0;
	qint64 startPos = 0;
	bool active = false;
};

inline bool isBasicWordChar(char ch)
{
	return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
}

// Finds the function call context at the caret: name, active parameter index.
// Mirrors getCursorFunction of the original with its scope stack.
inline bool cursorFunction(ScintillaEditBase &editor, const Dictionary &dict, QString &nameOut, int &paramOut)
{
	const qint64 curPos = editor.send(SCI_GETCURRENTPOS);
	const qint64 line = editor.send(SCI_LINEFROMPOSITION, curPos);
	const qint64 startPos = editor.send(SCI_POSITIONFROMLINE, line);
	const qint64 offset = curPos - startPos;
	if (offset < 2 || offset >= 256)
		return false;
	const QByteArray text = editorBytes(editor, startPos, curPos);
	if (text.size() != offset)
		return false;

	struct Token { int start, length; bool identifier; };
	QList<Token> tokens;
	int index = 0;
	while (index < text.size())
	{
		const char ch = text[index];
		const auto additional = dict.env.additionalWordChar;
		const auto isWord = [&](char c) {
			return isBasicWordChar(c) || additional.contains(QLatin1Char(c));
		};
		if (isWord(ch))
		{
			const int begin = index;
			while (index < text.size() && isWord(text[index]))
				++index;
			tokens.append({begin, index - begin, true});
			continue;
		}
		if (ch == '"' || ch == '\'')
		{
			const char quote = ch;
			++index;
			while (index < text.size() && text[index] != quote)
				++index;
			if (index < text.size())
				++index;
			continue;
		}
		if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r')
			tokens.append({index, 1, false});
		++index;
	}

	struct Frame { int lastIdentifier = -1, lastFunctionIdentifier = -1, param = 0, scopeLevel = -1; };
	QList<Frame> stack;
	Frame current;
	int scopeLevel = 0;
	for (int t = 0; t < tokens.size(); ++t)
	{
		const Token &token = tokens.at(t);
		if (token.identifier)
		{
			current.lastIdentifier = t;
			continue;
		}
		const QChar ch = QLatin1Char(text.at(token.start));
		if (ch == dict.env.start)
		{
			++scopeLevel;
			stack.append(current);
			current.scopeLevel = scopeLevel;
			if (t > 0 && current.lastIdentifier == t - 1)
			{
				current.lastFunctionIdentifier = current.lastIdentifier;
				current.param = 0;
			}
			else
				current.lastFunctionIdentifier = -1;
		}
		else if (ch == dict.env.param && current.lastFunctionIdentifier > -1)
			++current.param;
		else if (ch == dict.env.stop)
		{
			if (scopeLevel)
				--scopeLevel;
			if (!stack.isEmpty())
				current = stack.takeLast();
			else
				current = Frame();
		}
		else if (ch == dict.env.terminal)
		{
			stack.clear();
			current = Frame();
		}
	}
	while (current.lastFunctionIdentifier == -1 && !stack.isEmpty())
		current = stack.takeLast();
	if (current.lastFunctionIdentifier < 0)
		return false;
	const Token &funcToken = tokens.at(current.lastFunctionIdentifier);
	nameOut = QString::fromUtf8(text.mid(funcToken.start, funcToken.length));
	paramOut = current.param;
	return true;
}

inline QByteArray buildCallTip(const QString &funcName, const QList<Overload> &overloads, int overload, int param,
	const Environment &env, int &highlightStart, int &highlightEnd)
{
	QString text;
	if (overloads.size() > 1)
		text += QStringLiteral("\001") + QString::number(overload + 1) + QStringLiteral(" of ") + QString::number(overloads.size()) + QStringLiteral("\002");
	const Overload &current = overloads.at(overload);
	text += current.retVal + u' ' + funcName + u' ' + env.start;
	highlightStart = highlightEnd = 0;
	for (int i = 0; i < current.params.size(); ++i)
	{
		if (i == param)
		{
			highlightStart = text.toUtf8().size();
			highlightEnd = highlightStart + current.params.at(i).toUtf8().size();
		}
		text += current.params.at(i);
		if (i < current.params.size() - 1)
			text += env.param + u' ';
	}
	text += env.stop;
	if (!current.descr.isEmpty())
		text += u'\n' + current.descr;
	return text.toUtf8();
}

// Shows or refreshes the calltip for the caret context. When the active
// parameter exceeds the overload's arity, a fitting overload takes over like upstream.
inline bool showCallTip(ScintillaEditBase &editor, const Dictionary &dict, CallTipState &state)
{
	QString name;
	int param = 0;
	if (!dict.loaded || !cursorFunction(editor, dict, name, param))
	{
		if (state.active)
		{
			editor.send(SCI_CALLTIPCANCEL);
			editor.setProperty("nppCallTipText", QVariant());
			state.active = false;
			state.currentOverload = 0;
		}
		return false;
	}
	if (!state.active || state.funcName.compare(name, dict.env.ignoreCase ? Qt::CaseInsensitive : Qt::CaseSensitive) != 0)
	{
		const auto it = dict.functions.constFind(functionKey(name, dict.env.ignoreCase));
		if (it == dict.functions.constEnd() || it.value().overloads.isEmpty())
		{
			if (state.active)
			{
				editor.send(SCI_CALLTIPCANCEL);
				state.active = false;
			}
			return false;
		}
		state.funcName = name;
		state.overloads = it.value().overloads;
		state.currentOverload = 0;
	}
	state.currentParam = param;
	// Overload arity correction of the original showCalltip.
	if (state.currentOverload < state.overloads.size() && param >= state.overloads.at(state.currentOverload).params.size())
		for (int i = 0; i < state.overloads.size(); ++i)
			if (param < state.overloads.at(i).params.size())
			{
				state.currentOverload = i;
				break;
			}
	if (state.currentOverload >= state.overloads.size())
		state.currentOverload = state.overloads.size() - 1;

	int highlightStart = 0, highlightEnd = 0;
	const QByteArray tip = buildCallTip(state.funcName, state.overloads, state.currentOverload, param, dict.env, highlightStart, highlightEnd);
	if (!state.active)
		state.startPos = editor.send(SCI_GETCURRENTPOS);
	else
		editor.send(SCI_CALLTIPCANCEL);
	editor.send(SCI_CALLTIPSHOW, state.startPos, reinterpret_cast<sptr_t>(tip.constData()));
	if (highlightEnd > highlightStart)
		editor.send(SCI_CALLTIPSETHLT, highlightStart, highlightEnd);
	editor.setProperty("nppCallTipText", QString::fromUtf8(tip));
	editor.setProperty("nppCallTipHighlight", QString::number(highlightStart) + u':' + QString::number(highlightEnd));
	state.active = true;
	return true;
}

inline bool callTipNavigate(ScintillaEditBase &editor, const Dictionary &dict, CallTipState &state, bool next)
{
	if (!state.active || editor.send(SCI_CALLTIPACTIVE) == 0 || state.overloads.size() < 2)
		return false;
	const int count = state.overloads.size();
	state.currentOverload = next ? (state.currentOverload + 1) % count
		: (state.currentOverload > 0 ? state.currentOverload - 1 : count - 1);
	int highlightStart = 0, highlightEnd = 0;
	const QByteArray tip = buildCallTip(state.funcName, state.overloads, state.currentOverload, state.currentParam, dict.env, highlightStart, highlightEnd);
	editor.send(SCI_CALLTIPCANCEL);
	editor.send(SCI_CALLTIPSHOW, state.startPos, reinterpret_cast<sptr_t>(tip.constData()));
	if (highlightEnd > highlightStart)
		editor.send(SCI_CALLTIPSETHLT, highlightStart, highlightEnd);
	editor.setProperty("nppCallTipText", QString::fromUtf8(tip));
	editor.setProperty("nppCallTipHighlight", QString::number(highlightStart) + u':' + QString::number(highlightEnd));
	return true;
}

inline bool isWordCharacter(int ch)
{
	return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch >= 0x80;
}

// The update() of the original CHARADDED handler: the calltip reacts to typed
// characters first, then word characters may trigger the completion lists.
inline bool charAdded(ScintillaEditBase &editor, const Dictionary &dict, CallTipState &state, int ch, const Settings &settings)
{
	if (!ch)
		return false;
	if (state.active && editor.send(SCI_CALLTIPACTIVE) == 0)
		state.active = false;
	// The calltip consumes brackets/separators even when autocomplete is off,
	// exactly like the original update() when function parameters are enabled.
	// The upstream gate is the calltip's actual visibility, not the cached flag:
	// content resets and external cancellation must not keep the feature alive.
	if (settings.funcParams || editor.send(SCI_CALLTIPACTIVE) != 0)
	{
		const QChar qc = QLatin1Char(char(ch));
		if (qc == dict.env.start || qc == dict.env.param || qc == dict.env.stop
			|| (state.active && isWordCharacter(ch)))
		{
			if (showCallTip(editor, dict, state))
				return false;
		}
		else if (state.active && (ch == 8 || qc == dict.env.terminal))
			showCallTip(editor, dict, state); // backspace/terminal refresh or cancel
	}
	if (settings.action == 0 || !isWordCharacter(ch))
		return false;
	if (!settings.brief && editor.send(SCI_AUTOCACTIVE) != 0)
		return false; // Scintilla filters an already visible list, like upstream
	const qint64 curPos = editor.send(SCI_GETCURRENTPOS);
	const qint64 startPos = editor.send(SCI_WORDSTARTPOSITION, curPos, 1);
	if (curPos - startPos < settings.fromLen)
		return false;
	switch (settings.action)
	{
		case 1: // func only
			return showCompletion(editor, dict, true, false, false);
		case 2: // word only
			return showCompletion(editor, dict, false, true, false);
		case 3: // both
			return showCompletion(editor, dict, true, true, false);
	}
	return false;
}
}
