#include <QApplication>
#include <QMainWindow>
#include <QTabWidget>
#include <QTest>

#include <iostream>
#include <stdexcept>

#include "../bookmarks.h"
#include "../upstream-menu.h"

namespace
{
void require(bool result, const char *message)
{
	if (!result)
		throw std::runtime_error(message);
}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QMainWindow window;
	auto *tabs = new QTabWidget(&window);
	window.setCentralWidget(tabs);
	auto *a = new ScintillaEditBase(tabs);
	auto *b = new ScintillaEditBase(tabs);
	tabs->addTab(a, "a.txt");
	tabs->addTab(b, "b.txt");
	UpstreamMenu menus(window.menuBar());
	auto current = [&] { return static_cast<ScintillaEditBase *>(tabs->currentWidget()); };
	for (int id : NppBookmarks::commandIds)
		QObject::connect(menus.activate(id), &QAction::triggered, &window, [&, id] { NppBookmarks::execute(*current(), id); });
	QObject::connect(menus.activate(IDM_EDIT_UNDO), &QAction::triggered, &window, [&] { current()->send(SCI_UNDO); });
	auto *menu = qobject_cast<QMenu *>(menus.command(IDM_SEARCH_TOGGLE_BOOKMARK)->parent());
	for (auto *editor : {a, b})
	{
		editor->send(SCI_SETCODEPAGE, SC_CP_UTF8);
		editor->send(SCI_SETMARGINWIDTHN, 0, 42);
		NppBookmarks::install(*editor, menu);
	}
	window.resize(600, 380);
	window.show();
	window.activateWindow();
	a->setFocus();
	require(QTest::qWaitForWindowActive(&window), "Window did not become active");

	QByteArray original;
	auto document = [&](const QByteArray &bytes) {
		a->send(SCI_SETREADONLY, false);
		a->send(SCI_MARKERDELETEALL, -1);
		a->send(SCI_CLEARALL);
		a->sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
		a->send(SCI_SETEMPTYSELECTION, 0);
		a->send(SCI_EMPTYUNDOBUFFER);
		a->send(SCI_SETSAVEPOINT);
		original = bytes;
	};
	auto text = [&] {
		QByteArray out(a->send(SCI_GETLENGTH) + 1, Qt::Uninitialized);
		a->sends(SCI_GETTEXT, out.size(), out.data());
		out.chop(1);
		return out;
	};
	auto key = [&](const char *keys) {
		QTest::keySequence(current(), QKeySequence::fromString(QString::fromLatin1(keys), QKeySequence::PortableText));
		QApplication::processEvents();
	};
	auto trigger = [&](int id) { menus.command(id)->trigger(); };
	auto undo = [&] {
		require(a->send(SCI_CANUNDO), "Missing undo action");
		key("Ctrl+Z");
		require(text() == original && !a->send(SCI_CANUNDO) && !a->send(SCI_GETMODIFY), "One Undo did not restore exact bytes and save point");
	};
	auto line = [&] { return a->send(SCI_LINEFROMPOSITION, a->send(SCI_GETCURRENTPOS)); };
	auto mark = [&](sptr_t ln) { NppBookmarks::set(*a, ln); };
	auto has = [&](sptr_t ln) { return NppBookmarks::has(*a, ln); };

	try
	{
		document("one\r\nдва\r\n🚲\r\nlast");
		key("Ctrl+F2");
		require(has(0) && !a->send(SCI_GETMODIFY) && !a->send(SCI_CANUNDO), "Bookmark altered the document or was not set");
		mark(3);
		key("F2");
		require(line() == 3 && a->send(SCI_GETCOLUMN, a->send(SCI_GETCURRENTPOS)) == 0, "F2 did not move to the beginning of the last marked line");
		key("F2");
		require(line() == 0, "Forward wrap failed");
		key("Shift+F2");
		require(line() == 3, "Reverse wrap failed");
		key("Ctrl+F2");
		require(!has(3) && has(0), "Ctrl+F2 should remove a pre-existing mark");
		mark(0);
		require(a->send(SCI_MARKERHANDLEFROMLINE, 0, 1) == -1, "Setting the same bookmark added another handle");
		a->send(SCI_MARKERADD, 0, NppBookmarks::marker);
		NppBookmarks::set(*a, 0, false);
		require(!has(0), "Removing a mark should clear merged handles");
		b->sends(SCI_SETTEXT, 0, "b1\nb2");
		tabs->setCurrentWidget(b);
		b->setFocus();
		key("Ctrl+F2");
		require(NppBookmarks::has(*b, 0) && !has(0), "Bookmarks leaked to the other tab");
		tabs->setCurrentWidget(a);
		a->setFocus();
		a->send(SCI_GOTOPOS, 0);

		const int lh = a->send(SCI_TEXTHEIGHT, 0);
		const int left = a->send(SCI_GETMARGINWIDTHN, 0);
		const QPoint second(left + 8, a->send(SCI_POINTYFROMPOSITION, 0, a->send(SCI_POSITIONFROMLINE, 1)) + lh / 2);
		QTest::mouseClick(a->viewport(), Qt::LeftButton, Qt::NoModifier, second);
		require(has(1), "Click in the bookmark margin missed the indicated line");
		const auto image = a->viewport()->grab().toImage();
		bool ink = false;
		for (int y = second.y() - lh / 2; y < second.y() + lh / 2; ++y)
			for (int x = left; x < left + 16; ++x)
			{
				const auto colour = image.pixelColor(qRound(x * image.devicePixelRatio()), qRound(y * image.devicePixelRatio()));
				ink |= colour.blue() > colour.red() + 65 && colour.blue() > colour.green() + 45;
			}
		require(ink, "Original blue RGBA bookmark icon was not rendered in the margin");
		if (qEnvironmentVariableIsSet("BOOKMARK_SNAPSHOT"))
			window.grab().save(qEnvironmentVariable("BOOKMARK_SNAPSHOT"));
		QContextMenuEvent context(QContextMenuEvent::Mouse, second, a->viewport()->mapToGlobal(second));
		QApplication::sendEvent(a->viewport(), &context);
		require(menu->isVisible() && QApplication::activePopupWidget() == menu, "Right-click must show the canonical bookmark menu");
		menu->hide();

		a->send(SCI_MARKERADD, 1, 5);
		trigger(IDM_SEARCH_INVERSEMARKS);
		require(has(0) && !has(1) && has(2) && has(3), "Inversion did not cover precisely the original four lines");
		trigger(IDM_SEARCH_CLEAR_BOOKMARKS);
		require(a->send(SCI_MARKERNEXT, 0, NppBookmarks::mask) == -1 && (a->send(SCI_MARKERGET, 1) & (1 << 5)),
			"Clearing bookmarks must preserve unrelated markers");
		require(NppBookmarks::has(*b, 0), "Clearing marks affected an inactive tab");

		document("α\r\nβ\nγ");
		mark(0);
		mark(2);
		trigger(IDM_SEARCH_COPYMARKEDLINES);
		require(QApplication::clipboard()->text().toUtf8() == "α\r\nγ" && !a->send(SCI_CANUNDO),
			"Copy should concatenate the original marked lines with their own EOLs in order");
		trigger(IDM_SEARCH_CUTMARKEDLINES);
		require(text() == "β\n" && QApplication::clipboard()->text().toUtf8() == "α\r\nγ",
			"Cut must delete marked lines and copy their original text");
		undo();
		mark(0);
		mark(2);
		QApplication::clipboard()->setText("🌲\n字");
		trigger(IDM_SEARCH_PASTEMARKEDLINES);
		require(text() == "🌲\n字\r\nβ\n🌲\n字", "Multi-line paste must replace each marked line and retain its own EOL");
		undo();

		document("a\r\nb\nc"); mark(0); mark(2);
		trigger(IDM_SEARCH_DELETEMARKEDLINES);
		require(text() == "b\n", "Removing an unterminated last line must retain the previous EOL");
		undo();
		mark(0); mark(2);
		trigger(IDM_SEARCH_DELETEUNMARKEDLINES);
		require(text() == "a\r\nc", "Remove non-bookmarked lines used the wrong polarity");
		undo();

		document("a\n"); trigger(IDM_SEARCH_INVERSEMARKS);
		require(has(0) && has(1), "The final empty line must participate in inversion");
		trigger(IDM_SEARCH_CLEAR_BOOKMARKS);
		QApplication::clipboard()->setText("previous");
		trigger(IDM_SEARCH_COPYMARKEDLINES);
		require(QApplication::clipboard()->text().isEmpty(), "Copying with no marks must clear the text clipboard");
		trigger(IDM_SEARCH_DELETEUNMARKEDLINES);
		require(text().isEmpty(), "Removing unmarked lines with no bookmarks must clear the file");
		undo();
		document("a\nb"); mark(1);
		auto *mime = new QMimeData;
		mime->setData("application/octet-stream", "xyz");
		QApplication::clipboard()->setMimeData(mime);
		trigger(IDM_SEARCH_PASTEMARKEDLINES);
		require(text() == original && !a->send(SCI_CANUNDO), "A binary clipboard should not replace text");
		QApplication::clipboard()->setText("x");
		a->send(SCI_SETREADONLY, true);
		for (int id : {IDM_SEARCH_CUTMARKEDLINES, IDM_SEARCH_PASTEMARKEDLINES, IDM_SEARCH_DELETEMARKEDLINES, IDM_SEARCH_DELETEUNMARKEDLINES})
			trigger(id);
		require(text() == original && has(1) && !a->send(SCI_CANUNDO), "Read-only operation destroyed text or marks");
		std::cout << "PASS 10 bookmark commands, native blue margin and context menu, keyboard wrap, per-tab bookmarks, clipboard, mixed EOL and one-step Undo\n";
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
