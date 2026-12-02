// XML Tools pilot plugin for the Notepad++ Linux preview.
//
// The formatting and path engines are the original QuickXml sources of XML Tools
// 3.1.1.13 (https://github.com/morbac/xmltools, GPL v3 - see LICENSE in this
// directory), vendored in quickxml/. Command behavior follows the upstream
// handlers in ToolsPrettyPrintFast.cpp and ScintillaDoc.h: formatting applies to
// the selection when one exists and to the whole document otherwise, with the
// option defaults from Config.h (ppAutoclose=true, maxIndentLevel=0,
// ensureConformity=true, applySpacePreserve=false). "Check XML syntax now" is the
// documented adaptation: upstream validates through MSXML, the pilot uses
// QXmlStreamReader. The menu order and entry names mirror nppMenu.cpp.
//
// Copyright (C) 2011-2022 morbac (XML Tools), GPL v3 or later. Adaptation glue
// for the Linux preview is released under the same license.

#include "../../plugin-api.h"

#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include <QXmlStreamReader>

#include "Scintilla.h"
#include "quickxml/XmlFormater.h"
#include "quickxml/XmlParser.h"

namespace {

const NppPluginHostV1 *host = nullptr;
void *hostUser = nullptr;

intptr_t sci(unsigned int message, uintptr_t wParam = 0, intptr_t lParam = 0)
{
	return host->scintilla(message, wParam, lParam);
}

// Mirrors ScintillaDoc::GetWorkText/SetWorkText: when the selection is not empty the
// commands work on the selection only, leaving prefix and suffix bytes untouched.
struct WorkText {
	std::string text;
	intptr_t start = 0;
	intptr_t end = 0;
};

WorkText workText()
{
	WorkText work;
	const intptr_t selStart = sci(SCI_GETSELECTIONSTART);
	const intptr_t selEnd = sci(SCI_GETSELECTIONEND);
	if (selEnd > selStart) {
		work.start = selStart;
		work.end = selEnd;
		work.text.resize(static_cast<size_t>(selEnd - selStart) + 1, '\0');
		sci(SCI_GETSELTEXT, 0, reinterpret_cast<intptr_t>(work.text.data()));
		work.text.resize(static_cast<size_t>(selEnd - selStart));
	}
	else {
		const intptr_t length = sci(SCI_GETLENGTH);
		work.end = length;
		work.text.resize(static_cast<size_t>(length) + 1, '\0');
		sci(SCI_GETTEXT, length + 1, reinterpret_cast<intptr_t>(work.text.data()));
		work.text.resize(static_cast<size_t>(length));
	}
	return work;
}

// Adaptation: upstream SetWorkText uses SCI_SETTEXT/SCI_REPLACESEL. The pilot replaces
// the same byte range as one undoable target replacement, so a single Undo reverts any
// formatting command whether it covered the selection or the whole document.
void setWorkText(const WorkText &work, const std::string &result)
{
	sci(SCI_SETTARGETSTART, work.start);
	sci(SCI_SETTARGETEND, work.end);
	sci(SCI_REPLACETARGET, static_cast<uintptr_t>(result.size()), reinterpret_cast<intptr_t>(result.data()));
}

// Mirrors ScintillaDoc::Tab()/EOL() using the real constants from Scintilla.h.
std::string editorTab()
{
	if (sci(SCI_GETUSETABS))
		return "\t";
	int width = static_cast<int>(sci(SCI_GETTABWIDTH));
	if (width <= 0)
		width = 4;
	return std::string(static_cast<size_t>(width), ' ');
}

std::string editorEol()
{
	switch (sci(SCI_GETEOLMODE)) {
	case SC_EOL_CR: return "\r";
	case SC_EOL_LF: return "\n";
	case SC_EOL_CRLF:
	default: return "\r\n";
	}
}

// Option defaults from Config.h of XML Tools 3.1.1.13.
QuickXml::XmlFormaterParamsType xmlToolsParams()
{
	QuickXml::XmlFormaterParamsType params;
	params.indentChars = editorTab();
	params.eolChars = editorEol();
	params.maxIndentLevel = 0;      // xmltoolsoptions.maxIndentLevel (0 == unlimited)
	params.ensureConformity = true; // xmltoolsoptions.ensureConformity
	params.autoCloseTags = true;    // xmltoolsoptions.ppAutoclose
	params.indentAttributes = false;
	params.indentOnly = false;
	params.applySpacePreserve = false;
	return params;
}

// Original code path: sciDocPrettyPrintQuickXml() / sciDocLinearizeQuickXml() in
// ToolsPrettyPrintFast.cpp with the QuickXml engine and the Config.h defaults above.
void format(bool linearize, bool indentAttributes)
{
	if (sci(SCI_GETREADONLY))
		return;
	WorkText work = workText();
	if (work.text.empty())
		return;

	QuickXml::XmlFormaterParamsType params = xmlToolsParams();
	params.indentAttributes = indentAttributes;

	QuickXml::XmlFormater formater(work.text.data(), work.text.size(), params);
	std::stringstream *out = linearize ? formater.linearize() : formater.prettyPrint();
	const std::string result = out->str();
	if (result.empty() || result == work.text)
		return;
	setWorkText(work, result);
}

void cmdPrettyPrint(void *) { format(false, false); }
void cmdPrettyPrintIndentAttributes(void *) { format(false, true); }
void cmdLinearize(void *) { format(true, false); }

// Original code path: the QuickXml branch of "Current XML Path" (XmlFormater::currentPath
// with XPATH_MODE_WITHNAMESPACE). The display is adapted: message box instead of the
// upstream dialog.
void cmdCurrentXmlPath(void *)
{
	WorkText work = workText();
	if (work.text.empty())
		return;
	const size_t position = static_cast<size_t>(sci(SCI_GETCURRENTPOS)) - static_cast<size_t>(work.start);

	QuickXml::XmlFormater formater(work.text.data(), work.text.size());
	std::stringstream *path = formater.currentPath(position, XPATH_MODE_WITHNAMESPACE);
	const std::string result = path->str();
	if (result.empty()) {
		host->messageBox(hostUser, 1, "XML Tools", "No XML path found at the caret position.");
		return;
	}
	host->messageBox(hostUser, 0, "XML Tools - Current XML Path", result.c_str());
	host->statusMessage(hostUser, result.c_str());
}

// Adaptation, not upstream code: upstream "Check XML syntax now" validates with MSXML,
// which is Windows-only. The pilot parses the document with QXmlStreamReader - a full
// XML parser - and additionally enforces the single-root document rule, which the
// stream reader itself does not check. Scintilla hands over already decoded text as
// UTF-8 bytes, so the parse runs on the Unicode string, not on the original disk
// encoding. The command never modifies buffer or disk.
void cmdCheckSyntax(void *)
{
	WorkText work = workText();
	if (work.text.empty()) {
		host->messageBox(hostUser, 1, "XML Tools", "The document is empty.");
		return;
	}
	const QString text = QString::fromUtf8(work.text.data(), static_cast<qsizetype>(work.text.size()));
	QXmlStreamReader xml(text);
	int depth = 0;
	bool rootDone = false;
	while (!xml.atEnd()) {
		const auto type = xml.readNext();
		if (type == QXmlStreamReader::StartElement) {
			if (depth == 0) {
				if (rootDone) {
					const QString message = QStringLiteral("XML syntax error at line %1, column %2: extra content at end of document, second root element <%3>")
						.arg(xml.lineNumber()).arg(xml.columnNumber()).arg(xml.name().toString());
					host->messageBox(hostUser, 1, "XML Tools - Check XML syntax", message.toUtf8().constData());
					return;
				}
			}
			++depth;
		}
		else if (type == QXmlStreamReader::EndElement) {
			--depth;
			if (depth == 0)
				rootDone = true;
		}
	}
	if (xml.hasError()) {
		const QString message = QStringLiteral("XML syntax error at line %1, column %2: %3")
			.arg(xml.lineNumber()).arg(xml.columnNumber()).arg(xml.errorString());
		host->messageBox(hostUser, 1, "XML Tools - Check XML syntax", message.toUtf8().constData());
		return;
	}
	if (!rootDone) {
		host->messageBox(hostUser, 1, "XML Tools - Check XML syntax", "XML syntax error: no root element found");
		return;
	}
	host->messageBox(hostUser, 0, "XML Tools - Check XML syntax", "No error found. The document is well-formed XML.");
}

} // namespace

// Entry names and relative order mirror initMenu() in nppMenu.cpp of XML Tools
// 3.1.1.13: Check XML syntax now precedes the formatting entries, the linearize
// entry is called "Linearize". Shortcuts are the upstream Ctrl+Alt+Shift+letter.
extern "C" int nppPluginEntry(const NppPluginHostV1 *interface, void *user)
{
	if (!interface || !interface->scintilla || !interface->addCommand)
		return 1;
	host = interface;
	hostUser = user;
	interface->addCommand(user, "XML Tools", "Check XML syntax now", nullptr, cmdCheckSyntax, nullptr);
	interface->addCommand(user, "XML Tools", "Pretty print", "Ctrl+Alt+Shift+B", cmdPrettyPrint, nullptr);
	interface->addCommand(user, "XML Tools", "Pretty print - indent attributes", "Ctrl+Alt+Shift+A", cmdPrettyPrintIndentAttributes, nullptr);
	interface->addCommand(user, "XML Tools", "Linearize", "Ctrl+Alt+Shift+L", cmdLinearize, nullptr);
	interface->addCommand(user, "XML Tools", "Current XML Path", nullptr, cmdCurrentXmlPath, nullptr);
	return 0;
}
