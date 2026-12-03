#pragma once

// Port of the Print preference subpage: IDD_PREFERENCE_SUB_PRINT of
// PowerEditor/src/WinControls/Preference/preference.rc with the control layout
// and persistence of preferenceDlg.cpp, writing the same ini group the print
// pipeline reads. Variable insertion follows the upstream Variable list of
// Printer.cpp. SPDX-License-Identifier: GPL-3.0-or-later

#include "../PowerEditor/src/WinControls/Preference/preference_rc.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QEvent>
#include <QApplication>
#include <QButtonGroup>

namespace NppPrintPreferences
{
inline QString caption(int id) { return NppUiLanguage::dialog("Preference/Print", id); }

// One header/footer row: three part edits plus font controls, like the
// IDC_EDIT_HL/HM/HR + IDC_COMBO_HFONTNAME/HSIZE layout of preference.rc.
struct PartRow
{
	QLineEdit *left, *middle, *right;
};

inline QWidget *partGroup(QWidget *parent, QSettings &prefs, int titleId, int leftId, int middleId, int rightId,
	int boldId, int italicId, const QString &prefix, QList<QLineEdit *> *tracked)
{
	auto *box = new QGroupBox(caption(titleId), parent);
	box->setAlignment(Qt::AlignHCenter);
	auto *grid = new QGridLayout(box);
	const auto row = [&](int id, const QString &key, int y) {
		auto *label = new QLabel(caption(id), box);
		auto *edit = new QLineEdit(prefs.value(QStringLiteral("Print/") + key).toString(), box);
		edit->setObjectName(prefix + key);
		label->setBuddy(edit);
		grid->addWidget(label, y, 0);
		grid->addWidget(edit, y, 1, 1, 3);
		if (tracked)
			tracked->append(edit);
		QObject::connect(edit, &QLineEdit::textChanged, box, [&prefs, key](const QString &text) {
			prefs.setValue(QStringLiteral("Print/") + key, text);
		});
		return edit;
	};
	row(leftId, prefix + QStringLiteral("Left"), 0);
	row(middleId, prefix + QStringLiteral("Middle"), 1);
	row(rightId, prefix + QStringLiteral("Right"), 2);
	auto *fonts = new QFontComboBox(box);
	fonts->setObjectName(prefix + QStringLiteral("Font"));
	fonts->setEditable(false);
	const QString savedName = prefs.value(QStringLiteral("Print/") + prefix + QStringLiteral("FontName")).toString();
	if (!savedName.isEmpty())
		fonts->setCurrentFont(QFont(savedName));
	grid->addWidget(fonts, 3, 0, 1, 2);
	QObject::connect(fonts, &QFontComboBox::currentFontChanged, box, [&prefs, prefix](const QFont &font) {
		prefs.setValue(QStringLiteral("Print/") + prefix + QStringLiteral("FontName"), font.family());
	});
	auto *sizes = new QComboBox(box);
	sizes->setObjectName(prefix + QStringLiteral("FontSize"));
	for (const int size : {6, 7, 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 28})
		sizes->addItem(QString::number(size), size);
	const int savedSize = prefs.value(QStringLiteral("Print/") + prefix + QStringLiteral("FontSize"), 0).toInt();
	if (savedSize > 0 && sizes->findData(savedSize) >= 0)
		sizes->setCurrentIndex(sizes->findData(savedSize));
	grid->addWidget(sizes, 3, 2);
	QObject::connect(sizes, &QComboBox::currentIndexChanged, box, [&prefs, prefix, sizes](int index) {
		prefs.setValue(QStringLiteral("Print/") + prefix + QStringLiteral("FontSize"), index >= 0 ? sizes->itemData(index).toInt() : 0);
	});
	auto *bold = new QCheckBox(caption(boldId), box);
	bold->setObjectName(prefix + QStringLiteral("FontBold"));
	bold->setChecked(prefs.value(QStringLiteral("Print/") + prefix + QStringLiteral("FontBold"), false).toBool());
	grid->addWidget(bold, 3, 3);
	QObject::connect(bold, &QCheckBox::toggled, box, [&prefs, prefix](bool checked) {
		prefs.setValue(QStringLiteral("Print/") + prefix + QStringLiteral("FontBold"), checked);
	});
	auto *italic = new QCheckBox(caption(italicId), box);
	italic->setObjectName(prefix + QStringLiteral("FontItalic"));
	italic->setChecked(prefs.value(QStringLiteral("Print/") + prefix + QStringLiteral("FontItalic"), false).toBool());
	grid->addWidget(italic, 3, 4);
	QObject::connect(italic, &QCheckBox::toggled, box, [&prefs, prefix](bool checked) {
		prefs.setValue(QStringLiteral("Print/") + prefix + QStringLiteral("FontItalic"), checked);
	});
	return box;
}

inline QWidget *page(QWidget *parent, QSettings &prefs)
{
	auto *widget = new QWidget(parent);
	widget->setObjectName("printPreferences");
	auto *layout = new QVBoxLayout(widget);

	auto *lineNumbers = new QCheckBox(caption(IDC_CHECK_PRINTLINENUM), widget);
	lineNumbers->setObjectName("printLineNumbers");
	lineNumbers->setChecked(prefs.value(QStringLiteral("Print/lineNumber"), true).toBool());
	layout->addWidget(lineNumbers);
	QObject::connect(lineNumbers, &QCheckBox::toggled, widget, [&prefs](bool checked) {
		prefs.setValue(QStringLiteral("Print/lineNumber"), checked);
	});
	auto *formFeed = new QCheckBox(caption(IDC_CHECK_PRINTFORMFEED), widget);
	formFeed->setObjectName("printFormFeed");
	formFeed->setChecked(prefs.value(QStringLiteral("Print/formFeedPageBreak"), false).toBool());
	layout->addWidget(formFeed);
	QObject::connect(formFeed, &QCheckBox::toggled, widget, [&prefs](bool checked) {
		prefs.setValue(QStringLiteral("Print/formFeedPageBreak"), checked);
	});

	auto *colours = new QGroupBox(caption(IDC_COLOUROPT_STATIC), widget);
	colours->setAlignment(Qt::AlignHCenter);
	auto *colourLayout = new QHBoxLayout(colours);
	auto *modes = new QButtonGroup(colours);
	const struct { int id, option; const char *name; } colourModes[]{
		{IDC_RADIO_WYSIWYG, 0, "printWysiwyg"}, {IDC_RADIO_INVERT, 1, "printInvert"},
		{IDC_RADIO_BW, 2, "printBlackOnWhite"}, {IDC_RADIO_NOBG, 3, "printNoBackground"}};
	const int active = std::clamp(prefs.value(QStringLiteral("Print/printOption"), 3).toInt(), 0, 3);
	for (const auto &mode : colourModes)
	{
		auto *button = new QRadioButton(caption(mode.id), colours);
		button->setObjectName(mode.name);
		modes->addButton(button, mode.option);
		colourLayout->addWidget(button);
		if (mode.option == active)
			button->setChecked(true);
	}
	QObject::connect(modes, &QButtonGroup::idClicked, widget, [&prefs](int option) {
		prefs.setValue(QStringLiteral("Print/printOption"), option);
	});
	layout->addWidget(colours);

	auto *margins = new QGroupBox(caption(IDC_MARGESETTINGS_STATIC), widget);
	margins->setAlignment(Qt::AlignHCenter);
	auto *marginGrid = new QGridLayout(margins);
	const struct { int id; const char *key, *name; } marginKeys[]{
		{IDC_ML_STATIC, "marginLeft", "printMarginLeft"}, {IDC_MT_STATIC, "marginTop", "printMarginTop"},
		{IDC_MR_STATIC, "marginRight", "printMarginRight"}, {IDC_MB_STATIC, "marginBottom", "printMarginBottom"}};
	int column = 0;
	for (const auto &margin : marginKeys)
	{
		auto *label = new QLabel(caption(margin.id), margins);
		auto *spin = new QSpinBox(margins);
		spin->setObjectName(margin.name);
		spin->setRange(0, 99);
		spin->setSuffix(QStringLiteral(" mm"));
		spin->setValue(prefs.value(QStringLiteral("Print/") + QLatin1String(margin.key), 0).toInt());
		label->setBuddy(spin);
		marginGrid->addWidget(label, 0, column * 2);
		marginGrid->addWidget(spin, 0, column * 2 + 1);
		++column;
		const QString key = QLatin1String(margin.key);
		QObject::connect(spin, &QSpinBox::valueChanged, margins, [&prefs, key](int value) {
			prefs.setValue(QStringLiteral("Print/") + key, value);
		});
	}
	layout->addWidget(margins);

	auto *parts = new QGroupBox(caption(IDC_HEADERFPPTER_GR_STATIC), widget);
	parts->setAlignment(Qt::AlignHCenter);
	auto *partsLayout = new QVBoxLayout(parts);
	QList<QLineEdit *> edits;
	partsLayout->addWidget(partGroup(parts, prefs, IDC_HGB_STATIC, IDC_HL_STATIC, IDC_HM_STATIC, IDC_HR_STATIC,
		IDC_CHECK_HBOLD, IDC_CHECK_HITALIC, QStringLiteral("header"), &edits));
	partsLayout->addWidget(partGroup(parts, prefs, IDC_FGB_STATIC, IDC_FL_STATIC, IDC_FM_STATIC, IDC_FR_STATIC,
		IDC_CHECK_FBOLD, IDC_CHECK_FITALIC, QStringLiteral("footer"), &edits));

	// The variable row: combo 6724 entries in original order, Add inserts the
	// variable syntax into the header/footer part edit last focused, like
	// preferenceDlg.cpp redirecting IDC_BUTTON_ADDVAR to the active edit.
	auto *variableRow = new QHBoxLayout;
	auto *variableLabel = new QLabel(caption(IDC_VAR_STATIC), parts);
	variableRow->addWidget(variableLabel);
	auto *variables = new QComboBox(parts);
	variables->setObjectName("printVariableList");
	variableLabel->setBuddy(variables);
	static const char *variableSyntax[] = {
		"$(FULL_CURRENT_PATH)", "$(FILE_NAME)", "$(CURRENT_DIRECTORY)", "$(CURRENT_PRINTING_PAGE)",
		"$(SHORT_DATE)", "$(LONG_DATE)", "$(TIME)"};
	for (int index = 0; index < 7; ++index)
	{
		const QString name = NppUiLanguage::catalog().lookup(
			QStringLiteral("dialog/Preference/Print/") + QString::number(IDC_COMBO_VARLIST) + '/' + QString::number(index), {});
		variables->addItem(name.isEmpty() ? QLatin1String(variableSyntax[index]) : NppUiLanguage::plainCaption(name),
			QLatin1String(variableSyntax[index]));
	}
	variableRow->addWidget(variables, 1);
	auto *add = new QPushButton(caption(IDC_BUTTON_ADDVAR), parts);
	add->setObjectName("printVariableAdd");
	variableRow->addWidget(add);
	partsLayout->addLayout(variableRow);
	// Track the last focused part edit with an event filter on each edit.
	for (QLineEdit *edit : edits)
		edit->installEventFilter(parts);
	parts->setProperty("lastEdit", QVariant::fromValue(static_cast<QObject *>(nullptr)));
	parts->setProperty("edits", QVariant::fromValue(edits.size()));
	layout->addWidget(parts);
	layout->addStretch();

	// Track the most recently focused part edit through the application focus
	// chain: clicking the combo or the Add button must not lose the target.
	auto *lastEdit = new QLineEdit; // sentinel holder, never shown
	lastEdit->setObjectName(QStringLiteral("printVariableTarget"));
	delete lastEdit;
	QObject::connect(qApp, &QApplication::focusChanged, widget, [edits, widget](QWidget *old, QWidget *) {
		if (auto *edit = qobject_cast<QLineEdit *>(old))
			if (edits.contains(edit))
				widget->setProperty("printVariableTarget", QVariant::fromValue(static_cast<QObject *>(edit)));
	});
	QObject::connect(add, &QPushButton::clicked, parts, [edits, variables, widget] {
		auto *target = qobject_cast<QLineEdit *>(widget->property("printVariableTarget").value<QObject *>());
		if (!target)
			target = edits.value(0);
		if (target)
		{
			target->insert(variables->currentData().toString());
			target->setFocus();
		}
	});
	return widget;
}
}
