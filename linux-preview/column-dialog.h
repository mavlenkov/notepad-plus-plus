#pragma once

// Based on PowerEditor/src/ScintillaComponent/columnEditor.cpp and columnEditor.rc
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <functional>
#include <utility>

#include <QButtonGroup>
#include <QComboBox>
#include <QDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include "column-edit.h"
#include "ui-language.h"

class ColumnDialog : public QDialog
{
public:
	ColumnDialog(QWidget *parent, QSettings &prefs, std::function<void(const NppColumn::Values &)> apply) :
		QDialog(parent), _prefs(prefs), _apply(std::move(apply))
	{
		setObjectName("columnEditor");
		setWindowTitle(NppUiLanguage::attribute("ColumnEditor", "title"));
		const auto controlText = [](int id) { return NppUiLanguage::dialog("ColumnEditor", id); };
		setWindowFlag(Qt::WindowContextHelpButtonHint, false);
		// Breeze omits its normal input frame at compact dialog-unit heights.
		setStyleSheet("QLineEdit { border: 1px solid palette(mid); border-radius: 2px;"
			" padding: 0 3px; background: palette(base); }"
			" QLineEdit:focus { border-color: palette(highlight); }"
			" QLineEdit:disabled { background: palette(window); }");
		auto *layout = new QGridLayout(this);
		layout->setSizeConstraint(QLayout::SetFixedSize);
		const int digit = fontMetrics().horizontalAdvance(QLatin1Char('0'));
		const int lineHeight = fontMetrics().height();
		layout->setContentsMargins(12, 6, 12, 10);
		layout->setHorizontalSpacing(12);
		layout->setVerticalSpacing(4);
		layout->setColumnStretch(0, 124);
		layout->setColumnStretch(1, 70);

		_textMode = new QRadioButton(controlText(2023), this);
		auto *numberMode = new QRadioButton(controlText(2033), this);
		_textMode->setObjectName("columnTextMode");
		numberMode->setObjectName("columnNumberMode");
		auto *modes = new QButtonGroup(this);
		modes->addButton(_textMode);
		modes->addButton(numberMode);
		layout->addWidget(_textMode, 0, 0);
		auto *textBox = new QGroupBox(this);
		auto *textLayout = new QVBoxLayout(textBox);
		textLayout->setContentsMargins(16, 5, 16, 5);
		textBox->setMinimumHeight(lineHeight * 4 + 2);
		_text = new QLineEdit(textBox);
		_text->setFixedHeight(lineHeight + 5);
		_text->setObjectName("columnText");
		_text->setAccessibleName(NppUiLanguage::plainCaption(_textMode->text()));
		textLayout->addWidget(_text);
		layout->addWidget(textBox, 1, 0);

		auto *buttons = new QVBoxLayout;
		_ok = new QPushButton(controlText(1), this);
		auto *cancel = new QPushButton(controlText(2), this);
		_ok->setObjectName("columnOk");
		cancel->setObjectName("columnCancel");
		_ok->setDefault(true);
		cancel->setAutoDefault(false);
		_ok->setFixedHeight(lineHeight + 7);
		cancel->setFixedHeight(lineHeight + 7);
		buttons->setSpacing(5);
		buttons->addWidget(_ok);
		buttons->addWidget(cancel);
		buttons->addStretch();
		layout->addLayout(buttons, 1, 1);

		layout->addWidget(numberMode, 2, 0, 1, 2);
		_numberBox = new QGroupBox(this);
		layout->addWidget(_numberBox, 3, 0, 1, 2);
		auto *numberLayout = new QVBoxLayout(_numberBox);
		numberLayout->setContentsMargins(11, 8, 11, 8);
		numberLayout->setSpacing(8);
		auto *format = new QGroupBox(controlText(2032), _numberBox);
		format->setAlignment(Qt::AlignHCenter);
		format->setMinimumWidth(digit * 40);
		auto *formats = new QGridLayout(format);
		formats->setContentsMargins(9, 0, 8, 2);
		formats->setVerticalSpacing(1);
		formats->setColumnStretch(0, 2);
		formats->setColumnStretch(1, 1);
		_bases = new QButtonGroup(this);
		const auto addBase = [&](const QString &label, const char *name, int base, int row, int column) {
			auto *button = new QRadioButton(label, format);
			button->setObjectName(name);
			_bases->addButton(button, base);
			formats->addWidget(button, row, column);
		};
		addBase(controlText(2024), "columnDecimal", 10, 0, 0);
		addBase(controlText(2026), "columnHex", 16, 0, 1);
		addBase(controlText(2025), "columnOctal", 8, 1, 0);
		addBase(controlText(2027), "columnBinary", 2, 1, 1);
		_hexCase = new QComboBox(format);
		_hexCase->setObjectName("columnHexCase");
		_hexCase->setAccessibleName(NppUiLanguage::port("column.hex-case"));
		_hexCase->addItems({"a-f", "A-F"});
		_hexCase->setFixedHeight(lineHeight + 6);
		formats->addWidget(_hexCase, 0, 2);
		numberLayout->addWidget(format);

		auto *fields = new QGridLayout;
		fields->setVerticalSpacing(5);
		fields->setColumnMinimumWidth(0, digit * 15);
		const auto addRow = [&](int row, const QString &label, QWidget *field) {
			auto *caption = new QLabel(label, _numberBox);
			caption->setBuddy(field);
			field->setAccessibleName(NppUiLanguage::plainCaption(label));
			fields->addWidget(caption, row, 0, Qt::AlignRight | Qt::AlignVCenter);
			fields->addWidget(field, row, 1, Qt::AlignLeft);
		};
		const std::array captions{controlText(2030), controlText(2031), controlText(2036)};
		for (int i = 0; i < 3; ++i)
		{
			auto &field = _numbers[i];
			field.edit = new QLineEdit(_numberBox);
			field.edit->setObjectName(field.name);
			field.edit->setFixedSize(digit * 8 + 4, lineHeight + 5);
			addRow(i, captions[i], field.edit);
			bool ok = false;
			const int n = _prefs.value(field.key, -1).toInt(&ok);
			field.value = ok && n >= 0 ? n : -1;
		}
		_leading = new QComboBox(_numberBox);
		_leading->setObjectName("columnLeading");
		_leading->addItem(NppUiLanguage::combo("ColumnEditor", 2039, 0), "none");
		_leading->addItem(NppUiLanguage::combo("ColumnEditor", 2039, 1), "zeros");
		_leading->addItem(NppUiLanguage::combo("ColumnEditor", 2039, 2), "spaces");
		_leading->setMinimumContentsLength(13);
		_leading->setMinimumWidth(digit * 20 + 6);
		_leading->setFixedHeight(lineHeight + 6);
		addRow(3, controlText(2038), _leading);
		fields->setColumnStretch(2, 1);
		numberLayout->addLayout(fields);

		const auto formatCode = _prefs.value("ColumnEditor/Format").toString();
		int base = 10;
		if (formatCode == "hex" || formatCode == "hexuc")
			base = 16;
		else if (formatCode == "oct")
			base = 8;
		else if (formatCode == "bin")
			base = 2;
		_bases->button(base)->setChecked(true);
		_hexCase->setCurrentIndex(formatCode == "hexuc" ? 1 : 0);
		const int leading = _leading->findData(_prefs.value("ColumnEditor/Leading"));
		_leading->setCurrentIndex(leading < 0 ? 0 : leading);
		_text->setText(_prefs.value("ColumnEditor/Text").toString());
		if (_prefs.value("ColumnEditor/Numeric", true).toBool())
			numberMode->setChecked(true);
		else
			_textMode->setChecked(true);
		renderNumbers();
		updateMode();

		QWidget *order[]{_textMode, numberMode, _text, _bases->button(10), _bases->button(16),
			_bases->button(8), _bases->button(2), _hexCase, _numbers[0].edit, _numbers[1].edit,
			_numbers[2].edit, _leading, _ok, cancel};
		for (size_t i = 1; i < std::size(order); ++i)
			setTabOrder(order[i - 1], order[i]);

		connect(_textMode, &QRadioButton::toggled, this, [this](bool textMode) {
			_prefs.setValue("ColumnEditor/Numeric", !textMode);
			updateMode();
		});
		connect(modes, &QButtonGroup::buttonClicked, this, &ColumnDialog::focusInput);
		connect(_text, &QLineEdit::textChanged, this, [this](const QString &text) {
			// The native editor remembers 259 UTF-16 units and inserts up to 1023.
			_prefs.setValue("ColumnEditor/Text", prefix(text, 259));
			_ok->setEnabled(!_textMode->isChecked() || !text.isEmpty());
		});
		connect(_bases, &QButtonGroup::idToggled, this, [this](int, bool checked) {
			if (checked)
				changeFormat();
		});
		connect(_hexCase, &QComboBox::currentIndexChanged, this, [this] { changeFormat(); });
		connect(_leading, &QComboBox::currentIndexChanged, this, [this] {
			_prefs.setValue("ColumnEditor/Leading", _leading->currentData());
		});
		for (int i = 0; i < 3; ++i)
			connect(_numbers[i].edit, &QLineEdit::textChanged, this,
				[this, i](const QString &text) { numberEdited(i, text); });
		_flash.setSingleShot(true);
		connect(&_flash, &QTimer::timeout, this, [this] { clearFlash(); });
		_warning.setSingleShot(true);
		connect(_ok, &QPushButton::clicked, this, &ColumnDialog::accept);
		connect(cancel, &QPushButton::clicked, this, &ColumnDialog::reject);
	}

	void openEditor()
	{
		show();
		raise();
		activateWindow();
		focusInput();
	}

	void accept() override
	{
		if (!_ok->isEnabled())
			return;
		NppColumn::Values values;
		values.numeric = !_textMode->isChecked();
		values.text = prefix(_text->text(), 1023);
		values.initial = _numbers[0].value == -1 ? 0 : _numbers[0].value;
		values.increment = _numbers[1].value == -1 ? 0 : _numbers[1].value;
		values.repeat = _numbers[2].value > 0 ? _numbers[2].value : 1;
		values.base = _bases->checkedId();
		values.uppercase = _hexCase->currentIndex() == 1;
		values.leading = static_cast<NppColumn::Leading>(_leading->currentIndex());
		clearWarning();
		QDialog::accept();
		_apply(values);
	}

	void reject() override
	{
		if (_warning.isActive())
		{
			clearWarning();
			return;
		}
		QDialog::reject();
	}

private:
	struct NumberField
	{
		const char *name;
		const char *key;
		QLineEdit *edit = nullptr;
		int value = -1;
	};

	QSettings &_prefs;
	std::function<void(const NppColumn::Values &)> _apply;
	QRadioButton *_textMode;
	QLineEdit *_text;
	QGroupBox *_numberBox;
	QButtonGroup *_bases;
	QComboBox *_hexCase;
	QComboBox *_leading;
	QPushButton *_ok;
	std::array<NumberField, 3> _numbers{{
		{"columnInitial", "ColumnEditor/Initial"},
		{"columnIncrement", "ColumnEditor/Increment"},
		{"columnRepeat", "ColumnEditor/Repeat"}
	}};
	QTimer _flash;
	QTimer _warning;
	QLineEdit *_flashing = nullptr;

	static QString prefix(const QString &text, qsizetype limit)
	{
		if (text.size() > limit && text[limit - 1].isHighSurrogate() && text[limit].isLowSurrogate())
			--limit;
		return text.left(limit);
	}

	void focusInput() { (_textMode->isChecked() ? _text : _numbers[0].edit)->setFocus(); }

	void updateMode()
	{
		const bool numeric = !_textMode->isChecked();
		_text->setEnabled(!numeric);
		_numberBox->setEnabled(numeric);
		_hexCase->setEnabled(numeric && _bases->checkedId() == 16);
		_ok->setEnabled(numeric || !_text->text().isEmpty());
	}

	void renderNumbers()
	{
		const int base = _bases->checkedId();
		for (const auto &field : _numbers)
		{
			const QSignalBlocker block(field.edit);
			QString number;
			if (field.value != -1)
			{
				const qint64 n = field.value;
				number = QString::number(qAbs(n), base);
				if (base == 16 && _hexCase->currentIndex() == 1)
					number = number.toUpper();
				if (n < 0)
					number.prepend('-');
			}
			field.edit->setText(number);
		}
	}

	void changeFormat()
	{
		const int base = _bases->checkedId();
		const char *code = "dec";
		if (base == 16)
			code = _hexCase->currentIndex() == 1 ? "hexuc" : "hex";
		else if (base == 8)
			code = "oct";
		else if (base == 2)
			code = "bin";
		_prefs.setValue("ColumnEditor/Format", code);
		_hexCase->setEnabled(!_textMode->isChecked() && base == 16);
		renderNumbers();
	}

	void numberEdited(int index, const QString &text)
	{
		auto &field = _numbers[index];
		int value = -1;
		if (!text.isEmpty())
		{
			bool ok = false;
			value = text.toInt(&ok, _bases->checkedId());
			if (!ok || text.back().isSpace() || value == -1 || (index == 2 && value < 0))
			{
				// textChanged's argument can refer to the edit's own string.
				const QString rejected = text;
				renderNumbers();
				showWarning(field.edit, rejected);
				return;
			}
		}
		clearWarning();
		field.value = value;
		_prefs.setValue(field.key, value);
	}

	void clearFlash()
	{
		if (_flashing)
			_flashing->setPalette({});
		_flashing = nullptr;
	}

	void clearWarning()
	{
		if (_warning.isActive())
		{
			_warning.stop();
			QToolTip::hideText();
		}
		_flash.stop();
		clearFlash();
	}

	void showWarning(QLineEdit *field, const QString &text)
	{
		clearFlash();
		_flashing = field;
		QPalette colors = field->palette();
		colors.setColor(QPalette::Base, Qt::red);
		colors.setColor(QPalette::Text, Qt::black);
		field->setPalette(colors);
		_flash.start(250);
		QString hint;
		switch (_bases->checkedId())
		{
			case 16: hint = NppUiLanguage::port("column.hex-digits"); break;
			case 8: hint = NppUiLanguage::port("column.octal-digits"); break;
			case 2: hint = NppUiLanguage::port("column.binary-digits"); break;
			default: hint = NppUiLanguage::port("column.decimal-digits"); break;
		}
		if (field == _numbers[2].edit && text.startsWith('-'))
			hint = NppUiLanguage::port("column.repeat-nonnegative");
		const auto message = QStringLiteral("<b>%1</b><br>%2<br>%3").arg(NppUiLanguage::port("column.invalid-number").toHtmlEscaped(),
			NppUiLanguage::port("column.entered-value").arg(text).toHtmlEscaped(), hint.toHtmlEscaped());
		_warning.start(3500);
		QToolTip::showText(field->mapToGlobal(QPoint(0, field->height())), message, field, {}, 3500);
	}
};
