#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QResource>
#include <QSettings>

namespace NppUiLanguage
{
inline constexpr auto setting = "Application/UiLanguage";

inline QJsonObject read(const QString &name)
{
	QFile file(":/npp/languages/" + name + ".json");
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return QJsonDocument::fromJson(file.readAll()).object();
}

struct Catalog
{
	QJsonObject languages, english, selected;
	QString id;
	bool ready = false;

	Catalog()
	{
		const auto path = qEnvironmentVariable("NPP_UI_CATALOGS",
			QDir(QCoreApplication::applicationDirPath()).filePath("ui-languages.rcc"));
		if (!QResource::registerResource(path))
			return;
		const auto index = read("languages");
		languages = index.value("languages").toObject();
		const auto codes = index.value("codes").toObject();
		const QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
		const auto requested = qEnvironmentVariable("NPP_UI_LANGUAGE", prefs.value(setting).toString());
		if (languages.contains(requested))
			id = requested;
		else
		{
			const auto candidates = requested.isEmpty() ? QLocale::system().uiLanguages() : QStringList{requested};
			for (QString tag : candidates)
			{
				tag = tag.toLower().replace('_', '-');
				const QString territory = QLocale(tag).name().toLower().replace('_', '-');
				for (const auto &code : {tag, territory, tag.section('-', 0, 0)})
					if (languages.contains(codes.value(code).toString()))
					{
						id = codes.value(code).toString();
						break;
					}
				if (!id.isEmpty())
					break;
			}
		}
		if (id.isEmpty())
			id = "english";
		english = read("english");
		selected = id == "english" ? english : read(id);
		ready = !selected.isEmpty() && !english.isEmpty();
	}

	QString lookup(const QString &key, const QString &fallback) const
	{
		const auto entry = selected.value(key);
		return entry.isString() ? entry.toString() : english.value(key).toString(fallback);
	}
};

inline const Catalog &catalog()
{
	static const Catalog current;
	return current;
}

inline QString menu(const char *section, const QString &key, const QString &fallback = {})
{
	return catalog().lookup(QStringLiteral("menu/") + section + '/' + key, fallback);
}

inline QString attribute(const char *section, const char *name, const QString &fallback = {})
{
	return catalog().lookup(QStringLiteral("dialog/") + section + "/@" + name, fallback);
}

inline QString dialog(const char *section, int id, const QString &fallback = {})
{
	return catalog().lookup(QStringLiteral("dialog/") + section + '/' + QString::number(id), fallback);
}

inline QString misc(const char *key, const QString &fallback = {})
{
	return catalog().lookup(QStringLiteral("misc/") + key, fallback);
}

inline QString message(const char *key, const char *name, const QString &fallback = {})
{
	return catalog().lookup(QStringLiteral("message/") + key + '/' + name, fallback);
}

inline QString port(const char *key)
{
	return catalog().lookup(QStringLiteral("port/") + key, {});
}
}
