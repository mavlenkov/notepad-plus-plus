#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMainWindow>
#include <QSemaphore>
#include <QSettings>
#include <QTabWidget>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fcntl.h>

namespace {
QByteArray delayedPath;
std::atomic<bool> armed{false};
QSemaphore entered, resume;

void check(bool ok, const char *reason)
{
	if (!ok)
		qFatal("Asynchronous monitoring: %s", reason);
}

void command(QMainWindow &window, int id)
{
	for (auto *a : window.findChildren<QAction *>())
		if (a->data().toInt() == id && a->isEnabled())
		{
			a->trigger();
			return;
		}
	qFatal("Missing monitor test command %d", id);
}

template<class Condition>
void waitUntil(Condition condition)
{
	QElapsedTimer clock;
	clock.start();
	while (!condition())
	{
		check(clock.elapsed() < 5000, "timed out waiting for the file worker");
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
		QThread::msleep(5);
	}
}

QByteArray text(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void write(const QString &name, const QByteArray &value)
{
	QFile file(name);
	check(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(value) == value.size(), "external write");
}

void holdNextRead(QMainWindow &window, const QByteArray &value)
{
	delayedPath = QFile::encodeName(window.windowFilePath());
	armed = true;
	write(window.windowFilePath(), value);
	waitUntil([] { return entered.tryAcquire(); });
}

void verify()
{
	QSettings settings(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	settings.setValue("File/Auto-detection", "no");
	auto *pool = QThreadPool::globalInstance();
	pool->setMaxThreadCount(std::max(2, pool->maxThreadCount()));
	QMainWindow *window = nullptr;
	for (auto *top : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(top))
			window = main;
	check(window, "window is open");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() == 2, "two independent files");
	tabs->setCurrentIndex(0);
	auto *first = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	command(*window, IDM_VIEW_MONITORING);
	holdNextRead(*window, "old delayed read");
	command(*window, IDM_VIEW_MONITORING);
	first->sends(SCI_APPENDTEXT, 5, "local");
	resume.release();

	tabs->setCurrentIndex(1);
	auto *second = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	const auto before = text(*second);
	command(*window, IDM_VIEW_MONITORING);
	holdNextRead(*window, "previous path");
	QTimer::singleShot(0, [] {
		auto *chooser = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		check(chooser, "Save As opens without waiting for the old log");
		chooser->selectFile(QFileInfo("saved-copy.log").absoluteFilePath());
		QMetaObject::invokeMethod(chooser, "accept", Qt::DirectConnection);
	});
	command(*window, IDM_FILE_SAVEAS);
	check(window->windowFilePath().endsWith("/saved-copy.log") && text(*second) == before, "Save As keeps the visible text");
	write("saved-copy.log", "new path");
	waitUntil([&] { return text(*second) == "new path"; });
	resume.release();
	check(text(*first) == "local" && first->send(SCI_GETMODIFY), "a stopped worker cannot replace local edits");

	holdNextRead(*window, "closed tab");
	command(*window, IDM_FILE_CLOSE);
	resume.release();
	QTimer::singleShot(550, [tabs, first] {
		check(tabs->count() == 1 && tabs->currentWidget() == first && text(*first) == "local",
			"closing a tab discards its pending result");
		first->send(SCI_UNDO);
		check(!first->send(SCI_GETMODIFY), "local undo history survived the stopped worker");
		std::puts("PASS a delayed log read keeps the GUI responsive through stop, new edits, Save As and close");
		qApp->quit();
	});
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verify);
}
}

// Delay only this test's chosen read, after opening its inode and before reading the bytes.
extern "C" int open_read_nonblocking(const char *path)
{
	const int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd >= 0 && armed.load() && delayedPath == path && armed.exchange(false))
	{
		check(QThread::currentThread() != qApp->thread(), "a log is being read on the GUI thread");
		entered.release();
		check(resume.tryAcquire(1, 8000), "the GUI did not respond during a delayed log read");
	}
	return fd;
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
