#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QEventLoop>
#include <QFileDialog>
#include <QGroupBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>
#include <fcntl.h>
#include <functional>
#include <sys/stat.h>
#include <utility>

namespace {
void check(bool passed, const char *message)
{
	if (!passed)
		qFatal("File status: %s", message);
}

void settle()
{
	QEventLoop loop;
	QTimer::singleShot(60, &loop, &QEventLoop::quit);
	loop.exec();
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *a : window.findChildren<QAction *>())
		if (a->data().toInt() == id)
			return *a;
	qFatal("File status: missing command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &a = action(window, id);
	check(a.isEnabled(), "requested command is enabled");
	a.trigger();
	settle();
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

QByteArray disk(const QString &path)
{
	QFile file(path);
	check(file.open(QIODevice::ReadOnly), "read fixture from disk");
	return file.readAll();
}

void write(const QString &path, const QByteArray &bytes, bool atomic = false)
{
	if (atomic)
	{
		QSaveFile file(path);
		check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(), "atomically replace the fixture");
	}
	else
	{
		QFile file(path);
		check(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size(), "write the fixture in place");
	}
}

void timestamp(const QString &path, const QDateTime &stamp)
{
	QFile file(path);
	check(file.open(QIODevice::ReadOnly) && file.setFileTime(stamp, QFileDevice::FileModificationTime), "set exact fixture modification time");
}

ino_t inode(const QString &path)
{
	struct stat info{};
	check(::stat(QFile::encodeName(path).constData(), &info) == 0, "read the actual file identity");
	return info.st_ino;
}

void rewriteWithSameTime(const QString &path, const QByteArray &bytes)
{
	const auto name = QFile::encodeName(path);
	struct stat before{}, after{};
	check(::stat(name.constData(), &before) == 0 && before.st_size == bytes.size(), "fixture changes bytes without changing file size");
	write(path, bytes);
	const timespec times[]{before.st_atim, before.st_mtim};
	check(::utimensat(AT_FDCWD, name.constData(), times, 0) == 0 && ::stat(name.constData(), &after) == 0 &&
		before.st_ino == after.st_ino && before.st_size == after.st_size &&
		before.st_mtim.tv_sec == after.st_mtim.tv_sec && before.st_mtim.tv_nsec == after.st_mtim.tv_nsec,
		"in-place write preserved the inode, size and exact timestamp");
}

enum class Question { Clean, Dirty, Deleted, Overwrite };

class Prompts final : public QObject
{
public:
	explicit Prompts(bool russian) : ru(russian) {}

	void expect(Question type, const QString &path, QMessageBox::StandardButton answer, std::function<void()> beforeClick = {})
	{
		check(expectedPath.isEmpty(), "one expectation at a time");
		expectedPath = path;
		expected = type;
		response = answer;
		beforeAnswer = std::move(beforeClick);
	}

	void answered()
	{
		if (!expectedPath.isEmpty())
			qFatal("File status: missing dialog for %s", qPrintable(expectedPath));
	}

protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		auto *box = qobject_cast<QMessageBox *>(object);
		if (event->type() != QEvent::Show || !box)
			return false;
		if (expectedPath.isEmpty())
			qFatal("File status: unexpected dialog %s: %s", qPrintable(box->windowTitle()), qPrintable(box->text()));
		QString title = ru ? "Обновление файла" : "Reload";
		QString body = ru ? "Этот файл был изменен другой программой." : "This file has been modified by another program.";
		auto defaultButton = expected == Question::Dirty ? QMessageBox::No : QMessageBox::Yes;
		if (expected == Question::Deleted)
		{
			title = ru ? "Удержание несуществующего файла" : "Keep non existing file";
			body = ru ? "Удержать этот файл" : "Keep this file";
		}
		if (expected == Question::Overwrite)
		{
			title = ru ? "Файл изменился на диске" : "File changed on disk";
			body = ru ? "прежнему пути" : "original path";
			defaultButton = QMessageBox::No;
		}
		check(box->windowTitle() == title && box->text().contains(body) && (box->text() + box->informativeText()).contains(expectedPath),
			"localized dialog names the correct operation and absolute path");
		if (expected == Question::Clean || expected == Question::Dirty)
			check(box->text().contains(ru ? "потеряете" : "lose the changes") == (expected == Question::Dirty),
				"only the dirty warning describes losing editor changes");
		check(box->defaultButton() == box->button(defaultButton), "default answer matches upstream");
		auto *button = box->button(response);
		check(button, "the dialog offers the expected answer");
		expectedPath.clear();
		QTimer::singleShot(0, button, [button, change = std::move(beforeAnswer)] {
			if (change)
				change();
			button->click();
		});
		return false;
	}

private:
	bool ru;
	QString expectedPath;
	Question expected = Question::Clean;
	QMessageBox::StandardButton response = QMessageBox::Yes;
	std::function<void()> beforeAnswer;
};

void preferences(QMainWindow &w, int scope, bool silent, bool end, bool ru, bool verifyDefaults = false)
{
	QTimer::singleShot(0, [&] {
		auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		check(dlg, "Preferences is visible");
		auto *categories = dlg->findChild<QListWidget *>();
		const auto misc = categories->findItems(ru ? "Разное" : "MISC.", Qt::MatchExactly);
		check(misc.size() == 1, "MISC preferences category");
		categories->setCurrentItem(misc.first());
		auto *box = dlg->findChild<QGroupBox *>("fileDetectionGroup");
		auto *choice = dlg->findChild<QComboBox *>("fileDetectionScope");
		auto *quiet = dlg->findChild<QCheckBox *>("fileDetectionSilent");
		auto *toEnd = dlg->findChild<QCheckBox *>("fileDetectionGoToEnd");
		check(box && box->isVisible() && choice && quiet && toEnd, "file-status controls on the active Preferences page");
		if (verifyDefaults)
			check(choice->currentIndex() == 0 && !quiet->isChecked() && !toEnd->isChecked(), "default scope is current, with both options off");
		choice->setCurrentIndex(scope);
		if (scope != 2)
		{
			if (quiet->isChecked() != silent) quiet->click();
			if (toEnd->isChecked() != end) toEnd->click();
		}
		check(quiet->isEnabled() == (scope != 2) && toEnd->isEnabled() == (scope != 2), "Disabled scope disables both options");
		dlg->accept();
	});
	command(w, IDM_SETTING_PREFERENCE);
}

ScintillaEditBase *open(QMainWindow &window, QTabWidget &main, const QString &path)
{
	QTimer::singleShot(0, [&] {
		auto *chooser = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(chooser, "Open displays the path chooser");
		chooser->findChild<QLineEdit *>("fileNameEdit")->setText(path);
		QMetaObject::invokeMethod(chooser, "accept", Qt::DirectConnection);
	});
	command(window, IDM_FILE_OPEN);
	check(window.windowFilePath() == path, "opened requested file");
	return static_cast<ScintillaEditBase *>(main.currentWidget());
}

void select(QTabWidget &view, QWidget *page)
{
	view.window()->activateWindow();
	QApplication::processEvents();
	view.setCurrentWidget(page);
	page->setFocus();
	settle();
}

void returnToEditor()
{
	// Offscreen has no second application. Deliver the Qt notifications produced by a task switch.
	qApp->applicationStateChanged(Qt::ApplicationInactive);
	qApp->applicationStateChanged(Qt::ApplicationActive);
	settle();
}

bool marked(QTabWidget &tabs, QWidget *page)
{
	return tabs.indexOf(page) >= 0 && tabs.tabText(tabs.indexOf(page)).endsWith('*');
}

void verify(QMainWindow &w)
{
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	Prompts prompts(ru);
	qApp->installEventFilter(&prompts);
	auto *main = w.findChild<QTabWidget *>("mainDocumentTabs"), *sub = w.findChild<QTabWidget *>("subDocumentTabs");
	check(main && sub && main->count() == 2, "isolated runner documents");
	const auto dir = QDir::current().absoluteFilePath(ru ? "status-ru" : "status-en");
	check(QDir().mkpath(dir), "create private fixtures");
	const auto a = dir + "/current.txt", b = dir + "/companion.txt", c = dir + "/background.txt";
	const auto stamp = QDateTime::fromSecsSinceEpoch(1'700'000'000);
	write(a, "main-0"); write(b, "peer-0"); write(c, "back-0");
	timestamp(b, stamp);
	preferences(w, 0, false, false, ru, true);
	command(w, IDM_FILE_CLOSEALL);
	auto *current = open(w, *main, a);
	auto *background = open(w, *main, c);
	open(w, *main, b);
	command(w, IDM_VIEW_GOTO_ANOTHER_VIEW);
	auto *peer = static_cast<ScintillaEditBase *>(sub->currentWidget());
	select(*main, current);

	write(c, "back-1-in-place");
	const auto oldIdentity = inode(b);
	write(b, "peer-1", true);
	timestamp(b, stamp);
	check(inode(b) != oldIdentity && QFileInfo(b).lastModified() == stamp, "atomic replacement changed only identity, not size or mtime");
	prompts.expect(Question::Clean, b, QMessageBox::Yes);
	returnToEditor();
	prompts.answered();
	check(contents(*peer) == "peer-1" && contents(*background) == "back-0", "current scope checks both visible panes and skips hidden files");

	rewriteWithSameTime(b, "peer-A");
	prompts.expect(Question::Clean, b, QMessageBox::Yes);
	returnToEditor();
	prompts.answered();
	check(contents(*peer) == "peer-A", "detection finds new bytes with the same inode, size and mtime");
	select(*sub, peer);
	peer->sends(SCI_APPENDTEXT, 6, " local");
	rewriteWithSameTime(b, "peer-B");
	prompts.expect(Question::Overwrite, b, QMessageBox::No);
	command(w, IDM_FILE_SAVE);
	prompts.answered();
	check(contents(*peer) == "peer-A local" && disk(b) == "peer-B" && marked(*sub, peer),
		"Save without a focus change protects external and local edits when metadata matches");
	prompts.expect(Question::Dirty, b, QMessageBox::Yes, [&] {
		rewriteWithSameTime(b, "peer-C");
		prompts.expect(Question::Dirty, b, QMessageBox::No);
	});
	returnToEditor();
	prompts.answered();
	check(contents(*peer) == "peer-A local" && disk(b) == "peer-C" && marked(*sub, peer),
		"consent to reload one version cannot discard edits for a different version written while the question is open");
	prompts.expect(Question::Overwrite, b, QMessageBox::Yes, [&] {
		rewriteWithSameTime(b, "peer-D");
		prompts.expect(Question::Overwrite, b, QMessageBox::No);
	});
	command(w, IDM_FILE_SAVE);
	prompts.answered();
	check(disk(b) == "peer-D" && contents(*peer) == "peer-A local" && marked(*sub, peer),
		"consent to overwrite one disk version cannot replace a different version written while the question is open");
	prompts.expect(Question::Overwrite, b, QMessageBox::Yes);
	command(w, IDM_FILE_SAVE);
	prompts.answered();

	prompts.expect(Question::Clean, c, QMessageBox::Yes);
	select(*main, background);
	prompts.answered();
	check(contents(*background) == "back-1-in-place", "activating an unchecked tab detects an in-place write");

	preferences(w, 1, false, false, ru);
	select(*main, current);
	write(c, "all-scope");
	prompts.expect(Question::Clean, c, QMessageBox::Yes);
	returnToEditor();
	prompts.answered();
	check(contents(*background) == "all-scope", "all-files scope detects changes on a hidden tab");
	preferences(w, 2, false, false, ru);
	write(a, "disabled pending\nline two\n");
	returnToEditor();
	select(*main, background);
	select(*main, current);
	check(contents(*current) == "main-0", "Disabled ignores both application return and tab activation");
	preferences(w, 0, true, true, ru);
	returnToEditor();
	const auto before = disk(a);
	check(contents(*current) == before && current->send(SCI_GETCURRENTPOS) == before.size() && !marked(*main, current),
		"silent reloading accepts disk contents and moves the visible caret to the end");
	command(w, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto *clone = static_cast<ScintillaEditBase *>(sub->currentWidget());
	check(clone != current && contents(*clone) == before && main->currentWidget() == current, "both visible editors share the changed file");

	clone->sends(SCI_APPENDTEXT, 6, " local");
	write(a, "external revision", true);
	prompts.expect(Question::Dirty, a, QMessageBox::No);
	returnToEditor();
	prompts.answered();
	check(contents(*clone) == before + " local" && contents(*current) == contents(*clone) && disk(a) == "external revision",
		"silent mode still asks for local changes and No preserves shared bytes");
	returnToEditor();
	command(w, IDM_EDIT_UNDO);
	check(contents(*current) == before && marked(*main, current) && marked(*sub, clone), "Undo survives a declined reload and the divergent file stays dirty");
	command(w, IDM_EDIT_REDO);
	check(contents(*clone) == before + " local", "Redo restores the pending local change");
	for (auto answer : {QMessageBox::No, QMessageBox::Yes})
	{
		prompts.expect(Question::Overwrite, a, answer);
		command(w, IDM_FILE_SAVE);
		prompts.answered();
		if (answer == QMessageBox::No)
			check(disk(a) == "external revision" && marked(*main, current), "declining the separate overwrite confirmation preserves the external file");
	}
	check(disk(a) == before + " local" && !marked(*main, current) && !marked(*sub, clone), "explicit overwrite saves both clones and accepts the new baseline");
	clone->sends(SCI_APPENDTEXT, 1, "!");
	write(a, "accepted");
	prompts.expect(Question::Dirty, a, QMessageBox::Yes, [&] {
		check(::chmod(QFile::encodeName(a).constData(), 0444) == 0, "chmod while the reload dialog awaits an answer");
	});
	returnToEditor();
	prompts.answered();
	check(contents(*clone) == "accepted" && contents(*current) == "accepted" && !marked(*main, current), "accepting a dirty reload replaces both buffers");
	check(current->send(SCI_GETREADONLY) && clone->send(SCI_GETREADONLY), "reload uses permissions in effect when the user answered");

	auto &manual = action(w, IDM_EDIT_TOGGLEREADONLY);
	auto permission = [&](mode_t mode) {
		check(::chmod(QFile::encodeName(a).constData(), mode) == 0, "change permission bits");
		returnToEditor();
	};
	permission(0444);
	check(!manual.isEnabled() && !manual.isChecked() && current->send(SCI_GETREADONLY) && clone->send(SCI_GETREADONLY),
		"mode 0444 locks both editors and disables the separate manual command");
	permission(0644);
	check(manual.isEnabled() && !manual.isChecked() && !clone->send(SCI_GETREADONLY), "restoring write permission unlocks the shared editor");
	command(w, IDM_EDIT_TOGGLEREADONLY);
	permission(0444);
	check(!manual.isEnabled() && manual.isChecked(), "a manual lock stays checked while the filesystem also locks the file");
	permission(0644);
	check(manual.isEnabled() && manual.isChecked() && current->send(SCI_GETREADONLY), "the manual lock survives restoration of write permission");
	command(w, IDM_EDIT_TOGGLEREADONLY);
	check(!current->send(SCI_GETREADONLY) && !clone->send(SCI_GETREADONLY), "clearing the manual lock unlocks both clones");

	check(QFile::remove(a), "remove the shared fixture");
	prompts.expect(Question::Deleted, a, QMessageBox::Yes);
	returnToEditor();
	prompts.answered();
	check(!QFileInfo::exists(a) && contents(*current) == "accepted" && marked(*main, current) && marked(*sub, clone),
		"keeping a missing file retains both dirty views with their contents");
	returnToEditor();
	write(a, "returned from disk");
	prompts.expect(Question::Dirty, a, QMessageBox::Yes);
	returnToEditor();
	prompts.answered();
	check(contents(*current) == "returned from disk" && contents(*clone) == contents(*current) && !marked(*sub, clone),
		"the reappearing file can replace both retained copies");
	check(QFile::remove(a), "remove the shared fixture again");
	prompts.expect(Question::Deleted, a, QMessageBox::No);
	returnToEditor();
	prompts.answered();
	check(main->count() == 1 && main->currentWidget() == background && sub->count() == 1 && sub->currentWidget() == peer &&
		!QFileInfo::exists(a), "No closes both copies while unrelated documents stay open");
	preferences(w, 0, false, false, ru);
	qApp->removeEventFilter(&prompts);
	std::printf("PASS %s external changes, two panes, atomic replacement, detection scopes, silent reload, conflict and Undo, chmod, deletion and return\n",
		ru ? "Russian" : "English");
	qApp->quit();
}

void schedule()
{
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
			{
				verify(*window);
				return;
			}
		qFatal("File status: no editor window");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
