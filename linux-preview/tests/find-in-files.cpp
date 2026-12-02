#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../../PowerEditor/src/WinControls/FileBrowser/fileBrowser_rc.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QMessageBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenuBar>
#include <QMenu>
#include <QProgressDialog>
#include <QPushButton>
#include <QSemaphore>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <atomic>
#include <fcntl.h>

namespace {
const QString project = QStringLiteral("Проект поиска #1"), nested = project + QStringLiteral("/модуль");
const QString dirtyFile = project + QStringLiteral("/открытый.rs"), utf16 = nested + QStringLiteral("/данные.txt");
const QString word = QStringLiteral("МЕТКА"), hiddenWord = QStringLiteral("ТОЛЬКО_СКРЫТЫЙ");
const QString filters = QStringLiteral("*.rs *.txt !старый* !\\tests !+\\кэш*");
const QString negatives = QStringLiteral("!старый* !*.txt !\\tests !+\\кэш*");
QByteArray slowDirectory, waitingFile;
std::atomic<int> readsUntilHold{0};
QSemaphore reading, releaseRead;

QString absolute(const QString &name) { return QDir::current().absoluteFilePath(name); }
QString label(const char *en, const char *ru) { return QString::fromUtf8(qgetenv("NPP_UI_LANGUAGE") == "russian" ? ru : en); }

void check(bool condition, const QString &reason)
{
	if (!condition)
		qFatal("Find in Files [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(reason));
}

template <typename T>
T &control(QObject &owner, const char *name)
{
	auto *item = owner.findChild<T *>(name);
	check(item, "missing control " + QString::fromLatin1(name));
	return *item;
}

template <typename Condition>
void waitUntil(Condition done, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!done())
	{
		check(clock.elapsed() < 5000, reason);
		QEventLoop turn;
		QTimer::singleShot(10, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

void key(QWidget &w, Qt::Key k, Qt::KeyboardModifiers mods = {})
{
	QKeyEvent down(QEvent::KeyPress, k, mods), up(QEvent::KeyRelease, k, mods);
	QApplication::sendEvent(&w, &down);
	QApplication::sendEvent(&w, &up);
}

QAction &command(QMainWindow &w, int id)
{
	for (auto *item : w.menuBar()->findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Find in Files: missing menu item %d", id);
}

QDialog &dialog(QMainWindow &w)
{
	auto &find = control<QDialog>(w, "findDialog");
	waitUntil([&] { return find.isVisible(); }, "find dialog is visible");
	auto *tabs = find.findChild<QTabBar *>();
	check(tabs && tabs->currentIndex() == 2 && tabs->isTabEnabled(2) &&
		tabs->tabText(2).remove('&') == label("Find in Files", "Найти в файлах"), "the localized Find in Files tab is active");
	return find;
}

QDialog &shortcut(QMainWindow &w, QWidget &page)
{
	w.activateWindow();
	page.setFocus();
	QApplication::processEvents();
	key(page, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
	return dialog(w);
}

void dismiss(QDialog &find)
{
	if (find.isVisible())
	{
		key(find, Qt::Key_Escape);
		waitUntil([&] { return !find.isVisible(); }, "Escape closes the search dialog");
	}
}

QDialog &fromWorkspace(QMainWindow &w, const QString &directory)
{
	auto &tree = control<QTreeWidget>(w, "workspaceTree");
	for (QTreeWidgetItemIterator it(&tree); *it; ++it)
		if ((*it)->data(0, Qt::UserRole).toString() == absolute(directory))
		{
			tree.setCurrentItem(*it);
			tree.scrollToItem(*it);
			tree.setFocus();
			key(tree, Qt::Key_Menu);
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			check(menu && menu->objectName() == "workspaceContext", "folder context menu");
			for (auto *a : menu->actions())
				if (a->data().toInt() == IDM_FILEBROWSER_FINDINFILES)
				{
					check(a->isEnabled() && a->text().remove('&') == label("Find in Files...", "Найти в Файлах..."), "localized folder action 3517");
					menu->setActiveAction(a);
					key(*menu, Qt::Key_Return);
					return dialog(w);
				}
		}
	qFatal("Find in Files: missing folder or action for %s", qPrintable(directory));
}

QByteArray contents(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

struct Search
{
	QDialog &find;
	QComboBox &what = control<QComboBox>(find, "findWhat");
	QComboBox &dir = control<QComboBox>(find, "findDirectory");
	QComboBox &patterns = control<QComboBox>(find, "findFilters");
	QCheckBox &recursive = control<QCheckBox>(find, "findSubfolders");
	QCheckBox &hidden = control<QCheckBox>(find, "findHiddenFolders");
	QPushButton &all = control<QPushButton>(find, "findFilesAll");
	QTreeView &results;
	QAbstractItemModel &model = *results.model();

	Search(QDialog &dialog, QMainWindow &w) : find(dialog),
		results(*control<QDockWidget>(w, "searchResults").findChild<QTreeView *>()) {}

	QModelIndex run(const QString &needle, const QString &mask, const QStringList &names)
	{
		what.setEditText(needle);
		patterns.setEditText(mask);
		const int before = model.rowCount();
		all.click();
		waitUntil([&] { return model.rowCount() > before; }, "search finished: " + needle);
		check(model.rowCount() == before + 1 && results.isVisible(), "one visible result group per search");
		const auto group = model.index(0, 0);
		check(group.data().toString().contains(needle), "most recent group names the actual query");
		QStringList actual, expected;
		for (const auto &file : names)
			expected << absolute(file);
		for (int i = 0; i < model.rowCount(group); ++i)
		{
			const auto file = model.index(i, 0, group);
			actual << file.data(Qt::ToolTipRole).toString();
			check(model.rowCount(file) >= 1, "each matching file has an occurrence");
		}
		actual.sort();
		expected.sort();
		check(actual == expected, "result files for " + mask + ": " + actual.join(" | ") + " expected: " + expected.join(" | "));
		return group;
	}
};

void mainSearch(QMainWindow &w, QTabWidget &main, QTabWidget &sub)
{
	auto &editor = *static_cast<ScintillaEditBase *>(main.widget(0));
	auto &clone = *static_cast<ScintillaEditBase *>(sub.widget(0));
	check(editor.send(SCI_GETDOCPOINTER) == clone.send(SCI_GETDOCPOINTER), "two panes share the named source");
	const auto original = contents(editor);
	const auto extra = QStringLiteral("в буфере МЕТКА\r\n").toUtf8();
	editor.sends(SCI_APPENDTEXT, extra.size(), extra.constData());
	editor.send(SCI_SETSEL, 8, 2);
	clone.send(SCI_SETSEL, 2, 6);
	auto &action = command(w, IDM_SEARCH_FINDINFILES);
	check(action.isEnabled() && action.shortcuts().contains(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F)), "standard Ctrl+Shift+F binding");
	Search s(shortcut(w, editor), w);
	check(s.dir.currentText().isEmpty() && s.patterns.currentText().isEmpty() && s.recursive.isChecked() && !s.hidden.isChecked(),
		"a fresh profile has empty directory and filter and searches subfolders except hidden folders");
	check(s.all.text().remove('&') == label("Find All", "Найти все") &&
		s.recursive.text().remove('&') == label("In all sub-folders", "Во всех подпапках") &&
		s.hidden.text().remove('&') == label("In hidden folders", "В скрытых папках"), "localized directory options and action");
	s.what.setEditText(word);
	s.all.click();
	waitUntil([&] { return s.find.focusWidget() == &s.dir || s.find.focusWidget() == s.dir.lineEdit(); },
		"empty directory keeps the dialog focused on its path");
	check(s.model.rowCount() == 0, "an empty directory does not create a result group");
	control<QPushButton>(s.find, "useDocumentDirectory").click();
	check(s.dir.currentText() == absolute(project), "current document button supplies the named file's parent");
	dismiss(s.find);

	command(w, IDM_FILE_CONTAININGFOLDERASWORKSPACE).trigger();
	fromWorkspace(w, project);
	check(s.dir.currentText() == absolute(project), "workspace root supplies its directory");
	const auto group = s.run(word, filters, {dirtyFile, utf16, nested + "/tests/вложенный.rs", project + "/.видимый.rs"});
	check(main.count() == 2 && sub.count() == 1 && contents(editor) == original + extra && contents(clone) == contents(editor) &&
		editor.send(SCI_GETMODIFY) && editor.send(SCI_CANUNDO) && editor.send(SCI_GETANCHOR) == 8 && editor.send(SCI_GETCURRENTPOS) == 2 &&
		clone.send(SCI_GETANCHOR) == 2 && clone.send(SCI_GETCURRENTPOS) == 6, "search preserves the dirty clone, both selections, undo and tab count");
	for (int i = 0; i < s.model.rowCount(group); ++i)
	{
		const auto file = s.model.index(i, 0, group);
		if (file.data(Qt::ToolTipRole).toString() == absolute(utf16))
		{
			const auto hit = s.model.index(0, 0, file);
			check(hit.data().toString().contains(label("Line 2", "Строка 2")) && hit.data().toString().contains(QStringLiteral("🌨 МЕТКА")),
				"results show the decoded UTF-16 line with its original line number");
			w.activateWindow();
			s.results.setCurrentIndex(hit);
			s.results.setFocus();
			waitUntil([&] { return s.results.hasFocus(); }, "the results tree has keyboard focus");
			key(s.results, Qt::Key_Return);
		}
	}
	auto &active = *static_cast<ScintillaEditBase *>(main.currentWidget());
	const auto start = QStringLiteral("зима\r\n🌨 ").toUtf8().size();
	check(w.windowFilePath() == absolute(utf16) && main.count() == 3 && sub.count() == 1 &&
		active.send(SCI_GETSELECTIONSTART) == start && active.send(SCI_GETSELECTIONEND) == start + word.toUtf8().size(),
		QString("Enter on UTF-16 result: file %1, main %2, sub %3, selection %4..%5 (expected %6..%7)")
			.arg(w.windowFilePath()).arg(main.count()).arg(sub.count()).arg(active.send(SCI_GETSELECTIONSTART))
			.arg(active.send(SCI_GETSELECTIONEND)).arg(start).arg(start + word.toUtf8().size()));

	shortcut(w, active);
	check(s.dir.currentText() == absolute(project), "Ctrl+Shift+F retains the previous directory despite the active file changing folders");
	s.recursive.setChecked(false);
	s.run(word, negatives, {dirtyFile, project + "/.видимый.rs"});
	shortcut(w, active);
	check(s.patterns.currentText() == negatives, "implicit include-all leaves exclusions untouched");
	s.run(QStringLiteral("БЕЗ_ТОЧКИ"), {}, {project + "/README"});
	shortcut(w, active);
	check(s.patterns.currentText() == "*.*", "a blank filter is normalized to *.*");
	dismiss(s.find);
	fromWorkspace(w, nested);
	check(s.dir.currentText() == absolute(nested), "workspace subfolder overrides the previous directory");
	s.recursive.setChecked(true);
	s.hidden.setChecked(true);
	s.run(hiddenWord, "*.rs", {nested + "/.тайник/скрытый.rs"});
	editor.send(SCI_UNDO);
	check(contents(editor) == original && contents(clone) == original && !editor.send(SCI_GETMODIFY), "Undo still removes the original edit and nothing else");
}

void history(QMainWindow &w, ScintillaEditBase &editor)
{
	Search s(shortcut(w, editor), w);
	check(s.dir.currentText() == absolute(nested) && s.dir.itemText(0) == absolute(nested) && s.dir.itemText(1) == absolute(project) &&
		s.patterns.currentText() == "*.rs" && s.patterns.itemText(0) == "*.rs" && s.patterns.findText(filters) >= 0 &&
		s.dir.findText(filters) < 0 && s.patterns.findText(absolute(project)) < 0 && s.what.findText(hiddenWord) >= 0 &&
		s.recursive.isChecked() && s.hidden.isChecked(), "separate directory, filter and query histories and flags survive restart");

	QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	prefs.setValue("Search/FiF_ignoreunsavedChangesInOpenedFiles", true);
	prefs.setValue("Search/fillDirFieldFromActiveDoc", true);
	prefs.setValue("Search/fifFilterFollowsDoc", true);
	prefs.sync();
	dismiss(s.find);
	shortcut(w, editor);
	check(s.dir.currentText() == absolute(project) && s.patterns.currentText() == "*.rs",
		"optional directory and filter defaults follow the active Rust document");
	const auto original = contents(editor);
	const auto inMemory = QStringLiteral("ТОЛЬКО_В_ПАМЯТИ").toUtf8();
	editor.send(SCI_SELECTALL);
	editor.sends(SCI_REPLACESEL, 0, inMemory.constData());
	s.run(QString::fromUtf8(inMemory), "открытый.rs", {});
	s.run(QStringLiteral("версия на диске"), "открытый.rs", {dirtyFile});
	check(editor.send(SCI_GETMODIFY) && contents(editor) == inMemory, "disk-only search reads the original file and preserves its different buffer");
	editor.send(SCI_UNDO);
	check(contents(editor) == original && !editor.send(SCI_GETMODIFY), "disk-only search leaves undo intact");
	dismiss(s.find);
}

void cancel(QMainWindow &w, ScintillaEditBase &editor)
{
	Search s(shortcut(w, editor), w);
	const auto directory = QStringLiteral("Задержка");
	s.dir.setEditText(absolute(directory));
	s.run("baseline", "*.absent", {});
	shortcut(w, editor);
	s.what.setEditText(QStringLiteral("ОБЩИЙ_ТЕКСТ"));
	s.patterns.setEditText("*.txt");
	slowDirectory = QFile::encodeName(absolute(directory) + '/');
	readsUntilHold = 2;
	bool clicked = false;
	QTimer cancelWhenReading;
	QObject::connect(&cancelWhenReading, &QTimer::timeout, [&] {
		auto *progress = w.findChild<QProgressDialog *>("findFilesProgress");
		if (clicked || !progress || !progress->isVisible() || !reading.tryAcquire())
			return;
		auto *button = progress->findChild<QPushButton *>();
		check(button && button->isEnabled(), "visible cancellation action during a disk read");
		clicked = true;
		button->click();
	});
	cancelWhenReading.start(10);
	s.all.click();
	check(clicked && s.model.rowCount() == 2, "cancellation returns while the file read is still pending");
	const auto partial = s.model.index(0, 0);
	check(s.model.rowCount(partial) == 1 &&
		s.model.index(0, 0, partial).data(Qt::ToolTipRole).toString() != QFile::decodeName(waitingFile) &&
		s.model.index(1, 0).data().toString().contains("baseline") && !editor.send(SCI_GETMODIFY),
		"cancel preserves completed matches and preceding searches, with no match from the pending file");
	releaseRead.release();
	dismiss(s.find);
}

void schedule()
{
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (!stage.startsWith("find-files-"))
		return;
	QTimer::singleShot(0, [stage] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [stage, ready] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					auto &main = control<QTabWidget>(*window, "mainDocumentTabs");
					auto &sub = control<QTabWidget>(*window, "subDocumentTabs");
				if (stage == "find-files-replace")
			{
				auto &page = *static_cast<ScintillaEditBase *>(main.currentWidget());
				Search s(shortcut(*window, page), *window);
				s.what.setEditText(QStringLiteral("replaceME"));
				s.patterns.setEditText(QStringLiteral("*.txt"));
				s.dir.setEditText(QStringLiteral("."));
				control<QComboBox>(s.find, "replaceWith").setEditText(QStringLiteral("done"));
				QTimer confirm;
				confirm.setInterval(100);
				int attempts = 0;
				QObject::connect(&confirm, &QTimer::timeout, [&] {
					if (++attempts > 50)
						confirm.stop();
					for (auto *widget : QApplication::topLevelWidgets())
						if (auto *box = qobject_cast<QMessageBox *>(widget))
							if (box->objectName() == QLatin1String("replaceInFilesConfirm"))
							{
								box->button(QMessageBox::Ok)->click();
								confirm.stop();
							}
				});
				confirm.start();
				control<QPushButton>(s.find, "replaceInFiles").click();
				const QByteArray expected = QByteArray::fromHex("eeeffa4061") + " done";
				waitUntil([&] {
					QFile file(QStringLiteral("spelled.txt"));
					return file.open(QIODevice::ReadOnly) && file.readAll() == expected;
				}, "batch replacement preserves the ambiguous byte spellings");
				check(window->close(), "normal exit after batch replacement");
				return;
			}
				const bool first = stage == "find-files-search";
					if (main.count() != (first ? 2 : 1) || sub.count() != (first ? 1 : 0) ||
						(stage != "find-files-cancel" && window->windowFilePath() != absolute(dirtyFile)))
						return;
					ready->stop();
					if (first)
						mainSearch(*window, main, sub);
					else if (stage == "find-files-history")
						history(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()));
					else
						cancel(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()));
					check(window->close(), "normal exit after directory searches");
					return;
				}
		});
		ready->start(30);
	});
}
}

// Hold the second file independently of the order in which the filesystem lists it.
extern "C" int open_read_nonblocking(const char *path)
{
	const int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd >= 0 && readsUntilHold.load() > 0 && QByteArrayView(path).startsWith(slowDirectory) && readsUntilHold.fetch_sub(1) == 1)
	{
		check(QThread::currentThread() != qApp->thread(), "directory file read runs off the GUI thread");
		waitingFile = path;
		reading.release();
		check(releaseRead.tryAcquire(1, 7000), "editor responds to cancellation during pending file I/O");
	}
	return fd;
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
