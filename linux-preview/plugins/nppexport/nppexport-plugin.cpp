// NppExport native plugin for the Notepad++ Linux preview.
//
// Exports the current document (or active selection when non-empty) with its
// live Scintilla/Lexilla syntax highlighting to HTML and RTF files or to the
// system clipboard:
//   - Export to RTF
//   - Export to HTML
//   - Copy RTF to clipboard
//   - Copy HTML to clipboard
//   - Copy all formats to clipboard

#include "../../plugin-api.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <QApplication>
#include <QByteArray>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QMimeData>
#include <QString>

#include "Scintilla.h"

namespace {

const NppPluginHostV1 *host = nullptr;
void *hostUser = nullptr;

intptr_t sci(unsigned int message, uintptr_t wParam = 0, intptr_t lParam = 0)
{
	return host->scintilla(message, wParam, lParam);
}

struct StyleSpec {
	uint32_t fore = 0x000000; // 0x00BBGGRR
	uint32_t back = 0xFFFFFF; // 0x00BBGGRR
	bool bold = false;
	bool italic = false;
	bool underline = false;
	std::string font;
	int size = 10;
};

struct StyledSpan {
	int style = 0;
	std::string text;
};

struct ExportRange {
	intptr_t start = 0;
	intptr_t end = 0;
	std::vector<StyledSpan> spans;
	std::map<int, StyleSpec> styles;
	StyleSpec defaultStyle;
};

StyleSpec readStyle(int styleId)
{
	StyleSpec spec;
	spec.fore = static_cast<uint32_t>(sci(SCI_STYLEGETFORE, static_cast<uintptr_t>(styleId)));
	spec.back = static_cast<uint32_t>(sci(SCI_STYLEGETBACK, static_cast<uintptr_t>(styleId)));
	spec.bold = sci(SCI_STYLEGETBOLD, static_cast<uintptr_t>(styleId)) != 0;
	spec.italic = sci(SCI_STYLEGETITALIC, static_cast<uintptr_t>(styleId)) != 0;
	spec.underline = sci(SCI_STYLEGETUNDERLINE, static_cast<uintptr_t>(styleId)) != 0;
	spec.size = static_cast<int>(sci(SCI_STYLEGETSIZE, static_cast<uintptr_t>(styleId)));
	if (spec.size <= 0)
		spec.size = 10;
	const intptr_t fontLen = sci(SCI_STYLEGETFONT, static_cast<uintptr_t>(styleId), 0);
	if (fontLen > 0) {
		std::string fontBuf(static_cast<size_t>(fontLen) + 1, '\0');
		sci(SCI_STYLEGETFONT, static_cast<uintptr_t>(styleId), reinterpret_cast<intptr_t>(fontBuf.data()));
		fontBuf.resize(std::strlen(fontBuf.c_str()));
		spec.font = std::move(fontBuf);
	}
	if (spec.font.empty())
		spec.font = "monospace";
	return spec;
}

ExportRange captureRange()
{
	ExportRange out;
	const intptr_t selStart = sci(SCI_GETSELECTIONSTART);
	const intptr_t selEnd = sci(SCI_GETSELECTIONEND);
	if (selEnd > selStart) {
		out.start = selStart;
		out.end = selEnd;
	}
	else {
		out.start = 0;
		out.end = sci(SCI_GETLENGTH);
	}
	if (out.end > out.start)
		sci(SCI_COLOURISE, static_cast<uintptr_t>(out.start), out.end);

	out.defaultStyle = readStyle(STYLE_DEFAULT);
	out.styles[STYLE_DEFAULT] = out.defaultStyle;

	if (out.end <= out.start)
		return out;

	const size_t len = static_cast<size_t>(out.end - out.start);
	std::string text(len + 1, '\0');
	Sci_TextRangeFull range{};
	range.chrg.cpMin = out.start;
	range.chrg.cpMax = out.end;
	range.lpstrText = text.data();
	sci(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<intptr_t>(&range));
	text.resize(len);

	// Group contiguous bytes sharing the same Scintilla style id.
	size_t i = 0;
	while (i < len) {
		const int style = static_cast<int>(sci(SCI_GETSTYLEAT, static_cast<uintptr_t>(out.start + static_cast<intptr_t>(i)))) & 0xFF;
		size_t j = i + 1;
		while (j < len) {
			const int nextStyle = static_cast<int>(sci(SCI_GETSTYLEAT, static_cast<uintptr_t>(out.start + static_cast<intptr_t>(j)))) & 0xFF;
			if (nextStyle != style)
				break;
			++j;
		}
		if (out.styles.find(style) == out.styles.end())
			out.styles[style] = readStyle(style);
		out.spans.push_back({style, text.substr(i, j - i)});
		i = j;
	}
	return out;
}

std::string plainTextFrom(const ExportRange &range)
{
	std::string out;
	for (const auto &span : range.spans)
		out.append(span.text);
	return out;
}

std::string bgrToCssHex(uint32_t bgr)
{
	static constexpr char kHex[] = "0123456789ABCDEF";
	const unsigned r = bgr & 0xFFu;
	const unsigned g = (bgr >> 8) & 0xFFu;
	const unsigned b = (bgr >> 16) & 0xFFu;
	std::string s = "#000000";
	s[1] = kHex[(r >> 4) & 0xF];
	s[2] = kHex[r & 0xF];
	s[3] = kHex[(g >> 4) & 0xF];
	s[4] = kHex[g & 0xF];
	s[5] = kHex[(b >> 4) & 0xF];
	s[6] = kHex[b & 0xF];
	return s;
}

void appendHtmlEscaped(std::string &out, const std::string &text)
{
	for (size_t i = 0; i < text.size(); ++i) {
		const char c = text[i];
		switch (c) {
			case '&': out.append("&amp;"); break;
			case '<': out.append("&lt;"); break;
			case '>': out.append("&gt;"); break;
			case '"': out.append("&quot;"); break;
			case '\r':
				if (i + 1 < text.size() && text[i + 1] == '\n')
					++i;
				out.push_back('\n');
				break;
			default:
				out.push_back(c);
				break;
		}
	}
}

std::string styleCssDecls(const StyleSpec &s, const StyleSpec &def)
{
	std::string css;
	css += "color:" + bgrToCssHex(s.fore) + ";";
	if (s.back != def.back)
		css += "background-color:" + bgrToCssHex(s.back) + ";";
	if (s.bold)
		css += "font-weight:bold;";
	if (s.italic)
		css += "font-style:italic;";
	if (s.underline)
		css += "text-decoration:underline;";
	return css;
}

std::string buildHtml(const ExportRange &range, bool inlineStyles)
{
	const StyleSpec &def = range.defaultStyle;
	std::string out;
	if (!inlineStyles) {
		out += "<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<title>Exported from Notepad++</title>\n<style>\n";
		out += "pre.npp-export { font-family: '" + def.font + "', monospace; font-size: " + std::to_string(def.size) + "pt; "
			"color: " + bgrToCssHex(def.fore) + "; background-color: " + bgrToCssHex(def.back) + "; "
			"line-height: 1.3; padding: 8px; white-space: pre; }\n";
		for (const auto &[id, spec] : range.styles) {
			out += ".sc" + std::to_string(id) + " { " + styleCssDecls(spec, def) + " }\n";
		}
		out += "</style>\n</head>\n<body>\n<pre class=\"npp-export\">";
		for (const auto &span : range.spans) {
			out += "<span class=\"sc" + std::to_string(span.style) + "\">";
			appendHtmlEscaped(out, span.text);
			out += "</span>";
		}
		out += "</pre>\n</body>\n</html>\n";
	}
	else {
		out += "<pre style=\"font-family:'" + def.font + "',monospace;font-size:" + std::to_string(def.size) + "pt;"
			"color:" + bgrToCssHex(def.fore) + ";background-color:" + bgrToCssHex(def.back) + ";\">";
		for (const auto &span : range.spans) {
			const auto it = range.styles.find(span.style);
			const StyleSpec &spec = (it != range.styles.end()) ? it->second : def;
			out += "<span style=\"" + styleCssDecls(spec, def) + "\">";
			appendHtmlEscaped(out, span.text);
			out += "</span>";
		}
		out += "</pre>";
	}
	return out;
}

std::string buildRtf(const ExportRange &range)
{
	const StyleSpec &def = range.defaultStyle;

	// Build unique color table (1-based indices in RTF).
	std::vector<uint32_t> colors;
	auto colorIndex = [&](uint32_t bgr) -> int {
		for (size_t i = 0; i < colors.size(); ++i) {
			if (colors[i] == bgr)
				return static_cast<int>(i + 1);
		}
		colors.push_back(bgr);
		return static_cast<int>(colors.size());
	};

	colorIndex(def.fore);
	colorIndex(def.back);
	for (const auto &[id, spec] : range.styles) {
		colorIndex(spec.fore);
		colorIndex(spec.back);
	}

	std::string out;
	out += "{\\rtf1\\ansi\\deff0\\uc1\n";
	out += "{\\fonttbl{\\f0\\fmodern\\fcharset0 " + def.font + ";}}\n";
	out += "{\\colortbl;";
	for (uint32_t bgr : colors) {
		const unsigned r = bgr & 0xFFu;
		const unsigned g = (bgr >> 8) & 0xFFu;
		const unsigned b = (bgr >> 16) & 0xFFu;
		out += "\\red" + std::to_string(r) + "\\green" + std::to_string(g) + "\\blue" + std::to_string(b) + ";";
	}
	out += "}\n";
	out += "\\f0\\fs" + std::to_string(def.size * 2) + " ";

	for (const auto &span : range.spans) {
		const auto it = range.styles.find(span.style);
		const StyleSpec &spec = (it != range.styles.end()) ? it->second : def;
		const int cf = colorIndex(spec.fore);
		const int cb = colorIndex(spec.back);
		out += "{\\cf" + std::to_string(cf);
		if (spec.back != def.back)
			out += "\\highlight" + std::to_string(cb);
		if (spec.bold)
			out += "\\b";
		if (spec.italic)
			out += "\\i";
		if (spec.underline)
			out += "\\ul";
		out += " ";

		const QString qs = QString::fromUtf8(span.text.data(), static_cast<qsizetype>(span.text.size()));
		for (qsizetype i = 0; i < qs.size(); ++i) {
			const ushort u = qs.at(i).unicode();
			if (u == '\\') out += "\\\\";
			else if (u == '{') out += "\\{";
			else if (u == '}') out += "\\}";
			else if (u == '\t') out += "\\tab ";
			else if (u == '\r') {
				if (i + 1 < qs.size() && qs.at(i + 1) == QLatin1Char('\n'))
					++i;
				out += "\\par\n";
			}
			else if (u == '\n') out += "\\par\n";
			else if (u >= 32 && u <= 126) out.push_back(static_cast<char>(u));
			else {
				const int16_t signedUnit = static_cast<int16_t>(u);
				out += "\\u" + std::to_string(signedUnit) + "?";
			}
		}
		out += "}";
	}
	out += "\n}\n";
	return out;
}

void saveExportFile(const char *dialogTitle, const char *filter, const char *defaultExt, const std::string &content)
{
	QString path = QFileDialog::getSaveFileName(QApplication::activeWindow(), QString::fromUtf8(dialogTitle),
		QString(), QString::fromUtf8(filter));
	if (path.isEmpty())
		return;
	if (!path.endsWith(QLatin1String(defaultExt), Qt::CaseInsensitive))
		path += QLatin1String(defaultExt);
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		const QString msg = QStringLiteral("Cannot write file:\n%1\n%2").arg(path, file.errorString());
		host->messageBox(hostUser, 1, dialogTitle, msg.toUtf8().constData());
		return;
	}
	file.write(content.data(), static_cast<qint64>(content.size()));
	file.close();
	if (host->statusMessage) {
		const QString msg = QStringLiteral("Exported to %1").arg(path);
		host->statusMessage(hostUser, msg.toUtf8().constData());
	}
}

void cmdExportRtf(void *)
{
	const ExportRange range = captureRange();
	saveExportFile("Export to RTF", "Rich Text Format (*.rtf);;All files (*)", ".rtf", buildRtf(range));
}

void cmdExportHtml(void *)
{
	const ExportRange range = captureRange();
	saveExportFile("Export to HTML", "HTML File (*.html *.htm);;All files (*)", ".html", buildHtml(range, false));
}

void cmdCopyRtf(void *)
{
	const ExportRange range = captureRange();
	const std::string rtf = buildRtf(range);
	const std::string plain = plainTextFrom(range);
	auto *mime = new QMimeData();
	mime->setData(QStringLiteral("text/rtf"), QByteArray(rtf.data(), static_cast<qsizetype>(rtf.size())));
	mime->setText(QString::fromUtf8(plain.data(), static_cast<qsizetype>(plain.size())));
	QApplication::clipboard()->setMimeData(mime);
	if (host->statusMessage)
		host->statusMessage(hostUser, "RTF copied to clipboard");
}

void cmdCopyHtml(void *)
{
	const ExportRange range = captureRange();
	const std::string html = buildHtml(range, true);
	const std::string plain = plainTextFrom(range);
	auto *mime = new QMimeData();
	mime->setHtml(QString::fromUtf8(html.data(), static_cast<qsizetype>(html.size())));
	mime->setText(QString::fromUtf8(plain.data(), static_cast<qsizetype>(plain.size())));
	QApplication::clipboard()->setMimeData(mime);
	if (host->statusMessage)
		host->statusMessage(hostUser, "HTML copied to clipboard");
}

void cmdCopyAll(void *)
{
	const ExportRange range = captureRange();
	const std::string html = buildHtml(range, true);
	const std::string rtf = buildRtf(range);
	const std::string plain = plainTextFrom(range);
	auto *mime = new QMimeData();
	mime->setHtml(QString::fromUtf8(html.data(), static_cast<qsizetype>(html.size())));
	mime->setData(QStringLiteral("text/rtf"), QByteArray(rtf.data(), static_cast<qsizetype>(rtf.size())));
	mime->setText(QString::fromUtf8(plain.data(), static_cast<qsizetype>(plain.size())));
	QApplication::clipboard()->setMimeData(mime);
	if (host->statusMessage)
		host->statusMessage(hostUser, "HTML and RTF copied to clipboard");
}

} // namespace

extern "C" int nppPluginEntry(const NppPluginHostV1 *interface, void *user)
{
	if (!interface || !interface->scintilla || !interface->addCommand)
		return 1;
	host = interface;
	hostUser = user;
	interface->addCommand(user, "NppExport", "Export to RTF", nullptr, cmdExportRtf, nullptr);
	interface->addCommand(user, "NppExport", "Export to HTML", nullptr, cmdExportHtml, nullptr);
	interface->addCommand(user, "NppExport", "Copy RTF to clipboard", nullptr, cmdCopyRtf, nullptr);
	interface->addCommand(user, "NppExport", "Copy HTML to clipboard", nullptr, cmdCopyHtml, nullptr);
	interface->addCommand(user, "NppExport", "Copy all formats to clipboard", nullptr, cmdCopyAll, nullptr);
	return 0;
}
