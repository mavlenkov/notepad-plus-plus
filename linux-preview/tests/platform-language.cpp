#include "../ui-language.h"
#include <QApplication>
#include <QFileDialog>
#include <QJsonArray>
#include <QLibraryInfo>
#include <QMessageBox>
#include <QPluginLoader>
#include <QPushButton>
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
					std::printf("PASS %s standard buttons and native KDE file chooser\n", ru ? "Russian" : "English");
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
