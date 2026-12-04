#pragma once

// Find Characters in Range, based on
// PowerEditor/src/WinControls/FindCharsInRange/FindCharsInRange.cpp.
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>

#include "ui-language.h"
#include "SciLexer.h"

// The scan compares raw Scintilla bytes as unsigned char, so NUL and high bytes
// of every single-byte encoding are found exactly like the native dialog.
class FindCharsInRangeDialog final : public QDialog
{
public:
	FindCharsInRangeDialog(QWidget *parent, std::function<ScintillaEditBase *()> active) :
		QDialog(parent), _editor(std::move(active))
	{
		setWindowTitle(NppUiLanguage::attribute("FindCharsInRange", "title", QStringLiteral("Find Characters in Range...")));
		_nonAscii = new QRadioButton(NppUiLanguage::dialog("FindCharsInRange", 2901, QStringLiteral("Non-ASCII characters (128-255)")), this);
		_ascii = new QRadioButton(NppUiLanguage::dialog("FindCharsInRange", 2902, QStringLiteral("ASCII characters (0 - 127)")), this);
		_custom = new QRadioButton(NppUiLanguage::dialog("FindCharsInRange", 2903, QStringLiteral("Custom range (0-255):")), this);
		_start = new QLineEdit(QStringLiteral("0"), this);
		_end = new QLineEdit(QStringLiteral("255"), this);
		_start->setMaxLength(3);
		_end->setMaxLength(3);
		_start->setMaximumWidth(48);
		_end->setMaximumWidth(48);
		_nonAscii->setChecked(true);
		_start->setEnabled(false);
		_end->setEnabled(false);
		auto *directionBox = new QGroupBox(NppUiLanguage::dialog("FindCharsInRange", 2908, QStringLiteral("Direction")), this);
		_up = new QRadioButton(NppUiLanguage::dialog("FindCharsInRange", 2906, QStringLiteral("Up")), directionBox);
		_down = new QRadioButton(NppUiLanguage::dialog("FindCharsInRange", 2907, QStringLiteral("Down")), directionBox);
		_down->setChecked(true);
		auto *directions = new QGridLayout(directionBox);
		directions->addWidget(_up, 0, 0);
		directions->addWidget(_down, 0, 1);
		_wrap = new QCheckBox(NppUiLanguage::dialog("FindCharsInRange", 2909, QStringLiteral("Wrap around")), this);
		_find = new QPushButton(NppUiLanguage::dialog("FindCharsInRange", 2910, QStringLiteral("Find")), this);
		_close = new QPushButton(NppUiLanguage::dialog("FindCharsInRange", 2, QStringLiteral("Close")), this);
		_find->setDefault(true);
		auto *layout = new QGridLayout(this);
		layout->addWidget(_nonAscii, 0, 0, 1, 4);
		layout->addWidget(_ascii, 1, 0, 1, 4);
		layout->addWidget(_custom, 2, 0, 1, 2);
		layout->addWidget(_start, 2, 2);
		layout->addWidget(_end, 2, 3);
		layout->addWidget(directionBox, 3, 0, 1, 4);
		layout->addWidget(_wrap, 4, 0, 1, 4);
		auto *buttons = new QHBoxLayout;
		buttons->addStretch(1);
		buttons->addWidget(_find);
		buttons->addWidget(_close);
		layout->addLayout(buttons, 5, 0, 1, 4);
		connect(_close, &QPushButton::clicked, this, &QDialog::hide);
		connect(_custom, &QRadioButton::toggled, this, [this](bool checked) {
			_start->setEnabled(checked);
			_end->setEnabled(checked);
		});
		connect(_find, &QPushButton::clicked, this, [this] { run(); });
	}

	void run()
	{
		auto *view = _editor ? _editor() : nullptr;
		if (!view)
			return;
		int startRange = 0, endRange = 255;
		bool valid = true;
		if (_nonAscii->isChecked())
		{
			startRange = 128;
			endRange = 255;
		}
		else if (_ascii->isChecked())
		{
			startRange = 0;
			endRange = 127;
		}
		else
		{
			bool startOk = false, endOk = false;
			startRange = _start->text().toInt(&startOk);
			endRange = _end->text().toInt(&endOk);
			valid = startOk && endOk && startRange <= 255 && endRange <= 255 && startRange <= endRange
				&& startRange >= 0 && endRange >= 0;
		}
		if (!valid)
		{
			QMessageBox::warning(this, NppUiLanguage::message("FindCharRangeValueError", "title", QStringLiteral("Range Value problem")),
				NppUiLanguage::message("FindCharRangeValueError", "message", QStringLiteral("You should type between 0 and 255.")));
			return;
		}
		findCharInRange(view, startRange, endRange, _up->isChecked(), _wrap->isChecked());
	}

	static bool findCharInRange(ScintillaEditBase *view, int beginRange, int endRange, bool up, bool wrap)
	{
		const auto totalSize = view->send(SCI_GETLENGTH);
		if (!totalSize)
			return false;
		sptr_t startPos = view->send(SCI_GETCURRENTPOS);
		if (startPos > totalSize)
			return false;
		const auto byteAt = [&](sptr_t pos) -> int {
			return static_cast<unsigned char>(view->send(SCI_GETCHARAT, pos));
		};
		const auto inRange = [&](sptr_t pos) {
			const int value = byteAt(pos);
			return value >= beginRange && value <= endRange;
		};
		sptr_t found = -1;
		// Down scans from the caret itself, up from the byte before it.
		for (sptr_t i = startPos - (up ? 1 : 0); up ? i >= 0 : i < totalSize; i += up ? -1 : 1)
			if (inRange(i))
			{
				found = i;
				break;
			}
		if (found < 0 && wrap)
			for (sptr_t i = up ? totalSize - 1 : 0; up ? i >= 0 : i < totalSize; i += up ? -1 : 1)
				if (inRange(i))
				{
					found = i;
					break;
				}
		if (found < 0)
			return false;
		view->send(SCI_ENSUREVISIBLE, view->send(SCI_LINEFROMPOSITION, found));
		view->send(SCI_GOTOPOS, found);
		// Reversed selection when searching up, so the caret keeps leading backwards.
		view->send(SCI_SETSEL, up ? found + 1 : found, up ? found : found + 1);
		return true;
	}

private:
	std::function<ScintillaEditBase *()> _editor;
	QRadioButton *_nonAscii, *_ascii, *_custom, *_up, *_down;
	QLineEdit *_start, *_end;
	QCheckBox *_wrap;
	QPushButton *_find, *_close;
};
