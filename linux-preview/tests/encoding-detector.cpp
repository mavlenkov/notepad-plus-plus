#include "../encodings.h"

#include <QCoreApplication>
#include <QSet>
#include <cstdint>
#include <cstdio>

extern "C" int declared_legacy_encoding(const char *path, const uint8_t *bytes, size_t length);
extern "C" int detect_legacy_encoding(const uint8_t *bytes, size_t length);

static void expect(const char *sample, int actual, int expected)
{
	if (actual != expected)
		qFatal("%s: got %d, expected %d", sample, actual, expected);
}

static void declaration(const char *path, const QByteArray &contents, int expected)
{
	const int result = declared_legacy_encoding(path, reinterpret_cast<const uint8_t *>(contents.constData()), contents.size());
	if (result != expected)
		qFatal("Declaration in %s: got %d, expected %d for %.1024s", path, result, expected, contents.constData());
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	if (argc != 2)
		qFatal("Pass the expected code page for this process locale");
	expect("System ANSI page", NppEncodings::systemAnsi(), QByteArray(argv[1]).toInt());
	QSet<int> commands;
	QSet<unsigned> pages;
	for (const auto &entry : NppEncodings::entries)
	{
		commands.insert(entry.command);
		pages.insert(entry.page);
		expect("Menu to code page", NppEncodings::codePage(entry.command), entry.page);
		if (!NppEncodings::supported(entry.page) || NppEncodings::name(entry.page).isEmpty())
			qFatal("Unregistered code page %u", entry.page);
	}
	expect("Number of regional menu commands", commands.size(), 46);
	expect("Number of regional code pages", pages.size(), 46);
	expect("ANSI has a separate command", NppEncodings::codePage(IDM_FORMAT_ANSI), -1);
	expect("UTF-8 has a separate command", NppEncodings::codePage(IDM_FORMAT_AS_UTF_8), -1);
	expect("Unknown code page", NppEncodings::supported(42), false);
	const char *unicodeNames[]{"UTF-8", "UTF-8-BOM", "UTF-16 LE BOM", "UTF-16 BE BOM"};
	for (unsigned i = 0; i < 4; ++i)
		if (!NppEncodings::supported(i) || NppEncodings::name(i) != QLatin1String(unicodeNames[i]))
			qFatal("Unexpected Unicode mode %u", i);
	const auto big5 = qgetenv("NPP_UI_LANGUAGE") == "russian" ? QStringLiteral("Big5 (Традиционный)") : QStringLiteral("Big5 (Traditional)");
	if (NppEncodings::name(950) != big5)
		qFatal("Big5 menu caption: %s", qPrintable(NppEncodings::name(950)));

	declaration("project.CSProj", "<?xml version='1.0' encoding='windows-1251'?><Project/>", 1251);
	declaration("unicode.xml", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>", 65001);
	declaration("unknown.xml", "<?xml version='1.0' encoding='unknown-legacy'?>", -1);
	declaration("comment.xml", "<!-- <?xml version='1.0' encoding='windows-1251'?> -->", -1);
	declaration("text.txt", "<?xml version='1.0' encoding='windows-1251'?>", -1);
	declaration("page.HTML", "<meta charset=windows-1252>", 1252);
	declaration("japan.html", "<MeTa HTTP-EQUIV='Content-Type' content='text/html; charset=Shift_JIS'>", 932);
	declaration("console.htm", "<meta content='text/html; charset=cp866' http-equiv='CONTENT-TYPE'>", 866);
	declaration("fake.htm", "<meta content='text/html; charset=cp866'>", -1);
	const QByteArray examples = R"html(<!-- <meta charset=cp1251> -->
		<script>const sample = "</style><meta charset=cp866>";</script>
		<style>.example {content: "<meta charset=cp1251>"}</style>
		<title><meta charset=cp1251></title><textarea><meta charset=cp866></textarea>
		<div data-example="<meta charset=cp1251>"><metadata charset=cp866></div>)html";
	declaration("sample.html", examples, -1);
	declaration("sample.html", examples + "<meta charset='KOI8-R'>", 20866);
	declaration("too-late.html", QByteArray(1010, ' ') + "<meta charset='windows-1251'>", -1);
	expect("Missing data", detect_legacy_encoding(nullptr, 0), -1);
	const auto guess = [](const QByteArray &bytes) {
		return detect_legacy_encoding(reinterpret_cast<const uint8_t *>(bytes.constData()), bytes.size());
	};
	expect("Plain ASCII", guess("plain ASCII"), -1);
	// The same Russian greeting in three legacy encodings and UTF-8.
	expect("Windows-1251", guess(QByteArray::fromHex("cff0e8e2e5f22c20ece8f02e20").repeated(6)), 1251);
	expect("OEM 866", guess(QByteArray::fromHex("8fe0a8a2a5e22c20aca8e02e20").repeated(6)), 866);
	expect("KOI8-R", guess(QByteArray::fromHex("f0d2c9d7c5d42c20cdc9d22e20").repeated(6)), 20866);
	expect("UTF-8", guess(QStringLiteral("Привет, мир. ").toUtf8().repeated(6)), 65001);
	std::puts("PASS: regional commands, locale, real uchardet and XML/HTML declarations");
}
