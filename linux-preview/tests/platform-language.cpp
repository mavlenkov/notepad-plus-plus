#include "../ui-language.h"
#include "menuCmdID.h"
#include "ScintillaEditBase.h"
#include <QAction>
#include <QApplication>
#include <QFileDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLibraryInfo>
#include <QMainWindow>
#include <QMessageBox>
#include <QPluginLoader>
#include <QPointer>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace {
bool hasKdeTranslations()
{
	const QDir plugins(QLibraryInfo::path(QLibraryInfo::PluginsPath) + "/platformthemes");
	for (const auto &file : plugins.entryInfoList(QDir::Files))
	{
		const auto metadata = QPluginLoader(file.absoluteFilePath()).metaData().value("MetaData").toObject();
		if (metadata.value("Keys").toArray().contains("kde"))
			return !QStandardPaths::locate(QStandardPaths::GenericDataLocation, "locale/ru/LC_MESSAGES/kwidgetsaddons6_qt.qm").isEmpty()
				&& !QStandardPaths::locate(QStandardPaths::GenericDataLocation, "locale/ru/LC_MESSAGES/kio6.mo").isEmpty();
	}
	return false;
}

void verifyDirtyReload()
{
	QMainWindow *window = nullptr;
	for (auto *top : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(top))
			window = main;
	if (!window || !window->windowFilePath().endsWith("/second.txt"))
		qFatal("The named file for the reload test is missing");
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	auto *page = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	const QByteArray edit("unsaved through Enter");
	page->sends(SCI_APPENDTEXT, edit.size(), edit.constData());
	for (auto *action : window->findChildren<QAction *>())
		if (action->data().toInt() == IDM_FILE_RELOAD && action->isEnabled())
		{
			QTimer::singleShot(30, [] {
				auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
				QPointer<QWidget> focus = QApplication::focusWidget();
				if (!message || !focus || (focus != message && !message->isAncestorOf(focus)))
					qFatal("Keyboard focus did not reach the reload question");
				QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
				QApplication::sendEvent(focus, &press);
				QKeyEvent release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
				if (focus)
					QApplication::sendEvent(focus, &release);
			});
			action->trigger();
			const QByteArray text(reinterpret_cast<const char *>(page->send(SCI_GETCHARACTERPOINTER)), page->send(SCI_GETLENGTH));
			if (text != edit || !page->send(SCI_GETMODIFY) || !window->isWindowModified())
				qFatal("Enter in KDE's reload question discarded the unsaved edit");
			page->send(SCI_UNDO);
			return;
		}
	qFatal("File > Reload is unavailable");
}

void verify()
{
	if (!hasKdeTranslations())
	{
		std::puts("SKIP KDE platform theme or its Russian translation catalogs unavailable");
		qApp->quit();
		return;
	}
	const bool ru = qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian";
	const QString cancel = ru ? "Отмена" : "Cancel", open = ru ? "Открыть" : "Open";
	QMessageBox box(QMessageBox::Question, {}, {}, QMessageBox::Ok | QMessageBox::Cancel);
	if (NppUiLanguage::plainCaption(box.button(QMessageBox::Cancel)->text()) != cancel)
		qFatal("Wrong standard Cancel button: %s", qPrintable(box.button(QMessageBox::Cancel)->text()));

	verifyDirtyReload();
	QFileDialog chooser;
	chooser.open();
	QApplication::processEvents();
	for (auto *top : QApplication::topLevelWidgets())
		if (top->isVisible())
			for (auto *part : top->findChildren<QWidget *>())
				if (part->inherits("KFileWidget"))
				{
					QStringList buttons;
					for (auto *button : top->findChildren<QPushButton *>())
						if (button->isVisible())
							buttons.append(NppUiLanguage::plainCaption(button->text()));
					if (!buttons.contains(open) || !buttons.contains(cancel))
						qFatal("Wrong native KDE buttons: %s", qPrintable(buttons.join(", ")));
					std::printf("PASS %s standard buttons, safe Enter on dirty reload and native KDE file chooser\n", ru ? "Russian" : "English");
					chooser.reject();
					qApp->quit();
					return;
				}
	qFatal("The installed KDE platform theme did not display a KFileWidget");
}

void schedule()
{
	qunsetenv("LD_PRELOAD"); // KIO helpers must not start another probe.
	QTimer::singleShot(0, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
