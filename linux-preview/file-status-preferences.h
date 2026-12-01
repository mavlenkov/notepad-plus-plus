#pragma once

// Based on the MISC preference page and Auto-detection setting in PowerEditor.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../PowerEditor/src/WinControls/Preference/preference_rc.h"
#include "ui-language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QSettings>
#include <QVBoxLayout>

namespace NppFileDetection
{
enum class Scope { Disabled, Current, All };

namespace Detail
{
inline constexpr char key[] = "File/Auto-detection";
inline constexpr char lastChecks[] = "nppFileDetectionLastChecks";
enum Flag { Silent = 1, GoToEnd = 2 };
// The "Old" suffix in Notepad++'s config.xml selects all open files.
inline constexpr const char *modes[]{"yes", "auto", "Update2End", "autoUpdate2End"};

struct Options
{
	Scope scope;
	int flags;
};

inline Options read(const QSettings &settings)
{
	auto value = settings.value(key, QStringLiteral("yes")).toString();
	const bool all = value.endsWith(QLatin1String("Old"));
	if (all)
		value.chop(3);
	for (int flags = 0; flags < 4; ++flags)
		if (value == QLatin1String(modes[flags]))
			return {all ? Scope::All : Scope::Current, flags};
	return {Scope::Disabled, 0};
}
}

inline Scope scope(const QSettings &settings) { return Detail::read(settings).scope; }
inline bool silent(const QSettings &settings) { return Detail::read(settings).flags & Detail::Silent; }
inline bool goToEnd(const QSettings &settings) { return Detail::read(settings).flags & Detail::GoToEnd; }

inline QGroupBox *group(QWidget *parent, QSettings &settings)
{
	constexpr auto section = "Preference/MISC";
	auto *box = new QGroupBox(NppUiLanguage::dialog(section, IDC_FILEAUTODETECTION_STATIC), parent);
	box->setObjectName("fileDetectionGroup");
	box->setAlignment(Qt::AlignHCenter);
	auto *layout = new QVBoxLayout(box);
	auto *choice = new QComboBox(box);
	choice->setObjectName("fileDetectionScope");
	choice->setAccessibleName(box->title());
	for (auto mode : {Scope::Current, Scope::All, Scope::Disabled})
		choice->addItem(NppUiLanguage::combo(section, IDC_COMBO_FILEUPDATECHOICE, choice->count()), static_cast<int>(mode));
	layout->addWidget(choice);
	auto *quiet = new QCheckBox(NppUiLanguage::dialog(section, IDC_CHECK_UPDATESILENTLY), box);
	quiet->setObjectName("fileDetectionSilent");
	layout->addWidget(quiet);
	auto *end = new QCheckBox(NppUiLanguage::dialog(section, IDC_CHECK_UPDATEGOTOEOF), box);
	end->setObjectName("fileDetectionGoToEnd");
	layout->addWidget(end);

	const auto options = Detail::read(settings);
	const bool enabled = options.scope != Scope::Disabled;
	// The original keeps the check marks when hiding Preferences until the process exits.
	const int checks = enabled ? options.flags : settings.property(Detail::lastChecks).toInt();
	choice->setCurrentIndex(choice->findData(static_cast<int>(options.scope)));
	quiet->setChecked(checks & Detail::Silent);
	end->setChecked(checks & Detail::GoToEnd);
	quiet->setEnabled(enabled);
	end->setEnabled(enabled);
	const auto update = [&settings, choice, quiet, end] {
		const auto scope = static_cast<Scope>(choice->currentData().toInt());
		const bool enabled = scope != Scope::Disabled;
		quiet->setEnabled(enabled);
		end->setEnabled(enabled);
		const int flags = (quiet->isChecked() ? Detail::Silent : 0) | (end->isChecked() ? Detail::GoToEnd : 0);
		settings.setProperty(Detail::lastChecks, flags);
		QString value = enabled ? QString::fromLatin1(Detail::modes[flags]) : QStringLiteral("no");
		if (scope == Scope::All)
			value += QLatin1String("Old");
		settings.setValue(Detail::key, value);
	};
	QObject::connect(choice, &QComboBox::currentIndexChanged, box, update);
	QObject::connect(quiet, &QCheckBox::toggled, box, update);
	QObject::connect(end, &QCheckBox::toggled, box, update);
	return box;
}
}
