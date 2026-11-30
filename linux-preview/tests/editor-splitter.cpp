#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QMainWindow>
#include <QTest>

#include "../editor-splitter.h"
#include "../tab-preferences.h"

static void require(bool ok, const char *message)
{
	if (!ok)
	{
		std::fprintf(stderr, "FAIL %s\n", message);
		std::exit(1);
	}
}

static ScintillaEditBase *addEditor(DocumentTabs &tabs, const char *title)
{
	auto *editor = new ScintillaEditBase;
	const auto line = QByteArray("0123456789").repeated(60) + '\n';
	const auto text = line.repeated(750);
	editor->sends(SCI_SETTEXT, 0, text.constData());
	editor->send(SCI_SETSCROLLWIDTH, 5000);
	editor->send(SCI_SETWRAPMODE, SC_WRAP_NONE);
	editor->sends(SCI_STYLESETFONT, STYLE_DEFAULT, "DejaVu Sans");
	editor->send(SCI_STYLECLEARALL);
	tabs.addTab(editor, title);
	return editor;
}

static sptr_t line(const ScintillaEditBase &editor) { return editor.send(SCI_GETFIRSTVISIBLELINE); }

static sptr_t column(const ScintillaEditBase &editor)
{
	return editor.send(SCI_GETXOFFSET) / std::max<sptr_t>(1, editor.sends(SCI_TEXTWIDTH, STYLE_DEFAULT, "P"));
}

static bool equalHalves(const QSplitter &split)
{
	const auto sizes = split.sizes();
	return sizes.size() == 2 && std::abs(sizes.first() - sizes.last()) <= 1;
}

static void rotate(EditorSplitter &split, bool right)
{
	auto *handle = split.handle(1);
	const auto pos = handle->rect().center();
	QContextMenuEvent request(QContextMenuEvent::Mouse, pos, handle->mapToGlobal(pos));
	QApplication::sendEvent(handle, &request);
	auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
	require(menu && menu->actions().size() == 2, "splitter context menu");
	require(menu->actions()[0]->text() == "Вращение вправо" && menu->actions()[1]->text() == "Вращение влево", "localized rotate commands and order");
	QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(menu->actions()[right ? 0 : 1]).center());
	QApplication::processEvents();
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	require(argc == 2, "path to isolated preferences");
	QSettings settings(QString::fromLocal8Bit(argv[1]), QSettings::IniFormat);
	{
		QMainWindow window;
		auto *main = new DocumentTabs, *sub = new DocumentTabs;
		auto *split = new EditorSplitter(settings, *main, *sub, &window);
		TabPreferences preferences(settings, *main, sub);
		QWidget settingsWindow;
		auto *tabOptions = preferences.page(&settingsWindow);
		for (auto *box : tabOptions->findChildren<QCheckBox *>())
			if (box->text() == "Запретить перетаскивание")
				box->click();
		require(!main->isMovable() && !sub->isMovable() && settings.value("TabBar/dragAndDrop").isValid(), "one tab preference applies to both views");
		window.setCentralWidget(split);
		auto *left = addEditor(*main, "main"), *right = addEditor(*sub, "sub");
		window.resize(1000, 680);
		window.show();
		QApplication::processEvents();
		require(main->isVisible() && !sub->isVisible() && !split->handle(1)->isVisible(), "single view at startup");
		split->showViews(true, true);
		QApplication::processEvents();
		require(split->orientation() == Qt::Horizontal && split->widget(0) == main && equalHalves(*split), "two equal panes side by side");
		for (auto *editor : {left, right})
			QObject::connect(editor, &ScintillaEditBase::updateUi, split, [split, editor] { split->editorUpdated(*editor); });

		left->send(SCI_SETFIRSTVISIBLELINE, 40);
		right->send(SCI_SETFIRSTVISIBLELINE, 100);
		left->send(SCI_SETXOFFSET, 120);
		right->send(SCI_SETXOFFSET, 270);
		const auto columnOffset = column(*right) - column(*left);
		split->setScrollSync(Qt::Vertical, true);
		split->setScrollSync(Qt::Horizontal, true);
		left->send(SCI_LINESCROLL, 10, 18);
		require(QTest::qWaitFor([&] {
			return line(*left) == 58 && line(*right) == 118 && right->send(SCI_GETXOFFSET) > 270 &&
				column(*right) - column(*left) == columnOffset;
		}), "main scroll preserves starting row and column differences for proportional fonts");
		right->send(SCI_LINESCROLL, -4, 20);
		require(QTest::qWaitFor([&] { return line(*left) == 78 && column(*right) - column(*left) == columnOffset; }),
			"secondary scrolls the main view");
		left->send(SCI_SETFIRSTVISIBLELINE, 749);
		const auto sourceAtEnd = line(*left);
		require(QTest::qWaitFor([&] { return line(*right) > 680; }), "receiving viewer reaches EOF");
		QTest::qWait(40);
		require(line(*left) == sourceAtEnd && line(*right) < sourceAtEnd + 60, "clamped update leaves source scroll position intact");

		split->showViews(false, true);
		QApplication::processEvents();
		require(!main->isVisible() && sub->isVisible() && !split->handle(1)->isVisible(), "only secondary view remains");
		require(!split->scrollSync(Qt::Horizontal) && !split->scrollSync(Qt::Vertical), "unsplitting disables both axes");
		split->showViews(true, true);
		left->send(SCI_SETFIRSTVISIBLELINE, 25);
		right->send(SCI_SETFIRSTVISIBLELINE, 41);
		split->setScrollSync(Qt::Vertical, true);
		right->send(SCI_LINESCROLL, 0, 8);
		require(QTest::qWaitFor([&] { return line(*left) == 33 && line(*right) == 49; }), "re-enabling takes a new relative baseline");

		rotate(*split, false);
		require(split->orientation() == Qt::Vertical && split->widget(0) == sub && equalHalves(*split), "left rotation puts secondary above primary");
		rotate(*split, true);
		require(split->orientation() == Qt::Horizontal && split->widget(0) == main, "right rotation restores layout");
		auto *handle = split->handle(1);
		QTest::mouseClick(handle, Qt::LeftButton, {}, QPoint(handle->width() / 2, 2));
		require(split->sizes()[0] <= 2 && main->isVisible(), "first handle arrow minimizes the first pane");
		QTest::mouseDClick(handle, Qt::LeftButton, {}, handle->rect().center());
		require(equalHalves(*split), "double click restores equal sizes");
		// A style overlay can forward individual mouse releases without
		// delivering Qt's double-click and context-menu events to the handle.
		QTest::mouseClick(handle, Qt::LeftButton, {}, QPoint(handle->width() / 2, 2));
		QTest::mouseClick(handle, Qt::LeftButton, {}, handle->rect().center());
		QTest::mouseClick(handle, Qt::LeftButton, {}, handle->rect().center());
		require(equalHalves(*split), "two forwarded clicks reset the divider");
		QTest::mouseClick(handle, Qt::RightButton, {}, handle->rect().center());
		require(QTest::qWaitFor([] { return QApplication::activePopupWidget(); }), "a forwarded right release opens the menu");
		auto *popup = QApplication::activePopupWidget();
		QContextMenuEvent duplicate(QContextMenuEvent::Mouse, handle->rect().center(), handle->mapToGlobal(handle->rect().center()));
		QApplication::sendEvent(handle, &duplicate);
		require(QApplication::activePopupWidget() == popup, "one rotation menu for duplicate native events");
		popup->close();
		rotate(*split, true);
		require(split->orientation() == Qt::Vertical && split->widget(0) == main, "right rotation from side-by-side puts primary on top");
		settings.sync();
	}
	// Upstream persists the separator direction. A new window always starts at 50 percent and primary first.
	QSettings reopened(QString::fromLocal8Bit(argv[1]), QSettings::IniFormat);
	auto *main = new DocumentTabs, *sub = new DocumentTabs;
	EditorSplitter restored(reopened, *main, *sub);
	restored.resize(800, 600);
	restored.showViews(true, true);
	restored.show();
	QApplication::processEvents();
	require(restored.orientation() == Qt::Vertical && restored.widget(0) == main && equalHalves(restored), "new window restores orientation and starts evenly split");
	std::puts("PASS dual-view splitter, localized rotation, divider sizes, saved orientation, bidirectional relative scrolling and EOF");
}
