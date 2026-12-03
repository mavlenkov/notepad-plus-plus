#pragma once

// Port of the print commands: Notepad_plus::filePrint and the upstream
// ScintillaComponent/Printer.cpp pipeline (margins, header/footer variables,
// line numbers, form feed page breaks, selection and page ranges) onto
// QtPrintSupport. Deviations from upstream are documented in PORTING.md.
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <limits>

#include <QDateTime>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QLocale>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPrinterInfo>
#include <QPageLayout>
#include <QDialog>
#include <QSettings>
#include <QStringList>

#include <ScintillaEditBase.h>

namespace NppPrint
{
struct Settings
{
	// Upstream defaults from struct PrintSettings in Parameters.h: line numbers
	// on, no form feed breaks, empty headers/footers, no user margins.
	bool lineNumbers = true;
	bool formFeedPageBreak = false;
	QString headerLeft, headerMiddle, headerRight;
	QString footerLeft, footerMiddle, footerRight;
	// Hundredths of a millimetre, like the upstream RECT _marge; zero means absent.
	int marginLeft = 0, marginTop = 0, marginRight = 0, marginBottom = 0;

	bool headerPresent() const { return !headerLeft.isEmpty() || !headerMiddle.isEmpty() || !headerRight.isEmpty(); }
	bool footerPresent() const { return !footerLeft.isEmpty() || !footerMiddle.isEmpty() || !footerRight.isEmpty(); }
	bool userMarginsPresent() const { return marginLeft || marginTop || marginRight || marginBottom; }

	static Settings load(QSettings &preferences)
	{
		Settings settings;
		preferences.beginGroup(QStringLiteral("Print"));
		settings.lineNumbers = preferences.value(QStringLiteral("lineNumber"), true).toBool();
		settings.formFeedPageBreak = preferences.value(QStringLiteral("formFeedPageBreak"), false).toBool();
		settings.headerLeft = preferences.value(QStringLiteral("headerLeft")).toString();
		settings.headerMiddle = preferences.value(QStringLiteral("headerMiddle")).toString();
		settings.headerRight = preferences.value(QStringLiteral("headerRight")).toString();
		settings.footerLeft = preferences.value(QStringLiteral("footerLeft")).toString();
		settings.footerMiddle = preferences.value(QStringLiteral("footerMiddle")).toString();
		settings.footerRight = preferences.value(QStringLiteral("footerRight")).toString();
		settings.marginLeft = preferences.value(QStringLiteral("marginLeft"), 0).toInt();
		settings.marginTop = preferences.value(QStringLiteral("marginTop"), 0).toInt();
		settings.marginRight = preferences.value(QStringLiteral("marginRight"), 0).toInt();
		settings.marginBottom = preferences.value(QStringLiteral("marginBottom"), 0).toInt();
		preferences.endGroup();
		return settings;
	}
};

// The upstream header/footer variables of Printer.cpp. Date and time formats
// follow the user locale like the Win32 GetDateFormat/GetTimeFormat calls.
inline QString expandVariables(QString text, int page)
{
	const QLocale locale;
	const QDateTime now = QDateTime::currentDateTime();
	text.replace(QStringLiteral("$(SHORT_DATE)"), locale.toString(now.date(), QLocale::ShortFormat));
	text.replace(QStringLiteral("$(LONG_DATE)"), locale.toString(now.date(), QLocale::LongFormat));
	text.replace(QStringLiteral("$(TIME)"), locale.toString(now.time(), QStringLiteral("hh:mm")));
	text.replace(QStringLiteral("$(CURRENT_PRINTING_PAGE)"), QString::number(page));
	return text;
}

struct VisualLine
{
	QString text;
	int number = 0; // 1-based document line number, 0 for wrapped continuations
};

// Lays the document text out into pages the way upstream does with Scintilla's
// FORMATRANGE: long lines wrap at the printable width, a form feed optionally
// breaks the page, and headers/footers plus the inner margin shrink the text area.
// All measurement is in device-independent points.
struct Layout
{
	QList<QList<VisualLine>> pages;
	qreal textLeft = 0, textTop = 0, textRight = 0, textBottom = 0;
	qreal lineHeight = 0, numberWidth = 0;
	int firstDocumentLine = 0;
};

inline Layout layoutDocument(const QString &text, int firstLineNumber, const QFont &font, const QFont &marginFont,
	const Settings &settings, qreal pageWidth, qreal pageHeight, qreal mmToDevice)
{
	Layout layout;
	const QFontMetricsF metrics(font);
	layout.lineHeight = metrics.lineSpacing();
	qreal digitsWidth = 0;
	if (settings.lineNumbers)
	{
		const QFontMetricsF marginMetrics(marginFont);
		const int lines = int(text.count(u'\n')) + 2;
		digitsWidth = marginMetrics.horizontalAdvance(QString::number(lines)) + marginMetrics.horizontalAdvance(QStringLiteral("  "));
	}
	layout.numberWidth = digitsWidth;

	// The upstream inner margin is one and a half text line heights on every side.
	const qreal printMargin = layout.lineHeight + layout.lineHeight / 2;
	QFont headerFont = font;
	headerFont.setPixelSize(qMax(6, int(std::lround(font.pixelSize() * 0.75))));
	const qreal headerHeight = settings.headerPresent() ? QFontMetricsF(headerFont).lineSpacing() * 1.5 : 0;
	const qreal footerHeight = settings.footerPresent() ? QFontMetricsF(headerFont).lineSpacing() * 1.5 : 0;
	const qreal userLeft = settings.marginLeft / 100.0 * mmToDevice;
	const qreal userTop = settings.marginTop / 100.0 * mmToDevice;
	const qreal userRight = settings.marginRight / 100.0 * mmToDevice;
	const qreal userBottom = settings.marginBottom / 100.0 * mmToDevice;

	layout.textLeft = printMargin + userLeft + digitsWidth;
	layout.textTop = printMargin + userTop + headerHeight;
	layout.textRight = pageWidth - printMargin - userRight;
	layout.textBottom = pageHeight - printMargin - userBottom - footerHeight;
	const qreal wrapWidth = layout.textRight - layout.textLeft;

	// Split into logical lines, breaking pages at form feeds when enabled.
	QStringList logical;
	QString current;
	int lineIndex = firstLineNumber;
	QList<QPair<QString, bool>> splitLines; // line text, form feed break after
	for (int index = 0; index <= text.size(); ++index)
	{
		const QChar ch = index < text.size() ? text.at(index) : QChar(u'\n');
		if (settings.formFeedPageBreak && ch == u'\f')
		{
			splitLines.append(qMakePair(current, true));
			current.clear();
			continue;
		}
		if (ch == u'\n' || ch == u'\r' || index == text.size())
		{
			if (ch == u'\r' && index + 1 < text.size() && text.at(index + 1) == u'\n')
				++index;
			splitLines.append(qMakePair(current, false));
			current.clear();
			// A trailing newline does not add a phantom empty line, but a final
			// unterminated line is real content and must be printed.
			if (index == text.size() && splitLines.last().first.isEmpty())
				splitLines.removeLast();
			continue;
		}
		current += ch;
	}

	layout.pages.append(QList<VisualLine>());
	qreal y = layout.textTop;
	const qreal charWidth = metrics.horizontalAdvance(u'M');
	for (const auto &[line, breakAfter] : splitLines)
	{
		// Wrap at the printable width, like Scintilla's FORMATRANGE does.
		QString rest = line;
		bool firstPiece = true;
		do
		{
			QString piece = rest;
			if (metrics.horizontalAdvance(piece) > wrapWidth)
			{
				const int chars = qMax(1, int(wrapWidth / charWidth));
				piece = rest.left(chars);
			}
			rest = rest.mid(piece.size());
			if (y + layout.lineHeight > layout.textBottom + 0.5)
			{
				layout.pages.append(QList<VisualLine>());
				y = layout.textTop;
			}
			layout.pages.last().append(VisualLine{piece, firstPiece ? lineIndex + 1 : 0});
			firstPiece = false;
			y += layout.lineHeight;
		} while (!rest.isEmpty());
		++lineIndex;
		if (breakAfter)
		{
			layout.pages.append(QList<VisualLine>());
			y = layout.textTop;
		}
	}
	while (layout.pages.size() > 1 && layout.pages.last().isEmpty())
		layout.pages.removeLast();
	return layout;
}

// Prints the given byte range of the editor document. Returns the number of
// pages actually sent to the printer.
inline int printBytes(ScintillaEditBase &editor, QPrinter &printer, qint64 startPos, qint64 endPos,
	const Settings &settings, int firstPage, int lastPage)
{
	if (endPos < startPos)
		std::swap(startPos, endPos);
	const qint64 length = editor.send(SCI_GETLENGTH);
	startPos = std::clamp<qint64>(startPos, 0, length);
	endPos = std::clamp<qint64>(endPos, 0, length);
	QByteArray bytes;
	if (endPos > startPos)
	{
		const auto *document = reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER));
		bytes = QByteArray(document + startPos, endPos - startPos);
	}
	const QString text = QString::fromUtf8(bytes);

	// The document font, like upstream printing with the Scintilla fonts. All
	// measurement happens in device pixels of the actual printer so that fonts,
	// wrapping and page geometry share one coordinate system at any resolution.
	const double resolution = printer.resolution();
	QByteArray fontName(64, '\0');
	editor.send(SCI_STYLEGETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(fontName.data()));
	const int fontSize = int(editor.send(SCI_STYLEGETSIZE, STYLE_DEFAULT));
	QFont font(QString::fromUtf8(fontName.constData()));
	if (font.family().isEmpty())
		font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	font.setPixelSize(qMax(1, int(std::lround(fontSize * resolution / 72.0))));
	QFont marginFont = font;
	marginFont.setPixelSize(qMax(1, int(std::lround(qMax(6, fontSize - 2) * resolution / 72.0))));

	const QRectF pageRect = printer.pageRect(QPrinter::DevicePixel);
	const int firstLine = settings.lineNumbers ? int(editor.send(SCI_LINEFROMPOSITION, startPos)) : 0;
	const Layout layout = layoutDocument(text, firstLine, font, marginFont, settings, pageRect.width(), pageRect.height(),
		resolution / 25.4);

	QPainter painter;
	if (!painter.begin(&printer))
		return 0;
	int printed = 0;
	for (int page = 1; page <= layout.pages.size(); ++page)
	{
		if (page < firstPage || page > lastPage)
			continue;
		if (printed)
			printer.newPage();
		painter.save();
		QFont headerFont = font;
		headerFont.setPixelSize(qMax(1, int(std::lround(font.pixelSize() * 0.75))));
		const QFontMetricsF headerMetrics(headerFont);
		const qreal headerLine = QFontMetricsF(headerFont).lineSpacing();
		painter.setPen(Qt::black);
		if (settings.headerPresent())
		{
			painter.setFont(headerFont);
			const qreal base = layout.textTop - headerLine / 2;
			const auto part = [&](const QString &text, int align) {
				if (text.isEmpty())
					return;
				const QString expanded = expandVariables(text, page);
				painter.drawText(QRectF(layout.textLeft + (align == 0 ? 5 : 0), base - headerLine, layout.textRight - layout.textLeft - (align == 0 ? 5 : 0), headerLine),
					align == 0 ? Qt::AlignLeft : align == 1 ? Qt::AlignHCenter : Qt::AlignRight, expanded);
			};
			part(settings.headerLeft, 0);
			part(settings.headerMiddle, 1);
			part(settings.headerRight, 2);
			painter.drawLine(QPointF(layout.textLeft, layout.textTop - headerLine / 4), QPointF(layout.textRight, layout.textTop - headerLine / 4));
		}
		if (settings.footerPresent())
		{
			painter.setFont(headerFont);
			const qreal base = layout.textBottom + headerLine / 2;
			const auto part = [&](const QString &text, int align) {
				if (text.isEmpty())
					return;
				const QString expanded = expandVariables(text, page);
				painter.drawText(QRectF(layout.textLeft + (align == 0 ? 5 : 0), base, layout.textRight - layout.textLeft - (align == 0 ? 5 : 0), headerLine),
					align == 0 ? Qt::AlignLeft : align == 1 ? Qt::AlignHCenter : Qt::AlignRight, expanded);
			};
			part(settings.footerLeft, 0);
			part(settings.footerMiddle, 1);
			part(settings.footerRight, 2);
		}
		qreal y = layout.textTop;
		for (const VisualLine &line : layout.pages.at(page - 1))
		{
			if (line.number && settings.lineNumbers)
			{
				painter.setFont(marginFont);
				painter.drawText(QRectF(layout.textLeft - layout.numberWidth, y, layout.numberWidth - headerMetrics.horizontalAdvance(u' '), layout.lineHeight),
					Qt::AlignRight, QString::number(line.number));
			}
			painter.setFont(font);
			painter.drawText(QPointF(layout.textLeft, y + QFontMetricsF(font).ascent()), line.text);
			y += layout.lineHeight;
		}
		painter.restore();
		++printed;
	}
	painter.end();
	return printed;
}


// Persists the page setup chosen in the print dialog across restarts, like the
// upstream printer DEVMODE remembering orientation and margins.
inline void savePageLayout(QSettings &preferences, const QPageLayout &layout)
{
	preferences.beginGroup(QStringLiteral("PrintPage"));
	preferences.setValue(QStringLiteral("orientation"), int(layout.orientation()));
	const QMarginsF margins = layout.margins(QPageLayout::Millimeter);
	preferences.setValue(QStringLiteral("marginLeft"), margins.left());
	preferences.setValue(QStringLiteral("marginTop"), margins.top());
	preferences.setValue(QStringLiteral("marginRight"), margins.right());
	preferences.setValue(QStringLiteral("marginBottom"), margins.bottom());
	preferences.setValue(QStringLiteral("pageSizeId"), int(layout.pageSize().id()));
	preferences.endGroup();
}

inline void restorePageLayout(QSettings &preferences, QPrinter &printer)
{
	preferences.beginGroup(QStringLiteral("PrintPage"));
	if (!preferences.contains(QStringLiteral("orientation")))
	{
		preferences.endGroup();
		return;
	}
	QPageLayout layout = printer.pageLayout();
	layout.setOrientation(QPageLayout::Orientation(preferences.value(QStringLiteral("orientation")).toInt()));
	layout.setPageSize(QPageSize(QPageSize::PageSizeId(preferences.value(QStringLiteral("pageSizeId"), int(QPageSize::A4)).toInt())));
	layout.setUnits(QPageLayout::Millimeter);
	layout.setMargins(QMarginsF(preferences.value(QStringLiteral("marginLeft")).toDouble(),
		preferences.value(QStringLiteral("marginTop")).toDouble(),
		preferences.value(QStringLiteral("marginRight")).toDouble(),
		preferences.value(QStringLiteral("marginBottom")).toDouble()));
	preferences.endGroup();
	printer.setPageLayout(layout);
}

// IDM_FILE_PRINT: the system print dialog. Like upstream, a non-empty selection
// enables printing just the selection and the page range limits the output;
// cancelling sends nothing anywhere.
inline int printWithDialog(QWidget *parent, ScintillaEditBase &editor, QSettings &preferences)
{
	QPrinter printer(QPrinter::HighResolution);
	restorePageLayout(preferences, printer);
	printer.setDocName(QStringLiteral("Notepad++"));
	QPrintDialog dialog(&printer, parent);
	const auto start = editor.send(SCI_GETSELECTIONSTART);
	const auto end = editor.send(SCI_GETSELECTIONEND);
	const bool hasSelection = end > start;
	if (hasSelection)
		dialog.setOption(QAbstractPrintDialog::PrintSelection, true);
	if (dialog.exec() != QDialog::Accepted)
		return 0;
	qint64 rangeStart = 0, rangeEnd = editor.send(SCI_GETLENGTH);
	if (hasSelection && dialog.printRange() == QAbstractPrintDialog::Selection)
	{
		rangeStart = start;
		rangeEnd = end;
	}
	int firstPage = 1, lastPage = std::numeric_limits<int>::max();
	if (dialog.printRange() == QAbstractPrintDialog::PageRange)
	{
		firstPage = dialog.fromPage();
		lastPage = dialog.toPage();
	}
	const Settings settings = Settings::load(preferences);
	const int printed = printBytes(editor, printer, rangeStart, rangeEnd, settings, firstPage, lastPage);
	if (printed > 0)
	{
		savePageLayout(preferences, printer.pageLayout());
		preferences.sync();
	}
	return printed;
}

inline int printNow(ScintillaEditBase &editor, QPrinter &printer, const Settings &settings)
{
	printer.setDocName(QStringLiteral("Notepad++"));
	// Upstream PRINTNOW prints the whole document on the default printer even
	// when a selection exists.
	return printBytes(editor, printer, 0, editor.send(SCI_GETLENGTH), settings, 1, std::numeric_limits<int>::max());
}
}
