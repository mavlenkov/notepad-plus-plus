#include <cstdio>
#include <stdexcept>

#include <QAbstractItemModelTester>
#include <QApplication>
#include <QMainWindow>
#include <QTest>

#include "ScintillaEditBase.h"
#include "search-results.h"

extern "C" FindMatches test_enumerator();
extern "C" const char *test_action(void *, unsigned, unsigned, const char *, intptr_t *);
extern "C" intptr_t send_message(void *view, unsigned id, uintptr_t value, intptr_t data)
{
	return static_cast<ScintillaEditBase *>(view)->send(id, value, data);
}

namespace
{
void check(bool valid, const char *reason)
{
	if (!valid)
		throw std::runtime_error(reason);
}

void text(ScintillaEditBase &editor, const QByteArray &value)
{
	editor.send(SCI_CLEARALL);
	editor.sends(SCI_ADDTEXT, value.size(), value.constData());
	editor.send(SCI_EMPTYUNDOBUFFER);
	editor.send(SCI_SETSAVEPOINT);
	editor.send(SCI_GOTOPOS, 0);
}

struct Copy
{
	SearchHit hit;
	QByteArray text;
};
using Matches = std::vector<Copy>;

void collect(void *ctx, const SearchHit *hit)
{
	static_cast<Matches *>(ctx)->push_back({*hit, QByteArray(hit->text, hit->textSize)});
}

Matches scan(ScintillaEditBase &editor, unsigned mode, unsigned flags, const char *pattern)
{
	Matches hits;
	const auto *error = test_enumerator()(&editor, mode, flags, pattern, MatchDetails::LineExcerpt, &hits, collect);
	if (error)
		throw std::runtime_error(error);
	return hits;
}

void testEngine()
{
	ScintillaEditBase editor;
	editor.send(SCI_SETCODEPAGE, SC_CP_UTF8);
	const QByteArray source("🔥кот кот\r\nвторая кот\r\n\r\n");
	text(editor, source);
	editor.send(SCI_SETSEL, 4, 10);
	editor.send(SCI_SETTARGETRANGE, 3, 11);
	editor.send(SCI_SETSEARCHFLAGS, SCFIND_MATCHCASE);
	const auto hits = scan(editor, 0, 4, "кот");
	check(hits.size() == 3, "three literal occurrences expected");
	qsizetype pos = -1;
	for (size_t i = 0; i < hits.size(); ++i)
	{
		const auto &row = hits[i];
		pos = source.indexOf("кот", pos + 1);
		check(row.hit.start == pos && row.hit.end == pos + QByteArray("кот").size(), "wrong UTF-8 byte offsets");
		check(row.hit.line == (i < 2 ? 1 : 2), "wrong CRLF line");
		check(row.text.mid(row.hit.markStart, row.hit.markEnd - row.hit.markStart) == "кот", "wrong highlighted UTF-8");
		check(!row.text.contains('\r') && !row.text.contains('\n'), "line ending leaked into row");
	}
	check(editor.send(SCI_GETSELECTIONSTART) == 4 && editor.send(SCI_GETSELECTIONEND) == 10, "enumerating moved selection");
	check(editor.send(SCI_GETTARGETSTART) == 3 && editor.send(SCI_GETTARGETEND) == 11, "enumerating changed target");
	check(editor.send(SCI_GETSEARCHFLAGS) == SCFIND_MATCHCASE && !editor.send(SCI_GETMODIFY), "enumerating changed flags or dirty state");
	check(scan(editor, 0, 4 | 16, "кот").size() == 1, "selection scope ignored");
	check(scan(editor, 2, 4, "^").size() == 4 && scan(editor, 2, 4, "^").size() == 4, "zero-length duplicate search wrong");
	auto multi = scan(editor, 2, 4 | 8, "кот.*?вторая");
	check(multi.size() == 1 && multi[0].hit.end == source.indexOf("вторая") + QByteArray("вторая").size(), "multiline range lost");
	text(editor, QByteArray("a\0b\r\n", 5));
	auto nul = scan(editor, 1, 4, "\\0");
	check(nul.size() == 1 && nul[0].hit.start == 1 && nul[0].text == QByteArray("a\0b", 3), "extended NUL missing");
	const auto huge = QByteArray("界").repeated(500000) + QByteArray("🔍") + QByteArray("🚀").repeated(500000);
	text(editor, huge);
	auto tail = scan(editor, 0, 4, "🔍");
	check(tail.size() == 1 && tail[0].hit.clipped == 3 && tail[0].text.size() <= 384, "huge line not bounded");
	check(tail[0].text.isValidUtf8() && tail[0].text.mid(tail[0].hit.markStart, tail[0].hit.markEnd-tail[0].hit.markStart) == "🔍", "excerpt split a multibyte character");
	check(tail[0].hit.start == 1500000, "full-document position lost");

	Matches none;
	check(test_enumerator()(&editor, 2, 4, "([", MatchDetails::LineExcerpt, &none, collect) != nullptr && none.empty(), "invalid regex did not fail atomically");
	intptr_t count = 7;
	check(QByteArrayView(test_action(&editor, 3, 2, "([", &count)) == "find-status-invalid-re" && count == -1, "invalid regex error contract");
	editor.send(SCI_SETREADONLY, 1);
	check(QByteArrayView(test_action(&editor, 2, 0, "界", &count)) == "find-status-replace-readonly" && count == -1, "read-only replace error");
	check(QByteArrayView(test_action(&editor, 3, 0, "界", &count)) == "find-status-replaceall-readonly" && count == -1, "read-only replace-all error");
	check(!editor.send(SCI_GETMODIFY), "failed operation modified document");
	std::puts("PASS literal, regex, extended NUL, CRLF, UTF-8, repeated zero-width matches, 3.5 MB line, selection, state and errors");
}

void testDock()
{
	QMainWindow parent;
	QWidget first;
	auto second = std::make_unique<QWidget>();
	QWidget *activated = nullptr;
	QString path;
	qintptr start = -1, end = -1;
	SearchResults dock(&parent, [&](QWidget *doc, const QString &name, qintptr a, qintptr b) {
		activated = doc; path = name; start = a; end = b;
	});
	parent.addDockWidget(Qt::BottomDockWidgetArea, &dock);
	parent.resize(780, 380);
	parent.show();
	auto *tree = dock.findChild<QTreeView *>();
	auto *model = tree->model();
	QAbstractItemModelTester tester(model, QAbstractItemModelTester::FailureReportingMode::Fatal);
	ScintillaEditBase editor;
	editor.send(SCI_SETCODEPAGE, SC_CP_UTF8);
	auto feed = [&](QWidget *widget, const QString &name, const QString &file, const QByteArray &content) {
		text(editor, content);
		dock.beginFile(widget, name, file);
		check(!test_enumerator()(&editor, 0, 4, "кот", MatchDetails::LineExcerpt, &dock, SearchResults::receive), "native scan failed");
	};
	dock.beginSearch("кот");
	feed(&first,"Первый.txt","/fixtures/Первый.txt","кот кот");
	feed(nullptr,"пропуск","/fixtures/nothing","none");
	feed(second.get(),"Два","/fixtures/Два","x\r\nкот");
	check(dock.finishSearch(3) == 3, "wrong total");
	auto group = model->index(0, 0);
	auto file = model->index(0, 0, group);
	auto row = model->index(1, 0, file);
	check(model->rowCount(group) == 2 && model->rowCount(file) == 2 &&
		row.data().toString() == NppUiLanguage::misc("find-result-line-prefix") + " 1: кот кот", "incorrect displayed hierarchy");
	check(dock.nextHit(false) && activated == &first && start == 0 && end == 6, "F4 first");
	check(dock.nextHit(false) && activated == &first && start == 7 && end == 13, "F4 over second hit on same row");
	second.reset();
	check(dock.nextHit(false) && !activated && path == "/fixtures/Два" && start == 3 && end == 9, "closed widget path fallback");
	check(dock.nextHit(true) && activated == &first && start == 7, "backwards across files");
	dock.focusResults();
	QApplication::processEvents();
	tree->setCurrentIndex(model->index(0,0,file));
	QTest::keyClick(tree, Qt::Key_Return);
	check(start == 0 && end == 6, "Enter not delivered");
	QRect r = tree->visualRect(row);
	QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, r.center());
	QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, r.center());
	check(start == 7 && end == 13, "double click not delivered");
	dock.beginSearch("[");
	dock.beginFile(&first,"Первый.txt","/fixtures/Первый.txt");
	check(test_enumerator()(&editor, 2, 4, "[", MatchDetails::LineExcerpt, &dock, SearchResults::receive), "regex error unavailable");
	dock.discardSearch();
	check(model->rowCount() == 1 && dock.finishSearch(1) == 0, "failed search polluted history");
	dock.beginSearch("missing");
	check(dock.finishSearch(2) == 0 && model->rowCount() == 2, "zero-hit group lost");
	check(dock.nextHit(false) && activated == &first && start == 0, "empty groups broke navigation");
	std::puts("PASS group/file/hit hierarchy, history, cancellation, zero groups, F4/Shift+F4, Enter, double click, closed-file navigation");
}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	try
	{
		testEngine();
		testDock();
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "FAIL %s\n", error.what());
		return 1;
	}
}
