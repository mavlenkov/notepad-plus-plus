#pragma once

// Port of the Auto-Completion preference subpage: IDD_PREFERENCE_SUB_AUTOCOMPLETION
// of PowerEditor/src/WinControls/Preference/preference.rc with the persistence
// semantics of preferenceDlg.cpp and Parameters.cpp, writing the same ini keys
// the completion engine reads. The Auto-Insert group of the original page is a
// separate behaviour (matched character pairs) and is listed in PORTING.md.
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QCheckBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ui-language.h"

namespace NppAutoCompletionPreferences
{
inline QString caption(int id) { return NppUiLanguage::dialog("Preference/AutoCompletion", id); }

inline QWidget *page(QWidget *parent, QSettings &prefs)
{
	auto *widget = new QWidget(parent);
	auto *layout = new QVBoxLayout(widget);

	auto *box = new QGroupBox(caption(6807), widget); // the Auto-Completion group title
	box->setAlignment(Qt::AlignHCenter);
	auto *grid = new QVBoxLayout(box);

	// Enable auto-completion on each input: the port keeps the radio choice when
	// the feature is switched off, instead of losing it like the single upstream
	// autoCAction value; the effective behaviour matches the original.
	const QString enabledKey = QStringLiteral("AutoCompletion/enabled");
	const QString actionKey = QStringLiteral("AutoCompletion/autoCAction");
	const bool enabled = prefs.value(enabledKey, true).toBool();
	const int action = prefs.value(actionKey, 3).toInt();

	auto *enable = new QCheckBox(caption(6808), box);
	enable->setObjectName(QStringLiteral("autocEnable"));
	enable->setChecked(enabled);
	grid->addWidget(enable);

	auto *indent = new QVBoxLayout;
	indent->setContentsMargins(20, 0, 0, 0);
	auto *func = new QRadioButton(caption(6809), box);
	func->setObjectName(QStringLiteral("autocFunc"));
	auto *word = new QRadioButton(caption(6810), box);
	word->setObjectName(QStringLiteral("autocWord"));
	auto *both = new QRadioButton(caption(6816), box);
	both->setObjectName(QStringLiteral("autocBoth"));
	func->setChecked(action == 1 || (action != 2 && action != 3));
	word->setChecked(action == 2);
	both->setChecked(action == 3);
	indent->addWidget(func);
	indent->addWidget(word);
	indent->addWidget(both);
	grid->addLayout(indent);
	const auto radios = {func, word, both};
	for (auto *radio : radios)
		radio->setEnabled(enabled);
	const auto saveMode = [&prefs, func, word, both] {
		prefs.setValue(QStringLiteral("AutoCompletion/autoCAction"), func->isChecked() ? 1 : word->isChecked() ? 2 : 3);
	};
	for (auto *radio : radios)
		QObject::connect(radio, &QRadioButton::toggled, box, saveMode);
	QObject::connect(enable, &QCheckBox::toggled, box, [&prefs, enabledKey, func, word, both](bool checked) {
		prefs.setValue(enabledKey, checked);
		for (auto *radio : {func, word, both})
			radio->setEnabled(checked);
	});

	// From the Nth character: spinbox 1..9 like the upstream slider range.
	auto *fromRow = new QHBoxLayout;
	auto *fromLabel = new QLabel(caption(6811), box);
	auto *threshold = new QSpinBox(box);
	threshold->setObjectName(QStringLiteral("autocFromLen"));
	threshold->setRange(1, 9);
	threshold->setValue(std::clamp(prefs.value(QStringLiteral("AutoCompletion/triggerFromNbChar"), 1).toInt(), 1, 9));
	fromLabel->setBuddy(threshold);
	auto *thChar = new QLabel(caption(6813), box);
	fromRow->addStretch();
	fromRow->addWidget(fromLabel);
	fromRow->addWidget(threshold);
	fromRow->addWidget(thChar);
	grid->addLayout(fromRow);
	QObject::connect(threshold, &QSpinBox::valueChanged, box, [&prefs](int value) {
		prefs.setValue(QStringLiteral("AutoCompletion/triggerFromNbChar"), value);
	});

	auto *brief = new QCheckBox(caption(6872), box);
	brief->setObjectName(QStringLiteral("autocBrief"));
	brief->setChecked(prefs.value(QStringLiteral("AutoCompletion/autoCBrief"), false).toBool());
	grid->addWidget(brief);
	QObject::connect(brief, &QCheckBox::toggled, box, [&prefs](bool checked) {
		prefs.setValue(QStringLiteral("AutoCompletion/autoCBrief"), checked);
	});

	auto *hint = new QCheckBox(caption(6815), box);
	hint->setObjectName(QStringLiteral("autocFuncParams"));
	hint->setChecked(prefs.value(QStringLiteral("AutoCompletion/funcParams"), true).toBool());
	grid->addWidget(hint);
	QObject::connect(hint, &QCheckBox::toggled, box, [&prefs](bool checked) {
		prefs.setValue(QStringLiteral("AutoCompletion/funcParams"), checked);
	});

	auto *insertBox = new QGroupBox(caption(6869), box); // Insert Selection
	insertBox->setAlignment(Qt::AlignHCenter);
	auto *insertLayout = new QVBoxLayout(insertBox);
	auto *tab = new QCheckBox(caption(6870), insertBox);
	tab->setObjectName(QStringLiteral("autocUseTab"));
	tab->setChecked(prefs.value(QStringLiteral("AutoCompletion/insertSelectedItemUseTAB"), true).toBool());
	auto *enter = new QCheckBox(caption(6871), insertBox);
	enter->setObjectName(QStringLiteral("autocUseEnter"));
	enter->setChecked(prefs.value(QStringLiteral("AutoCompletion/insertSelectedItemUseENTER"), true).toBool());
	insertLayout->addWidget(tab);
	insertLayout->addWidget(enter);
	QObject::connect(tab, &QCheckBox::toggled, insertBox, [&prefs](bool checked) {
		prefs.setValue(QStringLiteral("AutoCompletion/insertSelectedItemUseTAB"), checked);
	});
	QObject::connect(enter, &QCheckBox::toggled, insertBox, [&prefs](bool checked) {
		prefs.setValue(QStringLiteral("AutoCompletion/insertSelectedItemUseENTER"), checked);
	});

	auto *numbers = new QCheckBox(caption(6824), box);
	numbers->setObjectName(QStringLiteral("autocIgnoreNumbers"));
	numbers->setChecked(prefs.value(QStringLiteral("AutoCompletion/autoCIgnoreNumbers"), true).toBool());

	auto *bottom = new QHBoxLayout;
	bottom->addWidget(insertBox);
	bottom->addWidget(numbers);
	bottom->addStretch();
	grid->addLayout(bottom);

	layout->addWidget(box);
	layout->addStretch();
	return widget;
}
}
