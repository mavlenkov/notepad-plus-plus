#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <QWindow>
#include <algorithm>
#include <cstdio>

namespace {
void check(bool passed, const char *message)
{
	if (!passed)
		qFatal("Windows dialog: %s", message);
}

QAction &action(QObject &scope, int id)
{
	for (auto *a : scope.findChildren<QAction *>())
		if (a->data().toInt() == id)
			return *a;
	qFatal("Windows dialog: missing command %d", id);
}

void run(QMainWindow &window, int id)
{
	auto &a = action(window, id);
	check(a.isEnabled(), "the command is available in the current view");
	a.trigger();
	QApplication::processEvents();
}

QList<QWidget *> tabs(QTabWidget &area)
{
	QList<QWidget *> pages;
	for (int i = 0; i < area.count(); ++i)
		pages.append(area.widget(i));
	return pages;
}

void activate(QTabWidget &area, QWidget *page)
{
	// The offscreen platform can leave an already closed file chooser as the active window.
	area.window()->activateWindow();
	QApplication::processEvents();
	area.setCurrentWidget(page);
	page->setFocus();
	QApplication::processEvents();
	check(page->hasFocus(), "focus reached the requested editor pane");
}

QByteArray read(const QString &path)
{
	QFile f(path);
	check(f.open(QIODevice::ReadOnly), "read the saved fixture");
	return f.readAll();
}

struct File
{
	QString path;
	QWidget *page;
	QDateTime modified;
};

File openFixture(QMainWindow &window, const QString &relative, const QByteArray &bytes, int minute)
{
	const auto path = QDir::current().absoluteFilePath(qEnvironmentVariable("NPP_UI_LANGUAGE") + '/' + relative);
	check(QDir().mkpath(QFileInfo(path).absolutePath()), "create temporary fixture directory");
	QFile file(path);
	const auto stamp = QDateTime::fromSecsSinceEpoch(1'600'000'000 + minute * 60);
	check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush() &&
		file.setFileTime(stamp, QFileDevice::FileModificationTime), "write fixture with a controlled modification time");
	file.close();
	QTimer::singleShot(0, [&] {
		auto *chooser = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(chooser, "Open presents the file chooser");
		chooser->findChild<QLineEdit *>("fileNameEdit")->setText(path);
		QMetaObject::invokeMethod(chooser, "accept", Qt::DirectConnection);
	});
	run(window, IDM_FILE_OPEN);
	check(window.windowFilePath() == path, "opening the fixture activates its editor");
	auto *main = window.findChild<QTabWidget *>("mainDocumentTabs");
	return {path, main->currentWidget(), stamp};
}

QList<QWidget *> rows(QTreeWidget &list)
{
	QList<QWidget *> pages;
	for (int i = 0; i < list.topLevelItemCount(); ++i)
		pages.append(list.topLevelItem(i)->data(0, Qt::UserRole).value<QWidget *>());
	return pages;
}

QTreeWidgetItem &row(QTreeWidget &list, QWidget *page)
{
	const int index = rows(list).indexOf(page);
	check(index >= 0, "requested file occurs in the active view's table");
	return *list.topLevelItem(index);
}

void click(QWidget &widget, QPoint point, Qt::KeyboardModifiers mods = {}, bool twice = false)
{
	auto *window = widget.window()->windowHandle();
	const auto at = window->mapFromGlobal(widget.mapToGlobal(point));
	if (twice)
		QTest::mouseDClick(window, Qt::LeftButton, mods, at);
	else
		QTest::mouseClick(window, Qt::LeftButton, mods, at);
}

void select(QTreeWidget &list, QWidget *page, Qt::KeyboardModifiers mods = {}, bool twice = false)
{
	auto &item = row(list, page);
	list.scrollToItem(&item);
	const auto rect = list.visualItemRect(&item);
	const QPoint at(rect.left() + 15, rect.center().y());
	check(list.itemAt(at) == &item, "requested row is visible");
	click(*list.viewport(), at, mods, twice);
}

void header(QTreeWidget &list, int column)
{
	auto *h = list.header();
	click(*h->viewport(), {h->sectionViewportPosition(column) + 15, h->height() / 2});
}

QPushButton &button(QDialog &dlg, const char *name)
{
	auto *b = dlg.findChild<QPushButton *>(name);
	check(b && b->isVisible(), "localized dialog button is present");
	return *b;
}

template<class F>
void openDialog(QMainWindow &window, F test)
{
	bool visited = false;
	QTimer::singleShot(0, [&] {
		auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		check(dlg && dlg->objectName() == "windowsDialog" && dlg->isModal(), "Window command opens a distinct modal dialog");
		auto *list = dlg->findChild<QTreeWidget *>("windowsList");
		check(list && list->isVisible(), "document table is visible");
		test(*dlg, *list);
		check(!dlg->isVisible(), "the dialog closed through a user command");
		visited = true;
	});
	run(window, IDM_WINDOW_WINDOWS);
	check(visited, "the modal command completed");
}

template<class F, class Prompt>
void withQuestion(F invoke, Prompt answer)
{
	bool seen = false;
	QTimer timer;
	timer.setSingleShot(true);
	QObject::connect(&timer, &QTimer::timeout, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		check(box, "expected confirmation is visible");
		seen = true;
		answer(*box);
	});
	timer.start(0);
	invoke();
	check(seen, "command consulted the user");
}

void append(QWidget *page, const char *s)
{
	const QByteArray text(s);
	static_cast<ScintillaEditBase *>(page)->sends(SCI_APPENDTEXT, text.size(), text.constData());
}

void copyNames(QTreeWidget &list, bool ru)
{
	const auto at = list.visualItemRect(list.topLevelItem(0)).center();
	QContextMenuEvent e(QContextMenuEvent::Mouse, at, list.viewport()->mapToGlobal(at));
	QApplication::sendEvent(list.viewport(), &e);
	auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
	check(menu && menu->objectName() == "windowsContextMenu", "context menu opens for the table selection");
	const auto choices = menu->actions();
	check(choices.size() == 2 && choices[0]->data().toInt() == IDM_WINDOW_COPY_NAME &&
		choices[1]->data().toInt() == IDM_WINDOW_COPY_PATH && choices[0]->text() == (ru ? "Имя файла в буфер" : "Copy Name(s)") &&
		choices[1]->text() == (ru ? "Путь и Имя в буфер" : "Copy Pathname(s)"), "the two context commands match upstream");
	menu->setActiveAction(choices[0]);
	QTest::keyClick(menu, Qt::Key_Return);
}

struct Scenario
{
	QMainWindow &window;
	QTabWidget &main, &sub;
	bool ru;
	File a, b, c, d, other;
	QWidget *clone;

	void sortCommands()
	{
		const auto original = tabs(main);
		openDialog(window, [&](QDialog &, QTreeWidget &list) {
			check(rows(list) == QList<QWidget *>{other.page, clone} && row(list, clone).isSelected(), "only the active split view appears");
			select(list, other.page, {}, true);
		});
		check(sub.currentWidget() == other.page && window.windowFilePath() == other.path, "double click activates a document in the same view");
		run(window, IDM_WINDOW_SORT_FN_ASC);
		check(tabs(sub) == QList<QWidget *>{clone, other.page} && tabs(main) == original && sub.currentWidget() == other.page,
			"sorting the second pane keeps the first intact and preserves the active file");
		activate(main, a.page);
		auto *controls = main.tabBar()->tabButton(main.indexOf(a.page), QTabBar::RightSide);
		controls->findChild<QAbstractButton *>("tabPinButton")->click();
		const auto pinnedOrder = tabs(main);
		for (auto answer : {QMessageBox::No, QMessageBox::Yes})
		{
			check(a.page->property("nppTabPinned").toBool() && clone->property("nppTabPinned").toBool(), "the original and the clone share the pin");
			withQuestion([&] { run(window, IDM_WINDOW_SORT_FN_ASC); }, [&](QMessageBox &box) {
				check(box.windowTitle() == (ru ? "Сортировка вкладок" : "Sort tabs question") &&
					box.text() == (ru ? "Чтобы отсортировать вкладки, нужно снять закрепление. Открепить все закреплённые вкладки в этой области?" :
						"Cannot sort pinned files. Unpin all pinned files firstly?"), "localized unpin question");
				auto *choice = box.button(answer);
				check(choice, "the unpin prompt offers Yes and No");
				choice->click();
			});
			if (answer == QMessageBox::No)
				check(tabs(main) == pinnedOrder && a.page->property("nppTabPinned").toBool(), "No preserves pin and tab order");
		}
		check(!a.page->property("nppTabPinned").toBool() && !clone->property("nppTabPinned").toBool(), "Yes removes the shared pin before sorting");
		activate(main, c.page);
		const auto peerOrder = tabs(sub);
		const QList<QList<QWidget *>> ascending{
			{c.page, b.page, d.page, a.page},  // part02 before part2, part10 ties broken by full path
			{b.page, d.page, c.page, a.page},  // a/part2, a/part10, m/part02, z/part10
			{b.page, c.page, d.page, a.page},  // json, normal, rust, rust
			{a.page, d.page, c.page, b.page},  // 3, 4, 6 decoded UTF-8 bytes, 7
			{c.page, d.page, a.page, b.page}   // timestamps 1, 3, 3, 4, tied by full path
		};
		for (int col = 0; col < ascending.size(); ++col)
		{
			auto expected = ascending[col];
			for (int reverse = 0; reverse < 2; ++reverse)
			{
				const int id = IDM_WINDOW_SORT_FN_ASC + 2 * col + reverse;
				run(window, id);
				if (tabs(main) != expected)
					qFatal("Windows dialog: sort command %d produced the wrong tab order", id);
				check(main.currentWidget() == c.page && tabs(sub) == peerOrder, "menu sorting preserves active identity and the other view");
				std::reverse(expected.begin(), expected.end());
			}
		}
	}

	void dialogActions()
	{
		activate(main, a.page);
		run(window, IDM_EDIT_TOGGLEREADONLY);
		activate(main, b.page);
		append(b.page, "!");
		run(window, IDM_EDIT_TOGGLEREADONLY);
		openDialog(window, [&](QDialog &dlg, QTreeWidget &list) {
			check(row(list, b.page).text(0) == "part2.json*", "unsaved marker takes precedence over the read-only suffix");
			withQuestion([&] { button(dlg, "windowsSave").click(); }, [&](QMessageBox &box) {
				check(box.windowTitle() == (ru ? "Сохранение не удалось — файл только для чтения." : "Save failed - File is Read-Only") &&
					box.text().contains("part2.json"), "read-only save shows the localized error naming its target");
				box.accept();
			});
			check(read(b.path) == "1234567" && row(list, b.page).text(0) == "part2.json*" &&
				static_cast<ScintillaEditBase *>(b.page)->send(SCI_GETMODIFY), "a failed save preserves the disk and pending changes");
			button(dlg, "windowsOk").click();
		});
		run(window, IDM_EDIT_TOGGLEREADONLY);
		QFile externallyTouched(c.path);
		check(externallyTouched.open(QIODevice::ReadOnly) &&
			externallyTouched.setFileTime(c.modified.addDays(10), QFileDevice::FileModificationTime),
			"change just the on-disk timestamp after opening the file");
		externallyTouched.close();
		check(QFileInfo(c.path).lastModified() != c.modified, "the external timestamp actually differs");
		const auto initial = tabs(main);
		const QStringList headers = ru ? QStringList{"Имя", "Путь", "Тип", "Размер", "Время изменения"} :
			QStringList{"Name", "Path", "Type", "Size", "Modified time"};
		const QStringList captions = ru ? QStringList{"Открыть", "Сохранить", "Закрыть Окно(а)", "Упорядочить", "О&К"} :
			QStringList{"&Activate", "&Save", "&Close window(s)", "Sort &tabs", "&OK"};
		const auto count = [&](int n) { return (ru ? QString("Список Файлов - всего : ") : QString("Windows - total documents: ")) + QString::number(n); };
		openDialog(window, [&](QDialog &dlg, QTreeWidget &list) {
			check(dlg.windowTitle() == count(4) && rows(list) == initial && list.columnCount() == 5 && row(list, b.page).isSelected(),
				"localized caption, five columns, physical order, active document");
			for (int i = 0; i < headers.size(); ++i)
				check(list.headerItem()->text(i) == "⇵ " + headers[i], "unsorted columns have upstream captions");
			auto &open = button(dlg, "windowsActivate"), &save = button(dlg, "windowsSave"), &close = button(dlg, "windowsClose");
			auto &sort = button(dlg, "windowsSort"), &ok = button(dlg, "windowsOk");
			check(QStringList{open.text(), save.text(), close.text(), sort.text(), ok.text()} == captions && open.isDefault(),
				"five localized buttons and default Activate");
			auto &unicode = row(list, c.page);
			check(unicode.text(0) == "part02.txt" && unicode.text(1) == QFileInfo(c.path).absolutePath() + '/' &&
				unicode.text(2) == "normal" && unicode.text(3) == "6" && unicode.text(4) == c.modified.toLocalTime().toString("yyyy-MM-dd HH:mm:ss"),
				"filename, containing directory, language, decoded length and modification time");
			// Finish the timestamp check before activating this tab later in the scenario.
			check(externallyTouched.open(QIODevice::ReadOnly) &&
				externallyTouched.setFileTime(c.modified, QFileDevice::FileModificationTime), "restore the unchanged file's timestamp");
			externallyTouched.close();
			check(row(list, b.page).text(0) == "part2.json*" && row(list, b.page).text(3) == "8" &&
				row(list, a.page).text(0) == (ru ? "part10.rs [Только чтение]" : "part10.rs [Read Only]"),
				"the name marks dirty and read-only documents, and length includes unsaved edits");
			select(list, b.page, Qt::ControlModifier);
			check(list.selectedItems().isEmpty() && !open.isEnabled() && !save.isEnabled() && !close.isEnabled() && sort.isEnabled(),
				"selection determines Activate, Save and Close availability");
			QTest::keyClick(&list, Qt::Key_A, Qt::ControlModifier);
			check(list.selectedItems().size() == 4 && !open.isEnabled() && save.isEnabled() && close.isEnabled(), "Ctrl+A selects the view's documents");
			QTest::keyClick(&list, Qt::Key_C, Qt::ControlModifier);
			QStringList paths, names;
			for (auto *page : initial)
			{
				const auto path = main.tabToolTip(main.indexOf(page));
				paths << path;
				names << QFileInfo(path).fileName();
			}
			check(QApplication::clipboard()->text() == paths.join("\r\n") + "\r\n", "Ctrl+C copies complete paths in table order");
			copyNames(list, ru);
			check(QApplication::clipboard()->text() == names.join("\r\n") + "\r\n", "copy names excludes status labels and retains duplicate file names");
			select(list, initial.last());
			QTest::keyClick(&list, Qt::Key_P);
			check(row(list, initial.first()).isSelected(), "first-character navigation wraps from the last matching filename");
			QTest::keyClick(&list, Qt::Key_P);
			QTest::keyClick(&list, Qt::Key_Q);
			check(row(list, initial[1]).isSelected(), "repeated initials cycle and a missing initial preserves selection");
			select(list, b.page);
			save.click();
			check(dlg.isVisible() && row(list, b.page).text(0) == "part2.json" && read(b.path) == "1234567!", "Save writes the selected document without closing the dialog");
			header(list, 0);
			const QList<QWidget *> sorted{c.page, b.page, d.page, a.page};
			check(rows(list) == sorted && list.headerItem()->text(0) == "▽ " + headers[0] && tabs(main) == initial && row(list, b.page).isSelected(),
				"header sorts the table only and preserves the selection");
			header(list, 0);
			check(rows(list).front() == a.page && list.headerItem()->text(0) == "△ " + headers[0], "second header click reverses the preview");
			header(list, 0);
			select(list, a.page);
			select(list, b.page, Qt::ControlModifier);
			const int activeIndex = main.currentIndex();
			sort.click();
			check(tabs(main) == sorted && main.currentIndex() == activeIndex && dlg.isVisible(),
				"Sort tabs applies the preview and keeps the active index in the current pane");
			check(list.selectedItems().size() == 2 && row(list, sorted.at(initial.indexOf(a.page))).isSelected() &&
				row(list, sorted.at(initial.indexOf(b.page))).isSelected(), "multiple selection follows the original physical indices");
			auto *beforeOk = main.currentWidget();
			select(list, beforeOk == a.page ? b.page : a.page);
			ok.click();
			check(main.currentWidget() == beforeOk, "OK dismisses without activating the selected row");
		});

		activate(main, a.page);
		run(window, IDM_EDIT_TOGGLEREADONLY);
		append(a.page, "shared");
		append(b.page, "?");
		openDialog(window, [&](QDialog &dlg, QTreeWidget &list) {
			select(list, b.page);
			select(list, d.page, Qt::ControlModifier);
			auto &close = button(dlg, "windowsClose");
			withQuestion([&] { close.click(); }, [&](QMessageBox &box) {
				check(box.text().contains("part2.json"), "the close question names the modified file");
				for (auto *choice : box.buttons())
					if (box.buttonRole(choice) == QMessageBox::RejectRole)
					{
						choice->click();
						return;
					}
				qFatal("Windows dialog: missing Cancel button");
			});
			check(rows(list).contains(b.page) && !rows(list).contains(d.page) && dlg.windowTitle() == count(3) &&
				read(b.path) == "1234567!", "Cancel protects its dirty file and the next selected clean file still closes");
			select(list, a.page);
			close.click();
			check(!rows(list).contains(a.page) && tabs(sub).contains(clone) && dlg.windowTitle() == count(2) &&
				static_cast<ScintillaEditBase *>(clone)->send(SCI_GETMODIFY), "closing just one dirty clone keeps the peer and updates the count");
			select(list, c.page);
			button(dlg, "windowsActivate").click();
		});
		check(main.currentWidget() == c.page && window.windowFilePath() == c.path, "Activate switches to the selected document");
		openDialog(window, [&](QDialog &dlg, QTreeWidget &list) {
			select(list, b.page);
			QTest::keyClick(&dlg, Qt::Key_Escape);
		});
		check(main.currentWidget() == c.page, "Escape returns to the active file");
		for (auto *page : {b.page, clone})
		{
			auto *editor = static_cast<ScintillaEditBase *>(page);
			editor->send(SCI_UNDO);
			check(!editor->send(SCI_GETMODIFY), "the surviving editor can undo the pending change back to its save point");
		}
	}
};

void verify()
{
	QMainWindow *w = nullptr;
	for (auto *top : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(top))
			w = main;
	check(w, "application window exists");
	auto *main = w->findChild<QTabWidget *>("mainDocumentTabs"), *sub = w->findChild<QTabWidget *>("subDocumentTabs");
	check(main && sub && main->count() == 2, "two runner fixtures");
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	check(action(*w, IDM_WINDOW_WINDOWS).text() == (ru ? "Список Ф&айлов..." : "&Windows..."), "Windows command uses its own native menu label");
	run(*w, IDM_FILE_CLOSEALL);
	auto *blank = main->currentWidget();
	openDialog(*w, [&](QDialog &dlg, QTreeWidget &list) {
		check(list.topLevelItemCount() == 1, "one blank document remains");
		button(dlg, "windowsClose").click();
		check(!dlg.isVisible(), "closing the last blank draft dismisses the dialog");
	});
	check(main->count() == 1 && main->currentWidget() == blank, "the editor retains its blank page");
	const auto a = openFixture(*w, "z/part10.rs", "abc", 3);
	const auto b = openFixture(*w, "a/part2.json", "1234567", 4);
	const auto c = openFixture(*w, "m/part02.txt", QByteArray::fromHex("fffe2f043cd80ddf"), 1);
	const auto d = openFixture(*w, "a/part10.rs", "word", 3);
	auto other = openFixture(*w, "p/solo.py", "pass\n", 2);
	run(*w, IDM_VIEW_GOTO_ANOTHER_VIEW);
	check(sub->count() == 1 && sub->tabToolTip(0) == other.path, "moving the independent file populates the second view");
	other.page = sub->currentWidget();
	activate(*main, a.page);
	run(*w, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	Scenario test{*w, *main, *sub, ru, a, b, c, d, other, sub->currentWidget()};
	test.sortCommands();
	test.dialogActions();
	std::printf("PASS %s Windows dialog, five columns, ten tab sorts, pinned No/Yes, split clones, selection, save and cancel during multiple close\n",
		ru ? "Russian" : "English");
	qApp->quit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
