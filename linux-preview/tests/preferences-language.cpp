#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QXmlStreamReader>
#include <cstdio>

namespace
{
struct Page
{
	QString title;
	QHash<int, QString> items;
};
using Pages = QHash<QString, Page>;

void readItem(QXmlStreamReader &xml, Page &page)
{
	const auto attrs = xml.attributes();
	const auto caption = attrs.value("name").toString();
	if (!caption.isEmpty())
		page.items.insert(attrs.value("id").toInt(), caption);
	xml.skipCurrentElement();
}

// Read from the original XML independently of the application's packed resources.
void readPreferences(const QDir &tests, const QString &language, Pages &pages)
{
	QFile file(tests.filePath("../../PowerEditor/installer/nativeLang/" + language + ".xml"));
	if (!file.open(QIODevice::ReadOnly))
		qFatal("Cannot open the reference catalog %s", qPrintable(file.fileName()));
	QXmlStreamReader xml(&file);
	while (!xml.atEnd())
	{
		xml.readNext();
		if (!xml.isStartElement() || xml.name() != u"Preference")
			continue;
		const auto title = xml.attributes().value("title").toString();
		if (!title.isEmpty())
			pages[QString()].title = title;
		while (xml.readNextStartElement())
		{
			if (xml.name() == u"Item")
			{
				readItem(xml, pages[QString()]);
				continue;
			}
			auto &page = pages[xml.name().toString()];
			const auto pageTitle = xml.attributes().value("title").toString();
			if (!pageTitle.isEmpty())
				page.title = pageTitle;
			while (xml.readNextStartElement())
			{
				if (xml.name() == u"Item")
					readItem(xml, page);
				else
					xml.skipCurrentElement();
			}
		}
		if (xml.hasError())
			qFatal("Cannot read Preferences from %s: %s", qPrintable(language), qPrintable(xml.errorString()));
		return;
	}
	// Legacy catalogs may have no Preferences section. The English reference remains.
	if (language == "english" || xml.hasError())
		qFatal("Missing English Preferences or invalid catalog: %s", qPrintable(language));
}

QJsonObject readPortStrings(const QDir &tests, const QString &language)
{
	QFile file(tests.filePath("../translations/" + language + ".json"));
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return QJsonDocument::fromJson(file.readAll()).object();
}

QStringList visibleCaptions(QWidget *page)
{
	QStringList captions;
	auto controls = page->findChildren<QWidget *>();
	controls.prepend(page); // Backup uses a group box as the page itself.
	for (auto *widget : controls)
	{
		if (!widget->isVisible())
			continue;
		if (auto *group = qobject_cast<QGroupBox *>(widget))
			captions.append(group->title());
		else if (auto *box = qobject_cast<QCheckBox *>(widget))
			captions.append(box->text());
		else if (auto *label = qobject_cast<QLabel *>(widget))
			captions.append(label->text());
	}
	captions.sort();
	return captions;
}

void verify(QDialog &dialog)
{
	const auto language = qEnvironmentVariable("NPP_UI_LANGUAGE", "english");
	const QDir tests = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
	Pages reference;
	readPreferences(tests, "english", reference);
	if (language != "english")
		readPreferences(tests, language, reference);
	const auto english = readPortStrings(tests, "english");
	const auto selected = readPortStrings(tests, language);
	const auto port = [&](const QString &key) { return selected.value(key).toString(english.value(key).toString()); };

	struct Category { const char *section; QList<int> ids; };
	const Category pages[] = {
		{"Global", {6123}},
		{"Tabbar", {6125, 6108, 6126, 6109, 6110, 6112, 6115, 6135, 6111}},
		{"Scintillas2", {6521, 6522, 6523}},
		{"Highlighting", {6351, 6352, 6353}},
		{"Backup", {6817, 6309, 6818, 6819, 6821, 6822}},
		{"MultiInstance", {6181, 6182, 6183, 6184}},
		{"MISC", {6361}},
	};
	auto *list = dialog.findChild<QListWidget *>();
	auto *stack = dialog.findChild<QStackedWidget *>();
	auto *close = dialog.findChild<QPushButton *>();
	const auto &root = reference.value(QString());
	if (!list || !stack || !close || !close->isVisible() || close->text() != root.items.value(6001)
		|| dialog.windowTitle() != root.title)
		qFatal("Preferences title, pages or Close button are incorrect for %s", qPrintable(language));
	for (const auto &[section, ids] : pages)
	{
		const auto &expected = reference.value(section);
		const auto categories = list->findItems(expected.title, Qt::MatchExactly);
		if (expected.title.isEmpty() || categories.size() != 1)
			qFatal("Missing or duplicate %s category in %s", section, qPrintable(language));
		list->setCurrentItem(categories.first());
		QCoreApplication::processEvents();
		QStringList captions;
		for (int id : ids)
		{
			if (!expected.items.contains(id))
				qFatal("Missing reference item %s/%d", section, id);
			captions.append(expected.items.value(id));
		}
		if (QLatin1String(section) == QLatin1String("Global"))
		{
			const auto *languages = stack->currentWidget()->findChild<QComboBox *>("uiLanguage");
			if (!languages || !languages->isVisible() || languages->itemText(0) != port("preferences.system-language"))
				qFatal("Missing translated system-language choice for %s", qPrintable(language));
			captions.append(port("preferences.language-restart"));
		}
		captions.sort();
		const auto actual = visibleCaptions(stack->currentWidget());
		if (actual != captions)
			qFatal("%s/%s: expected [%s], found [%s]", qPrintable(language), section,
				qPrintable(captions.join(" | ")), qPrintable(actual.join(" | ")));
	}
	close->click();
	std::printf("PASS %s visible controls on all Preferences pages\n", qPrintable(language));
}

void schedule()
{
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *window = qobject_cast<QMainWindow *>(widget))
				for (auto *action : window->findChildren<QAction *>())
					if (action->data().toInt() == IDM_SETTING_PREFERENCE && action->isEnabled())
					{
						QTimer::singleShot(0, [] {
							auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
							if (!dialog)
								qFatal("Preferences did not open");
							verify(*dialog);
						});
						action->trigger();
						qApp->quit();
						return;
					}
		qFatal("Preferences command is unavailable");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
