#include "encodings.h"
#include "languages.h"
#include "../PowerEditor/src/uchardet/uchardet.h"

#include <algorithm>
#include <cstdint>

extern "C" int detect_legacy_encoding(const uint8_t *bytes, size_t length)
{
	if (!bytes || !length)
		return -1;
	const auto detector = uchardet_new();
	if (!detector)
		return -1;
	int codePage = -1;
	// Buffer.cpp feeds the first block to uchardet and ignores false TIS-620 detections.
	if (uchardet_handle_data(detector, reinterpret_cast<const char *>(bytes), std::min<size_t>(length, 128 * 1024 + 4)) == 0)
	{
		uchardet_data_end(detector);
		const auto alias = QByteArray(uchardet_get_charset(detector));
		if (alias.compare("TIS-620", Qt::CaseInsensitive) != 0)
			codePage = NppEncodings::fromAlias(alias);
	}
	uchardet_delete(detector);
	return codePage;
}

extern "C" int declared_legacy_encoding(const char *path, const uint8_t *bytes, size_t length)
{
	if (!path || !bytes || !length)
		return -1;
	const auto extension = QFileInfo(QFile::decodeName(path)).suffix().toLower();
	const int language = Languages::Detail::extensions().value(extension, IDM_LANG_TEXT);
	if (language != IDM_LANG_XML && language != IDM_LANG_HTML)
		return -1;
	// Both declarations are ASCII-compatible. Notepad++ inspects the first 1024 bytes.
	const auto header = QString::fromLatin1(reinterpret_cast<const char *>(bytes), std::min<size_t>(length, 1024));
	constexpr auto insensitive = QRegularExpression::CaseInsensitiveOption;
	if (language == IDM_LANG_XML)
	{
		static const QRegularExpression xml(QStringLiteral(
			R"xml(^\s*<\?xml\s+version\s*=\s*(["'])[^"']+\1\s+encoding\s*=\s*(["'])([A-Z0-9_-]{1,127})\2[^?]*\?>)xml"), insensitive);
		return NppEncodings::fromAlias(xml.match(header).captured(3).toLatin1());
	}

	// The legacy Content-Type pragma allows either order of its attributes.
	// HTML5 also permits the charset attribute directly on the meta element.
	// Consume complete tags (including quoted attributes) and raw-text elements before looking for meta.
	static const QRegularExpression tags(QStringLiteral(
		R"html(<!--[\s\S]*?(?:-->|$)|<(script|style|textarea|title)(?=[\s/>])(?:[^"'<>]|"[^"]*"|'[^']*')*>[\s\S]*?(?:</\1\s*>|$)|<([A-Z][A-Z0-9:-]*)(?=[\s/>])(?:[^"'<>]|"[^"]*"|'[^']*')*>)html"), insensitive);
	static const QRegularExpression attributes(QStringLiteral(
		R"html(\s+([^\s"'=<>/]+)\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'=<>]+)))html"), insensitive);
	static const QRegularExpression contentType(QStringLiteral(
		R"html(^\s*text/html\s*;\s*charset\s*=\s*([A-Z0-9_-]{1,127})(?=[;\s]|$))html"), insensitive);
	auto found = tags.globalMatch(header);
	while (found.hasNext())
	{
		const auto tag = found.next();
		if (tag.captured(2).compare("meta", Qt::CaseInsensitive) != 0)
			continue;
		QString charset, pragma, content;
		auto fields = attributes.globalMatch(tag.captured());
		while (fields.hasNext())
		{
			const auto field = fields.next();
			const auto key = field.captured(1).toLower();
			const auto value = field.captured(field.lastCapturedIndex()).trimmed();
			if (key == QLatin1String("charset"))
				charset = value;
			else if (key == QLatin1String("http-equiv"))
				pragma = value;
			else if (key == QLatin1String("content"))
				content = value;
		}
		if (charset.isEmpty() && pragma.compare("Content-Type", Qt::CaseInsensitive) == 0)
			charset = contentType.match(content).captured(1);
		const int codePage = NppEncodings::fromAlias(charset.toLatin1());
		if (codePage != -1)
			return codePage;
	}
	return -1;
}
