#include "menuCmdID.h"
#include "ScintillaEditBase.h"
#include <QAction>
#include <QApplication>
#include <QFileDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace {
void require(bool ok, const char *message)
{
	if (!ok)
		qFatal("File dialog language: %s", message);
}

void command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id && action->isEnabled())
		{
			action->trigger();
			return;
		}
	qFatal("Missing command %d", id);
}

void verify(QMainWindow &window)
{
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	const QString filename = QStringLiteral("отчёт & %1 $STR_REPLACE$.txt");
	const QString path = QDir::current().filePath(filename);
	QFile file(path);
	require(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "create named document");
	file.close();

	QTimer::singleShot(0, [&] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		require(dialog && dialog->windowTitle() == (ru ? "Открыть" : "Open"), "Open caption");
		dialog->selectFile(path);
		QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
	});
	command(window, IDM_FILE_OPEN);
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	require(tabs && window.windowFilePath() == path, "opened original path");
	auto edit = [&] { static_cast<ScintillaEditBase *>(tabs->currentWidget())->sends(SCI_APPENDTEXT, 1, "x"); };
	edit();

	QTimer::singleShot(0, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		require(box && box->windowTitle() == (ru ? "Сохранение..." : "Save"), "close confirmation title");
		const QString question = ru ? "Сохранить файл \"%1\" ?" : "Save file \"%1\" ?";
		require(box->text() == question.arg(filename) && box->informativeText() == path, "verbatim name and path");
		require(box->escapeButton()->text() == (ru ? "&Отмена" : "&Cancel"), "close confirmation buttons");
		box->escapeButton()->click();
	});
	command(window, IDM_FILE_CLOSE);

	QTimer::singleShot(0, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		require(box && box->windowTitle() == (ru ? "Перезагрузка" : "Reload"), "reload caption");
		require(box->text().contains(ru ? "изменения" : "changes made in Notepad++"), "reload question");
		box->button(QMessageBox::No)->click();
	});
	command(window, IDM_FILE_RELOAD);

	require(file.open(QIODevice::Append) && file.write("disk") == 4, "external edit");
	file.close();
	QTimer::singleShot(0, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		require(box && box->windowTitle() == (ru ? "Файл изменился на диске" : "File changed on disk"), "overwrite caption");
		require(box->text().contains(ru ? "другой программой" : "Another program") && box->informativeText() == path, "overwrite question");
		box->button(QMessageBox::No)->click();
	});
	command(window, IDM_FILE_SAVE);
	require(file.open(QIODevice::ReadOnly) && file.readAll() == "disk", "declined overwrite preserves external edit");
	file.close();

	command(window, IDM_FILE_NEW);
	edit();
	QTimer::singleShot(0, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		require(box && box->windowTitle() == (ru ? "Подтверждение - Сохранить Все" : "Save All Confirmation"), "Save All caption");
		require(box->text().contains(ru ? "\n\nВыберите" : "\n\nChoose"), "Save All keeps the explanation on a separate paragraph");
		require(box->escapeButton()->text() == (ru ? "&Нет" : "&No"), "Save All buttons");
		box->escapeButton()->click();
	});
	command(window, IDM_FILE_SAVEALL);
	QTimer::singleShot(0, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		require(box, "close multiple modified tabs");
		for (auto *button : box->buttons())
			if (box->buttonRole(button) == QMessageBox::NoRole)
			{
				require(button->text() == (ru ? "Н&ет, для всех" : "N&o to all"), "discard all confirmation");
				button->click();
				return;
			}
		qFatal("Missing No to all");
	});
	command(window, IDM_FILE_CLOSEALL);
	std::printf("PASS %s Open, Save All, reload, overwrite and unsaved close with literal filename\n", ru ? "russian" : "english");
	qApp->quit();
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
			{
				verify(*window);
				return;
			}
		qFatal("Editor window is missing");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
