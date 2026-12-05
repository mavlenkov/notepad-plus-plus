#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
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
	QHash<int, QHash<int, QString>> combos;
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

void readCombo(QXmlStreamReader &xml, Page &page)
{
	auto &captions = page.combos[xml.attributes().value("id").toInt()];
	int index = 0;
	while (xml.readNextStartElement())
	{
		if (xml.name() == u"Element")
		{
			const auto value = xml.attributes().value("name");
			if (!value.isEmpty())
				captions[index] = value.toString();
			++index;
		}
		xml.skipCurrentElement();
	}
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
				else if (xml.name() == u"ComboBox")
					readCombo(xml, page);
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
		else if (auto *radio = qobject_cast<QRadioButton *>(widget); radio && !radio->text().isEmpty())
			captions.append(radio->text());
		else if (auto *label = qobject_cast<QLabel *>(widget))
		{
			// The live date-time preview carries a changing formatted value,
			// not a localized caption; it is proven strictly per page instead.
			if (label->objectName() == QLatin1String("dateTimePreview"))
				continue;
			captions.append(label->text());
		}
	}
	captions.sort();
	return captions;
}

void checkDetection(QWidget *page, const Page &reference)
{
	auto *group = page->findChild<QGroupBox *>("fileDetectionGroup");
	auto *scope = page->findChild<QComboBox *>("fileDetectionScope");
	auto *quiet = page->findChild<QCheckBox *>("fileDetectionSilent");
	auto *end = page->findChild<QCheckBox *>("fileDetectionGoToEnd");
	if (!group || !scope || !quiet || !end || !scope->isVisible() || scope->count() != 3 ||
		scope->accessibleName() != group->title() || group->layout()->indexOf(scope) != 0 ||
		group->layout()->indexOf(quiet) != 1 || group->layout()->indexOf(end) != 2)
		qFatal("File status controls or their order differ from Preferences/MISC");
	for (int i = 0; i < scope->count(); ++i)
		if (scope->itemText(i).isEmpty() || scope->itemText(i) != reference.combos.value(6347).value(i))
			qFatal("Wrong caption for file detection choice %d", i);

	const int stage = qEnvironmentVariableIntValue("PREVIEW_FILE_DETECTION_STAGE");
	if (!stage)
		return;
	QSettings settings(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	auto state = [&](int index, bool silent, bool atEnd, const char *token) {
		const bool enabled = index != 2;
		if (scope->currentIndex() != index || quiet->isEnabled() != enabled || end->isEnabled() != enabled ||
			quiet->isChecked() != silent || end->isChecked() != atEnd ||
			settings.value("File/Auto-detection", "yes").toString() != QLatin1String(token))
			qFatal("File detection stage %d expected index %d, checks %d/%d, config %s", stage, index, silent, atEnd, token);
	};
	switch (stage)
	{
		case 1:
			state(0, false, false, "yes");
			quiet->click();
			state(0, true, false, "auto");
			end->click();
			state(0, true, true, "autoUpdate2End");
			quiet->click();
			state(0, false, true, "Update2End");
			scope->setCurrentIndex(1);
			state(1, false, true, "Update2EndOld");
			end->click();
			state(1, false, false, "yesOld");
			quiet->click();
			state(1, true, false, "autoOld");
			end->click();
			state(1, true, true, "autoUpdate2EndOld");
			break;
		case 2:
			state(1, true, true, "autoUpdate2EndOld");
			scope->setCurrentIndex(2);
			state(2, true, true, "no");
			scope->setCurrentIndex(0);
			state(0, true, true, "autoUpdate2End");
			scope->setCurrentIndex(2);
			break;
		case 3:
			state(2, false, false, "no");
			scope->setCurrentIndex(0);
			end->click();
			state(0, false, true, "Update2End");
			break;
		case 4:
			state(0, false, true, "Update2End");
			break;
		default:
			qFatal("Unexpected file detection test stage %d", stage);
	}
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
		{"NewDoc", {6419, 6401, 6402, 6403, 6404, 6405, 6406, 6407, 6420, 6408, 6409, 6410, 6411, 6432, 6433}},
		{"DefaultDir", {6431}},
		{"Highlighting", {6351, 6352, 6353}},
		{"Searching", {6903, 6913, 6917}},
		{"Backup", {6817, 6309, 6818, 6819, 6821, 6822, 6825}},
		{"MultiInstance", {6171, 6172, 6175, 6181, 6182, 6183, 6184, 6185, 6186, 6187, 6188, 6189}},
		{"AutoCompletion", {6807, 6808, 6809, 6810, 6816, 6869, 6870, 6871, 6824, 6811, 6813, 6872, 6815}},
		{"MISC", {6312, 6313, 6325, 6337, 6361, 6366}},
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
		if (QLatin1String(section) == QLatin1String("MultiInstance"))
		{
			captions.append(QStringLiteral("yyyy-MM-dd HH:mm:ss\nH:m d/M/yyyy\nMMM d, yyyy  tt h:m"));
			captions.append(QStringLiteral("1985-10-26 16:24:42\n16:24 26/10/1985\nOct 26, 1985  PM 4:24"));
			auto *edit = stack->currentWidget()->findChild<QLineEdit *>("dateTimeFormat");
			auto *preview = stack->currentWidget()->findChild<QLabel *>("dateTimePreview");
			auto *reverse = stack->currentWidget()->findChild<QCheckBox *>("dateTimeReverse");
			if (!edit || !preview || !reverse || !edit->isVisible() || !preview->isVisible() || !reverse->isVisible())
				qFatal("Missing visible date-time controls in %s", qPrintable(language));
			if (preview->text().isEmpty())
				qFatal("Empty date-time preview in %s", qPrintable(language));
			const QString originalFormat = edit->text();
			edit->setText(QStringLiteral("'FIXED'"));
			if (preview->text() != QStringLiteral("FIXED"))
				qFatal("Quoted literal must preview verbatim in %s, got [%s]", qPrintable(language), qPrintable(preview->text()));
			edit->setText(QStringLiteral("yyyy"));
			if (preview->text() != QDateTime::currentDateTime().toString(QStringLiteral("yyyy")))
				qFatal("Year-only format must preview the current year in %s, got [%s]", qPrintable(language), qPrintable(preview->text()));
			edit->setText(originalFormat);
		}
		if (QLatin1String(section) == QLatin1String("MISC"))
			checkDetection(stack->currentWidget(), expected);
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
						if (qEnvironmentVariableIntValue("PREVIEW_FILE_DETECTION_STAGE") == 2)
						{
							QTimer::singleShot(0, [] {
								auto *reopened = qobject_cast<QDialog *>(QApplication::activeModalWidget());
								auto *scope = reopened ? reopened->findChild<QComboBox *>("fileDetectionScope") : nullptr;
								if (!scope || !scope->isVisible() || scope->currentIndex() != 2)
									qFatal("Reopening Preferences lost the disabled file detection scope");
								for (const char *name : {"fileDetectionSilent", "fileDetectionGoToEnd"})
								{
									auto *box = reopened->findChild<QCheckBox *>(name);
									if (!box || box->isEnabled() || !box->isChecked())
										qFatal("Reopening Preferences lost the inactive check marks before restart");
								}
								reopened->accept();
							});
							action->trigger();
						}
						qApp->quit();
						return;
					}
		qFatal("Preferences command is unavailable");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
