// Probe for installed-binary large-file and write-failure scenarios.
// Driven by NPP_SESSION_TEST_STAGE; controlled write failure injection through
// NPP_FAULT_DIR/NPP_FAULT_BASE/NPP_FAULT_AFTER: once the temporary output file
// matching <dir>/<base>.* has received more than AFTER bytes, the next write
// fails with ENOSPC exactly once, then the injector disarms for the retry.
#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>
#include <dlfcn.h>

namespace {

// ---- scenario helpers -------------------------------------------------------
static bool faultFired()
{
	static int (*flag)() = (int (*)())dlsym(RTLD_DEFAULT, "fault_fired_flag");
	return flag && flag();
}

void require(bool ok, const char *message)
{
	if (!ok)
		qFatal("Large-file stage %s: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), message);
}

QByteArray bytes(const QString &name)
{
	QFile file(name);
	require(file.open(QIODevice::ReadOnly), "open test document");
	return file.readAll();
}

QByteArray text(const ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void append(ScintillaEditBase &page, const QByteArray &extra)
{
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.sends(SCI_ADDTEXT, extra.size(), extra.constData());
}

void insertStart(ScintillaEditBase &page, const QByteArray &marker)
{
	page.send(SCI_GOTOPOS, 0);
	page.sends(SCI_ADDTEXT, marker.size(), marker.constData());
}

void command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id && action->isEnabled())
		{
			action->trigger();
			return;
		}
	qFatal("Large-file stage %s: missing enabled menu command %d", qgetenv("NPP_SESSION_TEST_STAGE").constData(), id);
}

// ---- stage driver -----------------------------------------------------------
struct Context
{
	QMainWindow *window = nullptr;
	QTabWidget *tabs = nullptr;
	ScintillaEditBase *page = nullptr;
	QByteArray stage;
	int step = 0;
};

Context context;

// Dismiss the next modal message box, recording its text into the log.
void expectErrorDialog(const QByteArray &needle, bool &seen, int attempts = 100)
{
	// The write happens only after the file dialog's nested loop unwinds, so poll
	// instead of a single shot: the modal widget may still be the file dialog or
	// nothing at all while writeFile has not reached the error path yet.
	QTimer::singleShot(50, [&seen, needle, attempts] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!dialog)
		{
			if (attempts <= 0)
				qFatal("Large-file stage %s: expected error dialog did not appear", context.stage.constData());
			expectErrorDialog(needle, seen, attempts - 1);
			return;
		}
		fprintf(stderr, "error dialog: %s\n", qPrintable(dialog->text() + " / " + dialog->informativeText()));
		const auto whole = dialog->text() + " / " + dialog->informativeText() + " / " + dialog->detailedText();
		require(whole.contains("space", Qt::CaseInsensitive) || whole.contains(QString::fromUtf8("места"), Qt::CaseInsensitive)
			|| whole.contains(QString::fromUtf8("простран"), Qt::CaseInsensitive),
			"error dialog names the write failure cause");
		if (!needle.isEmpty())
			require(whole.contains(QString::fromUtf8(needle)), "error dialog text");
		seen = true;
		for (auto *button : dialog->buttons())
			if (dialog->buttonRole(button) == QMessageBox::AcceptRole)
			{
				button->click();
				return;
			}
		dialog->accept();
	});
}

void largeEdit()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_LARGE_LEN").toLongLong();
	if (context.step == 0 && page.send(SCI_GETLENGTH) != wantLength)
		return; // still loading
	if (context.step == 0)
	{
		require(context.tabs->tabText(0).startsWith(QStringLiteral("большой")), "large file tab present");
		require(!context.window->isWindowModified(), "clean after loading");
		insertStart(page, "START-MARK\r\n");
		append(page, "\r\nEND-MARK");
		require(context.window->isWindowModified(), "edits mark the document modified");
		command(*context.window, IDM_FILE_SAVE);
		context.step = 1;
		return;
	}
	if (!context.window->isWindowModified())
	{
		fprintf(stderr, "large-edit: saved, length now %lld\n", qlonglong(page.send(SCI_GETLENGTH)));
		context.window->close();
	}
}

void largeReopen()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_LARGE_LEN2").toLongLong();
	if (page.send(SCI_GETLENGTH) != wantLength)
		return;
	require(!context.window->isWindowModified(), "reopened large file is clean");
	const auto content = text(page);
	require(content.startsWith("START-MARK\r\n"), "start edit present after reopen");
	require(content.endsWith("\r\nEND-MARK"), "end edit present after reopen");
	require(content.indexOf("\r\n") > 0, "CRLF line endings retained");
	fprintf(stderr, "large-reopen: verified %lld bytes in editor\n", qlonglong(content.size()));
	context.window->close();
}

void saveFail()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_MEDIUM_LEN").toLongLong();
	if (page.send(SCI_GETLENGTH) != wantLength && context.step == 0)
		return; // still loading the original
	switch (context.step)
	{
	case 0:
		append(page, "\r\nRETRY-MARK");
		require(context.window->isWindowModified(), "edit pending before failed save");
		{
			static bool seen = false;
			expectErrorDialog({}, seen);
		}
		command(*context.window, IDM_FILE_SAVE);
		context.step = 1;
		return;
	case 1:
	{
		// After the failed save: original bytes intact on disk, edits retained.
		if (!faultFired())
			return; // save still in progress or injection missed
		require(context.window->isWindowModified(), "edits retained after the failed save");
		require(text(page).endsWith("\r\nRETRY-MARK"), "editor keeps the unsaved edit");
		const auto disk = bytes(QStringLiteral("сбой.txt"));
		require(!disk.contains("RETRY-MARK"), "disk bytes untouched by the failed save");
		fprintf(stderr, "save-fail: first attempt failed as injected, disk intact, retrying\n");
		command(*context.window, IDM_FILE_SAVE);
		context.step = 2;
		return;
	}
	case 2:
		if (!context.window->isWindowModified())
		{
			require(bytes(QStringLiteral("сбой.txt")).endsWith("\r\nRETRY-MARK"), "successful retry wrote the edit");
			fprintf(stderr, "save-fail: retry succeeded\n");
			context.window->close();
		}
		return;
	}
}

void saveAsFail()
{
	auto &page = *context.page;
	switch (context.step)
	{
	case 0:
	{
		if (page.send(SCI_GETLENGTH) == 0)
			return;
		append(page, "\r\nCOPY-MARK");
		QTimer::singleShot(0, [] {
			auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
			if (!dialog)
				qFatal("Large-file stage %s: save-as dialog did not appear", context.stage.constData());
			auto *name = dialog->findChild<QLineEdit *>("fileNameEdit");
			require(name, "file name field in save-as dialog");
			name->setText(QStringLiteral("копия.txt"));
			QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
		{
			static bool seen = false;
			expectErrorDialog({}, seen);
		}
		command(*context.window, IDM_FILE_SAVEAS);
		context.step = 1;
		return;
	}
	case 1:
	{
		if (!faultFired())
			return;
		require(!QFile::exists(QStringLiteral("копия.txt")), "no partial output file after failed save-as");
		require(context.window->isWindowModified(), "edits retained after failed save-as");
		require(context.window->windowFilePath().endsWith(QStringLiteral("источник.txt")),
			"tab keeps the original binding after failed save-as");
		require(text(page).endsWith("\r\nCOPY-MARK"), "editor keeps the unsaved edit");
		fprintf(stderr, "saveas-fail: first attempt failed, no partial file, binding intact, retrying\n");
		QTimer::singleShot(0, [] {
			auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
			if (!dialog)
				qFatal("Large-file stage %s: second save-as dialog did not appear", context.stage.constData());
			auto *name = dialog->findChild<QLineEdit *>("fileNameEdit");
			require(name, "file name field in second save-as dialog");
			name->setText(QStringLiteral("копия.txt"));
			QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
		command(*context.window, IDM_FILE_SAVEAS);
		context.step = 2;
		return;
	}
	case 2:
		if (!context.window->isWindowModified() && QFile::exists(QStringLiteral("копия.txt")))
		{
			require(bytes(QStringLiteral("копия.txt")).endsWith("\r\nCOPY-MARK"), "retried save-as wrote exact bytes");
			require(!bytes(QStringLiteral("источник.txt")).contains("COPY-MARK"), "original file untouched by save-as");
			require(context.window->windowFilePath().endsWith(QStringLiteral("копия.txt")),
				"tab rebound to the copy after successful save-as");
			fprintf(stderr, "saveas-fail: retry succeeded\n");
			context.window->close();
		}
		return;
	}
}

void largeCrash()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_LARGE_LEN").toLongLong();
	if (context.step == 0 && page.send(SCI_GETLENGTH) != wantLength)
		return;
	if (context.step == 0)
	{
		append(page, "\r\nCRASH-MARK");
		require(context.window->isWindowModified(), "crash edit pending");
		context.step = 1;
		fprintf(stderr, "large-crash: edit made, waiting for snapshot backup\n");
		// Deliberately no close: the driver kills the process once the backup exists.
	}
}

void largeRecovered()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_LARGE_LEN3").toLongLong();
	if (page.send(SCI_GETLENGTH) != wantLength)
		return;
	require(context.window->isWindowModified(), "recovered large edit marked modified");
	require(text(page).endsWith("\r\nCRASH-MARK"), "unsaved large edit recovered exactly");
	fprintf(stderr, "large-recovered: recovered %lld bytes with the crash edit\n", qlonglong(page.send(SCI_GETLENGTH)));
	// Discard the recovered edit on exit: the driver only verifies the recovery itself.
	QTimer::singleShot(0, [] {
		for (int round = 0; round < 2; ++round)
		{
			auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			if (!dialog)
				break;
			for (auto *button : dialog->buttons())
				if (dialog->buttonRole(button) == QMessageBox::DestructiveRole)
				{
					button->click();
					return;
				}
			dialog->reject();
		}
	});
	QTimer::singleShot(150, [] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (dialog)
			for (auto *button : dialog->buttons())
				if (dialog->buttonRole(button) == QMessageBox::DestructiveRole)
				{
					button->click();
					return;
				}
	});
	context.window->close();
}

void poll()
{
	const auto &stage = context.stage;
	if (stage == "large-edit")
		largeEdit();
	else if (stage == "large-reopen")
		largeReopen();
	else if (stage == "save-fail")
		saveFail();
	else if (stage == "saveas-fail")
		saveAsFail();
	else if (stage == "large-crash")
		largeCrash();
	else if (stage == "large-recovered")
		largeRecovered();
	else
		qFatal("Unknown large-file stage %s", stage.constData());
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	context.stage = qgetenv("NPP_SESSION_TEST_STAGE");
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *main = qobject_cast<QMainWindow *>(widget))
				context.window = main;
		require(context.window, "main window exists");
		context.tabs = context.window->findChild<QTabWidget *>("mainDocumentTabs");
		require(context.tabs, "document tabs exist");
		require(context.tabs->count() >= 1, "large file tab opened");
		context.page = qobject_cast<ScintillaEditBase *>(context.tabs->widget(0));
		require(context.page, "editor page in first tab");
		auto *timer = new QTimer(context.window);
		QObject::connect(timer, &QTimer::timeout, [] {
			// Guard against stuck stages: nothing should take minutes.
			static int ticks = 0;
			if (++ticks > 4000)
				qFatal("Large-file stage %s: timed out waiting for progress", context.stage.constData());
			poll();
		});
		timer->start(50);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
