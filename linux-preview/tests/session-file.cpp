#include "../session-file.h"

#include <QCoreApplication>
#include <cstdio>
#include <cstdlib>

using namespace NppSession;

static void require(bool condition, const char *message)
{
	if (!condition)
	{
		std::fprintf(stderr, "FAIL manual session: %s\n", message);
		std::exit(1);
	}
}

static void put(const QString &path, const QByteArray &data)
{
	QFile f(path);
	require(f.open(QIODevice::WriteOnly) && f.write(data) == data.size(), "write fixture");
}

static QByteArray contents(const QString &path)
{
	QFile f(path);
	require(f.open(QIODevice::ReadOnly), "read fixture");
	return f.readAll();
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	require(argc == 2, "expected private test directory");
	const QDir dir(QFile::decodeName(argv[1]));
	const auto input = dir.filePath("ручная сессия");
	const auto exported = dir.filePath("export.xml");
	// An independent Windows-format fixture with a cloned file, a work folder,
	// future elements and a relative path written with Windows separators.
	const QByteArray fixture = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<NotepadPlus><Session activeView="1">
  <mainView activeIndex="1">
    <File firstVisibleLine="42" xOffset="19" scrollWidth="314" startPos="5000000000" endPos="7"
          selMode="1" offset="3" wrapCount="4" lang="C++" encoding="1251" userReadOnly="yes"
          filename="C:\Users\Тест\A &amp; Б.cpp" backupFilePath="Z:\NoMount\backup"
          mapFirstVisibleDisplayLine="12" tabPinned="yes" tabColourId="4" wordWrap="yes" RTL="yes" linuxCustom="данные">
      <Mark line="0"/><Fold line="3"/><Mark line="8"/><Fold line="11"/>
      <Mark line="-1"/><Fold line="overflow"/><Future><Mark line="99"/></Future>
    </File>
    <File filename="отчёты\emoji-😀.py" lang="Python"/>
    <future><File filename="not-a-tab"/></future>
  </mainView>
  <subView activeIndex="0"><File filename="отчёты\emoji-😀.py" lang="Python" endPos="16"/></subView>
  <FileBrowser latestSelectedItem="C:\Каталог\src">
    <root foldername="C:\Каталог"><expanded path="C:\Каталог\src"/></root>
  </FileBrowser>
</Session></NotepadPlus>)XML";
	put(input, fixture);
	Document doc;
	require(read(input, doc).isEmpty(), "load hand-written upstream XML");
	require(doc.activeView == 1 && doc.mainView.activeIndex == 1 && doc.mainView.files.size() == 2
		&& doc.subView.activeIndex == 0 && doc.subView.files.size() == 1, "both ordered groups and active indexes");
	auto &file = doc.mainView.files[0];
	require(file.filename == QStringLiteral(R"(C:\Users\Тест\A & Б.cpp)") && file.lang == "C++"
		&& file.firstVisibleLine == 42 && file.startPos == 5000000000LL && file.endPos == 7
		&& file.xOffset == 19 && file.scrollWidth == 314 && file.offset == 3 && file.wrapCount == 4
		&& file.selMode == 1 && file.wordWrap && file.userReadOnly && file.encoding == 1251 && file.rtl,
		"UTF-8, reverse selection, 64-bit offsets, Windows codepage, per-buffer RTL and view state");
	require(file.marks == QList<qint64>{0, 8} && file.folds == QList<qint64>{3, 11},
		"zero-based marks/folds, ignored invalid lines and unknown subtrees");
	require(file.extraAttributes.value("backupFilePath") == QStringLiteral(R"(Z:\NoMount\backup)")
		&& file.extraAttributes.value("mapFirstVisibleDisplayLine") == "12"
		&& file.extraAttributes.value("linuxCustom") == "данные" && file.tabPinned && file.tabColourId == 4,
		"preserve inert upstream and Linux-specific attributes");
	const auto &second = doc.mainView.files[1];
	require(second.filename == doc.subView.files.first().filename && second.scrollWidth == 1 && second.encoding == -1
		&& !second.wordWrap && !second.userReadOnly && !second.tabPinned && second.tabColourId == -1 && !second.rtl
		&& !second.endPos && doc.subView.files.first().endPos == 16,
		"clones have independent view positions, omitted optional fields have native defaults");
	require(doc.fileBrowser && doc.fileBrowser->selected == QStringLiteral(R"(C:\Каталог\src)")
		&& doc.fileBrowser->roots.size() == 1 && doc.fileBrowser->roots.first().expanded == QStringList{doc.fileBrowser->selected},
		"round-trip Folder as Workspace information");

	require(write(exported, doc).isEmpty(), "export XML");
	const auto initial = contents(exported);
	Document restored;
	require(read(exported, restored).isEmpty() && restored.mainView.files.first().filename == file.filename
		&& restored.mainView.files.first().marks == file.marks && restored.mainView.files.first().folds == file.folds
		&& restored.mainView.files.first().extraAttributes == file.extraAttributes
		&& restored.mainView.files.first().tabPinned && restored.mainView.files.first().tabColourId == 4
		&& restored.subView.files.first().endPos == 16, "round-trip ordered files and extra attributes");
	require(initial.contains("encoding=\"UTF-8\"") && initial.contains("Тест") && initial.contains("&amp;"),
		"UTF-8 declaration, literal Unicode and XML escaping");
	require(initial.contains("tabPinned=\"yes\"") && initial.contains("tabPinned=\"no\"") &&
		initial.contains("tabColourId=\"4\"") && initial.contains("tabColourId=\"-1\""), "write native pin and colour attributes");
	require(initial.contains("RTL=\"yes\"") && initial.contains("RTL=\"no\""), "round-trip per-buffer RTL like Parameters.cpp of the original");

	for (int id = -2; id <= 5; ++id)
	{
		const auto input = QByteArray("<File filename=\"a\" tabPinned=\"true\" tabColourId=\"") + QByteArray::number(id) + "\"/>";
		QXmlStreamReader xml(input);
		File parsed;
		const auto expected = id < 0 || id >= 5 ? -1 : id;
		require(xml.readNextStartElement() && readFile(xml, parsed) && !parsed.tabPinned && parsed.tabColourId == expected,
			"five zero-based colour IDs, unknown colours unset, pin uses native yes/no");
	}

	QByteArray sequence;
	QXmlStreamWriter writer(&sequence);
	writer.writeStartElement("mainView");
	writeFile(writer, file);
	writeFile(writer, second);
	writer.writeEndDocument();
	QXmlStreamReader stream(sequence);
	File entry;
	require(stream.readNextStartElement() && stream.readNextStartElement() && readFile(stream, entry)
		&& stream.isEndElement() && stream.name() == QLatin1String("File") && entry.filename == file.filename,
		"shared parser consumes exactly one File");
	require(stream.readNextStartElement() && readFile(stream, entry) && entry.filename == second.filename
		&& !stream.readNextStartElement() && !stream.hasError(), "shared parser resumes at sibling File");

	for (const auto &bad : QList<QByteArray>{
		"not XML", "<NotepadPlus>", "<config/>", "<NotepadPlus><GUIConfig/></NotepadPlus>",
		"<NotepadPlus><Session/></NotepadPlus><NotepadPlus/>",
		"<NotepadPlus><Session/><Session/></NotepadPlus>",
		"<NotepadPlus><Session><mainView/><mainView/></Session></NotepadPlus>",
		"<NotepadPlus><Session><mainView><File lang=\"Rust\"/></mainView></Session></NotepadPlus>",
		"<NotepadPlus><Session><mainView><File filename=\"\xC0\x80\"/></mainView></Session></NotepadPlus>",
		"<!DOCTYPE NotepadPlus [<!ENTITY co \"file.txt\">]><NotepadPlus><Session/></NotepadPlus>"})
	{
		put(input, bad);
		require(!read(input, restored).isEmpty() && restored.activeView == 1
			&& restored.mainView.files.size() == 2 && restored.mainView.files.first().filename == file.filename,
			"invalid input leaves prior session intact");
	}
	require(!read(dir.filePath("missing"), restored).isEmpty(), "missing session");
	put(input, "<NotepadPlus><Session/></NotepadPlus>");
	Document empty;
	require(read(input, empty).isEmpty() && empty.mainView.files.isEmpty() && empty.subView.files.isEmpty(),
		"empty session file is valid");

	QFile previous(exported);
	require(previous.open(QIODevice::ReadOnly), "open previous session");
	auto changed = doc;
	changed.mainView.files.first().filename = QStringLiteral("quoted-\"'\t\n&<>.txt");
	require(write(exported, changed).isEmpty() && previous.readAll() == initial && contents(exported) != initial,
		"atomic replacement leaves previous open descriptor undisturbed");
	require(read(exported, restored).isEmpty() && restored.mainView.files.first().filename == changed.mainView.files.first().filename,
		"legal XML whitespace and punctuation survive in Linux filenames");
	require(write(exported, doc).isEmpty(), "restore reference export");
	changed.mainView.files.first().filename.clear();
	require(!write(exported, changed).isEmpty() && contents(exported) == initial,
		"invalid entry does not replace existing session");
	changed.mainView.files.first().filename = QStringLiteral("bad") + QChar(1);
	require(!write(exported, changed).isEmpty() && contents(exported) == initial,
		"XML-forbidden character does not replace existing session");
	require(!write(dir.path(), doc).isEmpty() && !write(dir.filePath("absent/dir/xml"), doc).isEmpty(),
		"filesystem failures are reported");

	const auto native = dir.filePath(QStringLiteral("отчёты/emoji-😀.py"));
	require(dir.mkpath(QStringLiteral("отчёты")), "create path fixture");
	put(native, "sample");
	require(localPath(second.filename, input) == native && localPath(QStringLiteral("./отчёты/../отчёты/emoji-😀.py"), input) == native,
		"relative Windows/POSIX paths resolve beside session, independent of process cwd");
	put(dir.filePath(second.filename), "literal backslash on Linux");
	require(localPath(second.filename, input) == dir.filePath(second.filename)
		&& localPath(dir.filePath(second.filename), input) == dir.filePath(second.filename),
		"preserve existing literal backslash filenames and POSIX absolute paths");
	for (const auto &foreign : QStringList{file.filename, R"(d:drive-relative)", R"(\Windows\rooted)", "E:/absolute",
		R"(\\host\share\file)", "//host/share/file", R"(\\?\C:\device)", {}})
		require(localPath(foreign, input).isEmpty(), "skip foreign drive, UNC, device and empty paths");
	for (const auto &uri : QStringList{"smb://host/share/a", "file:///C:/notes.txt", "Sftp+V1.2-test://host/a b"})
		require(localPath(uri, input).isEmpty(), "skip URI schemes instead of creating local placeholders");
	require(localPath("report:2026.txt", input) == dir.filePath("report:2026.txt")
		&& localPath("./file://cache/a", input) == dir.filePath("file:/cache/a")
		&& localPath(dir.filePath("smb://host/share/a"), input) == dir.filePath("smb:/host/share/a"),
		"keep colons in relative names and URI-like components inside local paths");
	require(localPath("ф:локальный", input) == dir.filePath("ф:локальный"), "Unicode is not a Windows drive letter");
	std::puts("PASS manual Notepad++ sessions: Windows XML, two views, UTF-8, paths, state, validation and atomic save");
}
