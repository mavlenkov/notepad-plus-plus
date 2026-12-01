#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QMainWindow>
#include <QSettings>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <cstdio>

namespace {
void require(bool ok, const char *description)
{
	if (!ok)
		qFatal("Window order session: %s", description);
}

void command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id && action->isEnabled())
		{
			action->trigger();
			QApplication::processEvents();
			return;
		}
	qFatal("Missing windows command %d", id);
}

void checkDate(QMainWindow &window, int count, const QString &backupDate)
{
	QTimer::singleShot(0, [=] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		require(dialog, "Windows dialog opened");
		const auto *table = dialog->findChild<QAbstractItemView *>("windowsList");
		require(table && table->model()->rowCount() == count, "only the current view is listed");
		const auto *model = table->model();
		bool foundDraft = false;
		for (int row = 0; row < count; ++row)
		{
			const auto name = model->index(row, 0).data().toString();
			const auto date = model->index(row, 4).data().toString();
			if (name == "new 1*")
			{
				require(date == backupDate, "draft and clone display their committed backup mtime");
				foundDraft = true;
			}
			else
				require(date == QFileInfo(name).lastModified().toString("yyyy-MM-dd HH:mm:ss"), "named buffer displays original file mtime");
		}
		require(foundDraft, "draft listed");
		dialog->accept();
	});
	command(window, IDM_WINDOW_WINDOWS);
}

void waitForBackupInDialog(QMainWindow &window, const QDir &session)
{
	QTimer timer;
	QObject::connect(&timer, &QTimer::timeout, [&] {
		const auto copies = session.entryInfoList({"buffer-*.utf8"}, QDir::Files);
		if (copies.isEmpty())
			return;
		timer.stop();
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		require(dialog, "dialog remains open when automatic backup runs");
		auto *list = dialog->findChild<QTreeWidget *>("windowsList");
		auto *header = list->header();
		const QPoint point(header->sectionViewportPosition(4) + header->sectionSize(4) / 2, header->height() / 2);
		QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier, point);
		auto *draft = list->topLevelItem(list->topLevelItemCount() - 1);
		require(draft->text(0) == "new 1*" && draft->text(4) == copies.first().lastModified().toString("yyyy-MM-dd HH:mm:ss"),
			"sorting by date sees a backup written after opening the dialog");
		dialog->accept();
	});
	require(session.entryList({"buffer-*.utf8"}, QDir::Files).isEmpty(), "draft has no backup before the dialog opens");
	timer.start(25);
	command(window, IDM_WINDOW_WINDOWS);
}

void verify(QMainWindow &window)
{
	auto *main = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
	require(main && sub, "both tab bars present");
	const bool restored = qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART");
	const QSettings settings(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	const QDir session(QFileInfo(settings.fileName()).dir().filePath("session"));
	if (!restored)
	{
		command(window, IDM_FILE_NEW);
		auto *draft = static_cast<ScintillaEditBase *>(main->currentWidget());
		draft->sends(SCI_ADDTEXT, 5, "draft");
		waitForBackupInDialog(window, session);
		command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	}
	require(main->count() == 3 && sub->count() == 1, "two files and a draft cloned into the second view");
	const auto copies = session.entryInfoList({"buffer-*.utf8"}, QDir::Files);
	require(copies.size() == 1, "one physical snapshot backs the two copies");
	const auto date = copies.first().lastModified().toString("yyyy-MM-dd HH:mm:ss");
	checkDate(window, 1, date);
	command(window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
	if (!restored)
		command(window, IDM_WINDOW_SORT_FD_DSC);
	require(main->tabText(0).contains("new 1") && main->tabText(1) == "second.txt" && main->tabText(2) == "unicode.txt",
		"date order includes 100-nanosecond differences and survives restart");
	require(main->currentIndex() == 0, "the original draft stays active when moved");
	checkDate(window, 3, date);
	command(window, IDM_VIEW_SWITCHTO_OTHER_VIEW);
	require(window.close(), "normal session close");
	std::printf("PASS %s sorted tabs, 100-nanosecond file dates and a shared draft backup in both views\n",
		restored ? "restored" : "live");
}

void schedule()
{
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
			{
				verify(*window);
				qApp->quit();
				return;
			}
		qFatal("Window order session: missing main window");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
