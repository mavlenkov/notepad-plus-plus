#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>

namespace {

void check(bool condition, const QString &reason)
{
	if (!condition)
		qFatal("Packaging [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(reason));
}

template <typename Condition>
void waitUntil(Condition done, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!done())
	{
		check(clock.elapsed() < 10000, reason);
		QEventLoop turn;
		QTimer::singleShot(10, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

QByteArray disk(const QString &name)
{
	QFile file(name);
	check(file.open(QIODevice::ReadOnly), "read " + name);
	return file.readAll();
}

QByteArray contents(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

void command(QMainWindow &window, int id)
{
	for (auto *action : window.menuBar()->findChildren<QAction *>())
		if (action->data().toInt() == id)
		{
			action->trigger();
			return;
		}
	qFatal("Packaging: missing menu command %d", id);
}

// File-save dialog driver: accepts both the KDE-native and the Qt dialog by typing
// the target name into the visible line edit and pressing the save button.
void saveDialog(const QString &path)
{
	auto *driver = new QTimer(qApp);
	QObject::connect(driver, &QTimer::timeout, [driver, path] {
		for (auto *widget : QApplication::topLevelWidgets())
		{
			auto *dialog = qobject_cast<QDialog *>(widget);
			if (!dialog || !dialog->isVisible())
				continue;
			const QString kind = QString::fromLatin1(dialog->metaObject()->className());
			if (!kind.contains("FileDialog"))
				continue;
			auto *edit = dialog->findChild<QLineEdit *>();
			if (!edit)
				continue;
			driver->stop();
			edit->setText(path);
			for (auto *button : dialog->findChildren<QPushButton *>())
			{
				const auto label = button->text().remove('&');
				if (label.compare("Save", Qt::CaseInsensitive) == 0 || label.compare("Сохранить", Qt::CaseInsensitive) == 0)
				{
					button->click();
					return;
				}
			}
			return;
		}
	});
	driver->start(150);
}

void installed(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());

	check(QCoreApplication::applicationDirPath().contains("lib/notepad-plus-plus"), "running from the installed libdir");
	bool found = false;
	for (auto *menu : window.menuBar()->findChildren<QMenu *>())
		if (menu->title() == QStringLiteral("XML Tools"))
			found = true;
	check(found, "XML Tools plugin loaded from the installed module");

	const QByteArray original = disk("sample.xml");
	check(contents(editor) == original, "UTF-8 cyrillic document opens decoded");
	check(contents(editor).contains("Кириллица"), "cyrillic content present");

	// Edit, undo, then a real modification and plain save with byte verification.
	editor.send(SCI_REPLACESEL, 0, reinterpret_cast<intptr_t>("XYZ"));
	check(contents(editor).startsWith("XYZ"), "edit applies");
	editor.send(SCI_UNDO);
	check(contents(editor) == original, "undo restores bytes");
	editor.send(SCI_REPLACESEL, 0, reinterpret_cast<intptr_t>("⚠"));
	const QByteArray modified = contents(editor);
	qInfo() << "STEP save";
	command(window, IDM_FILE_SAVE);
	waitUntil([&] { return disk("sample.xml") == modified; }, "plain save writes exact bytes");

	// Save as: a copy is written to the new path through the file-save dialog.
	const QString copyPath = QDir::current().absoluteFilePath(QStringLiteral("копия.xml"));
	qInfo() << "STEP saveas";
	saveDialog(copyPath);
	command(window, IDM_FILE_SAVEAS);
	waitUntil([&] { return QFile::exists(copyPath); }, "save-as writes the copy");
	qInfo() << "STEP copycheck";
	check(disk(copyPath) == modified, "save-as copy has exact bytes");

	// XML Tools runs on the installed module.
	for (auto *menu : window.menuBar()->findChildren<QMenu *>())
		if (menu->title() == QStringLiteral("XML Tools"))
			for (auto *action : menu->actions())
				if (action->text() == QStringLiteral("Linearize"))
					action->trigger();
	QApplication::processEvents();
	check(contents(editor).count("\r\n") <= 1 && !contents(editor).mid(0, contents(editor).size() - 2).contains("\r\n"),
		"linearize from the installed plugin collapses the document");
	editor.send(SCI_UNDO);
	check(contents(editor) == modified, "undo after linearize returns to the saved state");
}

void bombed(QMainWindow &window)
{
	auto &tabs = *window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	auto &editor = *static_cast<ScintillaEditBase *>(tabs.currentWidget());
	const QByteArray body = disk("bom.xml").mid(3);
	check(contents(editor) == body, "BOM is stripped and CRLF content decoded");
	check(editor.send(SCI_GETEOLMODE) == SC_EOL_CRLF, "CRLF line endings detected");
	qInfo().noquote() << "EOL" << editor.send(SCI_GETEOLMODE);
}

void schedule()
{
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (!stage.startsWith("packaging-"))
		return;
	QTimer::singleShot(0, [stage] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [stage, ready] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
					if (!tabs || tabs->count() < 1)
						return;
					ready->stop();
					if (stage == "packaging-installed")
						installed(*window);
					else if (stage == "packaging-bom")
						bombed(*window);
					else
						qFatal("Packaging: unknown stage %s", stage.constData());
					QApplication::processEvents();
					QCoreApplication::exit(0);
					return;
				}
		});
		ready->start(30);
	});
}
}

Q_COREAPP_STARTUP_FUNCTION(schedule)
