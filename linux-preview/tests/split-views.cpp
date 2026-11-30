#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>

namespace {
const QString keeper = QStringLiteral("keeper.txt");
const QString shared = QStringLiteral("общий.txt");
const QString renamed = QStringLiteral("новое имя.txt");
const QString manual = QStringLiteral("две области.xml");
const QByteArray draftBytes("draft 0123456789 — между панелями");
const QByteArray namedEdit(" + unsaved session edit");

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Split stage %s: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), message);
}

void xdo(const QStringList &args)
{
	check(!qgetenv("DISPLAY").isEmpty() && qgetenv("DISPLAY") == qgetenv("NPP_SPLIT_TEST_DISPLAY"),
		"keyboard input requires the private test display");
	QProcess child;
	auto env = QProcessEnvironment::systemEnvironment();
	env.remove("LD_PRELOAD");
	child.setProcessEnvironment(env);
	child.start("xdotool", args);
	check(child.waitForFinished(5000) && child.exitCode() == 0, "xdotool input on the private display");
	QCoreApplication::processEvents();
}

void key(QMainWindow &window, const QString &sequence)
{
	// Bare Xvfb has no window manager to return native focus after a modal file dialog.
	xdo({"windowfocus", "--sync", QString::number(window.winId()), "key",
		sequence == "F8" ? qEnvironmentVariable("NPP_SPLIT_F8") : sequence});
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Missing menu command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	if (!item.isEnabled())
		qFatal("Split stage %s: command %d is disabled", qgetenv("NPP_SESSION_TEST_STAGE").constData(), id);
	item.trigger();
	QCoreApplication::processEvents();
}

void enterFilename(QFileDialog &dialog, const QString &name)
{
	const auto path = QDir::current().absoluteFilePath(name);
	// selectFile() can retain the suggested draft name while the filesystem model is loading.
	auto *field = dialog.findChild<QLineEdit *>("fileNameEdit");
	check(field && field->isVisible(), "the file chooser shows an editable filename");
	field->setText(path);
	check(dialog.selectedFiles() == QStringList{path}, "the file chooser resolves the name entered in the visible field");
	QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection);
}

void choose(QMainWindow &window, int id, const QString &name)
{
	bool answered = false;
	QTimer timer;
	timer.setSingleShot(true);
	QObject::connect(&timer, &QTimer::timeout, [&] {
		auto *dlg = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(dlg, "expected a file chooser");
		answered = true;
		enterFilename(*dlg, name);
	});
	timer.start(0);
	command(window, id);
	check(answered, "the file chooser was used");
}

template <typename Function>
void answer(QMessageBox::ButtonRole role, Function run)
{
	bool answered = false;
	QTimer timer;
	timer.setSingleShot(true);
	QObject::connect(&timer, &QTimer::timeout, [&] {
		auto *dlg = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		check(dlg, "expected a confirmation dialog");
		for (auto *button : dlg->buttons())
			if (dlg->buttonRole(button) == role)
			{
				answered = true;
				button->click();
				return;
			}
		qFatal("No matching answer to %s", qPrintable(dlg->text()));
	});
	timer.start(0);
	run();
	check(answered, "confirmation was presented");
}

QByteArray disk(const QString &name)
{
	QFile file(name);
	if (!file.open(QIODevice::ReadOnly))
		qFatal("Split stage %s: opening %s: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(name), qPrintable(file.errorString()));
	return file.readAll();
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void append(ScintillaEditBase &page, const QByteArray &bytes)
{
	page.sends(SCI_APPENDTEXT, bytes.size(), bytes.constData());
	QCoreApplication::processEvents();
}

ScintillaEditBase &pageAt(QTabWidget &tabs, int index)
{
	auto *page = qobject_cast<ScintillaEditBase *>(tabs.widget(index));
	check(page, "expected a Scintilla editor in the tab");
	return *page;
}

QString name(QTabWidget &tabs, int index)
{
	return QFileInfo(tabs.tabToolTip(index)).fileName();
}

int indexOf(QTabWidget &tabs, const QString &file)
{
	for (int i = 0; i < tabs.count(); ++i)
		if (name(tabs, i) == file)
			return i;
	qFatal("Split stage %s: no tab for %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(file));
}

bool focused(ScintillaEditBase &page)
{
	auto *focus = QApplication::focusWidget();
	return focus && (focus == &page || page.isAncestorOf(focus));
}

ScintillaEditBase &select(QTabWidget &tabs, const QString &file)
{
	const int i = indexOf(tabs, file);
	tabs.setCurrentIndex(i);
	auto &page = pageAt(tabs, i);
	page.setFocus();
	QCoreApplication::processEvents();
	check(focused(page), "selected page receives editor focus");
	return page;
}

void selection(ScintillaEditBase &page, int anchor, int caret)
{
	check(page.send(SCI_GETANCHOR) == anchor && page.send(SCI_GETCURRENTPOS) == caret,
		"each view retains the direction and endpoints of its own selection");
}

void activeCopies(QTabWidget &left, QTabWidget &right, bool dirty)
{
	auto &a = pageAt(left, left.currentIndex());
	auto &b = pageAt(right, right.currentIndex());
	check(&a != &b && a.send(SCI_GETDOCPOINTER) == b.send(SCI_GETDOCPOINTER),
		"independent editors refer to the same Scintilla document");
	check(bool(a.send(SCI_GETMODIFY)) == dirty && bool(b.send(SCI_GETMODIFY)) == dirty
		&& left.tabText(left.currentIndex()).endsWith('*') == dirty
		&& right.tabText(right.currentIndex()).endsWith('*') == dirty,
		"both visible tab captions and save points reflect the shared modification");
}

void transfer(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	check(main.count() == 1 && !sub.isVisible(), "one startup file and one visible pane");
	command(window, IDM_VIEW_GOTO_ANOTHER_VIEW);
	key(window, "F8");
	check(!sub.isVisible() && focused(pageAt(main, 0)), "a sole document stays in place on Move and F8");
	choose(window, IDM_FILE_OPEN, shared);
	auto &source = pageAt(main, indexOf(main, shared));
	source.send(SCI_SETSEL, 28, 15);
	source.send(SCI_SETFIRSTVISIBLELINE, 40);
	command(window, IDM_VIEW_GOTO_ANOTHER_VIEW);
	check(main.count() == 1 && name(main, 0) == keeper && sub.count() == 1 && sub.isVisible(),
		"moving one of two files creates a second pane and removes its original tab");
	auto &right = pageAt(sub, 0);
	check(focused(right), "Move focuses the destination editor");
	selection(right, 28, 15);
	check(right.send(SCI_GETFIRSTVISIBLELINE) == 40, "moving the tab transfers its scroll position");
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &left = pageAt(main, indexOf(main, shared));
	check(focused(left) && main.count() == 2 && sub.count() == 1, "clone opens and focuses the other pane");
	activeCopies(main, sub, false);
	selection(left, 28, 15);
	check(left.send(SCI_GETFIRSTVISIBLELINE) == 40, "first clone inherits the viewport");
	left.send(SCI_SETSEL, 3, 8);
	left.send(SCI_SETFIRSTVISIBLELINE, 80);
	key(window, "F8");
	check(focused(right), "F8 transfers keyboard focus between editors");
	right.send(SCI_SETSEL, 26, 12);
	right.send(SCI_SETFIRSTVISIBLELINE, 130);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	check(main.count() == 2 && sub.count() == 1 && focused(left), "cloning again activates the existing tab");
	selection(left, 3, 8);
	selection(right, 26, 12);
	check(left.send(SCI_GETFIRSTVISIBLELINE) == 80 && right.send(SCI_GETFIRSTVISIBLELINE) == 130,
		"repeated cloning retains both independent vertical scroll positions");

	const auto original = disk(shared);
	left.send(SCI_GOTOPOS, left.send(SCI_GETLENGTH));
	key(window, "x");
	check(contents(left) == original + 'x' && contents(right) == contents(left), "typing edits both views");
	activeCopies(main, sub, true);
	key(window, "F8");
	key(window, "ctrl+z");
	check(focused(right) && contents(left) == original && contents(right) == original, "Undo from the other pane");
	activeCopies(main, sub, false);
	key(window, "ctrl+y");
	activeCopies(main, sub, true);
	check(contents(left) == original + 'x', "Redo from the second pane reaches the same undo history");
	command(window, IDM_VIEW_GOTO_ANOTHER_VIEW);
	check(!sub.isVisible() && main.count() == 2 && focused(left), "moving onto an existing clone hides the emptied pane");
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	QTimer unexpected;
	QObject::connect(&unexpected, &QTimer::timeout, [] {
		check(!QApplication::activeModalWidget(), "closing one representation of a dirty document must not prompt");
	});
	unexpected.start(30);
	key(window, "ctrl+w");
	unexpected.stop();
	check(!sub.isVisible() && main.count() == 2 && contents(left) == original + 'x',
		"closing the first dirty copy protects the remaining changes");
	select(main, shared);
	answer(QMessageBox::RejectRole, [&] { command(window, IDM_FILE_CLOSE); });
	check(main.count() == 2 && left.send(SCI_GETMODIFY), "cancel closing the last dirty copy");
	answer(QMessageBox::DestructiveRole, [&] { command(window, IDM_FILE_CLOSE); });
	check(main.count() == 1 && name(main, 0) == keeper && disk(shared) == original,
		"discard closes the last copy without touching disk");
}

void pinSelectedClone(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	auto &left = pageAt(main, 1);
	auto &right = pageAt(sub, 0);
	check(name(main, 1) == shared && main.currentWidget() == &left && focused(right),
		"the second main tab is already selected while its clean clone has keyboard focus");
	activeCopies(main, sub, false);
	auto stripe = [](QTabWidget &tabs) {
		auto *bar = tabs.tabBar();
		const auto r = bar->tabRect(tabs.currentIndex());
		const auto image = bar->grab(r).toImage();
		return image.pixelColor(qRound((r.width() / 2) * image.devicePixelRatio()), qRound(2 * image.devicePixelRatio()));
	};
	auto click = [](QPoint at, const QString &button) {
		xdo({"mousemove", QString::number(at.x()), QString::number(at.y()), "click", button});
	};
	command(window, IDM_VIEW_TAB_COLOUR_3);
	const auto activeColour = stripe(sub), inactiveColour = stripe(main);
	auto *bar = main.tabBar();
	click(bar->mapToGlobal(bar->tabRect(1).center()), "3");
	auto *menu = main.findChild<QMenu *>("tabContext");
	check(menu && menu->isVisible(), "right-click opens the tab context menu on the inactive pane");
	QAction *pin = nullptr;
	for (auto *item : menu->actions())
		if (item->data().toInt() == IDM_PINTAB)
			pin = item;
	check(pin && pin->isEnabled() && pin->text() == QStringLiteral("Закрепить Вкладку"), "context command pins this clean tab");
	click(menu->mapToGlobal(menu->actionGeometry(pin).center()), "1");
	check(!menu->isVisible() && main.widget(0) == &left && sub.widget(0) == &right && focused(left),
		"pinning moves the selected main clone to the front and retains focus in that pane");
	for (auto *view : {&main, &sub})
	{
		auto *group = view->tabBar()->tabButton(0, QTabBar::RightSide);
		auto *button = group ? group->findChild<QAbstractButton *>("tabPinButton") : nullptr;
		check(button && button->isVisible() && button->accessibleName() == QStringLiteral("Открепить Вкладку")
			&& view->tabBar()->tabData(0).toInt() == 2, "both clones retain their visible pin and tab colour");
	}
	check(stripe(main) == activeColour && stripe(sub) == inactiveColour, "the selected tab colour follows pane focus after the move");
	key(window, "ctrl+Tab");
	check(name(main, main.currentIndex()) == keeper && focused(pageAt(main, 1)) && sub.currentWidget() == &right,
		"Ctrl+Tab switches only the main pane after pinning");
	command(window, IDM_VIEW_TAB1);
	check(focused(left), "the numbered tab command also targets the main pane");
	key(window, "F8");
	check(focused(right), "F8 returns to the other clone");
}

void fileOperations(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	const auto original = disk(shared);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &a = pageAt(main, indexOf(main, shared));
	auto &b = pageAt(sub, indexOf(sub, shared));
	pinSelectedClone(window, main, sub);
	command(window, IDM_EDIT_TOGGLEREADONLY);
	check(a.send(SCI_GETREADONLY) && b.send(SCI_GETREADONLY), "read-only in either pane protects the shared document");
	key(window, "F8");
	check(focused(a) && action(window, IDM_EDIT_TOGGLEREADONLY).isChecked(), "read-only state in the other pane menu");
	key(window, "x");
	check(contents(a) == original && contents(b) == original, "typing in a read-only clone leaves both copies unchanged");
	command(window, IDM_EDIT_TOGGLEREADONLY);
	check(!a.send(SCI_GETREADONLY) && !b.send(SCI_GETREADONLY), "clearing read-only from the other pane");
	key(window, "F8");
	const auto initialZoom = a.send(SCI_GETZOOM);
	command(window, IDM_VIEW_ZOOMIN);
	check(b.send(SCI_GETZOOM) == initialZoom + 1 && a.send(SCI_GETZOOM) == initialZoom,
		"zoom is independent between panes by default");
	command(window, IDM_VIEW_ZOOM_SYNC);
	check(a.send(SCI_GETZOOM) == b.send(SCI_GETZOOM), "enabling zoom synchronization copies the active zoom");
	command(window, IDM_VIEW_ZOOMIN);
	check(a.send(SCI_GETZOOM) == initialZoom + 2 && b.send(SCI_GETZOOM) == initialZoom + 2,
		"changing zoom in one pane updates both while synchronized");
	command(window, IDM_VIEW_ZOOM_SYNC);
	command(window, IDM_VIEW_ZOOMRESTORE);
	check(a.send(SCI_GETZOOM) == initialZoom + 2 && b.send(SCI_GETZOOM) == 0, "disabling sync restores independent zoom");
	command(window, IDM_LANG_PYTHON);
	check(action(window, IDM_LANG_PYTHON).isChecked(), "selected a manual lexer");
	append(b, " edit");
	choose(window, IDM_FILE_SAVEAS, renamed);
	check(main.tabToolTip(main.indexOf(&a)) == QDir::current().absoluteFilePath(renamed)
		&& sub.tabToolTip(sub.indexOf(&b)) == main.tabToolTip(main.indexOf(&a))
		&& main.tabText(main.indexOf(&a)) == renamed && sub.tabText(sub.indexOf(&b)) == renamed,
		"Save As updates the physical path and caption on both tabs");
	activeCopies(main, sub, false);
	check(disk(shared) == original && disk(renamed) == original + " edit", "Save As keeps the initial file");
	key(window, "F8");
	check(focused(a) && action(window, IDM_LANG_PYTHON).isChecked() && a.send(SCI_GETLEXER) == b.send(SCI_GETLEXER)
		&& window.windowFilePath() == QDir::current().absoluteFilePath(renamed),
		"the other pane has the same lexer and the new window path");
	append(a, " saved");
	key(window, "ctrl+s");
	check(disk(renamed) == original + " edit saved", "Ctrl+S from the other pane writes the renamed path");
	activeCopies(main, sub, false);
	QFile external(renamed);
	const QByteArray changed("externally replaced text\n");
	check(external.open(QIODevice::Truncate | QIODevice::WriteOnly) && external.write(changed) == changed.size(),
		"independent disk writer changes the named file");
	external.close();
	append(a, " discard on reload");
	answer(QMessageBox::NoRole, [&] { command(window, IDM_FILE_RELOAD); });
	check(contents(a).endsWith(" discard on reload") && contents(a) == contents(b), "declining reload keeps both views");
	answer(QMessageBox::YesRole, [&] { command(window, IDM_FILE_RELOAD); });
	check(contents(a) == changed && contents(b) == changed && disk(shared) == original, "reload updates both panels");
	activeCopies(main, sub, false);
}

QDialog &findDialog(QMainWindow &window, int id)
{
	command(window, id);
	const auto title = id == IDM_SEARCH_FIND ? QStringLiteral("Найти") : QStringLiteral("Замена");
	for (auto *widget : QApplication::topLevelWidgets())
		if (widget->isVisible() && widget->windowTitle() == title)
			if (auto *dialog = qobject_cast<QDialog *>(widget))
				return *dialog;
	qFatal("Missing search dialog %s", qPrintable(title));
}

void field(QDialog &dialog, const QString &name, const QString &value)
{
	for (auto *field : dialog.findChildren<QComboBox *>())
		if (field->accessibleName() == name)
		{
			field->setEditText(value);
			return;
		}
	qFatal("Missing search field %s", qPrintable(name));
}

QPushButton &button(QDialog &dialog, const QString &label)
{
	for (auto *button : dialog.findChildren<QPushButton *>())
		if (button->isVisible() && button->isEnabled() && button->text().remove('&').replace('\n', ' ') == label)
			return *button;
	qFatal("Missing search button %s", qPrintable(label));
}

QTreeView &findAll(QMainWindow &window, const QString &term, int fileCount)
{
	auto &dialog = findDialog(window, IDM_SEARCH_FIND);
	field(dialog, QStringLiteral("Найти"), term);
	button(dialog, QStringLiteral("Найти все во Всех Открытых Документах")).click();
	dialog.close();
	auto *dock = window.findChild<QDockWidget *>("searchResults");
	check(dock && dock->isVisible(), "Find All results are visible");
	auto *tree = dock->findChild<QTreeView *>();
	check(tree && tree->model(), "results have a navigable tree");
	const auto *model = tree->model();
	const auto group = model->index(0, 0);
	check(group.isValid() && model->rowCount(group) == fileCount, "one result group per matching document");
	for (int i = 0; i < fileCount; ++i)
		check(model->rowCount(model->index(i, 0, group)) == 1, "one hit per matching document across cloned tabs");
	return *tree;
}

void draftResult(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	select(main, keeper);
	command(window, IDM_FILE_NEW);
	auto &draft = pageAt(main, main.currentIndex());
	const auto title = name(main, main.currentIndex());
	const QByteArray term("jump-to-draft");
	append(draft, "prefix " + term + " suffix");
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &clone = pageAt(sub, indexOf(sub, title));
	auto &tree = findAll(window, QString::fromLatin1(term), 1);
	command(window, IDM_SEARCH_GOTONEXTFOUND);
	check(focused(draft) || focused(clone), "result opens the matching untitled document");
	QPointer<ScintillaEditBase> first = focused(draft) ? &draft : &clone;
	auto &survivor = first == &draft ? clone : draft;
	key(window, "ctrl+w");
	QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
	check(first.isNull(), "the original result editor has been closed");
	select(main, keeper);
	tree.setCurrentIndex(tree.model()->index(0, 0));
	command(window, IDM_SEARCH_GOTONEXTFOUND);
	const auto start = survivor.send(SCI_GETSELECTIONSTART);
	const auto length = survivor.send(SCI_GETSELECTIONEND) - start;
	check(focused(survivor) && contents(survivor).mid(start, length) == term,
		"the result jumps to the surviving untitled clone and selects the matched text");
	answer(QMessageBox::DestructiveRole, [&] { command(window, IDM_FILE_CLOSE); });
}

void saveSingleClone(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	const auto filename = QStringLiteral("одна запись.txt");
	const QByteArray data("one save for both views");
	select(main, keeper);
	command(window, IDM_FILE_NEW);
	const auto draft = name(main, main.currentIndex());
	append(pageAt(main, main.currentIndex()), data);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	for (auto *tabs : {&main, &sub})
	{
		select(*tabs, draft);
		answer(QMessageBox::NoRole, [&] { command(window, IDM_FILE_SAVEALL); });
		activeCopies(main, sub, true);
		check(!QFile::exists(filename), "declining Save All from either clone leaves the unnamed file untouched");
	}

	// One shared dirty buffer displayed twice prompts for confirmation, then asks for its filename once.
	int confirmations = 0, choices = 0;
	QTimer responder;
	QObject::connect(&responder, &QTimer::timeout, [&] {
		auto *modal = QApplication::activeModalWidget();
		if (auto *confirm = qobject_cast<QMessageBox *>(modal))
		{
			check(++confirmations == 1 && choices == 0, "one confirmation before saving the shared buffer");
			for (auto *button : confirm->buttons())
				if (confirm->buttonRole(button) == QMessageBox::YesRole)
				{
					button->click();
					return;
				}
			qFatal("Save All confirmation has no affirmative answer");
		}
		if (auto *dialog = qobject_cast<QFileDialog *>(modal))
		{
			check(confirmations == 1 && ++choices == 1, "exactly one filename prompt for the untitled clone");
			enterFilename(*dialog, filename);
		}
	});
	responder.start(10);
	command(window, IDM_FILE_SAVEALL);
	responder.stop();
	check(confirmations == 1 && choices == 1 && disk(filename) == data
		&& name(main, main.currentIndex()) == filename && name(sub, sub.currentIndex()) == filename,
		"Saving both representations produces one file and gives its path to both tabs");
	activeCopies(main, sub, false);
}

void batch(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &a = pageAt(main, indexOf(main, shared));
	auto &b = pageAt(sub, indexOf(sub, shared));
	auto &other = pageAt(main, indexOf(main, keeper));
	findAll(window, QStringLiteral("needle"), 2);
	auto &find = findDialog(window, IDM_SEARCH_REPLACE);
	field(find, QStringLiteral("Найти"), QStringLiteral("needle"));
	field(find, QStringLiteral("Заменить на"), QStringLiteral("needle!"));
	answer(QMessageBox::AcceptRole, [&] { button(find, QStringLiteral("Заменить все во Всех Открытых Документах")).click(); });
	find.close();
	QCoreApplication::processEvents();
	// The replacement contains the search term: a second pass over a clone would leave two exclamation marks.
	check(contents(a) == "needle! shared\n" && contents(b) == contents(a) && contents(other) == "needle! left\n",
		"Replace All visits each distinct buffer exactly once");
	select(sub, shared);
	key(window, "ctrl+z");
	check(contents(a) == disk(shared) && contents(b) == disk(shared) && contents(other) == "needle! left\n",
		"one Undo reverses a shared replacement and leaves the other file modified");
	key(window, "ctrl+y");
	answer(QMessageBox::YesRole, [&] { command(window, IDM_FILE_SAVEALL); });
	check(disk(keeper) == contents(other) && disk(shared) == contents(a) && !other.send(SCI_GETMODIFY),
		"Save All writes the independent file and the shared file");
	check(window.statusBar()->currentMessage() == QStringLiteral("Сохранено 2 из 2"),
		"Save All reports two distinct files for three open tabs");
	activeCopies(main, sub, false);
	draftResult(window, main, sub);
	saveSingleClone(window, main, sub);
}

void prepareSession(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &b = select(sub, shared);
	append(b, namedEdit);
	b.send(SCI_SETSEL, 7, 24);
	b.send(SCI_SETFIRSTVISIBLELINE, 96);
	auto &a = select(main, shared);
	a.send(SCI_SETSEL, 26, 4);
	a.send(SCI_SETFIRSTVISIBLELINE, 43);
	select(sub, shared);
	command(window, IDM_FILE_NEW);
	auto &draftRight = pageAt(sub, sub.currentIndex());
	const auto draftName = name(sub, sub.currentIndex());
	append(draftRight, draftBytes);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &draftLeft = select(main, draftName);
	draftLeft.send(SCI_SETSEL, 3, 9);
	draftRight.send(SCI_SETSEL, 11, 2);
	check(contents(draftLeft) == draftBytes && contents(draftRight) == draftBytes, "a new document can be cloned");
	select(main, shared);
	select(sub, draftName);
	choose(window, IDM_FILE_SAVESESSION, manual);
}

// An exported XML contains existing paths. On import, the same physical path must resolve to
// the already-edited document if present or to a single freshly loaded document otherwise.
void manualSession(QMainWindow &window, QTabWidget &main, QTabWidget &sub, bool restored)
{
	QByteArray expected;
	if (restored)
	{
		check(main.count() == 3 && sub.count() == 2
			&& name(main, main.currentIndex()) == shared && focused(pageAt(sub, sub.currentIndex())),
			"restored the active tab in each pane and focus in the secondary pane");
		const auto draftName = name(sub, sub.currentIndex());
		auto &draftLeft = pageAt(main, indexOf(main, draftName));
		auto &draftRight = pageAt(sub, sub.currentIndex());
		selection(draftLeft, 3, 9);
		selection(draftRight, 11, 2);
		check(contents(draftLeft) == draftBytes && contents(draftRight) == draftBytes
			&& draftLeft.send(SCI_GETDOCPOINTER) == draftRight.send(SCI_GETDOCPOINTER),
			"both untitled copies restored the one dirty backup");
		auto &namedLeft = pageAt(main, indexOf(main, shared));
		auto &namedRight = pageAt(sub, indexOf(sub, shared));
		expected = disk(shared) + namedEdit;
		check(contents(namedLeft) == expected && contents(namedRight) == expected && namedLeft.send(SCI_GETMODIFY)
			&& namedLeft.send(SCI_GETDOCPOINTER) == namedRight.send(SCI_GETDOCPOINTER),
			"restored both named views from one unsaved buffer");
		selection(namedLeft, 26, 4);
		selection(namedRight, 7, 24);
		check(namedLeft.send(SCI_GETFIRSTVISIBLELINE) == 43 && namedRight.send(SCI_GETFIRSTVISIBLELINE) == 96,
			"automatic recovery retains both independent views of the named file");
		append(namedLeft, " merged");
		expected += " merged";
		choose(window, IDM_FILE_LOADSESSION, manual);
		check(main.count() == 3 && sub.count() == 2, "manual import preserves existing drafts and reuses each named tab");
	}
	else
	{
		choose(window, IDM_FILE_LOADSESSION, qEnvironmentVariable("NPP_MANUAL_SESSION"));
		check(main.count() == 2 && sub.count() == 1, "a fresh manual import restores only existing files in two panes");
		expected = disk(main.tabToolTip(indexOf(main, shared)));
	}
	auto &a = pageAt(main, indexOf(main, shared));
	auto &b = pageAt(sub, indexOf(sub, shared));
	check(contents(a) == expected && contents(b) == expected && a.send(SCI_GETDOCPOINTER) == b.send(SCI_GETDOCPOINTER),
		"manual import opens each view onto the same document");
	selection(a, 26, 4);
	selection(b, 7, 24);
	check(a.send(SCI_GETFIRSTVISIBLELINE) == 43 && b.send(SCI_GETFIRSTVISIBLELINE) == 96,
		"manual import positions both viewports independently");
	check(name(main, main.currentIndex()) == shared && name(sub, sub.currentIndex()) == shared && focused(b),
		"manual session restores both active named tabs and focuses the secondary pane");
	if (!restored)
	{
		append(b, "+");
		activeCopies(main, sub, true);
		select(main, shared);
		key(window, "ctrl+z");
		activeCopies(main, sub, false);
	}
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *candidate = qobject_cast<QMainWindow *>(widget))
			window = candidate;
	check(window, "real application window was created");
	auto *main = window->findChild<QTabWidget *>("mainDocumentTabs");
	auto *sub = window->findChild<QTabWidget *>("subDocumentTabs");
	check(main && sub, "the window contains the two document panes");
	xdo({"windowfocus", "--sync", QString::number(window->winId())});
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (stage == "transfer")
		transfer(*window, *main, *sub);
	else if (stage == "file-io")
		fileOperations(*window, *main, *sub);
	else if (stage == "batch")
		batch(*window, *main, *sub);
	else if (stage == "session-prepare")
		prepareSession(*window, *main, *sub);
	else if (stage == "session-restore" || stage == "session-import")
		manualSession(*window, *main, *sub, stage == "session-restore");
	else
		qFatal("Unknown fixture stage");
	check(window->close(), "normal window close accepted");
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(100, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
