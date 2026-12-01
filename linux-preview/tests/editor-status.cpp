#include <cstdio>
#include <stdexcept>

#include <QApplication>
#include <QMainWindow>
#include <QTabWidget>
#include <QTest>

#include "editor-status.h"
#include "languages.h"

namespace
{
void check(bool condition, const char *message)
{
	if (!condition)
		throw std::runtime_error(message);
}

void contents(ScintillaEditBase &editor, const QByteArray &text)
{
	editor.send(SCI_SETSELECTIONMODE, SC_SEL_STREAM);
	editor.send(SCI_CLEARSELECTIONS);
	editor.send(SCI_CLEARALL);
	editor.send(SCI_SETCODEPAGE, SC_CP_UTF8);
	editor.send(SCI_SETTABWIDTH, 4);
	editor.sends(SCI_ADDTEXT, text.size(), text.constData());
	editor.send(SCI_GOTOPOS, 0);
	editor.send(SCI_EMPTYUNDOBUFFER);
	editor.send(SCI_SETSAVEPOINT);
}

void test()
{
	const auto selected = qEnvironmentVariable("NPP_UI_LANGUAGE");
	check((selected == "russian" || selected == "english") && NppUiLanguage::catalog().id == selected, "load the requested language");
	const auto expected = [&](const char *english, const char *russian) {
		return QString::fromUtf8(selected == "russian" ? russian : english);
	};
	QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
	QMainWindow window;
	QTabWidget tabs;
	window.setCentralWidget(&tabs);
	ScintillaEditBase first, second;
	tabs.addTab(&first, "один.txt");
	tabs.addTab(&second, "два.rs");
	std::vector<EditorStatus::Part> activated;
	QPoint point;
	EditorStatus bar(&window, [&](EditorStatus::Part part, QPoint where) { activated.push_back(part); point = where; });
	window.setStatusBar(&bar);
	window.resize(1100, 450);
	window.show();
	QApplication::processEvents();
	auto label = [&](const char *name) {
		auto *found = bar.findChild<QLabel *>(name);
		check(found && found->isVisible(), name);
		return found;
	};
	auto position = [&] { return label("statusPosition")->text(); };
	const QString plain = Languages::description(IDM_LANG_TEXT);
	const QString rust = Languages::description(IDM_LANG_RUST);
	check(plain == "Normal text file" && rust == "Rust file", "upstream language descriptions");
	contents(first, "Ё\t🚀\r\nabc\r\n");
	first.send(SCI_SETEOLMODE, SC_EOL_CRLF);
	bar.setDocument(first, plain, 1, "CRLF");
	QApplication::processEvents();
	int right = -1;
	for (const char *name : {"statusLanguage", "statusSize", "statusPosition", "statusEndings", "statusCharset", "statusTyping"})
	{
		const auto bounds = label(name)->geometry();
		check(bounds.left() > right && bounds.width() > 0, "status parts must run left to right");
		right = bounds.right();
	}
	check(label("statusLanguage")->text() == plain && label("statusEndings")->text() == "Windows (CR LF)", "CRLF and type");
	check(label("statusCharset")->text() == "UTF-8-BOM" && label("statusTyping")->text() == "INS", "encoding and insert");
	check(label("statusSize")->text() == expected("length: 14    lines: 3", "длина: 14    строк: 3"), "UTF-8 length and last empty line");
	check(position() == expected("Ln: 1    Col: 1    Pos: 1", "Стр: 1    Кол: 1    Поз: 1"), "initial position");
	first.send(SCI_GOTOPOS, 7);
	bar.refresh(first);
	check(position() == expected("Ln: 1    Col: 6    Pos: 8", "Стр: 1    Кол: 6    Поз: 8"), "tab, emoji and UTF-8 byte position");
	first.send(SCI_SETSEL, 0, 9);
	bar.refresh(first);
	check(position() == expected("Ln: 2    Col: 1    Sel: 5 | 1", "Стр: 2    Кол: 1    Выд: 5 | 1"), "CRLF counts as two selected characters and one touched line");
	first.send(SCI_SETSEL, 10, 0);
	bar.refresh(first);
	check(position() == expected("Ln: 1    Col: 1    Sel: 6 | 2", "Стр: 1    Кол: 1    Выд: 6 | 2"), "reversed selection with two lines");
	first.send(SCI_SETMULTIPLESELECTION, 1);
	first.send(SCI_SETSELECTION, 11, 9);
	first.send(SCI_ADDSELECTION, 7, 3);
	first.send(SCI_ADDSELECTION, 2, 0);
	bar.refresh(first);
	check(position().endsWith(expected("Sel 3 : 4 | 2", "Выд 3 : 4 | 2")), "overlapping lines must only be counted once");

	contents(first, "xx\nx\nxx");
	first.send(SCI_SETRECTANGULARSELECTIONANCHOR, 0);
	first.send(SCI_SETRECTANGULARSELECTIONCARET, 7);
	bar.refresh(first);
	check(position().endsWith(expected("Sel: 3x2 -> 5", "Выд: 3x2 -> 5")), "ragged rectangular selection");
	contents(first, "xx\nxx\nxx");
	first.send(SCI_SETRECTANGULARSELECTIONANCHOR, 0);
	first.send(SCI_SETRECTANGULARSELECTIONCARET, 8);
	bar.refresh(first);
	check(position().endsWith(expected("Sel: 3x2 = 6", "Выд: 3x2 = 6")), "regular rectangular selection");

	contents(first, QByteArray(3004, 'x'));
	first.send(SCI_SETSELECTION, 1, 0);
	for (int i = 1; i < 100; ++i)
		first.send(SCI_ADDSELECTION, 3 * i + 1, 3 * i);
	bar.refresh(first);
	check(label("statusSize")->text() == expected("length: 3,004    lines: 1", "длина: 3,004    строк: 1"), "grouping uses locale");
	check(position().endsWith(expected("Sel 100 : 100 | ...", "Выд 100 : 100 | ...")), "large multiselection");

	tabs.setCurrentWidget(&second);
	contents(second, "ё🚀\n");
	second.send(SCI_SETEOLMODE, SC_EOL_LF);
	bar.setDocument(second, rust, 2, "LF");
	check(label("statusSize")->text() == expected("length: 7    lines: 2", "длина: 7    строк: 2") && label("statusCharset")->text() == "UTF-16 LE BOM", "UTF-16 files use decoded Scintilla byte positions");
	check(label("statusEndings")->text() == "Unix (LF)" && label("statusLanguage")->text() == rust && position().endsWith(expected("Pos: 1", "Поз: 1")), "tab switch updates all panes");
	second.send(SCI_SETEOLMODE, SC_EOL_CR);
	bar.setDocument(second, rust, 3, "mixed");
	check(label("statusCharset")->text() == "UTF-16 BE BOM", "big-endian UTF-16");
	check(label("statusEndings")->text() == expected("Mixed", "Смешанные") && label("statusEndings")->toolTip().contains("Macintosh (CR)"), "mixed endings editing mode");
	bar.setDocument(second, plain, 0, "CR-input");
	check(label("statusEndings")->text() == "Macintosh (CR)" && label("statusEndings")->toolTip().contains(expected("New lines", "при вводе")), "single-line editing mode");
	check(label("statusCharset")->text() == "UTF-8", "charset change");

	auto *typing = label("statusTyping");
	QTest::mouseClick(typing, Qt::LeftButton);
	check(typing->text() == "OVR" && second.send(SCI_GETOVERTYPE) && !first.send(SCI_GETOVERTYPE), "INS click affects current tab");
	tabs.setCurrentWidget(&first);
	bar.setDocument(first, plain, 1, "CRLF");
	check(typing->text() == "OVR" && first.send(SCI_GETOVERTYPE), "overtype follows the editor view across tabs");
	tabs.setCurrentWidget(&second);
	bar.setDocument(second, plain, 0, "CR-input");
	QTest::keyClick(&second, Qt::Key_Insert);
	bar.refresh(second);
	check(typing->text() == "INS" && !second.send(SCI_GETMODIFY), "Insert key updates OVR without editing");
	using Part = EditorStatus::Part;
	for (auto [name, part] : {std::pair{"statusLanguage", Part::Language}, {"statusSize", Part::Size}, {"statusPosition", Part::Position},
		{"statusEndings", Part::Endings}, {"statusCharset", Part::Charset}})
	{
		auto *item = label(name);
		const auto previous = activated.size();
		QTest::mouseDClick(item, Qt::LeftButton);
		check(activated.size() == previous + 1 && activated.back() == part &&
			item->rect().contains(item->mapFromGlobal(point)), "double-click did not send the matching pane and global position");
		QTest::mouseClick(item, Qt::RightButton);
		const bool popup = part == Part::Language || part == Part::Endings || part == Part::Charset;
		check(activated.size() == previous + 1 + popup && activated.back() == part, "context menu on wrong field");
	}
	bar.showMessage("Сохранено");
	check(!bar.findChild<QLabel *>("statusLanguage")->isVisible() && label("statusSize")->isVisible(), "notice hides only the language field");
	bar.clearMessage();
	check(label("statusLanguage")->isVisible(), "clearing notice restores document description");
	std::puts("PASS six ordered panels, upstream language descriptions, EOL/encoding, UTF-8 offsets, tabs, CRLF, stream and rectangle selections, 100 ranges, Insert and mouse actions");
}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	try
	{
		test();
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "FAIL %s\n", error.what());
		return 1;
	}
}
