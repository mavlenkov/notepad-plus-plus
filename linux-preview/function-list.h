#pragma once

// Port of PowerEditor/src/WinControls/FunctionList: the Function List panel
// driven by the SAME shipped parser definitions as the original — the XML
// files of PowerEditor/installer/functionList with their schema (parser /
// classRange / function / nameExpr chains, commentExpr zones, open/close
// symbols), the overrideMap.xml association layer and the user-directory
// priority of FunctionParsersManager::getParser. Nothing here is a hardcoded
// per-language regex set: every expression comes from the loaded XML at
// runtime, and the search engine is Scintilla's own regex target search
// (SCFIND_REGEXP | SCFIND_POSIX | SCFIND_REGEXP_DOTMATCHESNL), exactly the
// upstream mechanism — the parse never writes to the document, so user bytes,
// the dirty flag and the undo history are untouched by construction.
//
// Behaviour ported from functionListPanel.cpp: root item labelled with the
// buffer file name, class nodes grouped by first appearance, leaves carrying
// the byte position of the function NAME (parseSubLevel narrowing chains),
// case-insensitive flat leaf filter in a separate result tree, A-Z sort
// toggle against document-order custom sorting, manual reload, per-file
// folding/search/sort state, Enter and double-click navigation to the
// declaration (scrollPosToCenter of the original) with focus returned to the
// editor, Enter on a node toggling its expansion.

#include "ScintillaEditBase.h"
#include "BoostRegexSearch.h"
#include "encodings.h"
#include "languages.h"
#include "ui-language.h"

#include <QDockWidget>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QSettings>
#include <QStringDecoder>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>
#include <locale>
#include <unordered_map>
#include <memory>
#include <vector>

namespace NppFunctionList
{

struct Found
{
	QByteArray data, data2;
	sptr_t pos = -1, pos2 = -1;
};

using Zone = std::pair<size_t, size_t>;

// The Windows build of the vendored boost engine selects w32_regex_traits:
// GetStringTypeExW classifies letters and decimal digits of every script, so
// the \w atoms of the shipped parser XML match Cyrillic, Greek, CJK and other
// alphabets there. On Linux boost selects cpp_regex_traits instead, whose
// classification comes from std::ctype<wchar_t> of the active C++ locale —
// the default "C" locale knows ASCII only. This facet supplies the Unicode
// classification of the original engine through Qt's Unicode tables without
// touching scintilla/, lexilla/ or boostregex. It is installed only for the
// synchronous duration of a Function List parse, so every parser regex is
// compiled and matched with the same character classes the Windows editor
// uses while the rest of the process keeps its ordinary locale.
class UnicodeCtype final : public std::ctype<wchar_t>
{
protected:
	bool do_is(mask m, char_type c) const override
	{
		const char32_t u = static_cast<char32_t>(c);
		// libstdc++ composes alnum and graph from the alpha/digit/punct
		// bits instead of giving them independent bits. Build the same
		// classification mask first, then intersect it with the requested
		// mask; testing composite constants one by one would make every
		// printable punctuation character pass an alpha-only query.
		mask value = 0;
		if (QChar::isLetter(u))
			value |= alpha;
		if (QChar::isDigit(u))
			value |= digit;
		if (QChar::isLower(u))
			value |= lower;
		if (QChar::isUpper(u) || QChar::isTitleCase(u))
			value |= upper;
		if (QChar::isPunct(u) || QChar::isSymbol(u))
			value |= punct;
		if (QChar::isPrint(u))
			value |= print;
		if (QChar::isSpace(u))
			value |= space;
		if (QChar::category(u) == QChar::Other_Control)
			value |= cntrl;
		if ((u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F'))
			value |= xdigit;
		if (u == ' ' || u == '\t')
			value |= blank;
		return (value & m) != 0;
	}

	const char_type *do_scan_is(mask m, const char_type *lo, const char_type *hi) const override
	{
		while (lo != hi && !do_is(m, *lo))
			++lo;
		return lo;
	}

	const char_type *do_scan_not(mask m, const char_type *lo, const char_type *hi) const override
	{
		while (lo != hi && do_is(m, *lo))
			++lo;
		return lo;
	}

	char_type do_toupper(char_type c) const override
	{
		const char32_t converted = QChar::toUpper(static_cast<char32_t>(c));
		return converted <= 0x10ffff ? static_cast<char_type>(converted) : c;
	}

	const char_type *do_toupper(char_type *lo, const char_type *hi) const override
	{
		for (; lo != hi; ++lo)
			*lo = do_toupper(*lo);
		return hi;
	}

	char_type do_tolower(char_type c) const override
	{
		const char32_t converted = QChar::toLower(static_cast<char32_t>(c));
		return converted <= 0x10ffff ? static_cast<char_type>(converted) : c;
	}

	const char_type *do_tolower(char_type *lo, const char_type *hi) const override
	{
		for (; lo != hi; ++lo)
			*lo = do_tolower(*lo);
		return hi;
	}

	char_type do_widen(char c) const override
	{
		return static_cast<unsigned char>(c);
	}

	const char *do_widen(const char *lo, const char *hi, char_type *dest) const override
	{
		while (lo != hi)
			*dest++ = do_widen(*lo++);
		return hi;
	}

	char do_narrow(char_type c, char dfault) const override
	{
		return c <= 0xff ? static_cast<char>(c) : dfault;
	}

	const char_type *do_narrow(const char_type *lo, const char_type *hi, char dfault, char *dest) const override
	{
		while (lo != hi)
			*dest++ = do_narrow(*lo++, dfault);
		return hi;
	}
};

class RegexUnicodeLocaleScope final
{
public:
	RegexUnicodeLocaleScope()
		: _previous(std::locale::global(regexLocale()))
	{}
	~RegexUnicodeLocaleScope()
	{
		std::locale::global(_previous);
	}

private:
	static std::locale regexLocale()
	{
		static const std::locale locale(std::locale::classic(), new UnicodeCtype);
		return locale;
	}
	std::locale _previous;
};

inline void searchFlags(ScintillaEditBase *editor)
{
	editor->send(SCI_SETSEARCHFLAGS, SCFIND_REGEXP | SCFIND_POSIX | SCFIND_REGEXP_DOTMATCHESNL);
}

inline sptr_t searchInTarget(ScintillaEditBase *editor, const QByteArray &pattern, size_t begin, size_t end)
{
	editor->send(SCI_SETTARGETRANGE, static_cast<sptr_t>(begin), static_cast<sptr_t>(end));
	return editor->sends(SCI_SEARCHINTARGET, pattern.size(), pattern.constData());
}

// getGenericText of the original with its fixed 1024-byte buffer: longer
// matches are truncated exactly like upstream.
inline QByteArray genericText(ScintillaEditBase *editor, sptr_t start, sptr_t end)
{
	if (end <= start)
		return {};
	const sptr_t capped = qMin<sptr_t>(end - start, 1023);
	QByteArray bytes(static_cast<int>(capped) + 1, '\0');
	Sci_TextRangeFull range{{start, start + capped}, bytes.data()};
	editor->send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
	bytes.chop(1);
	return bytes;
}

inline bool isInZones(sptr_t pos, const std::vector<Zone> &zones)
{
	if (pos < 0)
		return false;
	for (const auto &zone : zones)
		if (static_cast<size_t>(pos) >= zone.first && static_cast<size_t>(pos) < zone.second)
			return true;
	return false;
}

class FunctionParser
{
public:
	FunctionParser(const QByteArray &id, const QByteArray &displayName, const QByteArray &commentExpr, const QByteArray &functionExpr,
		const std::vector<QByteArray> &functionNameExprArray, const std::vector<QByteArray> &classNameExprArray)
		: _id(id), _displayName(displayName), _commentExpr(commentExpr), _functionExpr(functionExpr),
		_functionNameExprArray(functionNameExprArray), _classNameExprArray(classNameExprArray)
	{}
	virtual ~FunctionParser() = default;

	virtual void parse(std::vector<Found> &foundInfos, size_t begin, size_t end, ScintillaEditBase *editor, const QByteArray &classStructName = {}) = 0;

	void funcParse(std::vector<Found> &foundInfos, size_t begin, size_t end, ScintillaEditBase *editor,
		const QByteArray &classStructName = {}, const std::vector<Zone> *commentZones = nullptr)
	{
		if (begin >= end || _functionExpr.isEmpty())
			return;

		searchFlags(editor);
		sptr_t targetStart = searchInTarget(editor, _functionExpr, begin, end);
		while (targetStart >= 0)
		{
			targetStart = editor->send(SCI_GETTARGETSTART);
			const sptr_t targetEnd = editor->send(SCI_GETTARGETEND);
			if (targetEnd > static_cast<sptr_t>(end))
				break;
			const size_t foundTextLen = targetEnd - targetStart;
			if (static_cast<size_t>(targetStart) + foundTextLen == end)
				break;

			Found fi;
			if (_functionNameExprArray.empty() && _classNameExprArray.empty())
			{
				fi.data = genericText(editor, targetStart, targetEnd);
				fi.pos = targetStart;
			}
			else
			{
				sptr_t foundPos = -1;
				if (!_functionNameExprArray.empty())
				{
					fi.data = parseSubLevel(targetStart, targetEnd, _functionNameExprArray, foundPos, editor);
					fi.pos = foundPos;
				}
				if (!classStructName.isEmpty())
				{
					fi.data2 = classStructName;
					fi.pos2 = -1;
				}
				else if (!_classNameExprArray.empty())
				{
					fi.data2 = parseSubLevel(targetStart, targetEnd, _classNameExprArray, foundPos, editor);
					fi.pos2 = foundPos;
				}
			}

			if (fi.pos != -1 || fi.pos2 != -1)
			{
				if (commentZones)
				{
					if (!isInZones(fi.pos, *commentZones) && !isInZones(fi.pos2, *commentZones))
						foundInfos.push_back(fi);
				}
				else
					foundInfos.push_back(fi);
			}

			begin = targetStart + foundTextLen;
			targetStart = searchInTarget(editor, _functionExpr, begin, end);
		}
	}

	void getCommentZones(std::vector<Zone> &commentZone, size_t begin, size_t end, ScintillaEditBase *editor)
	{
		if (begin >= end || _commentExpr.isEmpty())
			return;
		searchFlags(editor);
		sptr_t targetStart = searchInTarget(editor, _commentExpr, begin, end);
		while (targetStart >= 0)
		{
			targetStart = editor->send(SCI_GETTARGETSTART);
			const sptr_t targetEnd = editor->send(SCI_GETTARGETEND);
			if (targetEnd > static_cast<sptr_t>(end))
				break;
			commentZone.emplace_back(static_cast<size_t>(targetStart), static_cast<size_t>(targetEnd));
			const sptr_t foundTextLen = targetEnd - targetStart;
			if (targetStart + foundTextLen == static_cast<sptr_t>(end))
				break;
			begin = targetStart + foundTextLen;
			targetStart = searchInTarget(editor, _commentExpr, begin, end);
		}
	}

	static void getInvertZones(std::vector<Zone> &destZones, const std::vector<Zone> &sourceZones, size_t begin, size_t end)
	{
		if (sourceZones.empty())
		{
			destZones.emplace_back(begin, end);
			return;
		}
		if (begin < sourceZones[0].first)
			destZones.emplace_back(begin, sourceZones[0].first - 1);
		size_t i = 0;
		for (size_t len = sourceZones.size() - 1; i < len; ++i)
		{
			const size_t newBegin = sourceZones[i].second + 1;
			const size_t newEnd = sourceZones[i + 1].first - 1;
			if (newBegin < newEnd)
				destZones.emplace_back(newBegin, newEnd);
		}
		const size_t lastBegin = sourceZones[i].second + 1;
		if (lastBegin < end)
			destZones.emplace_back(lastBegin, end);
	}

	static QByteArray parseSubLevel(size_t begin, size_t end, std::vector<QByteArray> dataToSearch, sptr_t &foundPos, ScintillaEditBase *editor)
	{
		if (begin >= end)
		{
			foundPos = -1;
			return {};
		}
		if (dataToSearch.empty())
			return {};
		searchFlags(editor);
		const sptr_t targetStart = searchInTarget(editor, dataToSearch[0], begin, end);
		if (targetStart < 0)
		{
			foundPos = -1;
			return {};
		}
		const sptr_t targetEnd = editor->send(SCI_GETTARGETEND);
		if (dataToSearch.size() >= 2)
		{
			dataToSearch.erase(dataToSearch.begin());
			return parseSubLevel(targetStart, targetEnd, dataToSearch, foundPos, editor);
		}
		foundPos = targetStart;
		return genericText(editor, targetStart, targetEnd);
	}

protected:
	QByteArray _id, _displayName, _commentExpr, _functionExpr;
	std::vector<QByteArray> _functionNameExprArray, _classNameExprArray;
};

class FunctionZoneParser : public FunctionParser
{
public:
	FunctionZoneParser(const QByteArray &id, const QByteArray &displayName, const QByteArray &commentExpr, const QByteArray &rangeExpr,
		const QByteArray &openSymbole, const QByteArray &closeSymbole, const std::vector<QByteArray> &classNameExprArray,
		const QByteArray &functionExpr, const std::vector<QByteArray> &functionNameExprArray)
		: FunctionParser(id, displayName, commentExpr, functionExpr, functionNameExprArray, classNameExprArray),
		_rangeExpr(rangeExpr), _openSymbole(openSymbole), _closeSymbole(closeSymbole)
	{}

	void parse(std::vector<Found> &foundInfos, size_t begin, size_t end, ScintillaEditBase *editor, const QByteArray &classStructName = {}) override
	{
		std::vector<Zone> classZones, commentZones, nonCommentZones;
		getCommentZones(commentZones, begin, end, editor);
		getInvertZones(nonCommentZones, commentZones, begin, end);
		for (const auto &zone : nonCommentZones)
			classParse(foundInfos, classZones, commentZones, zone.first, zone.second, editor, classStructName);
	}

protected:
	static size_t getBodyClosePos(size_t begin, const QByteArray &bodyOpenSymbol, const QByteArray &bodyCloseSymbol,
		const std::vector<Zone> &commentZones, ScintillaEditBase *editor)
	{
		size_t cntOpen = 1;
		const size_t docLen = editor->send(SCI_GETLENGTH);
		if (begin >= docLen)
			return docLen;
		const QByteArray exprToSearch = "(" + bodyOpenSymbol + "|" + bodyCloseSymbol + ")";
		searchFlags(editor);
		sptr_t targetStart = searchInTarget(editor, exprToSearch, begin, docLen);
		sptr_t targetEnd = 0;
		do
		{
			if (targetStart >= 0)
			{
				targetEnd = editor->send(SCI_GETTARGETEND);
				if (!isInZones(targetStart, commentZones))
				{
					const sptr_t tmpStart = searchInTarget(editor, bodyOpenSymbol, targetStart, targetEnd);
					if (tmpStart >= 0)
						++cntOpen;
					else
						--cntOpen;
				}
			}
			else
			{
				cntOpen = 0;
				targetEnd = begin;
			}
			targetStart = searchInTarget(editor, exprToSearch, targetEnd, docLen);
		} while (cntOpen);
		return targetEnd;
	}

	void classParse(std::vector<Found> &foundInfos, std::vector<Zone> &scannedZones, const std::vector<Zone> &commentZones,
		size_t begin, size_t end, ScintillaEditBase *editor, const QByteArray &)
	{
		if (begin >= end)
			return;
		searchFlags(editor);
		sptr_t targetStart = searchInTarget(editor, _rangeExpr, begin, end);
		while (targetStart >= 0)
		{
			sptr_t targetEnd = editor->send(SCI_GETTARGETEND);
			sptr_t foundPos = 0;
			const QByteArray subLevelClassStructName = parseSubLevel(targetStart, targetEnd, _classNameExprArray, foundPos, editor);
			if (!_openSymbole.isEmpty() && !_closeSymbole.isEmpty())
				targetEnd = static_cast<sptr_t>(getBodyClosePos(targetEnd, _openSymbole, _closeSymbole, commentZones, editor));
			if (targetEnd > static_cast<sptr_t>(end))
				break;
			scannedZones.emplace_back(static_cast<size_t>(targetStart), static_cast<size_t>(targetEnd));
			const size_t foundTextLen = targetEnd - targetStart;
			if (static_cast<size_t>(targetStart) + foundTextLen == end)
				break;
			if (!isInZones(targetStart, commentZones))
				funcParse(foundInfos, targetStart, targetEnd, editor, subLevelClassStructName, &commentZones);
			begin = targetStart + foundTextLen;
			targetStart = searchInTarget(editor, _rangeExpr, begin, end);
		}
	}

private:
	QByteArray _rangeExpr, _openSymbole, _closeSymbole;
};

class FunctionUnitParser : public FunctionParser
{
public:
	FunctionUnitParser(const QByteArray &id, const QByteArray &displayName, const QByteArray &commentExpr, const QByteArray &mainExpr,
		const std::vector<QByteArray> &functionNameExprArray, const std::vector<QByteArray> &classNameExprArray)
		: FunctionParser(id, displayName, commentExpr, mainExpr, functionNameExprArray, classNameExprArray)
	{}

	void parse(std::vector<Found> &foundInfos, size_t begin, size_t end, ScintillaEditBase *editor, const QByteArray &classStructName = {}) override
	{
		std::vector<Zone> commentZones, nonCommentZones;
		getCommentZones(commentZones, begin, end, editor);
		getInvertZones(nonCommentZones, commentZones, begin, end);
		for (const auto &zone : nonCommentZones)
			funcParse(foundInfos, zone.first, zone.second, editor, classStructName);
	}
};

class FunctionMixParser : public FunctionZoneParser
{
public:
	FunctionMixParser(const QByteArray &id, const QByteArray &displayName, const QByteArray &commentExpr, const QByteArray &rangeExpr,
		const QByteArray &openSymbole, const QByteArray &closeSymbole, const std::vector<QByteArray> &classNameExprArray,
		const QByteArray &functionExpr, const std::vector<QByteArray> &functionNameExprArray, std::unique_ptr<FunctionUnitParser> funcUnitParser)
		: FunctionZoneParser(id, displayName, commentExpr, rangeExpr, openSymbole, closeSymbole, classNameExprArray, functionExpr, functionNameExprArray),
		_funcUnitParser(std::move(funcUnitParser))
	{}

	void parse(std::vector<Found> &foundInfos, size_t begin, size_t end, ScintillaEditBase *editor, const QByteArray &classStructName = {}) override
	{
		std::vector<Zone> commentZones, scannedZones, nonScannedZones;
		getCommentZones(commentZones, begin, end, editor);
		classParse(foundInfos, scannedZones, commentZones, begin, end, editor, classStructName);
		for (const auto &zone : scannedZones)
		{
			std::vector<Zone> temp;
			classParse(foundInfos, temp, commentZones, zone.first, zone.second, editor, classStructName);
		}
		getInvertZones(nonScannedZones, scannedZones, begin, end);
		if (_funcUnitParser)
			for (const auto &zone : nonScannedZones)
				_funcUnitParser->funcParse(foundInfos, zone.first, zone.second, editor, classStructName, &commentZones);
	}

private:
	std::unique_ptr<FunctionUnitParser> _funcUnitParser;
};


// tinyxml2 of the original preserves whitespace inside attribute values
// verbatim, and the shipped parser definitions RELY on it: their (?x) regexes
// use # comments terminated by literal newlines inside the attribute. QDom
// applies the XML attribute-value normalization (newline/tab -> space) which
// would extend the first # comment over the whole remainder of the pattern.
// Encoding the literal whitespace as character references before parsing is
// exempt from that normalization per the XML specification, so the loaded
// expressions are byte-identical to what the original engine compiles.
static QByteArray xmlWithAttributeWhitespacePreserved(const QByteArray &xml)
{
	QByteArray out;
	out.reserve(xml.size() + xml.size() / 4);
	enum State { Text, Tag, Quote, Comment, Cdata, Pi } state = Text;
	char quote = 0;
	for (qsizetype i = 0; i < xml.size(); ++i)
	{
		const char c = xml[i];
		switch (state)
		{
		case Text:
			if (c == '<')
			{
				if (xml.mid(i, 4) == "<!--") state = Comment;
				else if (xml.mid(i, 9) == "<![CDATA[") state = Cdata;
				else if (xml.mid(i, 2) == "<?") state = Pi;
				else state = Tag;
			}
			out += c;
			break;
		case Tag:
			if (c == '"' || c == '\'')
			{
				state = Quote;
				quote = c;
			}
			else if (c == '>')
				state = Text;
			out += c;
			break;
		case Quote:
			if (c == quote)
				state = Tag;
			if (c == '\n') out += "&#10;";
			else if (c == '\r') out += "&#13;";
			else if (c == '\t') out += "&#9;";
			else out += c;
			if (c == quote)
				state = Tag;
			break;
		case Comment:
			out += c;
			if (c == '>' && xml.mid(i - 2, 3) == "-->")
				state = Text;
			break;
		case Cdata:
			out += c;
			if (c == '>' && xml.mid(i - 2, 3) == "]]>")
				state = Text;
			break;
		case Pi:
			out += c;
			if (c == '>' && i > 0 && xml[i - 1] == '?')
				state = Text;
			break;
		}
	}
	return out;
}

// The XML layer of FunctionParsersManager: parser definitions loaded at
// runtime with the upstream schema, overrideMap.xml associations keyed by
// langID, the user profile functionList directory taking priority over the
// installed one, and the compiled-in fallback to the language's own xml name.
class ParsersManager
{
public:
	ParsersManager(const QString &userDir, const QString &installedDir)
		: _userDir(userDir), _installedDir(installedDir)
	{
		if (!readOverrideMap(_userDir) && _userDir != _installedDir)
			readOverrideMap(_installedDir);
	}

	bool hasParser(int langId)
	{
		return parserFor(langId) != nullptr;
	}

	bool parse(std::vector<Found> &out, int langId, ScintillaEditBase *editor)
	{
		FunctionParser *parser = parserFor(langId);
		if (!parser)
			return false;
		const RegexUnicodeLocaleScope unicodeClasses;
		const size_t length = editor->send(SCI_GETLENGTH);
		parser->parse(out, 0, length, editor);
		return true;
	}

	// Where the definition of this language would be loaded from — exposed for
	// diagnostics and tests proving the user directory priority.
	QString sourcePath(int langId)
	{
		const QString file = fileNameFor(langId);
		if (file.isEmpty())
			return {};
		if (QFileInfo::exists(_userDir + '/' + file))
			return _userDir + '/' + file;
		if (QFileInfo::exists(_installedDir + '/' + file))
			return _installedDir + '/' + file;
		return {};
	}

private:
	QString _userDir, _installedDir;
	QHash<int, QString> _overrides; // langID -> xml file name of overrideMap.xml
	std::unordered_map<int, std::unique_ptr<FunctionParser>> _cache;
	QHash<int, bool> _missing;

	bool readOverrideMap(const QString &dir)
	{
		QFile file(dir + QStringLiteral("/overrideMap.xml"));
		if (!file.open(QIODevice::ReadOnly))
			return false;
		QDomDocument doc;
		if (!doc.setContent(xmlWithAttributeWhitespacePreserved(file.readAll())))
			return false;
		const auto associations = doc.documentElement().firstChildElement(QStringLiteral("functionList")).firstChildElement(QStringLiteral("associationMap"));
		for (auto node = associations.firstChildElement(QStringLiteral("association")); !node.isNull(); node = node.nextSiblingElement(QStringLiteral("association")))
		{
			bool ok = false;
			const int langId = node.attribute(QStringLiteral("langID")).toInt(&ok);
			const QString id = node.attribute(QStringLiteral("id"));
			if (ok && langId >= 0 && !id.isEmpty())
				_overrides.insert(langId, id);
		}
		return true;
	}

	QString fileNameFor(int langId) const
	{
		if (_overrides.contains(langId))
			return _overrides.value(langId);
		const QString base = Languages::nameForLangType(langId);
		return base.isEmpty() ? QString() : base + QStringLiteral(".xml");
	}

	static bool zoneParameters(const QDomElement &classRangeParser, QByteArray &mainExpr, QByteArray &openSymbole, QByteArray &closeSymbole,
		std::vector<QByteArray> &classNameExprArray, QByteArray &functionExpr, std::vector<QByteArray> &functionNameExprArray)
	{
		mainExpr = classRangeParser.attribute(QStringLiteral("mainExpr")).toUtf8();
		if (mainExpr.isEmpty())
			return false;
		openSymbole = classRangeParser.attribute(QStringLiteral("openSymbole")).toUtf8();
		closeSymbole = classRangeParser.attribute(QStringLiteral("closeSymbole")).toUtf8();
		const auto classNameParser = classRangeParser.firstChildElement(QStringLiteral("className"));
		if (!classNameParser.isNull())
			for (auto child = classNameParser.firstChildElement(QStringLiteral("nameExpr")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("nameExpr")))
			{
				const QByteArray expr = child.attribute(QStringLiteral("expr")).toUtf8();
				if (!expr.isEmpty())
					classNameExprArray.push_back(expr);
			}
		const auto functionParser = classRangeParser.firstChildElement(QStringLiteral("function"));
		if (functionParser.isNull())
			return false;
		functionExpr = functionParser.attribute(QStringLiteral("mainExpr")).toUtf8();
		if (functionExpr.isEmpty())
			return false;
		const auto functionNameParser = functionParser.firstChildElement(QStringLiteral("functionName"));
		if (!functionNameParser.isNull())
			for (auto child = functionNameParser.firstChildElement(QStringLiteral("funcNameExpr")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("funcNameExpr")))
			{
				const QByteArray expr = child.attribute(QStringLiteral("expr")).toUtf8();
				if (!expr.isEmpty())
					functionNameExprArray.push_back(expr);
			}
		return true;
	}

	static bool unitParameters(const QDomElement &functionParser, QByteArray &mainExpr,
		std::vector<QByteArray> &functionNameExprArray, std::vector<QByteArray> &classNameExprArray)
	{
		mainExpr = functionParser.attribute(QStringLiteral("mainExpr")).toUtf8();
		if (mainExpr.isEmpty())
			return false;
		const auto functionNameParser = functionParser.firstChildElement(QStringLiteral("functionName"));
		if (!functionNameParser.isNull())
			for (auto child = functionNameParser.firstChildElement(QStringLiteral("nameExpr")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("nameExpr")))
			{
				const QByteArray expr = child.attribute(QStringLiteral("expr")).toUtf8();
				if (!expr.isEmpty())
					functionNameExprArray.push_back(expr);
			}
		const auto classNameParser = functionParser.firstChildElement(QStringLiteral("className"));
		if (!classNameParser.isNull())
			for (auto child = classNameParser.firstChildElement(QStringLiteral("nameExpr")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("nameExpr")))
			{
				const QByteArray expr = child.attribute(QStringLiteral("expr")).toUtf8();
				if (!expr.isEmpty())
					classNameExprArray.push_back(expr);
			}
		return true;
	}

	std::unique_ptr<FunctionParser> loadFile(const QString &path)
	{
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
			return nullptr;
		QDomDocument doc;
		if (!doc.setContent(xmlWithAttributeWhitespacePreserved(file.readAll())))
			return nullptr;
		const auto root = doc.documentElement().firstChildElement(QStringLiteral("functionList"));
		const auto parserRoot = root.firstChildElement(QStringLiteral("parser"));
		if (parserRoot.isNull())
			return nullptr;
		const QByteArray id = parserRoot.attribute(QStringLiteral("id")).toUtf8();
		const QByteArray displayName = parserRoot.attribute(QStringLiteral("displayName")).toUtf8();
		const QByteArray commentExpr = parserRoot.attribute(QStringLiteral("commentExpr")).toUtf8();

		const auto classRangeParser = parserRoot.firstChildElement(QStringLiteral("classRange"));
		const auto functionParser = parserRoot.firstChildElement(QStringLiteral("function"));
		QByteArray rangeExpr, openSymbole, closeSymbole, classFunctionExpr;
		std::vector<QByteArray> classNameExprArray, classFunctionNameExprArray;
		bool zoneValid = false;
		if (!classRangeParser.isNull())
			zoneValid = zoneParameters(classRangeParser, rangeExpr, openSymbole, closeSymbole, classNameExprArray, classFunctionExpr, classFunctionNameExprArray);

		QByteArray unitExpr;
		std::vector<QByteArray> unitNameExprArray, unitClassNameExprArray;
		bool unitValid = false;
		if (!functionParser.isNull())
			unitValid = unitParameters(functionParser, unitExpr, unitNameExprArray, unitClassNameExprArray);

		// loadFuncListFromXmlTree of the original branches on the EXISTENCE of
		// the elements, not on parameter validity: classRange + top-level
		// function build the mix parser, classRange alone the zone parser,
		// otherwise the unit parser of the top-level function.
		Q_UNUSED(zoneValid);
		Q_UNUSED(unitValid);
		if (!classRangeParser.isNull() && !functionParser.isNull())
		{
			auto unit = std::make_unique<FunctionUnitParser>(id, displayName, commentExpr, unitExpr, unitNameExprArray, unitClassNameExprArray);
			return std::make_unique<FunctionMixParser>(id, displayName, commentExpr, rangeExpr, openSymbole, closeSymbole,
				classNameExprArray, classFunctionExpr, classFunctionNameExprArray, std::move(unit));
		}
		if (!classRangeParser.isNull())
			return std::make_unique<FunctionZoneParser>(id, displayName, commentExpr, rangeExpr, openSymbole, closeSymbole,
				classNameExprArray, classFunctionExpr, classFunctionNameExprArray);
		if (!functionParser.isNull())
			return std::make_unique<FunctionUnitParser>(id, displayName, commentExpr, unitExpr, unitNameExprArray, unitClassNameExprArray);
		return nullptr;
	}

	FunctionParser *parserFor(int langId)
	{
		if (auto it = _cache.find(langId); it != _cache.end())
			return it->second.get();
		if (_missing.contains(langId))
			return nullptr;
		const QString file = fileNameFor(langId);
		if (!file.isEmpty())
		{
			// The user directory first, exactly like getParser of the original.
			for (const QString &dir : {_userDir, _installedDir})
			{
				if (dir.isEmpty())
					continue;
				const QString path = dir + '/' + file;
				if (!QFileInfo::exists(path))
					continue;
				if (auto parser = loadFile(path))
				{
					auto *raw = parser.get();
					_cache.emplace(langId, std::move(parser));
					return raw;
				}
			}
		}
		_missing.insert(langId, true);
		return nullptr;
	}
};

// The docked panel of functionListPanel.cpp: toolbar with the filter field,
// the sort check button, the reload button and the preferences menu holding
// the initial-sort option, then the main tree and the flat filter-result
// tree of the original pair.
class FunctionListPanel final : public QDockWidget
{
public:
	// One item role: the byte position of the function name in the document,
	// or -1 for the root. Class nodes carry the position of their first leaf,
	// exactly the lParam assignment of the upstream addEntry.
	static constexpr int PositionRole = Qt::UserRole;
	static constexpr int KindRole = Qt::UserRole + 1;

	FunctionListPanel(QWidget *parent, ParsersManager *manager,
		std::function<ScintillaEditBase *()> activeEditor,
		std::function<int()> activeLangType,
		std::function<QString()> activePath,
		std::function<QString()> activeName,
		std::function<unsigned()> activeEncoding)
		: QDockWidget(NppUiLanguage::panel("FunctionList", "PanelTitle"), parent), _manager(manager),
		_activeEditor(std::move(activeEditor)), _activeLangType(std::move(activeLangType)),
		_activePath(std::move(activePath)), _activeName(std::move(activeName)), _activeEncoding(std::move(activeEncoding))
	{
		setObjectName(QStringLiteral("functionList"));
		auto *body = new QWidget(this);
		auto *layout = new QVBoxLayout(body);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(0);

		_toolbar = new QToolBar(body);
		_toolbar->setObjectName(QStringLiteral("functionListToolbar"));
		_toolbar->setMovable(false);
		_toolbar->setFloatable(false);
		_toolbar->setIconSize(QSize(14, 14));
		_filter = new QLineEdit(_toolbar);
		_filter->setObjectName(QStringLiteral("functionListFilter"));
		_filter->setClearButtonEnabled(true);
		_toolbar->addWidget(_filter);
		_sort = _toolbar->addAction(NppUiLanguage::panel("FunctionList", "SortTip"));
		_sort->setObjectName(QStringLiteral("functionListSort"));
		_sort->setCheckable(true);
		_reload = _toolbar->addAction(NppUiLanguage::panel("FunctionList", "ReloadTip"));
		_reload->setObjectName(QStringLiteral("functionListReload"));
		auto *preferences = new QToolButton(_toolbar);
		preferences->setObjectName(QStringLiteral("functionListPreferences"));
		preferences->setText(NppUiLanguage::panel("FunctionList", "PreferencesTip"));
		preferences->setPopupMode(QToolButton::InstantPopup);
		auto *menu = new QMenu(preferences);
		_initialSort = menu->addAction(NppUiLanguage::panel("FunctionList", "PreferencesInitialSort"));
		_initialSort->setObjectName(QStringLiteral("functionListInitialSort"));
		_initialSort->setCheckable(true);
		preferences->setMenu(menu);
		_toolbar->addWidget(preferences);
		layout->addWidget(_toolbar);

		_tree = new QTreeWidget(body);
		_tree->setObjectName(QStringLiteral("functionListTree"));
		_tree->setHeaderHidden(true);
		_tree->setRootIsDecorated(true);
		_tree->setExpandsOnDoubleClick(false);
		_results = new QTreeWidget(body);
		_results->setObjectName(QStringLiteral("functionListResultTree"));
		_results->setHeaderHidden(true);
		_results->setRootIsDecorated(true);
		_results->setExpandsOnDoubleClick(false);
		_results->hide();
		layout->addWidget(_tree);
		layout->addWidget(_results);
		setWidget(body);

		QSettings prefs(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("notepad-plus-plus"), QStringLiteral("linux-preview"));
		_initialSort->setChecked(prefs.value(QStringLiteral("FunctionList/InitialSort"), false).toBool());

		connect(_reload, &QAction::triggered, this, [this] { reload(); });
		connect(_sort, &QAction::toggled, this, [this] { applySortOrder(); });
		connect(_initialSort, &QAction::toggled, this, [this](bool enabled) {
			QSettings prefs(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("notepad-plus-plus"), QStringLiteral("linux-preview"));
			prefs.setValue(QStringLiteral("FunctionList/InitialSort"), enabled);
		});
		connect(_filter, &QLineEdit::textChanged, this, [this] { searchFuncAndSwitchView(); });
		for (auto *tree : {_tree, _results})
		{
			connect(tree, &QTreeWidget::itemActivated, this, [this, tree](QTreeWidgetItem *item, int) { activateEntry(tree, item); });
			connect(tree, &QTreeWidget::itemDoubleClicked, this, [this, tree](QTreeWidgetItem *item, int) {
				// NM_DBLCLK of the original: navigation for a leaf, then focus
				// back to the editor in every case.
				openSelection(tree, item);
				focusEditor();
			});
			tree->installEventFilter(this);
		}
		_filter->installEventFilter(this);
	}

	QTreeWidget *tree() const { return _tree; }
	QLineEdit *filterEdit() const { return _filter; }
	QAction *sortAction() const { return _sort; }
	QAction *reloadAction() const { return _reload; }

	void focusTree()
	{
		setVisible(true);
		raise();
		(_results->isVisible() ? static_cast<QWidget *>(_results) : static_cast<QWidget *>(_tree))->setFocus();
	}

	// reload() of the original: the folding/search/sort state of the displayed
	// file is stored before the tree is rebuilt for the now-current buffer.
	void reload()
	{
		rememberState();
		_tree->clear();
		_results->clear();
		_filter->blockSignals(true);
		_filter->clear();
		_filter->blockSignals(false);
		_sort->setChecked(false);
		_tree->show();
		_results->hide();
		_findLine = -1;
		_findEndLine = -1;

		auto *editor = _activeEditor();
		// reload() of the original: the embedded JavaScript lexer shares the
		// standalone parser definition.
		int langType = _activeLangType();
		if (langType == 19) // L_JS_EMBEDDED
			langType = 58; // L_JAVASCRIPT
		std::vector<Found> found;
		bool parsed = false;
		if (editor && langType > 0)
			parsed = _manager->parse(found, langType, editor);
		if (!parsed)
		{
			_displayedPath.clear();
			return;
		}

		const QString path = _activePath();
		const QString name = _activeName();
		_displayedPath = path;
		auto *root = new QTreeWidgetItem(_tree, {name});
		root->setData(0, PositionRole, -1);
		root->setData(0, KindRole, 0);
		_decoder = decoderFor(_activeEncoding());
		for (const auto &info : found)
			addEntry(root, info);
		restoreState(path);
	}

	// markEntry of the original: select the leaf owning the caret line.
	void markEntry()
	{
		auto *editor = _activeEditor();
		if (!editor)
			return;
		const sptr_t caret = editor->send(SCI_GETCURRENTPOS);
		const sptr_t line = editor->send(SCI_LINEFROMPOSITION, caret);
		if (_findLine != -1 && _findEndLine != -1 && line >= _findLine && line < _findEndLine)
			return;
		_findLine = -1;
		_findEndLine = -1;
		auto *tree = _results->isVisible() ? _results : _tree;
		QTreeWidgetItem *best = nullptr;
		sptr_t bestLine = -1, nextLine = -1;
		walkLeaves(tree, [&](QTreeWidgetItem *leaf) {
			const auto pos = leaf->data(0, PositionRole).toLongLong();
			if (pos < 0)
				return;
			const sptr_t leafLine = editor->send(SCI_LINEFROMPOSITION, pos);
			if (line >= leafLine)
			{
				if (leafLine > bestLine)
				{
					bestLine = leafLine;
					best = leaf;
				}
			}
			else if (nextLine == -1 || leafLine < nextLine)
				nextLine = leafLine;
		});
		if (best)
		{
			_findLine = bestLine;
			_findEndLine = nextLine == -1 ? editor->send(SCI_GETLINECOUNT) + 1 : nextLine;
			if (tree->currentItem() != best)
				tree->setCurrentItem(best);
		}
		else if (auto *top = tree->topLevelItem(0))
		{
			if (tree->currentItem() != top)
				tree->setCurrentItem(top);
		}
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (event->type() == QEvent::KeyPress)
		{
			auto *key = static_cast<QKeyEvent *>(event);
			auto *tree = watched == _tree ? _tree : watched == _results ? _results : nullptr;
			if (tree && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter))
			{
				activateEntry(tree, tree->currentItem());
				return true;
			}
			if (tree && key->key() == Qt::Key_Tab)
			{
				_filter->setFocus();
				return true;
			}
			if (tree && key->key() == Qt::Key_Escape)
			{
				_filter->clear();
				focusEditor();
				return true;
			}
			if (watched == _filter && key->key() == Qt::Key_Escape)
			{
				_filter->clear();
				return true;
			}
			if (watched == _filter && key->key() == Qt::Key_Tab)
			{
				(_results->isVisible() ? static_cast<QWidget *>(_results) : static_cast<QWidget *>(_tree))->setFocus();
				return true;
			}
		}
		return QDockWidget::eventFilter(watched, event);
	}

private:
	ParsersManager *_manager;
	std::function<ScintillaEditBase *()> _activeEditor;
	std::function<int()> _activeLangType;
	std::function<QString()> _activePath, _activeName;
	std::function<unsigned()> _activeEncoding;
	QToolBar *_toolbar;
	QLineEdit *_filter;
	QAction *_sort, *_reload, *_initialSort;
	QTreeWidget *_tree, *_results;
	QString _displayedPath;
	sptr_t _findLine = -1, _findEndLine = -1;
	std::function<QString(const QByteArray &)> _decoder;

	struct FileState
	{
		QString search;
		bool sorted = false;
		QStringList expanded; // class node names expanded in the main tree
	};
	QHash<QString, FileState> _states;

	std::function<QString(const QByteArray &)> decoderFor(unsigned encoding)
	{
		// string2wstring(..., codePage) of the original panel: entries decode
		// with the document codepage — UTF-8 for the unicode representations,
		// the first alias of the legacy encoding otherwise.
		if (encoding > 3)
			for (const auto &entry : NppEncodings::entries)
				if (entry.page == encoding)
				{
					const QByteArray codec = QByteArray(entry.aliases).split(' ').first();
					return [codec](const QByteArray &bytes) {
						QStringDecoder decoder(codec.constData());
						return decoder.isValid() ? QString(decoder(bytes)) : QString::fromUtf8(bytes);
					};
				}
		return [](const QByteArray &bytes) { return QString::fromUtf8(bytes); };
	}

	void addEntry(QTreeWidgetItem *root, const Found &info)
	{
		const QString leafName = _decoder ? _decoder(info.data) : QString::fromUtf8(info.data);
		const QString nodeName = _decoder ? _decoder(info.data2) : QString::fromUtf8(info.data2);
		QTreeWidgetItem *parent = root;
		if (!nodeName.isEmpty())
		{
			// searchSubItemByName of the original: the class node is created
			// with the first leaf's position and reused afterwards.
			for (int i = 0; i < root->childCount(); ++i)
				if (root->child(i)->text(0) == nodeName && root->child(i)->data(0, KindRole).toInt() == 1)
				{
					parent = root->child(i);
					break;
				}
			if (parent == root)
			{
				parent = new QTreeWidgetItem(root, {nodeName});
				parent->setData(0, PositionRole, static_cast<qint64>(info.pos));
				parent->setData(0, KindRole, 1);
			}
		}
		auto *leaf = new QTreeWidgetItem(parent, {leafName});
		leaf->setData(0, PositionRole, static_cast<qint64>(info.pos));
		leaf->setData(0, KindRole, 2);
	}

	void walkLeaves(QTreeWidgetItem *item, const std::function<void(QTreeWidgetItem *)> &visit)
	{
		for (int i = 0; i < item->childCount(); ++i)
		{
			auto *child = item->child(i);
			if (child->data(0, KindRole).toInt() == 2)
				visit(child);
			else
				walkLeaves(child, visit);
		}
	}

	void walkLeaves(QTreeWidget *tree, const std::function<void(QTreeWidgetItem *)> &visit)
	{
		for (int i = 0; i < tree->topLevelItemCount(); ++i)
			walkLeaves(tree->topLevelItem(i), visit);
	}

	void activateEntry(QTreeWidget *tree, QTreeWidgetItem *item)
	{
		if (!item)
			return;
		// TVN_KEYDOWN/VK_RETURN of the original: a leaf jumps, any other item
		// toggles its expansion instead of navigating.
		if (!openSelection(tree, item))
			item->setExpanded(!item->isExpanded());
		else
			focusEditor();
	}

	bool openSelection(QTreeWidget *, QTreeWidgetItem *item)
	{
		if (!item || item->data(0, KindRole).toInt() != 2)
			return false;
		const auto pos = item->data(0, PositionRole).toLongLong();
		if (pos < 0)
			return false;
		auto *editor = _activeEditor();
		if (!editor)
			return false;
		// scrollPosToCenter of ScintillaEditView.
		editor->send(SCI_GOTOPOS, static_cast<sptr_t>(pos));
		const sptr_t line = editor->send(SCI_LINEFROMPOSITION, static_cast<sptr_t>(pos));
		const sptr_t firstVisibleDisplayLine = editor->send(SCI_GETFIRSTVISIBLELINE);
		const sptr_t firstVisibleDocLine = editor->send(SCI_DOCLINEFROMVISIBLE, firstVisibleDisplayLine);
		const sptr_t nbLine = editor->send(SCI_LINESONSCREEN, firstVisibleDisplayLine);
		const sptr_t lastVisibleDocLine = editor->send(SCI_DOCLINEFROMVISIBLE, firstVisibleDisplayLine + nbLine);
		sptr_t middleLine;
		if (line - firstVisibleDocLine < lastVisibleDocLine - line)
			middleLine = firstVisibleDocLine + nbLine / 2;
		else
			middleLine = lastVisibleDocLine - nbLine / 2;
		const sptr_t nbLines2scroll = line - middleLine;
		editor->send(SCI_LINESCROLL, 0, nbLines2scroll);
		editor->send(SCI_ENSUREVISIBLEENFORCEPOLICY, line);
		return true;
	}

	void focusEditor()
	{
		if (auto *editor = _activeEditor())
			editor->setFocus();
	}

	// searchFuncAndSwitchView: an empty filter shows the full tree, anything
	// else rebuilds the flat result tree with the case-insensitively matching
	// leaves copied under the file-name root.
	void searchFuncAndSwitchView()
	{
		const QString text = _filter->text();
		if (text.isEmpty())
		{
			_results->hide();
			_tree->show();
			applySortOrder();
			return;
		}
		auto *top = _tree->topLevelItem(0);
		if (!top)
			return;
		_results->clear();
		auto *root = new QTreeWidgetItem(_results, {top->text(0)});
		root->setData(0, PositionRole, -1);
		root->setData(0, KindRole, 0);
		const QString needle = text.toUpper();
		walkLeaves(_tree, [&](QTreeWidgetItem *leaf) {
			if (!leaf->text(0).toUpper().contains(needle))
				return;
			auto *copy = new QTreeWidgetItem(root, {leaf->text(0)});
			copy->setData(0, PositionRole, leaf->data(0, PositionRole));
			copy->setData(0, KindRole, 2);
		});
		_results->show();
		_tree->hide();
		_results->expandItem(root);
		applySortOrder();
	}

	void applySortOrder()
	{
		// sortOrUnsort of the original: the checked button sorts A to Z, the
		// unchecked one restores document order (categorySortFunc compares the
		// stored positions).
		for (auto *tree : {_tree, _results})
		{
			if (_sort->isChecked())
				sortAlphabetically(tree->invisibleRootItem());
			else
				sortByPosition(tree, tree->invisibleRootItem());
		}
	}

	static void sortAlphabetically(QTreeWidgetItem *parent)
	{
		// TreeView::sort of the original recurses into every level; the
		// children of the root mix class nodes and leaves in one alphabetical
		// sequence exactly like TVM_SORTCHILDREN over the root.
		std::vector<QTreeWidgetItem *> children;
		children.reserve(parent->childCount());
		while (parent->childCount())
			children.push_back(parent->takeChild(0));
		std::stable_sort(children.begin(), children.end(), [](QTreeWidgetItem *a, QTreeWidgetItem *b) {
			return a->text(0).compare(b->text(0), Qt::CaseInsensitive) < 0;
		});
		for (auto *child : children)
		{
			parent->addChild(child);
			sortAlphabetically(child);
		}
	}

	static void sortByPosition(QTreeWidget *, QTreeWidgetItem *parent)
	{
		// Manual reorder: QTreeWidget::sortItems cannot express positional
		// order, so children are detached and re-inserted by position.
		std::vector<std::pair<qint64, QTreeWidgetItem *>> children;
		children.reserve(parent->childCount());
		while (parent->childCount())
		{
			auto *child = parent->takeChild(0);
			children.emplace_back(child->data(0, PositionRole).toLongLong(), child);
		}
		std::stable_sort(children.begin(), children.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
		for (const auto &[pos, child] : children)
		{
			parent->addChild(child);
			sortByPosition(nullptr, child);
		}
	}

	void rememberState()
	{
		if (_displayedPath.isEmpty())
			return;
		FileState state;
		state.search = _filter->text();
		state.sorted = _sort->isChecked();
		if (auto *top = _tree->topLevelItem(0))
		{
			if (top->isExpanded())
				state.expanded.append(QString());
			for (int i = 0; i < top->childCount(); ++i)
				if (top->child(i)->data(0, KindRole).toInt() == 1 && top->child(i)->isExpanded())
					state.expanded.append(top->child(i)->text(0));
		}
		_states.insert(_displayedPath, state);
	}

	void restoreState(const QString &path)
	{
		auto *top = _tree->topLevelItem(0);
		if (!top)
			return;
		const bool known = _states.contains(path);
		const FileState state = _states.value(path);
		_sort->setChecked(known ? state.sorted : _initialSort->isChecked());
		if (known && !state.search.isEmpty())
		{
			_filter->setText(state.search);
			// the results tree is built by the textChanged cascade
		}
		if (!known)
		{
			_tree->expandItem(top);
			applySortOrder();
			return;
		}
		if (state.expanded.contains(QString()))
			_tree->expandItem(top);
		for (int i = 0; i < top->childCount(); ++i)
			if (state.expanded.contains(top->child(i)->text(0)))
				_tree->expandItem(top->child(i));
		applySortOrder();
	}
};

} // namespace NppFunctionList
