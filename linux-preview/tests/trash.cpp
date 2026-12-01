#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <sys/stat.h>

namespace {
const QString target = QStringLiteral("черновик & итог #1.rs"), left = QStringLiteral("сосед слева.txt"), right = QStringLiteral("сосед справа.txt");
const QByteArray edit = QStringLiteral("только в памяти\r\n").toUtf8();
QByteArray stage;
bool russian = false;
QString local(const char *en, const char *ru) { return QString::fromUtf8(russian ? ru : en); }
void check(bool value, const QString &message)
{
	if (!value)
		qFatal("Trash [%s]: %s", stage.constData(), qPrintable(message));
}
QString absolute(const QString &name) { return QDir::current().absoluteFilePath(name); }

QByteArray disk(const QString &name)
{
	QFile file(name);
	check(file.open(QIODevice::ReadOnly), "cannot read " + name);
	return file.readAll();
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.menuBar()->findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Trash: missing command %d", id);
}

ScintillaEditBase &at(QTabWidget &view, int index)
{
	auto *page = static_cast<ScintillaEditBase *>(view.widget(index));
	check(page, QString("missing view index %1").arg(index));
	return *page;
}
QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}
void focus(QTabWidget &view, int index)
{
	view.window()->activateWindow();
	QApplication::processEvents();
	view.setCurrentIndex(index);
	at(view, index).setFocus();
	QApplication::processEvents();
}

QString caption(QAbstractButton *button)
{
	return button ? button->text().remove('&').trimmed().toUpper() : QString();
}

enum class Response { None, Escape, Ok, Replace, Append };
Response response = Response::None;
int confirmations = 0, errors = 0;

void dialogs()
{
	auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
	if (!box || !box->isVisible() || box->property("trashTestAnswered").toBool())
		return;
	box->setProperty("trashTestAnswered", true);
	if (stage == "placeholder" && box->objectName() == "sessionAbsentFilesQuestion")
	{
		box->button(QMessageBox::Yes)->click();
		return;
	}
	if (box->standardButtons() == QMessageBox::Ok)
	{
		check(stage == "refusal" || stage == "changed-during-question", box->windowTitle() + " " + box->text());
		check(box->windowTitle() == local("Delete File", "Удаление Файла")
			&& box->text() == local("Delete File failed", "Не удалось удалить файл"), box->text());
		++errors;
		box->button(QMessageBox::Ok)->click();
		return;
	}
	check(response != Response::None && box->standardButtons() == (QMessageBox::Ok | QMessageBox::Cancel), box->text());
	check(box->windowTitle() == local("Delete file", "Удаление файла")
		&& box->text().contains(absolute(target)) && box->text().contains(local("Recycle Bin", "Корзину")), box->windowTitle() + " " + box->text());
	auto *ok = box->button(QMessageBox::Ok);
	check(box->defaultButton() == ok && caption(box->button(QMessageBox::Cancel)) == local("CANCEL", "ОТМЕНА")
		&& (caption(ok) == "OK" || (russian && caption(ok) == QStringLiteral("ОК"))), "translated OK/Cancel and default OK");
	++confirmations;
	const auto answer = response;
	response = Response::None;
	if (answer == Response::Escape)
	{
		QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
		QApplication::sendEvent(box, &key);
		return;
	}
	if (answer == Response::Replace || answer == Response::Append)
	{
		const auto path = QFile::encodeName(target);
		struct stat before{}, after{};
		check(::lstat(path.constData(), &before) == 0, "read the confirmed entry identity");
		if (answer == Response::Append)
		{
			const QByteArray tail("external append\r\n");
			QFile file(target);
			check(file.open(QIODevice::Append) && file.write(tail) == tail.size() && file.flush(),
				"append to the existing disk file before OK");
		}
		else
		{
			const QByteArray replacement("external replacement\n");
			QSaveFile file(target);
			check(file.open(QIODevice::WriteOnly) && file.write(replacement) == replacement.size() && file.commit(),
				"replace the disk file before OK");
		}
		check(::lstat(path.constData(), &after) == 0 && before.st_dev == after.st_dev
			&& (before.st_ino == after.st_ino) == (answer == Response::Append), "only the in-place update preserves the confirmed inode");
	}
	ok->click();
}

void run(QAction &item, Response answer)
{
	check(item.isEnabled(), "disabled command: " + item.text());
	const auto before = confirmations;
	response = answer;
	item.trigger();
	check(confirmations == before + 1 && response == Response::None, "exactly one confirmation");
}

QAction &contextDelete(QTabWidget &view, int index)
{
	auto *bar = view.tabBar();
	const QPoint p = bar->tabRect(index).center();
	QContextMenuEvent event(QContextMenuEvent::Mouse, p, bar->mapToGlobal(p));
	QApplication::sendEvent(bar, &event);
	auto *menu = view.findChild<QMenu *>("tabContext");
	check(menu && menu->isVisible() && view.currentIndex() == index, "context menu activated the secondary target tab");
	for (auto *choice : menu->actions())
		if (choice->text() == local("Move to Recycle Bin", "Удалить файл в корзину"))
			return *choice;
	qFatal("Trash: missing translated tab menu item");
}

void verify(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	auto &remove = action(window, IDM_FILE_DELETE);
	check(remove.shortcuts().isEmpty() && remove.text().remove('&') == local("Move to Recycle Bin", "Удалить файл (в корзину)"),
		"File menu command 41016 and its empty shortcut");
	if (stage == "restart")
	{
		check(main.tabText(0) == left && sub.tabText(0) == right, "only the neighbours returned at restart");
		action(window, IDM_FILE_NEW).trigger();
		check(!remove.isEnabled(), "cannot trash an unnamed document");
		action(window, IDM_FILE_CLOSE).trigger();
	}
	else if (stage == "placeholder")
	{
		focus(main, 1);
		check(!remove.isEnabled() && at(main, 1).send(SCI_GETREADONLY), "cannot trash an unavailable file");
		focus(main, 0);
		check(remove.isEnabled(), "an adjacent existing file enables the command");
	}
	else if (stage == "link")
	{
		const QString backing = QStringLiteral("исходные байты");
		check(QFileInfo(target).isSymLink() && QFile::remove(backing), "the opened symbolic link has become dangling");
		focus(main, 1);
		check(remove.isEnabled(), "a dangling symbolic link is still a trashable directory entry");
		check(QFile::link(target, backing), "create a test symlink loop through the existing entry");
		focus(main, 0);
		focus(main, 1);
		run(remove, Response::Ok);
		check(!QFileInfo(target).isSymLink() && QFileInfo(backing).isSymLink() && main.count() == 1 && sub.count() == 1,
			"trashing the link leaves the other entry in the loop intact and closes both copies");
	}
	else
	{
		auto &a = at(main, 1), &b = at(sub, 0);
		check(a.send(SCI_GETDOCPOINTER) == b.send(SCI_GETDOCPOINTER), "two panes share the same document");
		const auto original = disk(target);
		auto body = original.sliced(3); // UTF-8 BOM belongs to the disk file.
		if (stage == "prepare")
		{
			check(contents(a) == body && !a.send(SCI_GETMODIFY), "untouched original loaded");
			a.sends(SCI_APPENDTEXT, edit.size(), edit.constData());
			a.send(SCI_SETSEL, 9, 3);
			b.send(SCI_SETSEL, 2, 10);
			focus(main, 0);
		}
		else
		{
			check(contents(a) == body + edit && a.send(SCI_GETMODIFY), "snapshot restored the unsaved text");
			focus(main, 1);
			run(remove, Response::Escape);
			check(disk(target) == original && contents(b) == body + edit && a.send(SCI_GETANCHOR) == 9 && a.send(SCI_GETCURRENTPOS) == 3
				&& b.send(SCI_GETANCHOR) == 2 && b.send(SCI_GETCURRENTPOS) == 10, "Escape kept the file, edits, views and distinct selections");
			if (stage == "trash" || stage == "append-during-question")
			{
				focus(main, 0);
				check(window.windowFilePath() == absolute(left), "left neighbour initially has focus");
				auto &item = contextDelete(sub, 0);
				check(window.windowFilePath() == absolute(target), "secondary context menu switched from the neighbouring file to the intended target");
				run(item, stage == "trash" ? Response::Ok : Response::Append);
				check(!QFileInfo::exists(target) && main.count() == 1 && sub.count() == 1 && main.tabText(0) == left && sub.tabText(0) == right,
					"successful trash operation closes both representations, preserving the two neighbouring files");
			}
			else
			{
				check(stage == "refusal" || stage == "changed-during-question", "unexpected stage");
				a.sends(SCI_APPENDTEXT, 1, "?");
				run(remove, stage == "refusal" ? Response::Ok : Response::Replace);
				check(errors == 1 && main.count() == 2 && sub.count() == 2 && contents(b) == body + edit + '?'
					&& a.send(SCI_GETMODIFY) && a.send(SCI_CANUNDO), "failure retained both views, the pending edit and undo");
				b.send(SCI_UNDO);
				check(contents(a) == body + edit && a.send(SCI_GETMODIFY), "the failed filesystem operation left undo intact");
			}
		}
	}
	check(window.close(), "normal close after trash test");
}

void schedule()
{
	QTimer::singleShot(0, [] {
		stage = qgetenv("NPP_SESSION_TEST_STAGE");
		russian = qgetenv("NPP_UI_LANGUAGE") == "russian";
		const auto cwd = QDir::currentPath() + '/';
		const auto data = qEnvironmentVariable("XDG_DATA_HOME");
		check(data.startsWith(cwd) && qEnvironmentVariable("HOME").startsWith(cwd)
			&& QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) == data && QFileInfo(data + "/Trash/files").isDir(),
			"test editor must use an isolated XDG home trash");
		auto *boxes = new QTimer(qApp);
		QObject::connect(boxes, &QTimer::timeout, dialogs);
		boxes->start(10);
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready] {
			if (QApplication::activeModalWidget())
				return;
			for (auto *widget : QApplication::topLevelWidgets())
			{
				auto *window = qobject_cast<QMainWindow *>(widget);
				if (!window || !window->isVisible())
					continue;
				auto *main = window->findChild<QTabWidget *>("mainDocumentTabs");
				auto *sub = window->findChild<QTabWidget *>("subDocumentTabs");
				const int count = stage == "restart" ? 1 : 2;
				if (main && sub && main->count() == count && sub->count() == count && sub->tabText(count - 1) == right)
				{
					ready->stop();
					verify(*window, *main, *sub);
				}
				return;
			}
		});
		ready->start(50);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
