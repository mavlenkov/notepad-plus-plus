#pragma once

#include <algorithm>
#include <optional>
#include <utility>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include "ui-language.h"

namespace NppSession
{
// The parser's public API reserves an empty string for success, even when
// standalone callers have not loaded the interface catalog.
inline QString diagnostic(const char *key)
{
	const auto text = NppUiLanguage::port(key);
	return text.isEmpty() ? QString::fromLatin1(key) : text;
}

struct File
{
	QString filename, lang;
	qint64 firstVisibleLine = 0, startPos = 0, endPos = 0, xOffset = 0, scrollWidth = 1, offset = 0, wrapCount = 0;
	int selMode = 0, encoding = -1, tabColourId = -1;
	bool userReadOnly = false, wordWrap = false, tabPinned = false, rtl = false;
	QList<qint64> marks, folds;
	QMap<QString, QString> extraAttributes;
};

struct View
{
	int activeIndex = 0;
	QList<File> files;
};

struct Folder { QString name; QStringList expanded; };
struct FileBrowser { QString selected; QList<Folder> roots; };

struct Document
{
	int activeView = 0;
	View mainView, subView;
	std::optional<FileBrowser> fileBrowser;
};

// Keep filenames in the model exactly as supplied. Resolve portable relative paths
// against the XML's directory, regardless of which directory launched the editor.
inline QString localPath(const QString &filename, const QString &sessionPath)
{
	if (filename.isEmpty() || filename.contains(QChar::Null) || filename.startsWith(QLatin1Char('\\'))
		|| filename.startsWith(QLatin1String("//")))
		return {};
	const auto drive = filename.front().toLower().unicode();
	if (filename.size() >= 2 && drive >= 'a' && drive <= 'z' && filename[1] == QLatin1Char(':'))
		return {};
	if (QDir::isAbsolutePath(filename))
		return QDir::cleanPath(filename);
	static const QRegularExpression uriPrefix(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*://"));
	if (uriPrefix.match(filename).hasMatch())
		return {};

	const QDir base = QFileInfo(sessionPath).absoluteDir();
	QString relative = filename;
	// A literal backslash is a valid Linux filename. Prefer it when it exists.
	if (relative.contains(QLatin1Char('\\')) && !QFileInfo::exists(base.filePath(relative)))
		relative.replace(QLatin1Char('\\'), QLatin1Char('/'));
	return QDir::cleanPath(base.absoluteFilePath(relative));
}

namespace Detail
{
inline qint64 integer(const QString &value, qint64 fallback = 0)
{
	bool ok = false;
	const auto number = value.toLongLong(&ok);
	return ok ? number : fallback;
}

inline int smallInteger(const QString &value, int fallback = 0)
{
	bool ok = false;
	const auto number = value.toInt(&ok);
	return ok ? number : fallback;
}

inline int tabColour(int id) { return id >= 0 && id < 5 ? id : -1; }
}

// The reader enters on <File> and leaves on </File>. Extra attributes are data,
// including backupFilePath. The manual session reader never opens a backup.
inline bool readFile(QXmlStreamReader &xml, File &output)
{
	if (!xml.isStartElement() || xml.qualifiedName() != QLatin1String("File"))
	{
		xml.raiseError(NppSession::diagnostic("session.xml-expected-file"));
		return false;
	}
	File file;
	auto &attrs = file.extraAttributes;
	for (const auto &attr : xml.attributes())
		if (attr.namespaceUri().isEmpty())
			attrs.insert(attr.name().toString(), attr.value().toString());
	file.filename = attrs.take("filename");
	if (file.filename.isEmpty())
	{
		xml.raiseError(NppSession::diagnostic("session.xml-missing-filename"));
		return false;
	}
	file.lang = attrs.take("lang");
	file.firstVisibleLine = Detail::integer(attrs.take("firstVisibleLine"));
	file.startPos = Detail::integer(attrs.take("startPos"));
	file.endPos = Detail::integer(attrs.take("endPos"));
	file.xOffset = Detail::integer(attrs.take("xOffset"));
	file.scrollWidth = Detail::integer(attrs.take("scrollWidth"), 1);
	file.offset = Detail::integer(attrs.take("offset"));
	file.wrapCount = Detail::integer(attrs.take("wrapCount"));
	file.selMode = Detail::smallInteger(attrs.take("selMode"));
	file.encoding = Detail::smallInteger(attrs.take("encoding"), -1);
	file.tabColourId = Detail::tabColour(Detail::smallInteger(attrs.take("tabColourId"), -1));
	file.userReadOnly = attrs.take("userReadOnly") == QLatin1String("yes");
	file.wordWrap = attrs.take("wordWrap") == QLatin1String("yes");
	file.tabPinned = attrs.take("tabPinned") == QLatin1String("yes");
	file.rtl = attrs.take("RTL") == QLatin1String("yes");
	while (xml.readNextStartElement())
	{
		const auto name = xml.qualifiedName();
		if (name == QLatin1String("Mark") || name == QLatin1String("Fold"))
		{
			const auto line = Detail::integer(xml.attributes().value("line").toString(), -1);
			if (line >= 0)
				(name == QLatin1String("Mark") ? file.marks : file.folds).append(line);
		}
		xml.skipCurrentElement();
	}
	if (xml.hasError())
		return false;
	output = std::move(file);
	return true;
}

inline void writeFile(QXmlStreamWriter &xml, const File &file)
{
	xml.writeStartElement("File");
	auto attrs = file.extraAttributes;
	attrs.insert("filename", file.filename);
	attrs.insert("lang", file.lang);
	attrs.insert("firstVisibleLine", QString::number(file.firstVisibleLine));
	attrs.insert("startPos", QString::number(file.startPos));
	attrs.insert("endPos", QString::number(file.endPos));
	attrs.insert("xOffset", QString::number(file.xOffset));
	attrs.insert("scrollWidth", QString::number(file.scrollWidth));
	attrs.insert("offset", QString::number(file.offset));
	attrs.insert("wrapCount", QString::number(file.wrapCount));
	attrs.insert("selMode", QString::number(file.selMode));
	attrs.insert("encoding", QString::number(file.encoding));
	attrs.insert("tabColourId", QString::number(Detail::tabColour(file.tabColourId)));
	attrs.insert("userReadOnly", file.userReadOnly ? "yes" : "no");
	attrs.insert("wordWrap", file.wordWrap ? "yes" : "no");
	attrs.insert("tabPinned", file.tabPinned ? "yes" : "no");
	attrs.insert("RTL", file.rtl ? "yes" : "no");
	for (auto attr = attrs.cbegin(); attr != attrs.cend(); ++attr)
		xml.writeAttribute(attr.key(), attr.value());
	const auto writeLines = [&](const QString &name, const QList<qint64> &lines) {
		for (const auto line : lines)
		{
			xml.writeEmptyElement(name);
			xml.writeAttribute("line", QString::number(line));
		}
	};
	writeLines(QStringLiteral("Mark"), file.marks);
	writeLines(QStringLiteral("Fold"), file.folds);
	xml.writeEndElement();
}

inline FileBrowser readBrowser(QXmlStreamReader &xml)
{
	FileBrowser browser;
	browser.selected = xml.attributes().value("latestSelectedItem").toString();
	while (xml.readNextStartElement())
	{
		const auto folderName = xml.attributes().value("foldername").toString();
		if (xml.qualifiedName() != QLatin1String("root") || folderName.isEmpty())
		{
			xml.skipCurrentElement();
			continue;
		}
		Folder folder{folderName, {}};
		while (xml.readNextStartElement())
		{
			const auto path = xml.attributes().value("path").toString();
			if (xml.qualifiedName() == QLatin1String("expanded") && !path.isEmpty())
				folder.expanded.append(path);
			xml.skipCurrentElement();
		}
		browser.roots.append(std::move(folder));
	}
	return browser;
}

inline void writeBrowser(QXmlStreamWriter &xml, const FileBrowser &browser)
{
	xml.writeStartElement("FileBrowser");
	xml.writeAttribute("latestSelectedItem", browser.selected);
	for (const auto &folder : browser.roots)
	{
		xml.writeStartElement("root");
		xml.writeAttribute("foldername", folder.name);
		for (const auto &path : folder.expanded)
		{
			xml.writeEmptyElement("expanded");
			xml.writeAttribute("path", path);
		}
		xml.writeEndElement();
	}
	xml.writeEndElement();
}

namespace Detail
{
inline void readView(QXmlStreamReader &xml, View &view)
{
	view.activeIndex = std::max(0, smallInteger(xml.attributes().value("activeIndex").toString()));
	while (xml.readNextStartElement())
	{
		if (xml.qualifiedName() != QLatin1String("File"))
			xml.skipCurrentElement();
		else
		{
			File file;
			if (!readFile(xml, file))
				return;
			view.files.append(std::move(file));
		}
	}
}

inline void readSession(QXmlStreamReader &xml, Document &session)
{
	session.activeView = smallInteger(xml.attributes().value("activeView").toString()) == 1 ? 1 : 0;
	bool mainSeen = false, subSeen = false;
	while (xml.readNextStartElement())
	{
		const auto name = xml.qualifiedName();
		if (name == QLatin1String("mainView") || name == QLatin1String("subView"))
		{
			const bool main = name == QLatin1String("mainView");
			if (std::exchange(main ? mainSeen : subSeen, true))
			{
				xml.raiseError(NppSession::diagnostic("session.xml-duplicate-view"));
				return;
			}
			readView(xml, main ? session.mainView : session.subView);
		}
		else if (name == QLatin1String("FileBrowser"))
			session.fileBrowser = readBrowser(xml);
		else
			xml.skipCurrentElement();
	}
}

inline QString parse(QXmlStreamReader &xml, Document &output)
{
	Document session;
	while (!xml.atEnd() && !xml.isStartElement())
	{
		xml.readNext();
		if (xml.isDTD())
			xml.raiseError(NppSession::diagnostic("session.xml-forbidden-dtd"));
	}
	if (!xml.hasError() && (xml.qualifiedName() != QLatin1String("NotepadPlus") || !xml.namespaceUri().isEmpty()))
		xml.raiseError(NppSession::diagnostic("session.xml-expected-root"));
	bool seen = false;
	while (!xml.hasError() && xml.readNextStartElement())
	{
		if (xml.qualifiedName() != QLatin1String("Session"))
			xml.skipCurrentElement();
		else if (std::exchange(seen, true))
			xml.raiseError(NppSession::diagnostic("session.xml-duplicate-session"));
		else
			readSession(xml, session);
	}
	if (!xml.hasError() && !seen)
		xml.raiseError(NppSession::diagnostic("session.xml-missing-session"));
	while (!xml.atEnd())
		xml.readNext();
	if (xml.hasError())
		return NppSession::diagnostic("session.xml-error-location").arg(xml.errorString(), QString::number(xml.lineNumber()), QString::number(xml.columnNumber()));
	output = std::move(session);
	return {};
}
}

inline QString read(const QString &sessionPath, Document &output)
{
	QFile file(sessionPath);
	if (!file.open(QIODevice::ReadOnly))
		return file.errorString();
	QXmlStreamReader xml(&file);
	return Detail::parse(xml, output);
}

inline QString write(const QString &sessionPath, const Document &session)
{
	QByteArray data;
	QXmlStreamWriter xml(&data);
	xml.setAutoFormatting(true);
	xml.writeStartDocument();
	xml.writeStartElement("NotepadPlus");
	xml.writeStartElement("Session");
	xml.writeAttribute("activeView", QString::number(session.activeView));
	const auto writeView = [&](const QString &name, const View &view) {
		xml.writeStartElement(name);
		xml.writeAttribute("activeIndex", QString::number(view.activeIndex));
		for (const auto &file : view.files)
			writeFile(xml, file);
		xml.writeEndElement();
	};
	writeView(QStringLiteral("mainView"), session.mainView);
	writeView(QStringLiteral("subView"), session.subView);
	if (session.fileBrowser)
		writeBrowser(xml, *session.fileBrowser);
	xml.writeEndDocument();
	if (xml.hasError())
		return NppSession::diagnostic("session.xml-write");
	// Verify before replacing a previous session, including on Qt versions that
	// do not report every invalid XML character at write time.
	QXmlStreamReader verification(data);
	Document checked;
	if (const auto error = Detail::parse(verification, checked); !error.isEmpty())
		return error;
	QSaveFile file(sessionPath);
	file.setDirectWriteFallback(false);
	if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
		return file.errorString();
	return {};
}
}
