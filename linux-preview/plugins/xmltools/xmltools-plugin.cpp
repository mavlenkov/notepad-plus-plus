// XML Tools pilot plugin for the Notepad++ Linux preview.
//
// The formatting and path engines below are the unmodified original QuickXml sources
// from XML Tools 3.1.1.13 (https://github.com/morbac/xmltools, GPL v3), vendored in
// quickxml/. The menu glue replaces the Windows/Scintilla HWND plumbing with the
// preview plugin host; the original code paths that run are named per command.
//
// Copyright (C) 2011-2022 morbac (XML Tools), GPL v3 or later. Adaptation glue
// for the Linux preview is released under the same license.

#include "../../plugin-api.h"

#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "quickxml/XmlFormater.h"
#include "quickxml/XmlParser.h"

// Scintilla message constants needed by the adapter (subset of Scintilla.h).
#define SCI_GETLENGTH 2006
#define SCI_GETTEXT 2182
#define SCI_GETREADONLY 2140
#define SCI_GETCURRENTPOS 2008
#define SCI_GETUSETABS 2127
#define SCI_GETTABWIDTH 2125
#define SCI_GETEOLMODE 2030
#define SC_EOL_CRLF 0
#define SC_EOL_CR 1
#define SC_EOL_LF 2

namespace {

const NppPluginHostV1 *host = nullptr;
void *hostUser = nullptr;

std::string documentText()
{
	const intptr_t needed = host->documentText(hostUser, nullptr, 0);
	if (needed <= 1)
		return {};
	std::string text(static_cast<size_t>(needed), '\0');
	host->documentText(hostUser, text.data(), needed);
	text.resize(static_cast<size_t>(needed - 1));
	return text;
}

bool readOnly()
{
	return host->scintilla(SCI_GETREADONLY, 0, 0) != 0;
}

// Mirrors ScintillaDoc::Tab()/EOL() from the original ScintillaDoc.h.
std::string editorTab()
{
	if (host->scintilla(SCI_GETUSETABS, 0, 0))
		return "\t";
	int width = static_cast<int>(host->scintilla(SCI_GETTABWIDTH, 0, 0));
	if (width <= 0)
		width = 4;
	return std::string(static_cast<size_t>(width), ' ');
}

std::string editorEol()
{
	switch (host->scintilla(SCI_GETEOLMODE, 0, 0)) {
	case SC_EOL_CR: return "\r";
	case SC_EOL_LF: return "\n";
	case SC_EOL_CRLF:
	default: return "\r\n";
	}
}

// Original code path: sciDocPrettyPrintQuickXml() in ToolsPrettyPrintFast.cpp with
// xmltoolsoptions defaults (maxIndentLevel unlimited, ensureConformity, no autoclose).
// The text replacement is the one adaptation: the preview replaces the document as a
// single undoable action instead of SCI_SETTEXT (which upstream uses through SetWorkText).
void prettyPrint(bool indentAttributes)
{
	if (readOnly())
		return;
	const std::string in = documentText();
	if (in.empty())
		return;

	QuickXml::XmlFormaterParamsType params = QuickXml::XmlFormater::getDefaultParams();
	params.indentChars = editorTab();
	params.eolChars = editorEol();
	params.indentAttributes = indentAttributes;

	QuickXml::XmlFormater formater(in.data(), in.size(), params);
	std::stringstream *out = formater.prettyPrint();
	const std::string result = out->str();
	if (result.empty() || result == in)
		return;
	host->replaceDocument(hostUser, result.data(), static_cast<intptr_t>(result.size()));
}

void cmdPrettyPrint(void *) { prettyPrint(false); }
void cmdPrettyPrintIndentAttributes(void *) { prettyPrint(true); }

// Original code path: sciDocLinearizeQuickXml() in ToolsLinearizeFast.cpp.
void cmdLinearize(void *)
{
	if (readOnly())
		return;
	const std::string in = documentText();
	if (in.empty())
		return;

	QuickXml::XmlFormaterParamsType params = QuickXml::XmlFormater::getDefaultParams();
	params.indentChars = editorTab();
	params.eolChars = editorEol();

	QuickXml::XmlFormater formater(in.data(), in.size(), params);
	std::stringstream *out = formater.linearize();
	const std::string result = out->str();
	if (result.empty() || result == in)
		return;
	host->replaceDocument(hostUser, result.data(), static_cast<intptr_t>(result.size()));
}

// Original code path: the QuickXml branch of "Current XML Path" (XmlFormater::currentPath
// with XPATH_MODE_WITHNAMESPACE). The result display is the adaptation: upstream opens its
// own dialog, the pilot shows the path in a message box and the status bar.
void cmdCurrentXmlPath(void *)
{
	const std::string in = documentText();
	if (in.empty())
		return;
	const size_t position = static_cast<size_t>(host->scintilla(SCI_GETCURRENTPOS, 0, 0));

	QuickXml::XmlFormater formater(in.data(), in.size());
	std::stringstream *path = formater.currentPath(position, XPATH_MODE_WITHNAMESPACE);
	const std::string result = path->str();
	if (result.empty()) {
		host->messageBox(hostUser, 1, "XML Tools", "No XML path found at the caret position.");
		return;
	}
	host->messageBox(hostUser, 0, "XML Tools - Current XML Path", result.c_str());
	host->statusMessage(hostUser, result.c_str());
}

// Adaptation, not original code: upstream "Check XML syntax now" validates with MSXML,
// which is Windows-only. The pilot checks well-formedness with the original QuickXml
// tokenizer instead: it walks the token stream and verifies that every opening tag is
// closed by a matching closing tag, reporting the position of the first mismatch.
// DTD/XSD validation, XPath and XSLT remain unsupported (they are MSXML-based upstream).
struct OpenTag {
	std::string name;
	size_t position;
};

std::string tokenName(const QuickXml::XmlToken &token, size_t skip)
{
	if (token.size <= skip)
		return {};
	return std::string(token.chars + skip, token.size - skip);
}

void cmdCheckSyntax(void *)
{
	const std::string in = documentText();
	if (in.empty()) {
		host->messageBox(hostUser, 1, "XML Tools", "The document is empty.");
		return;
	}
	QuickXml::XmlParser parser(in.data(), in.size());
	std::vector<OpenTag> open;
	for (;;) {
		QuickXml::XmlToken token = parser.parseNext();
		if (token.type == QuickXml::XmlTokenType::EndOfFile || token.type == QuickXml::XmlTokenType::Undefined)
			break;
		if (token.type == QuickXml::XmlTokenType::TagOpening && !token.context.inClosingTag)
			open.push_back({tokenName(token, 1), token.pos});
		else if (token.type == QuickXml::XmlTokenType::TagSelfClosingEnd && !open.empty())
			open.pop_back();
		else if (token.type == QuickXml::XmlTokenType::TagClosing) {
			const std::string name = tokenName(token, 2);
			if (open.empty() || open.back().name != name) {
				std::string message = "XML syntax error at byte " + std::to_string(token.pos) +
					": unexpected closing tag </" + name + ">";
				if (!open.empty())
					message += " (expected </" + open.back().name + "> first)";
				host->messageBox(hostUser, 1, "XML Tools - Check XML syntax", message.c_str());
				return;
			}
			open.pop_back();
		}
	}
	if (!open.empty()) {
		std::string message = "XML syntax error at byte " + std::to_string(open.back().position) +
			": tag <" + open.back().name + "> is never closed";
		host->messageBox(hostUser, 1, "XML Tools - Check XML syntax", message.c_str());
		return;
	}
	host->messageBox(hostUser, 0, "XML Tools - Check XML syntax", "No error found. The document is well-formed XML (tag balance check).");
}

} // namespace

extern "C" int nppPluginEntry(const NppPluginHostV1 *interface, void *user)
{
	if (!interface || !interface->scintilla || !interface->addCommand)
		return 1;
	host = interface;
	hostUser = user;
	interface->addCommand(user, "XML Tools", "Pretty print", "Ctrl+Alt+Shift+B", cmdPrettyPrint, nullptr);
	interface->addCommand(user, "XML Tools", "Pretty print - indent attributes", "Ctrl+Alt+Shift+A", cmdPrettyPrintIndentAttributes, nullptr);
	interface->addCommand(user, "XML Tools", "Linearize XML", "Ctrl+Alt+Shift+L", cmdLinearize, nullptr);
	interface->addCommand(user, "XML Tools", "Current XML Path", nullptr, cmdCurrentXmlPath, nullptr);
	interface->addCommand(user, "XML Tools", "Check XML syntax now", nullptr, cmdCheckSyntax, nullptr);
	return 0;
}
