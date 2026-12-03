#pragma once

// Port of the single remaining Edit menu commands: Insert Date/Time (short, long,
// customized), Redact Selection, Copy All File Names/Paths, Open Selected File /
// Containing Folder in Explorer, Search on Internet and the Search Engine
// preferences page. Behaviour hand-derived from NppCommands.cpp, Common.cpp
// (getDateTimeStrFrom, buf2Clipboard) and preferenceDlg.cpp of this checkout.
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QDateTime>
#include <QLocale>
#include <QProcess>
#include <QSettings>
#include <QUrl>

#include "ScintillaEditBase.h"
#include "ui-language.h"

namespace NppEditExtras
{
// Windows GetDateFormatEx picture tokens interpreted over the user's regional
// data: d/dd/ddd/dddd, M/MM/MMM/MMMM, y/yy/yyyy, h/hh/H/HH, m/mm, s/ss, t/tt, gg,
// with single-quoted literals. The upstream passes the format string through
// GetTimeFormatEx first and GetDateFormatEx second; here one pass covers both.
inline QString formatDateTime(const QString &format, const QDateTime &moment, const QLocale &locale)
{
	static const QStringList tokens{"dddd", "ddd", "dd", "d", "MMMM", "MMM", "MM", "M",
		"yyyy", "yy", "y", "HH", "H", "hh", "h", "mm", "m", "ss", "s", "tt", "t", "gg"};
	QString result;
	const QDate date = moment.date();
	const QTime time = moment.time();
	for (int i = 0; i < format.size();)
	{
		const QChar ch = format.at(i);
		if (ch == QLatin1Char('\''))
		{
			const int close = format.indexOf(QLatin1Char('\''), i + 1);
			if (close < 0)
			{
				result += format.mid(i + 1);
				break;
			}
			if (close == i + 1)
				result += QLatin1Char('\''); // doubled quote inside a literal
			else
				result += format.mid(i + 1, close - i - 1);
			i = close + 1;
			continue;
		}
		QString matched;
		for (const auto &token : tokens)
			if (format.mid(i, token.size()) == token)
			{
				matched = token;
				break;
			}
		if (matched.isEmpty())
		{
			result += ch;
			++i;
			continue;
		}
		i += matched.size();
		if (matched == QLatin1String("dddd")) result += locale.dayName(date.dayOfWeek(), QLocale::LongFormat);
		else if (matched == QLatin1String("ddd")) result += locale.dayName(date.dayOfWeek(), QLocale::ShortFormat);
		else if (matched == QLatin1String("dd")) result += QString::number(date.day()).rightJustified(2, QLatin1Char('0'));
		else if (matched == QLatin1String("d")) result += QString::number(date.day());
		else if (matched == QLatin1String("MMMM")) result += locale.monthName(date.month(), QLocale::LongFormat);
		else if (matched == QLatin1String("MMM")) result += locale.monthName(date.month(), QLocale::ShortFormat);
		else if (matched == QLatin1String("MM")) result += QString::number(date.month()).rightJustified(2, QLatin1Char('0'));
		else if (matched == QLatin1String("M")) result += QString::number(date.month());
		else if (matched == QLatin1String("yyyy")) result += QString::number(date.year());
		else if (matched == QLatin1String("yy") || matched == QLatin1String("y")) result += QString::number(date.year() % 100).rightJustified(2, QLatin1Char('0'));
		else if (matched == QLatin1String("HH")) result += QString::number(time.hour()).rightJustified(2, QLatin1Char('0'));
		else if (matched == QLatin1String("H")) result += QString::number(time.hour());
		else if (matched == QLatin1String("hh")) result += QString::number(time.hour() % 12 == 0 ? 12 : time.hour() % 12).rightJustified(2, QLatin1Char('0'));
		else if (matched == QLatin1String("h")) result += QString::number(time.hour() % 12 == 0 ? 12 : time.hour() % 12);
		else if (matched == QLatin1String("mm")) result += QString::number(time.minute()).rightJustified(2, QLatin1Char('0'));
		else if (matched == QLatin1String("m")) result += QString::number(time.minute());
		else if (matched == QLatin1String("ss")) result += QString::number(time.second()).rightJustified(2, QLatin1Char('0'));
		else if (matched == QLatin1String("s")) result += QString::number(time.second());
		else if (matched == QLatin1String("tt")) result += time.hour() < 12 ? locale.amText() : locale.pmText();
		else if (matched == QLatin1String("t")) result += (time.hour() < 12 ? locale.amText() : locale.pmText()).left(1);
		else if (matched == QLatin1String("gg")) result += QString(); // era: no regional equivalent in QLocale
	}
	return result;
}

inline QString reverseOrderKey() { return QStringLiteral("dateTime/reverseDefaultOrder"); }
inline QString customFormatKey() { return QStringLiteral("dateTime/customizedFormat"); }

// Short/long insertions: TIME + DATE by default (the Microsoft Notepad order the
// upstream keeps), DATE + TIME when the reverse setting is on. The time has no
// seconds (TIME_NOSECONDS), the date follows the regional short/long format.
inline QString insertableDateTime(bool shortFormat, bool reverse, const QLocale &locale = QLocale::system())
{
	const QDateTime now = QDateTime::currentDateTime();
	const QString date = locale.toString(now.date(), shortFormat ? QLocale::ShortFormat : QLocale::LongFormat);
	const QString time = locale.toString(now.time(), QLocale::ShortFormat);
	return reverse ? date + QLatin1Char(' ') + time : time + QLatin1Char(' ') + date;
}

inline QString customizedDateTime(const QSettings &prefs, const QLocale &locale = QLocale::system())
{
	const QString format = prefs.value(customFormatKey(), QStringLiteral("yyyy-MM-dd HH:mm:ss")).toString();
	return formatDateTime(format, QDateTime::currentDateTime(), locale);
}

// One undoable insertion at whatever the selection is, exactly like the upstream
// BEGINUNDOACTION/REPLACESEL/ADDTEXT/ENDUNDOACTION sequence. Scintilla itself
// rejects the edit in a read-only document.
inline void insertTextOnce(ScintillaEditBase &editor, const QString &text)
{
	const QByteArray bytes = text.toUtf8();
	editor.send(SCI_BEGINUNDOACTION);
	editor.sends(SCI_REPLACESEL, 0, "");
	editor.sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
	editor.send(SCI_ENDUNDOACTION);
}

// Redact Selection: each character of every selection becomes the mask glyph,
// CR/LF pass through. Unicode documents use U+2588 (or U+2022 hmm — ● U+25CF
// with Shift), legacy-encoded ones #/. exactly like the upstream ANSI branch.
// One undo action for the whole command, positions computed per character.
inline void redactSelection(ScintillaEditBase &editor, bool bullet, bool unicodeDocument)
{
	const QByteArray mask = unicodeDocument
		? (bullet ? QByteArray("\xE2\x97\x8F", 3) : QByteArray("\xE2\x96\x88", 3))
		: (bullet ? QByteArray(".") : QByteArray("#"));
	editor.send(SCI_BEGINUNDOACTION);
	const int count = int(editor.send(SCI_GETSELECTIONS));
	for (int i = 0; i < count; ++i)
	{
		const sptr_t start = editor.send(SCI_GETSELECTIONNSTART, i);
		const sptr_t end = editor.send(SCI_GETSELECTIONNEND, i);
		const int chars = int(editor.send(SCI_COUNTCHARACTERS, start, end));
		if (!chars)
			continue;
		QByteArray replacement;
		for (int j = 0; j < chars; ++j)
		{
			const sptr_t bytePos = editor.send(SCI_POSITIONRELATIVE, start, j);
			const int at = int(editor.send(SCI_GETCHARAT, bytePos));
			if (at == '\r' || at == '\n')
				replacement += char(at);
			else
				replacement += mask;
		}
		editor.send(SCI_SETTARGETRANGE, start, end);
		editor.sends(SCI_REPLACETARGET, replacement.size(), replacement.constData());
	}
	editor.send(SCI_ENDUNDOACTION);
}

// The selected text as a filesystem path: $(VAR)/~ expansion is the Linux
// counterpart of the upstream ExpandEnvironmentStringsW; a relative path is
// resolved against the current document's directory, like the original.
inline QString resolveSelectedPath(const QString &selected, const QString &documentDir)
{
	QString path = selected.trimmed();
	if (path.startsWith(QLatin1String("~/")))
		path = QDir::homePath() + path.mid(1);
	static const QRegularExpression variable(QStringLiteral("\\$\\{?([A-Za-z_][A-Za-z0-9_]*)\\}?"));
	auto it = variable.globalMatch(path);
	while (it.hasNext())
	{
		const auto match = it.next();
		const QByteArray value = qgetenv(match.captured(1).toUtf8().constData());
		if (!value.isNull())
		{
			path.replace(match.capturedStart(), match.capturedLength(), QString::fromUtf8(value));
			it = variable.globalMatch(path); // positions shifted; restart the scan
		}
		else
			it = variable.globalMatch(path, match.capturedEnd());
	}
	if (!QFileInfo(path).isAbsolute() && !documentDir.isEmpty())
		path = documentDir + QLatin1Char('/') + path;
	return QDir::cleanPath(path);
}

// Search on Internet: engine URL from the settings, $(CURRENT_WORD) replaced by
// the selected text. A custom URL without a leading http(s) scheme falls back to
// Google, exactly like the upstream guard.
inline QString searchUrl(int choice, const QString &custom, const QString &word)
{
	QString url;
	switch (choice)
	{
		case 1: url = QStringLiteral("https://duckduckgo.com/?q=$(CURRENT_WORD)"); break;
		case 3: url = QStringLiteral("https://www.bing.com/search?q=$(CURRENT_WORD)"); break;
		case 4: url = QStringLiteral("https://search.yahoo.com/search?q=$(CURRENT_WORD)"); break;
		case 5: url = QStringLiteral("https://stackoverflow.com/search?q=$(CURRENT_WORD)"); break;
		case 0:
		{
			url = custom;
			url.removeIf([](QChar c) { return c.isSpace(); });
			if (!url.startsWith(QLatin1String("http://")) && !url.startsWith(QLatin1String("https://")))
				url = QStringLiteral("https://www.google.com/search?q=$(CURRENT_WORD)");
			break;
		}
		default: url = QStringLiteral("https://www.google.com/search?q=$(CURRENT_WORD)"); break;
	}
	return url.replace(QStringLiteral("$(CURRENT_WORD)"), word);
}

inline QString searchChoiceKey() { return QStringLiteral("searchEngine/choice"); }
inline QString searchCustomKey() { return QStringLiteral("searchEngine/custom"); }
}
