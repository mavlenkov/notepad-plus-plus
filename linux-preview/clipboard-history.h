#pragma once

// Based on PowerEditor/src/WinControls/ClipboardHistory/clipboardHistoryPanel.cpp
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <functional>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QDockWidget>
#include <QListWidget>
#include <QMimeData>

#include "ScintillaEditBase.h"
#include "ui-language.h"

class ClipboardHistory final : public QDockWidget
{
public:
	ClipboardHistory(QWidget *parent, std::function<ScintillaEditBase *()> currentEditor) :
		QDockWidget(NppUiLanguage::panel("ClipboardHistory", "PanelTitle"), parent), _currentEditor(std::move(currentEditor))
	{
		setObjectName("clipboardHistory");
		_entries = new QListWidget(this);
		_entries->setObjectName("clipboardEntries");
		_entries->setAccessibleName(windowTitle());
		_entries->setUniformItemSizes(true);
		setWidget(_entries);
		setFocusProxy(_entries);
		connect(_entries, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
			auto *editor = _currentEditor();
			const auto bytes = item->data(Qt::UserRole).toString().toUtf8();
			if (!editor || bytes.isEmpty())
				return;
			if (!editor->send(SCI_GETREADONLY))
			{
				editor->sends(SCI_REPLACESEL, 0, "");
				editor->sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
			}
			editor->setFocus();
		});
	}

protected:
	void showEvent(QShowEvent *event) override
	{
		QDockWidget::showEvent(event);
		if (!_tracking)
		{
			_tracking = true;
			connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &ClipboardHistory::record);
			record();
		}
	}

private:
	std::function<ScintillaEditBase *()> _currentEditor;
	QListWidget *_entries;
	bool _tracking = false;

	static QString label(const QString &text)
	{
		// The upstream list shows at most 256 UTF-16 units followed by three dots.
		constexpr qsizetype limit = 256;
		auto line = text;
		if (text.size() > limit)
		{
			const bool splitPair = text[limit - 1].isHighSurrogate() && text[limit].isLowSurrogate();
			line = text.left(limit - splitPair) + QStringLiteral("...");
		}
		return line.replace(QStringLiteral("\r\n"), QStringLiteral(" ")).replace(u'\r', u' ').replace(u'\n', u' ');
	}

	void record()
	{
		const auto *mime = QApplication::clipboard()->mimeData();
		if (!mime || !mime->hasText())
			return;
		const auto text = mime->text();
		// On Wayland a clipboard offer can still advertise text after the client loses access.
		if (text.isEmpty())
			return;
		for (int i = 0; i < _entries->count(); ++i)
			if (_entries->item(i)->data(Qt::UserRole).toString() == text)
			{
				if (i)
					_entries->insertItem(0, _entries->takeItem(i));
				return;
			}
		auto *entry = new QListWidgetItem(label(text));
		entry->setData(Qt::UserRole, text);
		_entries->insertItem(0, entry);
	}
};
