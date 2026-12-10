// MIME Tools native plugin for the Notepad++ Linux preview.
//
// Implements the standard MIME Tools command set shipped with Notepad++:
// Base64 (encode, encode with Unix EOL, encode by line, decode, strict decode,
// decode by line), Quoted-printable (encode/decode), URL (encode, full encode,
// decode), and SAML Decode (URL decode -> Base64 decode -> raw DEFLATE inflate).
//
// Commands apply to the active selection when non-empty, or to the entire
// document otherwise, replacing the target range as a single undoable edit.

#include "../../plugin-api.h"

#include <dlfcn.h>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "Scintilla.h"

namespace {

const NppPluginHostV1 *host = nullptr;
void *hostUser = nullptr;

intptr_t sci(unsigned int message, uintptr_t wParam = 0, intptr_t lParam = 0)
{
	return host->scintilla(message, wParam, lParam);
}

struct WorkText {
	std::string text;
	intptr_t start = 0;
	intptr_t end = 0;
	bool hasSelection = false;
};

WorkText workText()
{
	WorkText work;
	const intptr_t selStart = sci(SCI_GETSELECTIONSTART);
	const intptr_t selEnd = sci(SCI_GETSELECTIONEND);
	if (selEnd > selStart) {
		work.start = selStart;
		work.end = selEnd;
		work.hasSelection = true;
		work.text.resize(static_cast<size_t>(selEnd - selStart) + 1, '\0');
		Sci_TextRangeFull range{};
		range.chrg.cpMin = selStart;
		range.chrg.cpMax = selEnd;
		range.lpstrText = work.text.data();
		sci(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<intptr_t>(&range));
		work.text.resize(static_cast<size_t>(selEnd - selStart));
	}
	else {
		const intptr_t length = sci(SCI_GETLENGTH);
		work.end = length;
		work.text.resize(static_cast<size_t>(length) + 1, '\0');
		sci(SCI_GETTEXT, static_cast<uintptr_t>(length + 1), reinterpret_cast<intptr_t>(work.text.data()));
		work.text.resize(static_cast<size_t>(length));
	}
	return work;
}

void setWorkText(const WorkText &work, const std::string &result)
{
	sci(SCI_SETTARGETSTART, static_cast<uintptr_t>(work.start));
	sci(SCI_SETTARGETEND, static_cast<uintptr_t>(work.end));
	sci(SCI_REPLACETARGET, static_cast<uintptr_t>(result.size()), reinterpret_cast<intptr_t>(result.data()));
	if (work.hasSelection)
		sci(SCI_SETSEL, static_cast<uintptr_t>(work.start), work.start + static_cast<intptr_t>(result.size()));
}

bool ensureWritable(const char *title)
{
	if (sci(SCI_GETREADONLY)) {
		host->messageBox(hostUser, 1, title, "The current document is read-only.");
		return false;
	}
	return true;
}

std::string editorEol()
{
	switch (sci(SCI_GETEOLMODE)) {
		case SC_EOL_CRLF: return "\r\n";
		case SC_EOL_CR: return "\r";
		default: return "\n";
	}
}

// --- Base64 ---

constexpr char kBase64Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64EncodeRaw(const std::string &input, size_t wrapWidth = 0)
{
	std::string out;
	const size_t n = input.size();
	if (n == 0)
		return out;
	const size_t encodedLen = ((n + 2) / 3) * 4;
	out.reserve(encodedLen + (wrapWidth ? encodedLen / wrapWidth + 2 : 0));

	size_t lineLen = 0;
	auto push = [&](char c) {
		if (wrapWidth > 0 && lineLen == wrapWidth) {
			out.push_back('\n');
			lineLen = 0;
		}
		out.push_back(c);
		++lineLen;
	};

	size_t i = 0;
	while (i + 3 <= n) {
		const uint32_t triple = (static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16)
			| (static_cast<uint32_t>(static_cast<unsigned char>(input[i + 1])) << 8)
			| static_cast<uint32_t>(static_cast<unsigned char>(input[i + 2]));
		push(kBase64Alphabet[(triple >> 18) & 0x3F]);
		push(kBase64Alphabet[(triple >> 12) & 0x3F]);
		push(kBase64Alphabet[(triple >> 6) & 0x3F]);
		push(kBase64Alphabet[triple & 0x3F]);
		i += 3;
	}
	const size_t rem = n - i;
	if (rem == 1) {
		const uint32_t v = static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16;
		push(kBase64Alphabet[(v >> 18) & 0x3F]);
		push(kBase64Alphabet[(v >> 12) & 0x3F]);
		push('=');
		push('=');
	}
	else if (rem == 2) {
		const uint32_t v = (static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16)
			| (static_cast<uint32_t>(static_cast<unsigned char>(input[i + 1])) << 8);
		push(kBase64Alphabet[(v >> 18) & 0x3F]);
		push(kBase64Alphabet[(v >> 12) & 0x3F]);
		push(kBase64Alphabet[(v >> 6) & 0x3F]);
		push('=');
	}
	return out;
}

int base64Value(unsigned char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

bool base64DecodeImpl(const std::string &input, bool strict, std::string &output, std::string &error)
{
	output.clear();
	std::string clean;
	clean.reserve(input.size());
	for (unsigned char c : input) {
		if (!strict && (c == ' ' || c == '\t' || c == '\r' || c == '\n'))
			continue;
		clean.push_back(static_cast<char>(c));
	}
	if (clean.empty())
		return true;
	if (clean.size() % 4 != 0) {
		error = "Invalid Base64 length: input length must be a multiple of 4.";
		return false;
	}

	output.reserve((clean.size() / 4) * 3);
	for (size_t i = 0; i < clean.size(); i += 4) {
		const bool isLast = (i + 4 == clean.size());
		const unsigned char c0 = static_cast<unsigned char>(clean[i]);
		const unsigned char c1 = static_cast<unsigned char>(clean[i + 1]);
		const unsigned char c2 = static_cast<unsigned char>(clean[i + 2]);
		const unsigned char c3 = static_cast<unsigned char>(clean[i + 3]);

		const int v0 = base64Value(c0);
		const int v1 = base64Value(c1);
		if (v0 < 0 || v1 < 0) {
			error = "Invalid Base64 character encountered.";
			return false;
		}
		if (c2 == '=') {
			if (!isLast || c3 != '=') {
				error = "Invalid Base64 padding.";
				return false;
			}
			if (strict && (v1 & 0x0F) != 0) {
				error = "Non-zero trailing bits in strict Base64 input.";
				return false;
			}
			output.push_back(static_cast<char>((v0 << 2) | (v1 >> 4)));
		}
		else if (c3 == '=') {
			const int v2 = base64Value(c2);
			if (!isLast || v2 < 0) {
				error = "Invalid Base64 padding or character.";
				return false;
			}
			if (strict && (v2 & 0x03) != 0) {
				error = "Non-zero trailing bits in strict Base64 input.";
				return false;
			}
			output.push_back(static_cast<char>((v0 << 2) | (v1 >> 4)));
			output.push_back(static_cast<char>(((v1 & 0x0F) << 4) | (v2 >> 2)));
		}
		else {
			const int v2 = base64Value(c2);
			const int v3 = base64Value(c3);
			if (v2 < 0 || v3 < 0) {
				error = "Invalid Base64 character encountered.";
				return false;
			}
			output.push_back(static_cast<char>((v0 << 2) | (v1 >> 4)));
			output.push_back(static_cast<char>(((v1 & 0x0F) << 4) | (v2 >> 2)));
			output.push_back(static_cast<char>(((v2 & 0x03) << 6) | v3));
		}
	}
	return true;
}

template <typename Fn>
bool transformByLine(const std::string &input, Fn &&fn, std::string &output, std::string &error)
{
	output.clear();
	output.reserve(input.size());
	size_t pos = 0;
	const size_t n = input.size();
	while (pos < n) {
		size_t lineEnd = pos;
		while (lineEnd < n && input[lineEnd] != '\r' && input[lineEnd] != '\n')
			++lineEnd;
		size_t eolEnd = lineEnd;
		if (eolEnd < n) {
			if (input[eolEnd] == '\r' && eolEnd + 1 < n && input[eolEnd + 1] == '\n')
				eolEnd += 2;
			else
				eolEnd += 1;
		}
		std::string converted;
		if (!fn(input.substr(pos, lineEnd - pos), converted, error))
			return false;
		output.append(converted);
		output.append(input, lineEnd, eolEnd - lineEnd);
		pos = eolEnd;
	}
	return true;
}

// --- Quoted-printable (RFC 2045) ---

constexpr char kHexUpper[] = "0123456789ABCDEF";

int hexDigit(unsigned char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

std::string quotedPrintableEncode(const std::string &input, const std::string &softEol)
{
	std::string out;
	out.reserve(input.size() + input.size() / 4);
	size_t col = 0;
	const size_t n = input.size();

	auto emitSoftBreak = [&]() {
		out.push_back('=');
		out.append(softEol);
		col = 0;
	};
	auto emitEncoded = [&](unsigned char b) {
		if (col + 3 > 75)
			emitSoftBreak();
		out.push_back('=');
		out.push_back(kHexUpper[(b >> 4) & 0x0F]);
		out.push_back(kHexUpper[b & 0x0F]);
		col += 3;
	};
	auto emitLiteral = [&](char c) {
		if (col + 1 > 75)
			emitSoftBreak();
		out.push_back(c);
		++col;
	};

	for (size_t i = 0; i < n; ++i) {
		const unsigned char c = static_cast<unsigned char>(input[i]);
		if (c == '\r' || c == '\n') {
			out.push_back(static_cast<char>(c));
			col = 0;
			continue;
		}
		const bool atLineEnd = (i + 1 == n || input[i + 1] == '\r' || input[i + 1] == '\n');
		if ((c == ' ' || c == '\t') && !atLineEnd) {
			emitLiteral(static_cast<char>(c));
		}
		else if (c >= 33 && c <= 126 && c != '=') {
			emitLiteral(static_cast<char>(c));
		}
		else {
			emitEncoded(c);
		}
	}
	return out;
}

std::string quotedPrintableDecode(const std::string &input)
{
	std::string out;
	out.reserve(input.size());
	const size_t n = input.size();
	for (size_t i = 0; i < n; ++i) {
		if (input[i] == '=') {
			if (i + 1 < n && input[i + 1] == '\n') {
				++i;
				continue;
			}
			if (i + 2 < n && input[i + 1] == '\r' && input[i + 2] == '\n') {
				i += 2;
				continue;
			}
			if (i + 2 < n) {
				const int hi = hexDigit(static_cast<unsigned char>(input[i + 1]));
				const int lo = hexDigit(static_cast<unsigned char>(input[i + 2]));
				if (hi >= 0 && lo >= 0) {
					out.push_back(static_cast<char>((hi << 4) | lo));
					i += 2;
					continue;
				}
			}
		}
		out.push_back(input[i]);
	}
	return out;
}

// --- URL Encoding (RFC 3986) ---

bool isUrlUnreserved(unsigned char c)
{
	return (c >= 'A' && c <= 'Z')
		|| (c >= 'a' && c <= 'z')
		|| (c >= '0' && c <= '9')
		|| c == '-' || c == '_' || c == '.' || c == '~';
}

std::string urlEncode(const std::string &input, bool full)
{
	std::string out;
	out.reserve(input.size() * (full ? 3 : 2));
	for (unsigned char c : input) {
		if (!full && isUrlUnreserved(c)) {
			out.push_back(static_cast<char>(c));
		}
		else {
			out.push_back('%');
			out.push_back(kHexUpper[(c >> 4) & 0x0F]);
			out.push_back(kHexUpper[c & 0x0F]);
		}
	}
	return out;
}

std::string urlDecode(const std::string &input)
{
	std::string out;
	out.reserve(input.size());
	const size_t n = input.size();
	for (size_t i = 0; i < n; ++i) {
		if (input[i] == '%' && i + 2 < n) {
			const int hi = hexDigit(static_cast<unsigned char>(input[i + 1]));
			const int lo = hexDigit(static_cast<unsigned char>(input[i + 2]));
			if (hi >= 0 && lo >= 0) {
				out.push_back(static_cast<char>((hi << 4) | lo));
				i += 2;
				continue;
			}
		}
		out.push_back(input[i]);
	}
	return out;
}

// --- SAML Decode (URL decode -> Base64 decode -> raw DEFLATE inflate via libz.so.1) ---

struct ZStreamAbi {
	const unsigned char *next_in;
	unsigned int avail_in;
	unsigned long total_in;
	unsigned char *next_out;
	unsigned int avail_out;
	unsigned long total_out;
	const char *msg;
	void *state;
	void *zalloc;
	void *zfree;
	void *opaque;
	int data_type;
	unsigned long adler;
	unsigned long reserved;
};

using InflateInit2Fn = int (*)(ZStreamAbi *, int, const char *, int);
using InflateFn = int (*)(ZStreamAbi *, int);
using InflateEndFn = int (*)(ZStreamAbi *);

bool inflateBytes(const std::string &compressed, int windowBits, std::string &output, std::string &error)
{
	static void *libz = dlopen("libz.so.1", RTLD_LAZY | RTLD_LOCAL);
	if (!libz) {
		error = "libz.so.1 is not available for SAML decompression.";
		return false;
	}
	static auto fnInit2 = reinterpret_cast<InflateInit2Fn>(dlsym(libz, "inflateInit2_"));
	static auto fnInflate = reinterpret_cast<InflateFn>(dlsym(libz, "inflate"));
	static auto fnEnd = reinterpret_cast<InflateEndFn>(dlsym(libz, "inflateEnd"));
	if (!fnInit2 || !fnInflate || !fnEnd) {
		error = "Required zlib inflate symbols were not found in libz.so.1.";
		return false;
	}

	ZStreamAbi zs{};
	zs.next_in = reinterpret_cast<const unsigned char *>(compressed.data());
	zs.avail_in = static_cast<unsigned int>(compressed.size());
	constexpr int Z_OK = 0;
	constexpr int Z_STREAM_END = 1;
	constexpr int Z_NO_FLUSH = 0;
	constexpr size_t kMaxOutput = 64 * 1024 * 1024;

	if (fnInit2(&zs, windowBits, "1.2.11", static_cast<int>(sizeof(ZStreamAbi))) != Z_OK) {
		error = "Failed to initialize zlib inflate stream.";
		return false;
	}

	output.clear();
	std::vector<unsigned char> chunk(16384);
	int rc = Z_OK;
	while (rc == Z_OK) {
		zs.next_out = chunk.data();
		zs.avail_out = static_cast<unsigned int>(chunk.size());
		rc = fnInflate(&zs, Z_NO_FLUSH);
		const size_t produced = chunk.size() - zs.avail_out;
		if (output.size() + produced > kMaxOutput) {
			fnEnd(&zs);
			error = "SAML payload exceeds the 64 MiB decompression limit.";
			return false;
		}
		output.append(reinterpret_cast<const char *>(chunk.data()), produced);
	}
	fnEnd(&zs);
	if (rc != Z_STREAM_END) {
		error = "Failed to inflate SAML DEFLATE payload.";
		return false;
	}
	return true;
}

// --- Command callbacks ---

void cmdBase64Encode(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	setWorkText(work, base64EncodeRaw(work.text, 0));
}

void cmdBase64EncodeUnixEol(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	setWorkText(work, base64EncodeRaw(work.text, 64));
}

void cmdBase64EncodeByLine(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	std::string result, error;
	transformByLine(work.text, [](const std::string &line, std::string &out, std::string &) {
		out = base64EncodeRaw(line, 0);
		return true;
	}, result, error);
	setWorkText(work, result);
}

void runBase64Decode(bool strict)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	std::string result, error;
	if (!base64DecodeImpl(work.text, strict, result, error)) {
		host->messageBox(hostUser, 1, "MIME Tools - Base64 Decode", error.c_str());
		return;
	}
	setWorkText(work, result);
}

void cmdBase64Decode(void *) { runBase64Decode(false); }
void cmdBase64DecodeStrict(void *) { runBase64Decode(true); }

void cmdBase64DecodeByLine(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	std::string result, error;
	if (!transformByLine(work.text, [](const std::string &line, std::string &out, std::string &err) {
		return base64DecodeImpl(line, false, out, err);
	}, result, error)) {
		host->messageBox(hostUser, 1, "MIME Tools - Base64 Decode", error.c_str());
		return;
	}
	setWorkText(work, result);
}

void cmdQuotedPrintableEncode(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	setWorkText(work, quotedPrintableEncode(work.text, editorEol()));
}

void cmdQuotedPrintableDecode(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	setWorkText(work, quotedPrintableDecode(work.text));
}

void cmdUrlEncode(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	setWorkText(work, urlEncode(work.text, false));
}

void cmdFullUrlEncode(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	setWorkText(work, urlEncode(work.text, true));
}

void cmdUrlDecode(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	setWorkText(work, urlDecode(work.text));
}

void cmdSamlDecode(void *)
{
	if (!ensureWritable("MIME Tools"))
		return;
	const WorkText work = workText();
	const std::string unescaped = urlDecode(work.text);
	std::string raw, error;
	if (!base64DecodeImpl(unescaped, false, raw, error)) {
		host->messageBox(hostUser, 1, "MIME Tools - SAML Decode", error.c_str());
		return;
	}
	if (raw.empty()) {
		setWorkText(work, {});
		return;
	}
	std::string inflated;
	// SAML HTTP-Redirect binding uses raw DEFLATE (-15); accept zlib/gzip (+47) as fallback.
	if (!inflateBytes(raw, -15, inflated, error) && !inflateBytes(raw, 15 + 32, inflated, error)) {
		host->messageBox(hostUser, 1, "MIME Tools - SAML Decode", error.c_str());
		return;
	}
	setWorkText(work, inflated);
}

} // namespace

extern "C" int nppPluginEntry(const NppPluginHostV1 *interface, void *user)
{
	if (!interface || !interface->scintilla || !interface->addCommand)
		return 1;
	host = interface;
	hostUser = user;
	interface->addCommand(user, "MIME Tools", "Base64 Encode", nullptr, cmdBase64Encode, nullptr);
	interface->addCommand(user, "MIME Tools", "Base64 Encode with Unix EOL", nullptr, cmdBase64EncodeUnixEol, nullptr);
	interface->addCommand(user, "MIME Tools", "Base64 Encode by line", nullptr, cmdBase64EncodeByLine, nullptr);
	interface->addCommand(user, "MIME Tools", "Base64 Decode", nullptr, cmdBase64Decode, nullptr);
	interface->addCommand(user, "MIME Tools", "Base64 Decode (strict)", nullptr, cmdBase64DecodeStrict, nullptr);
	interface->addCommand(user, "MIME Tools", "Base64 Decode by line", nullptr, cmdBase64DecodeByLine, nullptr);
	interface->addCommand(user, "MIME Tools", "Quoted-printable Encode", nullptr, cmdQuotedPrintableEncode, nullptr);
	interface->addCommand(user, "MIME Tools", "Quoted-printable Decode", nullptr, cmdQuotedPrintableDecode, nullptr);
	interface->addCommand(user, "MIME Tools", "URL Encode", nullptr, cmdUrlEncode, nullptr);
	interface->addCommand(user, "MIME Tools", "Full URL Encode", nullptr, cmdFullUrlEncode, nullptr);
	interface->addCommand(user, "MIME Tools", "URL Decode", nullptr, cmdUrlDecode, nullptr);
	interface->addCommand(user, "MIME Tools", "SAML Decode", nullptr, cmdSamlDecode, nullptr);
	return 0;
}
