#include <QApplication>
#include <QMainWindow>
#include <QTabWidget>
#include <QTest>

#include <iostream>
#include <stdexcept>

#include "../navigation.h"

namespace
{
void require(bool value, const char *message)
{
	if (!value)
		throw std::runtime_error(message);
}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QMainWindow window;
	auto *tabs = new QTabWidget(&window);
	window.setCentralWidget(tabs);
	UpstreamMenu menus(window.menuBar());
	auto *a = new ScintillaEditBase(tabs);
	auto *b = new ScintillaEditBase(tabs);
	tabs->addTab(a, "a");
	tabs->addTab(b, "b");
	auto current = [&] { return static_cast<ScintillaEditBase *>(tabs->currentWidget()); };
	NppNavigation navigation(&window, menus, current);
	for (auto *editor : {a, b})
	{
		editor->send(SCI_SETCODEPAGE, SC_CP_UTF8);
		QObject::connect(editor, &ScintillaEditBase::updateUi, &navigation, [&, editor] {
			if (editor == current())
				navigation.refresh();
		});
	}
	QObject::connect(tabs, &QTabWidget::currentChanged, &navigation, [&] { navigation.refresh(); });
	const QByteArray first = "{[x]}\r\none\r\ntwo\r\n([x] <>";
	const QByteArray second = "Я😀\r\nβ";
	a->sends(SCI_SETTEXT, 0, first.constData());
	b->sends(SCI_SETTEXT, 0, second.constData());
	window.show();
	window.activateWindow();
	a->setFocus();
	require(QTest::qWaitForWindowActive(&window), "Main window is inactive");

	try
	{
		auto setCaret = [&](sptr_t n) {
			current()->send(SCI_GOTOPOS, n);
			navigation.refresh();
		};
		auto key = [&](QWidget *widget, const char *keys) {
			QTest::keySequence(widget, QKeySequence::fromString(QString::fromLatin1(keys), QKeySequence::PortableText));
			QApplication::processEvents();
		};
		auto show = [&] {
			current()->setFocus();
			key(current(), "Ctrl+G");
			require(navigation.isVisible() && !navigation.isModal(), "Ctrl+G should open the modeless dialog");
		};
		auto *go = menus.command(IDM_SEARCH_GOTOMATCHINGBRACE);
		auto *select = menus.command(IDM_SEARCH_SELECTMATCHINGBRACES);
		setCaret(1); // Both sides are braces, so the { on the left wins.
		require(go->isEnabled() && select->isEnabled(), "Both brace commands must be available");
		key(a, "Ctrl+B");
		require(a->send(SCI_GETCURRENTPOS) == 4, "Ctrl+B did not prefer the left brace");
		setCaret(3);
		key(a, "Ctrl+Alt+B");
		require(a->send(SCI_GETSELECTIONSTART) == 1 && a->send(SCI_GETSELECTIONEND) == 4,
			"Ctrl+Alt+B must select both delimiters around x");
		setCaret(first.indexOf("([x]") + 1);
		require(!go->isEnabled() && !select->isEnabled(), "An unmatched left brace must win over the matched right one");
		setCaret(first.indexOf('<'));
		require(!go->isEnabled() && !select->isEnabled(), "Angle brackets are not Notepad++ brace pairs");
		setCaret(0);

		QLineEdit *input = nullptr, *where = nullptr;
		for (auto *field : navigation.findChildren<QLineEdit *>())
		{
			if (field->isReadOnly())
				where = field;
			else
				input = field;
		}
		auto limit = [&] {
			for (auto *label : navigation.findChildren<QLabel *>())
			{
				bool ok = false;
				const auto n = label->text().toLongLong(&ok);
				if (ok)
					return n;
			}
			return qlonglong{-1};
		};
		QRadioButton *line = nullptr, *offset = nullptr;
		for (auto *radio : navigation.findChildren<QRadioButton *>())
		{
			if (radio->text() == "Строка")
				line = radio;
			if (radio->text() == "Символ")
				offset = radio;
		}
		require(input && where && line && offset, "Missing original controls");
		show();
		require(navigation.windowTitle() == "Перейти к..." && line->isChecked(), "Original title or initial mode missing");
		require(input->hasFocus() && where->text() == "1" && limit() == 4, "Initial focus/current line/line count mismatch");
		QTest::keyClicks(input, "abc");
		key(input, "Return");
		require(input->text().isEmpty() && navigation.isVisible(), "Non-numeric or empty input should not navigate");
		auto enter = [&](const char *number) {
			input->setFocus();
			QTest::keyClicks(input, number);
			key(input, "Return");
			require(!navigation.isVisible() && input->text().isEmpty(), "Accepted input must be cleared");
		};
		enter("3");
		require(a->send(SCI_GETCURRENTPOS) == first.indexOf("two"), "Numbered lines must start at one");
		show();
		require(where->text() == "3" && limit() == 4, "Dialog did not reopen on current line");
		QTest::mouseClick(offset, Qt::LeftButton, Qt::NoModifier, QPoint(8, offset->height() / 2));
		require(where->text().toLongLong() == first.indexOf("two") && limit() == first.size() - 1,
			"Offset displays current byte and final byte index");
		tabs->setCurrentWidget(b);
		require(where->text() == "0" && limit() == second.size() - 1, "Modeless dialog did not follow the active tab");
		enter("3"); // Inside the four-byte emoji following the two-byte Cyrillic letter.
		require(b->send(SCI_GETCURRENTPOS) == 6 && a->send(SCI_GETCURRENTPOS) == first.indexOf("two"),
			"UTF-8 byte offset must advance to the character boundary in the active document");
		show();
		require(offset->isChecked() && where->text() == "6", "Offset mode must persist between invocations");
		enter("7");
		require(b->send(SCI_GETCURRENTPOS) == 8, "An offset inside CRLF must advance past LF");
		show();
		enter("99999999999999999999999999");
		require(b->send(SCI_GETCURRENTPOS) == second.size(), "Large pasted offset must safely reach EOF");
		show();
		enter("0");
		require(b->send(SCI_GETCURRENTPOS) == 0, "Offset zero must select the document start");
		show();
		QTest::keyClicks(input, "12");
		key(input, "Escape");
		require(!navigation.isVisible() && input->text().isEmpty() && b->hasFocus(), "Esc must clear and return focus to editor");
		require(b->send(SCI_GETCURRENTPOS) == 0, "Escape unexpectedly moved caret");

		show();
		QTest::mouseClick(line, Qt::LeftButton, Qt::NoModifier, QPoint(8, line->height() / 2));
		require(line->isChecked(), "Line radio button did not switch the mode");
		enter("999999");
		require(b->send(SCI_GETCURRENTPOS) == second.size(), "Over-limit line should reach EOF");
		b->sends(SCI_SETTEXT, 0, "");
		show();
		require(where->text() == "1" && limit() == 1, "Empty document has line one");
		QTest::mouseClick(offset, Qt::LeftButton, Qt::NoModifier, QPoint(8, offset->height() / 2));
		require(where->text() == "0" && limit() == 0, "Empty document has offset zero");
		enter("1");
		require(b->send(SCI_GETCURRENTPOS) == 0, "Empty-document navigation moved past EOF");

		std::cout << "PASS modeless Ctrl+G, line/byte limits, UTF-8 and CRLF boundaries, active tabs, Esc, Ctrl+B and Ctrl+Alt+B\n";
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
