#pragma once

// Based on the Backup preference page in PowerEditor.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../PowerEditor/src/WinControls/Preference/preference_rc.h"
#include "ui-language.h"

#include <QCheckBox>
#include <QSettings>

namespace NppAbsentFiles
{
inline constexpr char key[] = "Backup/KeepSessionAbsentFileEntries";

inline bool keep(const QSettings &settings)
{
	return settings.value(key, false).toBool();
}

inline QCheckBox *checkBox(QWidget *parent, QSettings &settings)
{
	auto *box = new QCheckBox(NppUiLanguage::dialog("Preference/Backup", IDC_CHECK_KEEPABSENTFILESINSESSION), parent);
	box->setObjectName("keepAbsentFiles");
	box->setChecked(keep(settings));
	QObject::connect(box, &QCheckBox::toggled, box, [&settings](bool enabled) {
		settings.setValue(key, enabled);
	});
	return box;
}
}
