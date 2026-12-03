#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QMainWindow>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>
#include <unistd.h>

// The agreed first-release policy for binary insertions of invalid bytes into a
// UTF-8 document: the save is explicitly refused, the file on disk stays intact,
// the tab keeps its changes and the insertion is undoable; the automatic backup
// refuses the invalid buffer too, so the last good checkpoint survives and is
// what a restart restores.
namespace {
void progress(const char *line) { std::fprintf(stderr, "%s\n", line); }
void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("BinaryRefusal: %s", message);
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
		qFatal("Disabled command %d", id);
	item.trigger();
	QCoreApplication::processEvents();
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

QByteArray diskBytes(const QString &path)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return file.readAll();
}

void pasteBinary(ScintillaEditBase &page, QMainWindow &window, const QByteArray &bytes)
{
	auto *mime = new QMimeData;
	mime->setData(QStringLiteral("text/plain"), bytes);
	mime->setData(QStringLiteral("application/x-npp-textlen"), QByteArray::number(bytes.size()));
	mime->setData(QStringLiteral("application/x-npp-binarytext"), bytes);
	QGuiApplication::clipboard()->setMimeData(mime);
	QCoreApplication::processEvents();
	page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
	page.send(SCI_SETSELECTION, page.send(SCI_GETLENGTH), page.send(SCI_GETLENGTH));
	command(window, IDM_EDIT_PASTE_BINARY);
}

void setup(QMainWindow &window, QTabWidget &tabs, const QString &docPath)
{
	auto *page = qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
	check(page, "bom document open");
	const QByteArray original = diskBytes(docPath);
	check(original.startsWith("\xEF\xBB\xBF"), "fixture is a named UTF-8 BOM file");

	// A normal unsaved edit, then wait for the automatic checkpoint to commit it.
	page->send(SCI_GOTOPOS, page->send(SCI_GETLENGTH));
	page->sends(SCI_ADDTEXT, 9, "goodedit\n");
	const QSettings settings(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	const QDir session(QFileInfo(settings.fileName()).dir().filePath("session"));
	QByteArray checkpoint;
	QString backupFile;
	for (int spin = 0; spin < 200; ++spin)
	{
		QCoreApplication::processEvents();
		usleep(50000);
		for (const auto &entry : session.entryInfoList({"buffer-*.utf8"}, QDir::Files, QDir::Time))
		{
			const QByteArray copy = diskBytes(entry.absoluteFilePath());
			if (copy.contains("goodedit"))
			{
				checkpoint = copy;
				backupFile = entry.absoluteFilePath();
				break;
			}
		}
		if (!checkpoint.isEmpty())
			break;
	}
	check(!checkpoint.isEmpty(), "automatic checkpoint with the normal edit committed");
	check(!checkpoint.contains('\xFF'), "checkpoint is valid UTF-8 content");
	progress("binary-refusal: checkpoint with the normal edit committed");

	// Binary insertion of invalid UTF-8 bytes through the real clipboard command.
	pasteBinary(*page, window, QByteArray("\xFE\xFF", 2));
	check(contents(*page).contains("\xFE\xFF"), "binary bytes reach the buffer");
	check(page->send(SCI_GETMODIFY), "document modified after the insertion");

	// The checkpoint is NOT rewritten with the invalid content: the backup
	// validation refuses it, the last good copy survives the next intervals.
	for (int spin = 0; spin < 60; ++spin)
	{
		QCoreApplication::processEvents();
		usleep(50000);
	}
	check(diskBytes(backupFile) == checkpoint, "checkpoint keeps the pre-insertion bytes after the refusal intervals");
	progress("binary-refusal: checkpoint refuses the invalid buffer, good copy survives");

	// The real Save command: refusal dialog, disk checksum intact, live dirty buffer.
	const QByteArray beforeSave = diskBytes(docPath);
	QString dialogText;
	bool sawDialog = false;
	QTimer::singleShot(200, [&] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *box = qobject_cast<QMessageBox *>(widget))
				if (box->isModal())
				{
					sawDialog = true;
					dialogText = box->text();
					box->accept();
				}
	});
	command(window, IDM_FILE_SAVE);
	for (int spin = 0; spin < 40 && !sawDialog; ++spin)
	{
		QCoreApplication::processEvents();
		usleep(50000);
	}
	check(sawDialog, "save shows the refusal dialog");
	check(dialogText.contains("UTF-8"), "dialog names the UTF-8 problem");
	check(dialogText.length() > 60, "dialog explains the outcome (disk unchanged, undoable), not just the error");
	check(diskBytes(docPath) == beforeSave, "disk bytes unchanged after the refused save");
	check(page->send(SCI_GETMODIFY), "tab keeps its changes after the refusal");
	progress("binary-refusal: save refused, disk intact, tab dirty");

	// The insertion is undoable; redo it so the crashing buffer really holds the bytes.
	page->send(SCI_UNDO);
	check(!contents(*page).contains("\xFE\xFF"), "undo removes the binary insertion");
	page->send(SCI_REDO);
	check(contents(*page).contains("\xFE\xFF"), "redo restores the binary insertion for the crash state");
	progress("binary-refusal: insertion undoable, crash state prepared");
	std::puts("PASS binary-refusal stage 1: refusal dialog, disk checksum intact, checkpoint policy, undo");
	std::fflush(stdout);
	std::fflush(stderr);
	// Hard exit without any cleanup: the simulated crash. The committed checkpoint
	// is already on disk; nothing about the exit can rewrite it.
	::_exit(0);
}

void restarted(QMainWindow &window, QTabWidget &tabs)
{
	// A recovery dialog may appear; accept anything modal, then verify.
	for (int spin = 0; spin < 60; ++spin)
	{
		QCoreApplication::processEvents();
		usleep(50000);
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *dialog = qobject_cast<QDialog *>(widget))
				if (dialog->isModal() && dialog->isVisible())
					dialog->accept();
	}
	ScintillaEditBase *bom = nullptr;
	for (int i = 0; i < tabs.count(); ++i)
		if (tabs.tabText(i).contains("bomdoc"))
			bom = qobject_cast<ScintillaEditBase *>(tabs.widget(i));
	check(bom, "bom document restored after the crash");
	const QByteArray restored = contents(*bom);
	check(restored.contains("goodedit"), "recovery restores the committed normal edit");
	check(!restored.contains("\xFE\xFF"), "recovery does NOT contain the refused binary insertion");
	progress("binary-refusal: recovery restores the last good checkpoint");
	std::puts("PASS binary-refusal stage 2: restart recovery is the pre-insertion checkpoint");
	QTimer::singleShot(0, qApp, &QCoreApplication::quit);
	QTimer::singleShot(5000, [] {
		std::fflush(stdout);
		std::fflush(stderr);
		::_exit(0);
	});
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	check(window, "real preview window");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 1, "document open");
	const QString docPath = QDir::current().filePath("bomdoc.txt");
	if (qEnvironmentVariableIsSet("PREVIEW_REFUSAL_RESTART"))
		restarted(*window, *tabs);
	else
		setup(*window, *tabs, docPath);
}
void schedule() { QTimer::singleShot(3000, verify); } // let the session restore settle
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
