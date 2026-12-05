#pragma once

#include <array>
#include <algorithm>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QLockFile>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QtXml/QDomDocument>

#include "ScintillaEditBase.h"
#include "ILexer.h"
#include "Lexilla.h"
#include "LexerModule.h"
#include "SciLexer.h"
#include "../PowerEditor/src/menuCmdID.h"

// Runtime implementation of the userDefineLang*.xml schema of Notepad++.
// The port keeps definitions entirely in the per-user configuration area:
// userDefineLang.xml plus every xml file in userDefineLangs/ (the same two
// layers Parameters.cpp loads on Windows). No installed file is ever edited.
extern const Lexilla::LexerModule lmUserDefine;
namespace NppUdl
{
inline constexpr int maxCount = IDM_LANG_USER_LIMIT - IDM_LANG_USER - 1;
inline constexpr int langTypeUser = 15; // L_USER in the original enum.

inline const QHash<QString, int> &keywordIds()
{
	static const QHash<QString, int> ids = {
		{"Comments", SCE_USER_KWLIST_COMMENTS}, {"Numbers, prefix1", SCE_USER_KWLIST_NUMBER_PREFIX1},
		{"Numbers, prefix2", SCE_USER_KWLIST_NUMBER_PREFIX2}, {"Numbers, extras1", SCE_USER_KWLIST_NUMBER_EXTRAS1},
		{"Numbers, extras2", SCE_USER_KWLIST_NUMBER_EXTRAS2}, {"Numbers, suffix1", SCE_USER_KWLIST_NUMBER_SUFFIX1},
		{"Numbers, suffix2", SCE_USER_KWLIST_NUMBER_SUFFIX2}, {"Numbers, range", SCE_USER_KWLIST_NUMBER_RANGE},
		{"Operators", SCE_USER_KWLIST_OPERATORS1}, {"Operators1", SCE_USER_KWLIST_OPERATORS1},
		{"Operators2", SCE_USER_KWLIST_OPERATORS2}, {"Folder+", SCE_USER_KWLIST_FOLDERS_IN_CODE1_OPEN},
		{"Folder-", SCE_USER_KWLIST_FOLDERS_IN_CODE1_CLOSE},
		{"Folders in code1, open", SCE_USER_KWLIST_FOLDERS_IN_CODE1_OPEN},
		{"Folders in code1, middle", SCE_USER_KWLIST_FOLDERS_IN_CODE1_MIDDLE},
		{"Folders in code1, close", SCE_USER_KWLIST_FOLDERS_IN_CODE1_CLOSE},
		{"Folders in code2, open", SCE_USER_KWLIST_FOLDERS_IN_CODE2_OPEN},
		{"Folders in code2, middle", SCE_USER_KWLIST_FOLDERS_IN_CODE2_MIDDLE},
		{"Folders in code2, close", SCE_USER_KWLIST_FOLDERS_IN_CODE2_CLOSE},
		{"Folders in comment, open", SCE_USER_KWLIST_FOLDERS_IN_COMMENT_OPEN},
		{"Folders in comment, middle", SCE_USER_KWLIST_FOLDERS_IN_COMMENT_MIDDLE},
		{"Folders in comment, close", SCE_USER_KWLIST_FOLDERS_IN_COMMENT_CLOSE},
		{"Words1", SCE_USER_KWLIST_KEYWORDS1}, {"Words2", SCE_USER_KWLIST_KEYWORDS2},
		{"Words3", SCE_USER_KWLIST_KEYWORDS3}, {"Words4", SCE_USER_KWLIST_KEYWORDS4},
		{"Keywords1", SCE_USER_KWLIST_KEYWORDS1}, {"Keywords2", SCE_USER_KWLIST_KEYWORDS2},
		{"Keywords3", SCE_USER_KWLIST_KEYWORDS3}, {"Keywords4", SCE_USER_KWLIST_KEYWORDS4},
		{"Keywords5", SCE_USER_KWLIST_KEYWORDS5}, {"Keywords6", SCE_USER_KWLIST_KEYWORDS6},
		{"Keywords7", SCE_USER_KWLIST_KEYWORDS7}, {"Keywords8", SCE_USER_KWLIST_KEYWORDS8},
		{"Delimiters", SCE_USER_KWLIST_DELIMITERS},
		{"Numbers, additional", SCE_USER_KWLIST_NUMBER_RANGE}, {"Numbers, prefixes", SCE_USER_KWLIST_NUMBER_PREFIX2},
		{"Numbers, extras with prefixes", SCE_USER_KWLIST_NUMBER_EXTRAS2}, {"Numbers, suffixes", SCE_USER_KWLIST_NUMBER_SUFFIX2}
	};
	return ids;
}

inline const QHash<int, QString> &keywordNames()
{
	static const QHash<int, QString> names = [] {
		QHash<int, QString> out;
		const QStringList ordered = {"Comments", "Numbers, prefix1", "Numbers, prefix2", "Numbers, extras1",
			"Numbers, extras2", "Numbers, suffix1", "Numbers, suffix2", "Numbers, range", "Operators1", "Operators2",
			"Folders in code1, open", "Folders in code1, middle", "Folders in code1, close",
			"Folders in code2, open", "Folders in code2, middle", "Folders in code2, close",
			"Folders in comment, open", "Folders in comment, middle", "Folders in comment, close",
			"Keywords1", "Keywords2", "Keywords3", "Keywords4", "Keywords5", "Keywords6", "Keywords7", "Keywords8", "Delimiters"};
		for (int i = 0; i < ordered.size(); ++i)
			out.insert(i, ordered[i]);
		return out;
	}();
	return names;
}

inline const QHash<QString, int> &styleIds()
{
	static const QHash<QString, int> ids = {
		{"DEFAULT", 0}, {"COMMENTS", 1}, {"COMMENT", 1}, {"LINE COMMENTS", 2}, {"COMMENT LINE", 2}, {"NUMBERS", 3}, {"NUMBER", 3},
		{"KEYWORDS1", 4}, {"KEYWORD1", 4}, {"KEYWORDS2", 5}, {"KEYWORD2", 5}, {"KEYWORDS3", 6}, {"KEYWORD3", 6},
		{"KEYWORDS4", 7}, {"KEYWORD4", 7}, {"KEYWORDS5", 8}, {"KEYWORDS6", 9}, {"KEYWORDS7", 10}, {"KEYWORDS8", 11},
		{"OPERATORS", 12}, {"OPERATOR", 12}, {"FOLDER IN CODE1", 13}, {"FOLDEROPEN", 13}, {"FOLDERCLOSE", 13},
		{"FOLDER IN CODE2", 14}, {"FOLDER IN COMMENT", 15},
		{"DELIMITERS1", 16}, {"DELIMINER1", 16}, {"DELIMITERS2", 17}, {"DELIMINER2", 17}, {"DELIMITERS3", 18}, {"DELIMINER3", 18},
		{"DELIMITERS4", 19}, {"DELIMITERS5", 20}, {"DELIMITERS6", 21}, {"DELIMITERS7", 22}, {"DELIMITERS8", 23}
	};
	return ids;
}

inline const char *styleName(int id)
{
	static const char *names[] = {"DEFAULT", "COMMENTS", "LINE COMMENTS", "NUMBERS", "KEYWORDS1", "KEYWORDS2", "KEYWORDS3", "KEYWORDS4",
		"KEYWORDS5", "KEYWORDS6", "KEYWORDS7", "KEYWORDS8", "OPERATORS", "FOLDER IN CODE1", "FOLDER IN CODE2", "FOLDER IN COMMENT",
		"DELIMITERS1", "DELIMITERS2", "DELIMITERS3", "DELIMITERS4", "DELIMITERS5", "DELIMITERS6", "DELIMITERS7", "DELIMITERS8"};
	return id >= 0 && id < 24 ? names[id] : "DEFAULT";
}

struct Style
{
	bool present = false;
	int foreground = -1, background = -1, fontStyle = 0, fontSize = 0, colorStyle = 1, nesting = 0;
	QString fontName;
};

struct Definition
{
	QString name, extensions, sourcePath;
	bool caseIgnored = false, allowFoldOfComments = false, foldCompact = false;
	int forcePureLC = 0, decimalSeparator = 0;
	std::array<bool, 8> prefix{};
	std::array<QString, SCE_USER_KWLIST_TOTAL> keywords{};
	std::array<Style, 24> styles{};
};

inline bool sameStyle(const Style &a, const Style &b)
{
	return a.foreground == b.foreground && a.background == b.background &&
		a.fontStyle == b.fontStyle && a.fontSize == b.fontSize && a.colorStyle == b.colorStyle &&
		a.nesting == b.nesting && a.fontName == b.fontName;
}

inline bool sameDefinition(const Definition &a, const Definition &b)
{
	if (a.name != b.name || a.extensions != b.extensions || a.caseIgnored != b.caseIgnored ||
		a.allowFoldOfComments != b.allowFoldOfComments || a.foldCompact != b.foldCompact ||
		a.forcePureLC != b.forcePureLC || a.decimalSeparator != b.decimalSeparator ||
		a.prefix != b.prefix || a.keywords != b.keywords)
		return false;
	for (int i = 0; i < 24; ++i)
		if (!sameStyle(a.styles[i], b.styles[i]))
			return false;
	return true;
}

inline bool yes(const QString &value) { return value.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0 || value == QLatin1String("true") || value == QLatin1String("1"); }

inline int colour(const QString &hex)
{
	bool ok = false;
	const unsigned value = hex.left(6).toUInt(&ok, 16);
	if (!ok)
		return -1;
	// XML stores RRGGBB; Scintilla receives the Win32 COLORREF order used by
	// the original StyleArray::addStyler conversion.
	return int((value >> 16) | (value & 0xff00) | ((value & 0xff) << 16));
}

inline QString hexColour(int color)
{
	return color < 0 ? QString() : QStringLiteral("%1").arg((color & 0xff) << 16 | (color & 0xff00) | ((color >> 16) & 0xff), 6, 16, QLatin1Char('0')).toUpper();
}

inline bool readDefinition(const QDomElement &node, Definition &out, QString *error = nullptr)
{
	out = Definition();
	out.name = node.attribute(QStringLiteral("name"));
	out.extensions = node.attribute(QStringLiteral("ext")).trimmed();
	if (out.name.isEmpty())
	{
		if (error) *error = QStringLiteral("missing UserLang name");
		return false;
	}
	const auto settings = node.firstChildElement(QStringLiteral("Settings"));
	if (settings.isNull())
	{
		if (error) *error = QStringLiteral("missing Settings");
		return false;
	}
	const auto global = settings.firstChildElement(QStringLiteral("Global"));
	out.caseIgnored = yes(global.attribute(QStringLiteral("caseIgnored")));
	out.allowFoldOfComments = yes(global.attribute(QStringLiteral("allowFoldOfComments")));
	out.foldCompact = yes(global.attribute(QStringLiteral("foldCompact")));
	out.forcePureLC = global.attribute(QStringLiteral("forcePureLC")).toInt();
	out.decimalSeparator = global.attribute(QStringLiteral("decimalSeparator")).toInt();
	const auto prefix = settings.firstChildElement(QStringLiteral("Prefix"));
	for (int i = 0; i < 8; ++i)
		out.prefix[i] = yes(prefix.attribute(QStringLiteral("Keywords%1").arg(i + 1)));
	const auto lists = node.firstChildElement(QStringLiteral("KeywordLists"));
	if (lists.isNull())
	{
		if (error) *error = QStringLiteral("missing KeywordLists");
		return false;
	}
	for (auto child = lists.firstChildElement(QStringLiteral("Keywords")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("Keywords")))
	{
		const int id = keywordIds().value(child.attribute(QStringLiteral("name")), -1);
		if (id < 0)
			continue;
		QString text = child.text();
		out.keywords[id] = text;
	}
	const auto styles = node.firstChildElement(QStringLiteral("Styles"));
	if (styles.isNull())
	{
		if (error) *error = QStringLiteral("missing Styles");
		return false;
	}
	for (auto child = styles.firstChildElement(QStringLiteral("WordsStyle")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("WordsStyle")))
	{
		const int id = styleIds().value(child.attribute(QStringLiteral("name")), -1);
		if (id < 0 || id >= int(out.styles.size()))
			continue;
		auto &style = out.styles[id];
		style.present = true;
		style.foreground = colour(child.attribute(QStringLiteral("fgColor")));
		style.background = colour(child.attribute(QStringLiteral("bgColor")));
		style.fontStyle = child.attribute(QStringLiteral("fontStyle")).toInt();
		style.fontSize = child.attribute(QStringLiteral("fontSize")).toInt();
		style.colorStyle = child.attribute(QStringLiteral("colorStyle"), QStringLiteral("1")).toInt();
		style.nesting = child.attribute(QStringLiteral("nesting")).toInt();
		style.fontName = child.attribute(QStringLiteral("fontName"));
	}
	return true;
}

inline QDomDocument documentFor(const Definition &def)
{
	QDomDocument doc;
	doc.appendChild(doc.createProcessingInstruction(QStringLiteral("xml"), QStringLiteral("version=\"1.0\" encoding=\"UTF-8\"")));
	auto root = doc.createElement(QStringLiteral("NotepadPlus"));
	doc.appendChild(root);
	auto node = doc.createElement(QStringLiteral("UserLang"));
	root.appendChild(node);
	node.setAttribute(QStringLiteral("name"), def.name);
	node.setAttribute(QStringLiteral("ext"), def.extensions);
	node.setAttribute(QStringLiteral("udlVersion"), QStringLiteral("2.1"));
	auto settings = doc.createElement(QStringLiteral("Settings"));
	node.appendChild(settings);
	auto global = doc.createElement(QStringLiteral("Global"));
	settings.appendChild(global);
	global.setAttribute(QStringLiteral("caseIgnored"), def.caseIgnored ? "yes" : "no");
	global.setAttribute(QStringLiteral("allowFoldOfComments"), def.allowFoldOfComments ? "yes" : "no");
	global.setAttribute(QStringLiteral("foldCompact"), def.foldCompact ? "yes" : "no");
	global.setAttribute(QStringLiteral("forcePureLC"), def.forcePureLC);
	global.setAttribute(QStringLiteral("decimalSeparator"), def.decimalSeparator);
	auto prefix = doc.createElement(QStringLiteral("Prefix"));
	settings.appendChild(prefix);
	for (int i = 0; i < 8; ++i)
		prefix.setAttribute(QStringLiteral("Keywords%1").arg(i + 1), def.prefix[i] ? "yes" : "no");
	auto lists = doc.createElement(QStringLiteral("KeywordLists"));
	node.appendChild(lists);
	for (int i = 0; i < SCE_USER_KWLIST_TOTAL; ++i)
	{
		auto item = doc.createElement(QStringLiteral("Keywords"));
		lists.appendChild(item);
		item.setAttribute(QStringLiteral("name"), keywordNames().value(i));
		QString text = def.keywords[i];
		item.appendChild(doc.createTextNode(text));
	}
	auto styles = doc.createElement(QStringLiteral("Styles"));
	node.appendChild(styles);
	for (int i = 0; i < 24; ++i)
	{
		const auto &input = def.styles[i];
		auto item = doc.createElement(QStringLiteral("WordsStyle"));
		styles.appendChild(item);
		item.setAttribute(QStringLiteral("name"), QString::fromLatin1(styleName(i)));
		item.setAttribute(QStringLiteral("fgColor"), hexColour(input.foreground >= 0 ? input.foreground : 0));
		item.setAttribute(QStringLiteral("bgColor"), hexColour(input.background >= 0 ? input.background : 0xffffff));
		item.setAttribute(QStringLiteral("colorStyle"), input.colorStyle);
		item.setAttribute(QStringLiteral("fontName"), input.fontName);
		item.setAttribute(QStringLiteral("fontStyle"), input.fontStyle);
		item.setAttribute(QStringLiteral("fontSize"), input.fontSize ? QString::number(input.fontSize) : QString());
		item.setAttribute(QStringLiteral("nesting"), input.nesting);
	}
	return doc;
}

class Store
{
public:
	static Store &instance()
	{
		static Store store;
		return store;
	}

	void configure(const QString &profileDir)
	{
		if (_configured && _profileDir == profileDir)
			return;
		_profileDir = profileDir;
		_configured = true;
		reload();
	}

	QString profileDir() const { return _profileDir; }
	QString folderPath() const { return _profileDir + QStringLiteral("/userDefineLangs"); }
	const QVector<Definition> &definitions() const { return _definitions; }
	int count() const { return _definitions.size(); }

	void reload()
	{
		_definitions.clear();
		_defaultMalformed = false;
		_malformedFiles.clear();
		_revisions.clear();
		if (_profileDir.isEmpty())
			return;
		loadFile(_profileDir + QStringLiteral("/userDefineLang.xml"), false);
		QDir dir(folderPath());
		const auto files = dir.entryList({QStringLiteral("*.xml")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
		for (const auto &file : files)
			loadFile(dir.absoluteFilePath(file), true);
	}

	const Definition *at(int index) const
	{
		return index >= 0 && index < _definitions.size() ? &_definitions[index] : nullptr;
	}
	const Definition *byName(const QString &name) const
	{
		for (const auto &def : _definitions)
			if (def.name.compare(name, Qt::CaseInsensitive) == 0)
				return &def;
		return nullptr;
	}
	int indexOfName(const QString &name) const
	{
		for (int i = 0; i < _definitions.size(); ++i)
			if (_definitions[i].name.compare(name, Qt::CaseInsensitive) == 0)
				return i;
		return -1;
	}
	QString nameForCommand(int command) const
	{
		const int index = command - IDM_LANG_USER - 1;
		const auto *def = at(index);
		return def ? def->name : QString();
	}
	int commandForName(const QString &name) const
	{
		const int index = indexOfName(name);
		return index >= 0 ? IDM_LANG_USER + 1 + index : 0;
	}
	QString detect(const QString &path) const
	{
		const QString ext = QFileInfo(path).suffix().toLower();
		if (ext.isEmpty())
			return {};
		for (const auto &def : _definitions)
			for (const auto &candidate : def.extensions.split(u' ', Qt::SkipEmptyParts))
				if (candidate.compare(ext, Qt::CaseInsensitive) == 0)
					return def.name;
		return {};
	}

	bool add(Definition def, QString *error)
	{
		if (def.name.trimmed().isEmpty())
		{
			if (error) *error = QStringLiteral("empty name");
			return false;
		}
		if (byName(def.name))
		{
			if (error) *error = QStringLiteral("duplicate name");
			return false;
		}
		if (_definitions.size() >= maxCount)
		{
			if (error) *error = QStringLiteral("language limit");
			return false;
		}
		if (_defaultMalformed)
		{
			if (error) *error = QStringLiteral("userDefineLang.xml is not valid XML; it was left unchanged");
			return false;
		}
		const auto before = _definitions;
		_definitions.append(def);
		if (!saveDefault(error))
		{
			_definitions = before;
			return false;
		}
		return true;
	}

	bool replace(int index, const Definition &def, QString *error)
	{
		const auto *old = at(index);
		if (!old)
			return false;
		if (const int duplicate = indexOfName(def.name); duplicate >= 0 && duplicate != index)
		{
			if (error) *error = QStringLiteral("duplicate name");
			return false;
		}
		const QString oldName = old->name;
		const QString separate = old->sourcePath;
		if (separate != defaultPath() && _malformedFiles.contains(separate))
		{
			if (error) *error = QStringLiteral("source UDL XML is invalid; it was left unchanged");
			return false;
		}
		if (separate == defaultPath() && _defaultMalformed)
		{
			if (error) *error = QStringLiteral("userDefineLang.xml is not valid XML; it was left unchanged");
			return false;
		}
		const auto before = _definitions;
		_definitions[index] = def;
		// Definitions loaded from userDefineLangs/name.xml stay in their own file;
		// the other UserLang nodes of that file are preserved in the existing DOM.
		const bool ok = !separate.isEmpty() && separate != defaultPath() ? saveSeparate(index, oldName, error) : saveDefault(error, oldName, def.name);
		if (!ok)
		{
			_definitions = before;
			return false;
		}
		return true;
	}

	bool remove(int index, QString *error)
	{
		const auto *old = at(index);
		if (!old)
			return false;
		const QString separate = old->sourcePath;
		const QString name = old->name;
		if (separate != defaultPath() && _malformedFiles.contains(separate))
		{
			if (error) *error = QStringLiteral("source UDL XML is invalid; it was left unchanged");
			return false;
		}
		if (separate == defaultPath() && _defaultMalformed)
		{
			if (error) *error = QStringLiteral("userDefineLang.xml is not valid XML; it was left unchanged");
			return false;
		}
		const auto before = _definitions;
		_definitions.removeAt(index);
		bool ok = false;
		ok = removeFromSeparate(separate.isEmpty() ? defaultPath() : separate, name, error);
		if (!ok)
		{
			_definitions = before;
			return false;
		}
		return true;
	}

	bool exportDefinition(int index, const QString &path, QString *error) const
	{
		const auto *def = at(index);
		return def && exportDefinition(*def, path, error);
	}

	bool exportDefinition(const Definition &def, const QString &path, QString *error) const
	{
		QSaveFile file(path);
		if (!file.open(QIODevice::WriteOnly))
		{
			if (error) *error = file.errorString();
			return false;
		}
		file.write(documentFor(def).toByteArray(2));
		if (!file.commit())
		{
			if (error) *error = file.errorString();
			return false;
		}
		return true;
	}

	QVector<Definition> importDefinitions(const QString &path, QString *error) const
	{
		QVector<Definition> out;
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
		{
			if (error) *error = file.errorString();
			return out;
		}
		QDomDocument doc;
		QString parseError;
		int line = 0, column = 0;
		if (!doc.setContent(&file, false, &parseError, &line, &column))
		{
			if (error) *error = QStringLiteral("%1:%2: %3").arg(line).arg(column).arg(parseError);
			return out;
		}
		for (auto node = doc.documentElement().firstChildElement(QStringLiteral("UserLang")); !node.isNull(); node = node.nextSiblingElement(QStringLiteral("UserLang")))
		{
			Definition def;
			QString reason;
			if (readDefinition(node, def, &reason) && !byName(def.name) && std::none_of(out.begin(), out.end(), [&](const Definition &existing) { return existing.name.compare(def.name, Qt::CaseInsensitive) == 0; }))
				out.append(def);
		}
		if (out.isEmpty() && error && error->isEmpty())
			*error = QStringLiteral("no new valid UserLang");
		return out;
	}

	bool importFile(const QString &path, int *added, QString *error)
	{
		auto defs = importDefinitions(path, error);
		if (defs.isEmpty())
			return false;
		for (auto &def : defs)
		{
			def.sourcePath = defaultPath();
			_definitions.append(def);
		}
		if (!saveDefault(error))
		{
			reload();
			return false;
		}
		if (added) *added = defs.size();
		return true;
	}

	QString defaultPath() const { return _profileDir + QStringLiteral("/userDefineLang.xml"); }

	bool saveDefault(QString *error, const QString &oldName = {}, const QString &renamedName = {})
	{
		if (_defaultMalformed)
		{
			if (error) *error = QStringLiteral("userDefineLang.xml is not valid XML; it was left unchanged");
			return false;
		}
		return writeMerged(defaultPath(), [&](QDomDocument &doc) {
			for (const auto &def : _definitions)
			{
				if (!def.sourcePath.isEmpty() && def.sourcePath != defaultPath())
					continue;
				const QString lookup = !oldName.isEmpty() && def.name == renamedName ? oldName : def.name;
				auto node = findUserLang(doc, lookup);
				if (node.isNull())
					appendUserLang(doc, def);
				else
					updateUserLangNode(doc, node, def);
			}
			return true;
		}, error);
	}

private:
	QString _profileDir;
	bool _configured = false;
	bool _defaultMalformed = false;
	QSet<QString> _malformedFiles;
	struct Revision { bool exists = false; QByteArray hash; };
	QHash<QString, Revision> _revisions;
	QVector<Definition> _definitions;

	void loadFile(const QString &path, bool separate)
	{
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
		{
			_revisions.insert(path, {});
			return;
		}
		const QByteArray original = file.readAll();
		_revisions.insert(path, {true, digest(original)});
		QDomDocument doc;
		if (!doc.setContent(original, false) || doc.documentElement().tagName() != QStringLiteral("NotepadPlus"))
		{
			// Bad or foreign-schema user XML is ignored for highlighting and is
			// explicitly protected: no later editor/import action may replace it
			// with a partial rewrite.
			_malformedFiles.insert(path);
			if (path == defaultPath())
				_defaultMalformed = true;
			return;
		}
		for (auto node = doc.documentElement().firstChildElement(QStringLiteral("UserLang")); !node.isNull(); node = node.nextSiblingElement(QStringLiteral("UserLang")))
		{
			Definition def;
			if (!readDefinition(node, def) || byName(def.name) || _definitions.size() >= maxCount)
				continue;
			def.sourcePath = separate ? path : defaultPath();
			_definitions.append(def);
		}
	}

	static QByteArray digest(const QByteArray &bytes)
	{
		return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
	}

	static QDomElement findUserLang(QDomDocument &doc, const QString &name)
	{
		for (auto node = doc.documentElement().firstChildElement(QStringLiteral("UserLang")); !node.isNull(); node = node.nextSiblingElement(QStringLiteral("UserLang")))
			if (node.attribute(QStringLiteral("name")).compare(name, Qt::CaseInsensitive) == 0)
				return node;
		return {};
	}

	static QDomElement ensureChild(QDomDocument &doc, QDomElement &parent, const QString &name)
	{
		auto child = parent.firstChildElement(name);
		if (child.isNull())
		{
			child = doc.createElement(name);
			parent.appendChild(child);
		}
		return child;
	}

	static void replaceTextPreserveForeignNodes(QDomDocument &doc, QDomElement &node, const QString &text)
	{
		for (auto child = node.firstChild(); !child.isNull();)
		{
			auto next = child.nextSibling();
			if (child.isText() || child.isCDATASection())
				node.removeChild(child);
			child = next;
		}
		node.appendChild(doc.createTextNode(text));
	}

	static void appendUserLang(QDomDocument &doc, const Definition &def)
	{
		auto single = documentFor(def);
		auto node = single.documentElement().firstChildElement(QStringLiteral("UserLang"));
		if (doc.documentElement().isNull())
			doc.appendChild(doc.createElement(QStringLiteral("NotepadPlus")));
		doc.documentElement().appendChild(doc.importNode(node, true));
	}

	// Update only the understood schema values of an existing node. Unknown
	// attributes, foreign child elements and comments stay in the DOM; keywords
	// and styles are patched in place rather than replacing the whole language.
	static void updateUserLangNode(QDomDocument &doc, QDomElement &node, const Definition &def)
	{
		node.setAttribute(QStringLiteral("name"), def.name);
		node.setAttribute(QStringLiteral("ext"), def.extensions);
		node.setAttribute(QStringLiteral("udlVersion"), QStringLiteral("2.1"));
		auto settings = ensureChild(doc, node, QStringLiteral("Settings"));
		auto global = ensureChild(doc, settings, QStringLiteral("Global"));
		global.setAttribute(QStringLiteral("caseIgnored"), def.caseIgnored ? "yes" : "no");
		global.setAttribute(QStringLiteral("allowFoldOfComments"), def.allowFoldOfComments ? "yes" : "no");
		global.setAttribute(QStringLiteral("foldCompact"), def.foldCompact ? "yes" : "no");
		global.setAttribute(QStringLiteral("forcePureLC"), def.forcePureLC);
		global.setAttribute(QStringLiteral("decimalSeparator"), def.decimalSeparator);
		auto prefix = ensureChild(doc, settings, QStringLiteral("Prefix"));
		for (int i = 0; i < 8; ++i)
			prefix.setAttribute(QStringLiteral("Keywords%1").arg(i + 1), def.prefix[i] ? "yes" : "no");
		auto lists = ensureChild(doc, node, QStringLiteral("KeywordLists"));
		QHash<int, QDomElement> keywordNodes;
		for (auto child = lists.firstChildElement(QStringLiteral("Keywords")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("Keywords")))
		{
			const int id = keywordIds().value(child.attribute(QStringLiteral("name")), -1);
			if (id >= 0 && !keywordNodes.contains(id))
				keywordNodes.insert(id, child);
		}
		for (int i = 0; i < SCE_USER_KWLIST_TOTAL; ++i)
		{
			auto item = keywordNodes.value(i);
			if (item.isNull())
			{
				item = doc.createElement(QStringLiteral("Keywords"));
				item.setAttribute(QStringLiteral("name"), keywordNames().value(i));
				lists.appendChild(item);
			}
			replaceTextPreserveForeignNodes(doc, item, def.keywords[i]);
		}
		auto styles = ensureChild(doc, node, QStringLiteral("Styles"));
		QHash<int, QDomElement> styleNodes;
		for (auto child = styles.firstChildElement(QStringLiteral("WordsStyle")); !child.isNull(); child = child.nextSiblingElement(QStringLiteral("WordsStyle")))
		{
			const int id = styleIds().value(child.attribute(QStringLiteral("name")), -1);
			if (id >= 0 && id < 24 && !styleNodes.contains(id))
				styleNodes.insert(id, child);
		}
		for (int i = 0; i < 24; ++i)
		{
			const auto &input = def.styles[i];
			auto item = styleNodes.value(i);
			if (item.isNull())
			{
				item = doc.createElement(QStringLiteral("WordsStyle"));
				item.setAttribute(QStringLiteral("name"), QString::fromLatin1(styleName(i)));
				styles.appendChild(item);
			}
			item.setAttribute(QStringLiteral("fgColor"), hexColour(input.foreground >= 0 ? input.foreground : 0));
			item.setAttribute(QStringLiteral("bgColor"), hexColour(input.background >= 0 ? input.background : 0xffffff));
			item.setAttribute(QStringLiteral("colorStyle"), input.colorStyle);
			item.setAttribute(QStringLiteral("fontName"), input.fontName);
			item.setAttribute(QStringLiteral("fontStyle"), input.fontStyle);
			item.setAttribute(QStringLiteral("fontSize"), input.fontSize ? QString::number(input.fontSize) : QString());
			item.setAttribute(QStringLiteral("nesting"), input.nesting);
		}
	}

	// Serialize interacting instances through a small profile-local lock, then
	// prove that the exact bytes loaded by this Store are still current before
	// merging. Any external edit, deletion or corruption is a hard refusal.
	bool writeMerged(const QString &path, const std::function<bool(QDomDocument &)> &mutate, QString *error)
	{
		QLockFile lock(path + QStringLiteral(".lock"));
		if (!lock.tryLock(500))
		{
			if (error) *error = lock.error() == QLockFile::PermissionError ? QStringLiteral("UDL profile is not writable") : QStringLiteral("another UDL writer is active");
			return false;
		}
		const auto expected = _revisions.value(path);
		const bool exists = QFileInfo::exists(path);
		if (exists != expected.exists)
		{
			if (error) *error = exists ? QStringLiteral("UDL XML appeared externally; it was left unchanged") : QStringLiteral("UDL XML disappeared externally; nothing was written");
			return false;
		}
		QByteArray original;
		if (exists)
		{
			QFile input(path);
			if (!input.open(QIODevice::ReadOnly))
			{
				if (error) *error = input.errorString();
				return false;
			}
			original = input.readAll();
			if (digest(original) != expected.hash)
			{
				if (error) *error = QStringLiteral("UDL XML changed externally; it was left unchanged");
				return false;
			}
		}
		QDomDocument doc;
		if (exists && (!doc.setContent(original, false) || doc.documentElement().tagName() != QStringLiteral("NotepadPlus")))
		{
			if (error) *error = QStringLiteral("source UDL XML is invalid; it was left unchanged");
			return false;
		}
		if (!exists)
		{
			doc.appendChild(doc.createProcessingInstruction(QStringLiteral("xml"), QStringLiteral("version=\"1.0\" encoding=\"UTF-8\"")));
			doc.appendChild(doc.createElement(QStringLiteral("NotepadPlus")));
		}
		if (!mutate(doc))
			return false;
		const QByteArray output = doc.toByteArray(2);
		QSaveFile file(path);
		if (!file.open(QIODevice::WriteOnly))
		{
			if (error) *error = file.errorString();
			return false;
		}
		if (file.write(output) != output.size())
		{
			if (error) *error = file.errorString();
			return false;
		}
		if (!file.commit())
		{
			if (error) *error = file.errorString();
			return false;
		}
		_revisions.insert(path, {true, digest(output)});
		return true;
	}

	bool saveSeparate(int index, const QString &oldName, QString *error)
	{
		const auto *def = at(index);
		if (!def || def->sourcePath.isEmpty())
			return false;
		return writeMerged(def->sourcePath, [&](QDomDocument &doc) {
			auto node = findUserLang(doc, oldName);
			if (node.isNull())
				appendUserLang(doc, *def);
			else
				updateUserLangNode(doc, node, *def);
			return true;
		}, error);
	}

	bool removeFromSeparate(const QString &path, const QString &name, QString *error)
	{
		return writeMerged(path, [&](QDomDocument &doc) {
			auto victim = findUserLang(doc, name);
			if (!victim.isNull())
				doc.documentElement().removeChild(victim);
			return true;
		}, error);
	}

};

inline bool isCommand(int command)
{
	return command > IDM_LANG_USER && command < IDM_LANG_USER_LIMIT;
}

inline void configureFromSettings()
{
	QSettings settings(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	Store::instance().configure(QFileInfo(settings.fileName()).absolutePath());
}

inline QByteArray keywordSetBytes(QString text)
{
	// ScintillaEditView::setUserLexer: quote-delimited multi-part keywords keep
	// their inner whitespace as vertical-tab/backspace control markers; unquoted
	// whitespace remains the token separator and quote/backslash escapes are removed.
	const QByteArray input = text.toUtf8();
	QByteArray out;
	bool inDouble = false, inSingle = false, nonWhitespace = false;
	for (int i = 0; i < input.size() && out.size() < 30719; ++i)
	{
		const char c = input[i];
		if (!inSingle && c == '"') { inDouble = !inDouble; continue; }
		if (!inDouble && c == '\'') { inSingle = !inSingle; continue; }
		if (c == '\\' && i + 1 < input.size() && (input[i + 1] == '"' || input[i + 1] == '\'' || input[i + 1] == '\\'))
		{
			out += input[++i];
			continue;
		}
		if (inDouble || inSingle)
		{
			if (c > ' ')
			{
				out += c;
				nonWhitespace = true;
			}
			else if (nonWhitespace && i > 0 && input[i - 1] != '"' && i + 1 < input.size() && input[i + 1] != '"' && input[i + 1] > ' ')
				out += inDouble ? '\v' : '\b';
			continue;
		}
		out += c;
	}
	return out;
}

// setUserLexer of the original: properties first, keyword sets in the compact
// sequence expected by LexUser, then style colours and nesting masks.
inline bool apply(ScintillaEditBase &editor, const QString &name, bool sharedLexer = false)
{
	const auto *def = Store::instance().byName(name);
	if (!def)
		return false;
	if (!sharedLexer)
	{
		auto *lexer = lmUserDefine.Create();
		if (!lexer)
			return false;
		editor.send(SCI_SETILEXER, 0, reinterpret_cast<intptr_t>(lexer));
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("fold"), "1");
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("userDefine.isCaseIgnored"), def->caseIgnored ? "1" : "0");
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("userDefine.allowFoldOfComments"), def->allowFoldOfComments ? "1" : "0");
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("userDefine.foldCompact"), def->foldCompact ? "1" : "0");
		for (int i = 0; i < 8; ++i)
			editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>(QByteArray("userDefine.prefixKeywords" + QByteArray::number(i + 1)).constData()), def->prefix[i] ? "1" : "0");
		static const QHash<int, QByteArray> property = {
			{SCE_USER_KWLIST_COMMENTS, "userDefine.comments"}, {SCE_USER_KWLIST_DELIMITERS, "userDefine.delimiters"},
			{SCE_USER_KWLIST_OPERATORS1, "userDefine.operators1"}, {SCE_USER_KWLIST_NUMBER_PREFIX1, "userDefine.numberPrefix1"},
			{SCE_USER_KWLIST_NUMBER_PREFIX2, "userDefine.numberPrefix2"}, {SCE_USER_KWLIST_NUMBER_EXTRAS1, "userDefine.numberExtras1"},
			{SCE_USER_KWLIST_NUMBER_EXTRAS2, "userDefine.numberExtras2"}, {SCE_USER_KWLIST_NUMBER_SUFFIX1, "userDefine.numberSuffix1"},
			{SCE_USER_KWLIST_NUMBER_SUFFIX2, "userDefine.numberSuffix2"}, {SCE_USER_KWLIST_NUMBER_RANGE, "userDefine.numberRange"},
			{SCE_USER_KWLIST_FOLDERS_IN_CODE1_OPEN, "userDefine.foldersInCode1Open"},
			{SCE_USER_KWLIST_FOLDERS_IN_CODE1_MIDDLE, "userDefine.foldersInCode1Middle"},
			{SCE_USER_KWLIST_FOLDERS_IN_CODE1_CLOSE, "userDefine.foldersInCode1Close"}
		};
		int slot = 0;
		for (int i = 0; i < SCE_USER_KWLIST_TOTAL; ++i)
		{
			const QByteArray utf8 = def->keywords[i].toUtf8();
			if (property.contains(i))
				editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>(property[i].constData()), utf8.constData());
			else
			{
				const QByteArray converted = keywordSetBytes(def->keywords[i]);
				editor.sends(SCI_SETKEYWORDS, slot++, converted.constData());
			}
		}
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("userDefine.forcePureLC"), QByteArray::number(def->forcePureLC).constData());
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("userDefine.decimalSeparator"), QByteArray::number(def->decimalSeparator).constData());
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("userDefine.udlName"), "0");
		editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>("userDefine.currentBufferID"), "0");
	}

	const bool dark = editor.palette().color(QPalette::Base).lightness() < 128;
	const int defaultFg = dark ? 0xdadada : 0x000000;
	const int defaultBg = dark ? 0x202020 : 0xffffff;
	editor.send(SCI_STYLESETFORE, STYLE_DEFAULT, defaultFg);
	editor.send(SCI_STYLESETBACK, STYLE_DEFAULT, defaultBg);
	for (int id = 0; id <= STYLE_MAX; ++id)
		if (id < STYLE_DEFAULT || id > STYLE_LASTPREDEFINED)
		{
			editor.send(SCI_STYLESETFORE, id, defaultFg);
			editor.send(SCI_STYLESETBACK, id, defaultBg);
			editor.send(SCI_STYLESETBOLD, id, false);
			editor.send(SCI_STYLESETITALIC, id, false);
			editor.send(SCI_STYLESETUNDERLINE, id, false);
			editor.send(SCI_STYLESETEOLFILLED, id, false);
		}
	for (int id = 0; id < 24; ++id)
	{
		const auto &style = def->styles[id];
		if (!style.present)
			continue;
		if (style.foreground >= 0)
			editor.send(SCI_STYLESETFORE, id, style.foreground);
		if (style.background >= 0)
			editor.send(SCI_STYLESETBACK, id, style.background);
		editor.send(SCI_STYLESETBOLD, id, style.fontStyle & 1);
		editor.send(SCI_STYLESETITALIC, id, style.fontStyle & 2);
		editor.send(SCI_STYLESETUNDERLINE, id, style.fontStyle & 4);
			if (!style.fontName.isEmpty())
				editor.sends(SCI_STYLESETFONT, id, style.fontName.toUtf8().constData());
			if (style.fontSize > 0)
				editor.send(SCI_STYLESETSIZE, id, style.fontSize);
		if (!sharedLexer)
		{
			const QByteArray key = "userDefine.nesting." + QByteArray::number(id).rightJustified(2, '0');
			editor.sends(SCI_SETPROPERTY, reinterpret_cast<uintptr_t>(key.constData()), QByteArray::number(style.nesting).constData());
		}
	}
	if (!sharedLexer)
	{
		editor.send(SCI_CLEARDOCUMENTSTYLE);
		editor.send(SCI_COLOURISE, 0, -1);
	}
	return true;
}
}
