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
#include <QImage>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPrinterInfo>
#include <QRadioButton>
#include <QTimer>
#include <QFileInfo>
#include <QPageLayout>
#include <QDialog>
#include <QSettings>
#include <QSet>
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
	// Millimetres, like the upstream RECT _marge of preference.rc; zero means absent.
	int marginLeft = 0, marginTop = 0, marginRight = 0, marginBottom = 0;
	// SC_PRINT_* mode of the original Color Options; default COLOURONWHITE=3.
	int printOption = 3;
	// Header/footer fonts: upstream defaults Arial 9pt regular when unset.
	QString headerFontName, footerFontName;
	int headerFontSize = 0, footerFontSize = 0;
	bool headerFontBold = false, headerFontItalic = false;
	bool footerFontBold = false, footerFontItalic = false;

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
		settings.printOption = std::clamp(preferences.value(QStringLiteral("printOption"), 3).toInt(), 0, 3);
		settings.headerFontName = preferences.value(QStringLiteral("headerFontName")).toString();
		settings.footerFontName = preferences.value(QStringLiteral("footerFontName")).toString();
		settings.headerFontSize = preferences.value(QStringLiteral("headerFontSize"), 0).toInt();
		settings.footerFontSize = preferences.value(QStringLiteral("footerFontSize"), 0).toInt();
		settings.headerFontBold = preferences.value(QStringLiteral("headerFontBold"), false).toBool();
		settings.headerFontItalic = preferences.value(QStringLiteral("headerFontItalic"), false).toBool();
		settings.footerFontBold = preferences.value(QStringLiteral("footerFontBold"), false).toBool();
		settings.footerFontItalic = preferences.value(QStringLiteral("footerFontItalic"), false).toBool();
		preferences.endGroup();
		return settings;
	}
};

// The upstream header/footer variables of Printer.cpp and the preference page
// variable list: dates and time follow the user locale like the Win32
// GetDateFormat/GetTimeFormat calls, the file variables come from the printed
// document like expandNppEnvironmentStrs over the current buffer. For an
// unsaved document the untitled tab name is the only "path" the buffer has.
inline QString expandVariables(QString text, int page, const QString &filePath)
{
	const QLocale locale;
	const QDateTime now = QDateTime::currentDateTime();
	const QFileInfo file(filePath);
	text.replace(QStringLiteral("$(FULL_CURRENT_PATH)"), filePath);
	text.replace(QStringLiteral("$(FILE_NAME)"), file.fileName());
	text.replace(QStringLiteral("$(CURRENT_DIRECTORY)"), file.dir().absolutePath());
	text.replace(QStringLiteral("$(SHORT_DATE)"), locale.toString(now.date(), QLocale::ShortFormat));
	text.replace(QStringLiteral("$(LONG_DATE)"), locale.toString(now.date(), QLocale::LongFormat));
	text.replace(QStringLiteral("$(TIME)"), locale.toString(now.time(), QStringLiteral("hh:mm")));
	text.replace(QStringLiteral("$(CURRENT_PRINTING_PAGE)"), QString::number(page));
	return text;
}

inline QFont partFont(const QString &name, int size, bool bold, bool italic, const QFont &documentFont, double resolution)
{
	// Upstream default: Arial 9pt regular when the setting is empty.
	QFont font(name.isEmpty() ? QStringLiteral("Arial") : name);
	if (font.family().isEmpty())
		font = documentFont;
	font.setBold(bold);
	font.setItalic(italic);
	font.setPixelSize(qMax(1, int(std::lround((size > 0 ? size : 9) * resolution / 72.0))));
	return font;
}

struct VisualLine
{
	QString text;
	QVector<quint8> styles; // one style byte per QChar of text
	int number = 0; // 1-based document line number, 0 for wrapped continuations
};

// Per-style print attributes, transformed once by the Color Options mode like
// EditView.cxx does for vsPrint: InvertLight inverts both colours light-weighted,
// BlackOnWhite forces black on white, ColourOnWhite keeps the token foreground
// on white, WYSIWYG (NORMAL) keeps the screen colours.
inline QColor sciColour(int colourref)
{
	return QColor(colourref & 0xff, (colourref >> 8) & 0xff, (colourref >> 16) & 0xff);
}

struct StylePrint
{
	QFont font;
	QFontMetricsF metrics;
	QColor fore, back;
	bool underline = false;
	StylePrint(const QFont &f) : font(f), metrics(f) {}
};

inline QColor invertedLight(const QColor &orig)
{
	// InvertedLight of scintilla/src/EditView.cxx.
	unsigned int r = orig.red(), g = orig.green(), b = orig.blue();
	const unsigned int l = (r + g + b) / 3;
	if (l == 0)
		return Qt::white;
	const unsigned int il = 0xff - l;
	return QColor(int(std::min(r * il / l, 0xffu)), int(std::min(g * il / l, 0xffu)), int(std::min(b * il / l, 0xffu)));
}

struct Layout
{
	QList<QList<VisualLine>> pages;
	qreal textLeft = 0, textTop = 0, textRight = 0, textBottom = 0;
	qreal lineHeight = 0, numberWidth = 0;
	int firstDocumentLine = 0;
};

// Decoded document text with one style byte per character.
struct StyledText
{
	QString text;
	QVector<quint8> styles; // same length as text
};

inline StyledText decodeStyled(const QByteArray &bytes, const QByteArray &styleBytes)
{
	StyledText out;
	out.text.reserve(bytes.size());
	out.styles.reserve(bytes.size());
	int index = 0;
	while (index < bytes.size())
	{
		const auto lead = static_cast<unsigned char>(bytes[index]);
		int length = 1;
		char32_t code = lead;
		if (lead >= 0xF0) { length = 4; code = lead & 0x07; }
		else if (lead >= 0xE0) { length = 3; code = lead & 0x0F; }
		else if (lead >= 0xC0) { length = 2; code = lead & 0x1F; }
		if (index + length > bytes.size())
			length = 1, code = lead;
		for (int k = 1; k < length; ++k)
			code = (code << 6) | (static_cast<unsigned char>(bytes[index + k]) & 0x3F);
		const quint8 style = quint8(static_cast<unsigned char>(styleBytes.at(index)));
		if (code > 0xFFFF)
		{
			out.text.append(QChar::highSurrogate(code));
			out.styles.append(style);
			out.text.append(QChar::lowSurrogate(code));
			out.styles.append(style);
		}
		else
		{
			out.text.append(QChar(code));
			out.styles.append(style);
		}
		index += length;
	}
	return out;
}

// Horizontal tab advance like the upstream layout: positions are multiples of
// the document tab width measured from the visual line start.
inline qreal tabAdvance(qreal x, qreal tabWidthPx)
{
	if (tabWidthPx <= 0)
		return 0;
	return (std::floor(x / tabWidthPx) + 1) * tabWidthPx - x;
}

inline Layout layoutDocument(const StyledText &styled, int firstLineNumber,
	const QList<StylePrint> &stylePrints, const QFont &marginFont,
	const QFont &headerFont, const QFont &footerFont,
	const Settings &settings, qreal pageWidth, qreal pageHeight, qreal mmToDevice, qreal printMargin, qreal lineHeight,
	qreal tabWidthPx)
{
	Layout layout;
	layout.lineHeight = lineHeight;
	qreal digitsWidth = 0;
	if (settings.lineNumbers)
	{
		const QFontMetricsF marginMetrics(marginFont);
		const int lines = int(styled.text.count(u'\n')) + 2;
		digitsWidth = marginMetrics.horizontalAdvance(QString::number(lines)) + marginMetrics.horizontalAdvance(QStringLiteral("  "));
	}
	layout.numberWidth = digitsWidth;

	const qreal headerHeight = settings.headerPresent() ? QFontMetricsF(headerFont).lineSpacing() * 1.5 : 0;
	const qreal footerHeight = settings.footerPresent() ? QFontMetricsF(footerFont).lineSpacing() * 1.5 : 0;
	const qreal userLeft = settings.marginLeft * mmToDevice;
	const qreal userTop = settings.marginTop * mmToDevice;
	const qreal userRight = settings.marginRight * mmToDevice;
	const qreal userBottom = settings.marginBottom * mmToDevice;

	layout.textLeft = printMargin + userLeft + digitsWidth;
	layout.textTop = printMargin + userTop + headerHeight;
	layout.textRight = pageWidth - printMargin - userRight;
	layout.textBottom = pageHeight - printMargin - userBottom - footerHeight;
	const qreal wrapWidth = layout.textRight - layout.textLeft;

	// Split into logical lines, breaking pages at form feeds when enabled.
	struct Logical { int start = 0, length = 0; bool breakAfter = false; };
	QList<Logical> logical;
	{
		int start = 0;
		for (int index = 0; index <= styled.text.size(); ++index)
		{
			const QChar ch = index < styled.text.size() ? styled.text.at(index) : QChar(u'\n');
			if (settings.formFeedPageBreak && ch == u'\f')
			{
				logical.append(Logical{start, index - start, true});
				start = index + 1;
				continue;
			}
			const bool end = index == styled.text.size();
			if (ch == u'\n' || ch == u'\r' || end)
			{
				int extra = 0;
				if (ch == u'\r' && index + 1 < styled.text.size() && styled.text.at(index + 1) == u'\n')
					extra = 1;
				const bool emptyTail = end && index == start;
				if (!emptyTail)
					logical.append(Logical{start, index - start, false});
				start = index + 1 + extra;
				index += extra;
				continue;
			}
		}
	}

	layout.pages.append(QList<VisualLine>());
	qreal y = layout.textTop;
	int lineIndex = firstLineNumber;
	for (const Logical &line : logical)
	{
		// Wrap at the printable width measuring every character with the font of
		// its own style, like Scintilla's FORMATRANGE layout.
		int pos = line.start;
		const int end = line.start + line.length;
		bool firstPiece = true;
		do
		{
			int pieceEnd = pos;
			qreal width = 0;
			// Measure in whole units: a tab advances to the next stop like the
			// upstream layout; a surrogate pair is one glyph and is never torn,
			// neither by measurement nor by the wrap boundary.
			const auto unitAt = [&](int at, int &unitLen) -> qreal {
				unitLen = 1;
				const QChar ch = styled.text.at(at);
				if (ch == u'\t')
					return tabAdvance(width, tabWidthPx);
				if (ch.isHighSurrogate() && at + 1 < end && styled.text.at(at + 1).isLowSurrogate())
					unitLen = 2;
				const quint8 style = styled.styles.value(at);
				const auto &sp = stylePrints.value(style, stylePrints.first());
				return sp.metrics.horizontalAdvance(styled.text.mid(at, unitLen));
			};
			while (pieceEnd < end)
			{
				int unitLen = 1;
				const qreal advance = unitAt(pieceEnd, unitLen);
				if (pieceEnd > pos && width + advance > wrapWidth)
					break;
				width += advance;
				pieceEnd += unitLen;
			}
			if (pieceEnd == pos && end > pos)
			{
				int unitLen = 1;
				unitAt(pieceEnd, unitLen);
				pieceEnd += unitLen;
			}
			if (y + layout.lineHeight > layout.textBottom + 0.5)
			{
				layout.pages.append(QList<VisualLine>());
				y = layout.textTop;
			}
			VisualLine piece;
			piece.text = styled.text.mid(pos, pieceEnd - pos);
			piece.styles = styled.styles.mid(pos, pieceEnd - pos);
			piece.number = firstPiece ? lineIndex + 1 : 0;
			layout.pages.last().append(piece);
			firstPiece = false;
			y += layout.lineHeight;
			pos = pieceEnd;
		} while (pos < end);
		++lineIndex;
		if (line.breakAfter)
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
	const Settings &settings, int firstPage, int lastPage, const QString &filePath)
{
	if (endPos < startPos)
		std::swap(startPos, endPos);
	const qint64 length = editor.send(SCI_GETLENGTH);
	startPos = std::clamp<qint64>(startPos, 0, length);
	endPos = std::clamp<qint64>(endPos, 0, length);

	// Text plus one style byte per byte, like the upstream printing pipeline
	// reading styled text — without touching any screen style or the undo history.
	QByteArray bytes, styleBytes;
	if (endPos > startPos)
	{
		const auto span = endPos - startPos;
		bytes.resize(int(span));
		styleBytes.resize(int(span));
		QByteArray both(int(span) * 2 + 2, '\0');
		Sci_TextRangeFull range{};
		range.chrg.cpMin = startPos;
		range.chrg.cpMax = endPos;
		range.lpstrText = both.data();
		editor.send(SCI_GETSTYLEDTEXTFULL, 0, reinterpret_cast<sptr_t>(&range));
		for (int index = 0; index < span; ++index)
		{
			bytes[index] = both[index * 2];
			styleBytes[index] = both[index * 2 + 1];
		}
	}
	const StyledText styled = decodeStyled(bytes, styleBytes);

	// The document font, like upstream printing with the Scintilla fonts. All
	// measurement happens in device pixels of the actual printer so that fonts,
	// wrapping and page geometry share one coordinate system at any resolution.
	const double resolution = printer.resolution();
	const auto fontNameLen = editor.send(SCI_STYLEGETFONT, STYLE_DEFAULT, 0);
	QByteArray fontName(int(fontNameLen) + 1, '\0');
	editor.send(SCI_STYLEGETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(fontName.data()));
	const int fontSize = int(editor.send(SCI_STYLEGETSIZE, STYLE_DEFAULT));
	QFont font(QString::fromUtf8(fontName.constData()));
	if (font.family().isEmpty())
		font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	font.setPixelSize(qMax(1, int(std::lround(fontSize * resolution / 72.0))));
	QFont marginFont = font;
	marginFont.setPixelSize(qMax(1, int(std::lround(qMax(6, fontSize - 2) * resolution / 72.0))));

	// Build the per-style print table for every style byte the range uses.
	QList<StylePrint> stylePrints;
	{
		QFont base = font;
		stylePrints.append(StylePrint(base));
		QColor fore = sciColour(int(editor.send(SCI_STYLEGETFORE, STYLE_DEFAULT)));
		QColor back = sciColour(int(editor.send(SCI_STYLEGETBACK, STYLE_DEFAULT)));
		stylePrints.first().fore = fore;
		stylePrints.first().back = back;
	}
	QSet<quint8> used;
	for (const quint8 style : styled.styles)
		used.insert(style);
	for (const quint8 style : used)
	{
		QByteArray faceName(int(editor.send(SCI_STYLEGETFONT, style, 0)) + 1, '\0');
		editor.send(SCI_STYLEGETFONT, style, reinterpret_cast<sptr_t>(faceName.data()));
		QFont styleFont(QString::fromUtf8(faceName.constData()));
		if (styleFont.family().isEmpty())
			styleFont = font;
		const int size = int(editor.send(SCI_STYLEGETSIZE, style));
		styleFont.setPixelSize(qMax(1, int(std::lround((size > 0 ? size : fontSize) * resolution / 72.0))));
		styleFont.setBold(editor.send(SCI_STYLEGETBOLD, style) != 0);
		styleFont.setItalic(editor.send(SCI_STYLEGETITALIC, style) != 0);
		while (stylePrints.size() <= style)
			stylePrints.append(StylePrint(font));
		stylePrints[style] = StylePrint(styleFont);
		auto &sp = stylePrints[style];
		sp.underline = editor.send(SCI_STYLEGETUNDERLINE, style) != 0;
		sp.fore = sciColour(int(editor.send(SCI_STYLEGETFORE, style)));
		sp.back = sciColour(int(editor.send(SCI_STYLEGETBACK, style)));
	}
	// Scintilla colour numbers are BGR-less RGB in 0xRRGGBB order already; apply
	// the Color Options mode to every used style and to the default entry.
	for (auto &sp : stylePrints)
	{
		if (settings.printOption == 1) // SC_PRINT_INVERTLIGHT
		{
			sp.fore = invertedLight(sp.fore);
			sp.back = invertedLight(sp.back);
		}
		else if (settings.printOption == 2) // SC_PRINT_BLACKONWHITE
		{
			sp.fore = Qt::black;
			sp.back = Qt::white;
		}
		else if (settings.printOption == 3) // SC_PRINT_COLOURONWHITE
			sp.back = Qt::white;
	}

	// Line height from the tallest font in play, like the printer measuring text metrics.
	qreal lineHeight = QFontMetricsF(font).lineSpacing();
	for (const auto &sp : stylePrints)
		lineHeight = qMax(lineHeight, sp.metrics.lineSpacing());
	const qreal printMargin = lineHeight + lineHeight / 2;

	const QFont headerFont = partFont(settings.headerFontName, settings.headerFontSize,
		settings.headerFontBold, settings.headerFontItalic, font, resolution);
	const QFont footerFont = partFont(settings.footerFontName, settings.footerFontSize,
		settings.footerFontBold, settings.footerFontItalic, font, resolution);
	const QRectF pageRect = printer.pageRect(QPrinter::DevicePixel);
	const int firstLine = settings.lineNumbers ? int(editor.send(SCI_LINEFROMPOSITION, startPos)) : 0;
	// Upstream tab stops: multiples of SCI_GETTABWIDTH space widths of the document font.
	const qreal spaceWidth = QFontMetricsF(font).horizontalAdvance(u' ');
	const qreal tabWidthPx = qMax(1, int(editor.send(SCI_GETTABWIDTH))) * spaceWidth;
	const Layout layout = layoutDocument(styled, firstLine, stylePrints, marginFont, headerFont, footerFont,
		settings, pageRect.width(), pageRect.height(), resolution / 25.4, printMargin, lineHeight, tabWidthPx);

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
				const QString expanded = expandVariables(text, page, filePath);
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
			painter.setFont(footerFont);
			const qreal base = layout.textBottom + headerLine / 2;
			const auto part = [&](const QString &text, int align) {
				if (text.isEmpty())
					return;
				const QString expanded = expandVariables(text, page, filePath);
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
				painter.setPen(Qt::black);
				painter.setFont(marginFont);
				painter.drawText(QRectF(layout.textLeft - layout.numberWidth, y, layout.numberWidth - headerMetrics.horizontalAdvance(u' '), layout.lineHeight),
					Qt::AlignRight, QString::number(line.number));
			}
			// Draw the text in runs of equal style with their print colours. Tabs
			// are position advances of the upstream layout, never painted glyphs.
			qreal x = layout.textLeft;
			int pos = 0;
			while (pos < line.text.size())
			{
				if (line.text.at(pos) == u'\t')
				{
					x += tabAdvance(x - layout.textLeft, tabWidthPx);
					++pos;
					continue;
				}
				// Astral-plane glyphs come from color bitmap fonts (CBDT), which
				// cannot embed into a pdf as vector outlines — the Qt pdf engine
				// silently drops them. Paint them as embedded bitmaps like the
				// on-screen pipeline does, keeping the width already measured.
				if (line.text.at(pos).isHighSurrogate() && pos + 1 < line.text.size() && line.text.at(pos + 1).isLowSurrogate())
				{
					const QString glyph = line.text.mid(pos, 2);
					const auto &sp = stylePrints.value(line.styles.value(pos), stylePrints.first());
					const qreal advance = sp.metrics.horizontalAdvance(glyph);
					if (sp.back != QColor(Qt::white))
						painter.fillRect(QRectF(x, y, advance, layout.lineHeight), sp.back);
					const int w = qMax(1, int(std::ceil(advance)));
					const int h = qMax(1, int(std::ceil(sp.metrics.height())));
					QImage bitmap(w, h, QImage::Format_ARGB32);
					bitmap.fill(Qt::transparent);
					{
						QPainter bitmapPainter(&bitmap);
						bitmapPainter.setFont(sp.font);
						bitmapPainter.setPen(sp.fore);
						bitmapPainter.drawText(QPointF(0, sp.metrics.ascent()), glyph);
						bitmapPainter.end();
					}
					painter.drawImage(QRectF(x, y, advance, sp.metrics.height()), bitmap);
					x += advance;
					pos += 2;
					continue;
				}
				int runEnd = pos + 1;
				while (runEnd < line.text.size() && line.styles.value(runEnd) == line.styles.value(pos) && line.text.at(runEnd) != u'\t'
					&& !(line.text.at(runEnd).isHighSurrogate() && runEnd + 1 < line.text.size() && line.text.at(runEnd + 1).isLowSurrogate()))
					++runEnd;
				const QString run = line.text.mid(pos, runEnd - pos);
				const auto &sp = stylePrints.value(line.styles.value(pos), stylePrints.first());
				const qreal advance = sp.metrics.horizontalAdvance(run);
				if (sp.back != QColor(Qt::white))
				{
					painter.fillRect(QRectF(x, y, advance, layout.lineHeight), sp.back);
				}
				QFont runFont = sp.font;
				runFont.setUnderline(sp.underline);
				painter.setFont(runFont);
				painter.setPen(sp.fore);
				painter.drawText(QPointF(x, y + sp.metrics.ascent()), run);
				x += advance;
				pos = runEnd;
			}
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
inline int printWithDialog(QWidget *parent, ScintillaEditBase &editor, QSettings &preferences, const QString &filePath)
{
	QPrinter printer(QPrinter::HighResolution);
	restorePageLayout(preferences, printer);
	printer.setDocName(filePath);
	QPrintDialog dialog(&printer, parent);
	const auto start = editor.send(SCI_GETSELECTIONSTART);
	const auto end = editor.send(SCI_GETSELECTIONEND);
	const bool hasSelection = end > start;
	if (hasSelection)
	{
		dialog.setOption(QAbstractPrintDialog::PrintSelection, true);
		// Upstream passes PD_SELECTION: the dialog defaults to printing just the
		// selection, with All Pages still one explicit click away. The dialog
		// resets its radios while it is being shown, so the default is applied
		// once the exec event loop starts.
		QTimer::singleShot(0, &dialog, [&dialog] {
			if (auto *selection = dialog.findChild<QRadioButton *>(QStringLiteral("printSelection")))
				selection->setChecked(true);
		});
	}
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
	const int printed = printBytes(editor, printer, rangeStart, rangeEnd, settings, firstPage, lastPage, filePath);
	if (printed > 0)
	{
		savePageLayout(preferences, printer.pageLayout());
		preferences.sync();
	}
	return printed;
}

inline int printNow(ScintillaEditBase &editor, QPrinter &printer, const Settings &settings, const QString &filePath)
{
	printer.setDocName(filePath);
	// Upstream PRINTNOW prints the whole document on the default printer even
	// when a selection exists.
	return printBytes(editor, printer, 0, editor.send(SCI_GETLENGTH), settings, 1, std::numeric_limits<int>::max(), filePath);
}
}
