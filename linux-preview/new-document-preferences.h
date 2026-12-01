#pragma once

#include "../PowerEditor/src/WinControls/Preference/preference_rc.h"
#include "encodings.h"
#include "languages.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QCollator>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QRadioButton>
#include <QSettings>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>

namespace NppNewDocument
{
struct Values
{
	int eolMode = SC_EOL_LF;
	int encoding = 0;
	bool ansiMode = false;
	int language = IDM_LANG_TEXT;
	bool openAnsiAsUtf8 = false, addOnStartup = false, useContentAsTabName = false;
};

namespace Detail
{
inline constexpr char format[] = "NewDocDefaultSettings/format";
inline constexpr char encoding[] = "NewDocDefaultSettings/encoding";
inline constexpr char codepage[] = "NewDocDefaultSettings/codepage";
inline constexpr char language[] = "NewDocDefaultSettings/lang";
inline constexpr char openAnsi[] = "NewDocDefaultSettings/openAnsiAsUTF8";
inline constexpr char addNew[] = "NewDocDefaultSettings/addNewDocumentOnStartup";
inline constexpr char contentName[] = "NewDocDefaultSettings/useContentAsTabName";
// The original keeps its preference controls alive when the dialog is hidden.
inline constexpr char lastPage[] = "newDocumentLastRegionalCodePage";
inline constexpr char pendingPage[] = "newDocumentWaitingForCodePage";

// UniMode ordinals in config.xml differ from the Rust document encoding numbers.
enum Mode { Ansi = 0, Utf8Bom = 1, Utf16Be = 2, Utf16Le = 3, Utf8 = 4, Other = 5 };
struct Choice { Mode mode; int encoding, control; const char *name; };
inline constexpr Choice choices[]{
	{Ansi, -1, IDC_RADIO_ANSI, "newDocumentAnsi"},
	{Utf8, 0, IDC_RADIO_UTF8_NO_BOM, "newDocumentUtf8"},
	{Utf8Bom, 1, IDC_RADIO_UTF8, "newDocumentUtf8Bom"},
	{Utf16Be, 3, IDC_RADIO_UTF16BIG, "newDocumentUtf16Be"},
	{Utf16Le, 2, IDC_RADIO_UTF16SMALL, "newDocumentUtf16Le"},
};

inline int number(QSettings &prefs, const char *key, int fallback)
{
	bool ok = false;
	const int value = prefs.value(key, fallback).toInt(&ok);
	return ok ? value : fallback;
}

inline bool flag(QSettings &prefs, const char *key, bool fallback = false)
{
	const auto value = prefs.value(key, fallback);
	return value.toBool() && (value.typeId() != QMetaType::QString || value.toString().compare(QLatin1String("no"), Qt::CaseInsensitive) != 0);
}

inline QString caption(int id) { return NppUiLanguage::dialog("Preference/NewDoc", id); }
}

inline bool useContentAsTabName(QSettings &prefs) { return Detail::flag(prefs, Detail::contentName); }

inline Values settings(QSettings &prefs)
{
	Values values;
	const int eol = Detail::number(prefs, Detail::format, SC_EOL_LF);
	if (eol == SC_EOL_CRLF || eol == SC_EOL_CR)
		values.eolMode = eol;
	const int systemPage = NppEncodings::systemAnsi();
	const int page = Detail::number(prefs, Detail::codepage, -1);
	if (page > 3 && NppEncodings::supported(page))
		values.encoding = page;
	else
	{
		const int mode = Detail::number(prefs, Detail::encoding, Detail::Utf8);
		for (const auto &choice : Detail::choices)
			if (choice.mode == mode)
			{
				values.ansiMode = mode == Detail::Ansi && systemPage != -1;
				// Parameters.cpp maps an old ANSI default to UTF-8 with BOM on a UTF-8 system.
				const int ansiEncoding = systemPage != -1 ? systemPage : 1;
				values.encoding = mode == Detail::Ansi ? ansiEncoding : choice.encoding;
				break;
			}
	}
	values.language = Languages::fromLangType(Detail::number(prefs, Detail::language, 0));
	values.openAnsiAsUtf8 = systemPage != -1 && values.encoding == 0 && Detail::flag(prefs, Detail::openAnsi, true);
	values.addOnStartup = Detail::flag(prefs, Detail::addNew);
	values.useContentAsTabName = useContentAsTabName(prefs);
	return values;
}

inline QWidget *page(QWidget *parent, QSettings &prefs)
{
	using namespace Detail;
	const auto values = settings(prefs);
	auto *widget = new QWidget(parent);
	widget->setObjectName("newDocumentPreferences");
	auto *layout = new QVBoxLayout(widget);
	const auto group = [](int id, QWidget *owner) {
		auto *box = new QGroupBox(caption(id), owner);
		box->setAlignment(Qt::AlignHCenter);
		return box;
	};
	const auto radio = [](QWidget *owner, QButtonGroup *buttons, int id, int data, const char *name) {
		auto *button = new QRadioButton(caption(id), owner);
		button->setObjectName(name);
		buttons->addButton(button, data);
		return button;
	};
	auto *outer = group(IDC_NEWDOCUMENT_GR_STATIC, widget);
	layout->addWidget(outer);
	layout->addStretch();
	auto *grid = new QGridLayout(outer);
	auto *left = new QVBoxLayout;
	grid->addLayout(left, 0, 0);
	auto *eolBox = group(IDC_FORMAT_GB_STATIC, outer);
	left->addWidget(eolBox);
	auto *eols = new QButtonGroup(eolBox);
	auto *eolLayout = new QVBoxLayout(eolBox);
	eolLayout->addWidget(radio(eolBox, eols, IDC_RADIO_F_WIN, SC_EOL_CRLF, "newDocumentCrLf"));
	eolLayout->addWidget(radio(eolBox, eols, IDC_RADIO_F_UNIX, SC_EOL_LF, "newDocumentLf"));
	eolLayout->addWidget(radio(eolBox, eols, IDC_RADIO_F_MAC, SC_EOL_CR, "newDocumentCr"));
	eols->button(values.eolMode)->setChecked(true);
	QObject::connect(eols, &QButtonGroup::idClicked, widget, [&prefs](int mode) { prefs.setValue(format, mode); });

	auto *encBox = group(IDC_ENCODING_STATIC, outer);
	grid->addWidget(encBox, 0, 1);
	auto *modes = new QButtonGroup(encBox);
	auto *options = new QGridLayout(encBox);
	options->setColumnMinimumWidth(0, encBox->style()->pixelMetric(QStyle::PM_ExclusiveIndicatorWidth));
	auto *apply = new QCheckBox(caption(IDC_CHECK_OPENANSIASUTF8), encBox);
	apply->setObjectName("newDocumentOpenAnsiAsUtf8");
	const bool hasAnsi = NppEncodings::systemAnsi() != -1;
	int row = 0;
	int activeMode = Other;
	for (const auto &choice : choices)
	{
		auto *button = radio(encBox, modes, choice.control, choice.mode, choice.name);
		options->addWidget(button, row++, 0, 1, 2);
		if (choice.mode == Ansi)
			button->setEnabled(hasAnsi);
		if ((values.ansiMode && choice.mode == Ansi) || (!values.ansiMode && choice.encoding == values.encoding))
			activeMode = choice.mode;
		if (choice.mode == Utf8)
			options->addWidget(apply, row++, 1);
	}
	auto *other = radio(encBox, modes, IDC_RADIO_OTHERCP, Other, "newDocumentOtherEncoding");
	const auto charsets = NppUiLanguage::plainCaption(NppUiLanguage::menu("SubEntries", "encoding-characterSets"));
	other->setAccessibleName(charsets);
	options->addWidget(other, row, 0);
	auto *pages = new QComboBox(encBox);
	pages->setObjectName("newDocumentCodePage");
	pages->setAccessibleName(charsets);
	for (const auto &entry : NppEncodings::entries)
		pages->addItem(NppEncodings::name(entry.page), static_cast<int>(entry.page));
	if (activeMode == Other)
		prefs.setProperty(lastPage, values.encoding);
	pages->setCurrentIndex(pages->findData(prefs.property(lastPage)));
	if (prefs.property(pendingPage).toBool())
		activeMode = Other;
	options->addWidget(pages, row, 1);
	modes->button(activeMode)->setChecked(true);
	apply->setChecked(values.openAnsiAsUtf8);
	apply->setEnabled(hasAnsi && activeMode == Utf8);
	pages->setEnabled(activeMode == Other);
	QObject::connect(modes, &QButtonGroup::idClicked, widget, [&prefs, hasAnsi, pages, apply](int mode) {
		pages->setEnabled(mode == Other);
		prefs.setProperty(pendingPage, mode == Other && pages->currentIndex() < 0);
		apply->setEnabled(hasAnsi && mode == Utf8);
		if (mode != Utf8)
		{
			apply->setChecked(false);
			prefs.setValue(openAnsi, false);
		}
		if (mode != Other)
			prefs.setValue(encoding, mode);
		prefs.setValue(codepage, mode == Other && pages->currentIndex() >= 0 ? pages->currentData().toInt() : -1);
	});
	QObject::connect(pages, &QComboBox::currentIndexChanged, widget, [&prefs, pages, other](int index) {
		if (other->isChecked() && index >= 0)
		{
			prefs.setProperty(lastPage, pages->currentData());
			prefs.setProperty(pendingPage, false);
			prefs.setValue(codepage, pages->currentData().toInt());
		}
	});
	QObject::connect(apply, &QCheckBox::toggled, widget, [&prefs](bool checked) { prefs.setValue(openAnsi, checked); });

	left->addStretch();
	auto *langRow = new QHBoxLayout;
	left->addLayout(langRow);
	auto *label = new QLabel(caption(IDC_DEFAULTLANG_STATIC), outer);
	langRow->addWidget(label);
	auto *languages = new QComboBox(outer);
	languages->setObjectName("newDocumentLanguage");
	label->setBuddy(languages);
	langRow->addWidget(languages, 1);
	const auto langName = [](int id) {
		return NppUiLanguage::plainCaption(NppUiLanguage::menu("Commands", QString::number(id), Languages::label(id)));
	};
	languages->addItem(langName(IDM_LANG_TEXT), IDM_LANG_TEXT);
	QList<std::pair<QString, int>> names;
	for (const int command : Languages::commands())
		if (command != IDM_LANG_TEXT)
			names.append({langName(command), command});
	QCollator collator;
	collator.setCaseSensitivity(Qt::CaseInsensitive);
	std::stable_sort(names.begin(), names.end(), [&collator](const auto &a, const auto &b) {
		return collator.compare(a.first, b.first) < 0;
	});
	for (const auto &[name, command] : names)
		languages->addItem(name, command);
	languages->setCurrentIndex(languages->findData(values.language));
	QObject::connect(languages, &QComboBox::currentIndexChanged, widget, [&prefs, languages](int index) {
		if (index >= 0)
			prefs.setValue(language, Languages::langType(languages->currentData().toInt()));
	});

	const auto check = [outer, grid, &prefs](int row, int id, const char *name, const char *key, bool checked) {
		auto *box = new QCheckBox(caption(id), outer);
		box->setObjectName(name);
		box->setChecked(checked);
		grid->addWidget(box, row, 0, 1, 2);
		QObject::connect(box, &QCheckBox::toggled, box, [&prefs, key](bool on) { prefs.setValue(key, on); });
	};
	check(1, IDC_CHECK_ADDNEWDOCONSTARTUP, "newDocumentAddOnStartup", addNew, values.addOnStartup);
	check(2, IDC_CHECK_USECONTENTASTABNAME, "newDocumentUseContentAsTabName", contentName, values.useContentAsTabName);
	return widget;
}
}
