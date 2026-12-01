#pragma once

// Based on PowerEditor/src/NppCommands.cpp and Notepad_plus.cpp.
// Copyright (C) 2021 Don HO <don.h@free.fr>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QCheckBox>
#include <QGroupBox>
#include <QPainter>
#include <QSettings>
#include <QVBoxLayout>
#include <functional>

#include "edit-commands.h"
#include "find-dialog.h"
#include "mark.h"
#include "search-results.h"
#include "upstream-menu.h"

namespace NppMarkStyles
{
inline constexpr auto matchCaseKey = "MarkAll/matchCase";
inline constexpr auto wholeWordKey = "MarkAll/wholeWordOnly";

struct Style
{
	unsigned number;
	int indicator;
	int all, one, clear, next, previous, copy;
};

// Mark Style 1..5 from stylers.model.xml and DarkModeDefault.xml.
inline constexpr Style styles[] = {
	{1, SCE_UNIVERSAL_FOUND_STYLE_EXT1, IDM_SEARCH_MARKALLEXT1, IDM_SEARCH_MARKONEEXT1,
		IDM_SEARCH_UNMARKALLEXT1, IDM_SEARCH_GONEXTMARKER1, IDM_SEARCH_GOPREVMARKER1, IDM_SEARCH_STYLE1TOCLIP},
	{2, SCE_UNIVERSAL_FOUND_STYLE_EXT2, IDM_SEARCH_MARKALLEXT2, IDM_SEARCH_MARKONEEXT2,
		IDM_SEARCH_UNMARKALLEXT2, IDM_SEARCH_GONEXTMARKER2, IDM_SEARCH_GOPREVMARKER2, IDM_SEARCH_STYLE2TOCLIP},
	{3, SCE_UNIVERSAL_FOUND_STYLE_EXT3, IDM_SEARCH_MARKALLEXT3, IDM_SEARCH_MARKONEEXT3,
		IDM_SEARCH_UNMARKALLEXT3, IDM_SEARCH_GONEXTMARKER3, IDM_SEARCH_GOPREVMARKER3, IDM_SEARCH_STYLE3TOCLIP},
	{4, SCE_UNIVERSAL_FOUND_STYLE_EXT4, IDM_SEARCH_MARKALLEXT4, IDM_SEARCH_MARKONEEXT4,
		IDM_SEARCH_UNMARKALLEXT4, IDM_SEARCH_GONEXTMARKER4, IDM_SEARCH_GOPREVMARKER4, IDM_SEARCH_STYLE4TOCLIP},
	{5, SCE_UNIVERSAL_FOUND_STYLE_EXT5, IDM_SEARCH_MARKALLEXT5, IDM_SEARCH_MARKONEEXT5,
		IDM_SEARCH_UNMARKALLEXT5, IDM_SEARCH_GONEXTMARKER5, IDM_SEARCH_GOPREVMARKER5, IDM_SEARCH_STYLE5TOCLIP}
};

inline void configure(ScintillaEditBase &editor)
{
	for (const auto &style : styles)
		NppMark::configureStyle(editor, style.indicator, NppMark::colour(editor.palette(), style.number));
}

inline QWidget *preferencesPage(QWidget *parent, QSettings &settings)
{
	auto *page = new QWidget(parent);
	auto *layout = new QVBoxLayout(page);
	auto *group = new QGroupBox(QObject::tr("Пометить все Совпадения"), page);
	auto *options = new QVBoxLayout(group);
	auto checkbox = [&](const QString &label, const char *name, const char *key, bool initial) {
		auto *box = new QCheckBox(label, group);
		box->setObjectName(name);
		box->setChecked(settings.value(key, initial).toBool());
		options->addWidget(box);
		QObject::connect(box, &QCheckBox::toggled, page, [&settings, key](bool checked) { settings.setValue(key, checked); });
	};
	checkbox(QObject::tr("Учитывать регистр"), "markAllMatchCase", matchCaseKey, false);
	checkbox(QObject::tr("Только целые слова"), "markAllWholeWordOnly", wholeWordKey, true);
	layout->addWidget(group);
	layout->addStretch();
	return page;
}

inline void menuColours(UpstreamMenu &menus, const QPalette &palette)
{
	auto paint = [&menus](QColor colour, std::initializer_list<int> commands) {
		QPixmap image(16, 16);
		image.fill(Qt::black);
		QPainter painter(&image);
		painter.fillRect(1, 1, 14, 14, colour);
		painter.end();
		const QIcon icon(image);
		for (int id : commands)
		{
			auto *action = menus.command(id);
			action->setIcon(icon);
			action->setIconVisibleInMenu(true);
		}
	};
	for (const auto &s : styles)
		paint(NppMark::colour(palette, s.number), {s.all, s.one, s.clear, s.next, s.previous, s.copy});
	paint(NppMark::colour(palette), {IDM_SEARCH_GONEXTMARKER_DEF, IDM_SEARCH_GOPREVMARKER_DEF, IDM_SEARCH_MARKEDTOCLIP});
}

inline std::pair<sptr_t, sptr_t> tokenRange(ScintillaEditBase &editor, bool selectWord)
{
	auto start = editor.send(SCI_GETSELECTIONSTART);
	auto end = editor.send(SCI_GETSELECTIONEND);
	if (start == end)
	{
		const auto caret = editor.send(SCI_GETCURRENTPOS);
		start = editor.send(SCI_WORDSTARTPOSITION, caret, true);
		end = editor.send(SCI_WORDENDPOSITION, caret, true);
		if (selectWord && start < end)
		{
			editor.send(SCI_SETSELECTIONSTART, start);
			editor.send(SCI_SETSELECTIONEND, end);
		}
	}
	return {start, end};
}

inline QByteArray selectedToken(ScintillaEditBase &editor, sptr_t start, sptr_t end)
{
	const auto count = editor.send(SCI_GETSELECTIONS);
	if (count == 1)
		return NppEdit::textRange(editor, start, end);

	// CopySelectionRange orders rectangular rows top to bottom; other ranges retain their creation order.
	// Read from the document since SCI_GETSELTEXT replaces embedded NULs with spaces for the clipboard.
	QList<std::pair<sptr_t, sptr_t>> ranges;
	for (sptr_t i = 0; i < count; ++i)
		ranges.emplaceBack(editor.send(SCI_GETSELECTIONNSTART, i), editor.send(SCI_GETSELECTIONNEND, i));
	if (editor.send(SCI_GETSELECTIONMODE) == SC_SEL_RECTANGLE)
		std::sort(ranges.begin(), ranges.end());
	const auto eol = editor.send(SCI_GETEOLMODE);
	const char *separator = eol == SC_EOL_CRLF ? "\r\n" : eol == SC_EOL_CR ? "\r" : "\n";
	QByteArray text;
	for (const auto &[first, last] : ranges)
	{
		text += NppEdit::textRange(editor, first, last);
		text += separator;
	}
	return text;
}

inline void markAll(ScintillaEditBase &editor, int style, const QSettings &settings, FindMatches matches)
{
	const auto [start, end] = tokenRange(editor, true);
	if (start == end)
		return;
	QByteArray token = selectedToken(editor, start, end);
	auto mode = FindDialog::Mode::Normal;
	if (token.contains('\0'))
	{
		// The search bridge takes a C string. Escape the literal selection without dropping bytes after a NUL.
		token.replace("\\", "\\\\");
		token.replace(QByteArray(1, '\0'), "\\0");
		mode = FindDialog::Mode::Extended;
	}
	unsigned flags = FindDialog::Wrap;
	if (settings.value(wholeWordKey, true).toBool())
		flags |= FindDialog::WholeWord;
	if (settings.value(matchCaseKey, false).toBool())
		flags |= FindDialog::MatchCase;
	struct Target { ScintillaEditBase &editor; int style; } target{editor, style};
	matches(&editor, static_cast<unsigned>(mode), flags, token.constData(), MatchDetails::Offsets, &target,
		[](void *context, const SearchHit *hit) {
			const auto &target = *static_cast<Target *>(context);
			NppMark::add(target.editor, hit->start, hit->end, false, target.style);
		});
}

inline void install(UpstreamMenu &menus, QSettings &settings, FindMatches matches, std::function<ScintillaEditBase *()> current)
{
	auto bind = [&menus, &current](int id, auto handler) {
		auto *action = menus.activate(id);
		QObject::connect(action, &QAction::triggered, &menus, [current, handler] {
			if (auto *editor = current())
				handler(*editor);
		});
	};
	for (const auto &s : styles)
	{
		const int style = s.indicator;
		bind(s.all, [style, &settings, matches](ScintillaEditBase &editor) { markAll(editor, style, settings, matches); });
		bind(s.one, [style](ScintillaEditBase &editor) {
			const auto [start, end] = tokenRange(editor, false);
			NppMark::add(editor, start, end, false, style);
		});
		bind(s.clear, [style](ScintillaEditBase &editor) { NppMark::clear(editor, false, false, style); });
		bind(s.next, [style](ScintillaEditBase &editor) { NppMark::goTo(editor, true, style); });
		bind(s.previous, [style](ScintillaEditBase &editor) { NppMark::goTo(editor, false, style); });
		bind(s.copy, [style](ScintillaEditBase &editor) { NppMark::copy(editor, {style}); });
	}
	bind(IDM_SEARCH_CLEARALLMARKS, [](ScintillaEditBase &editor) {
		for (const auto &s : styles)
			NppMark::clear(editor, false, false, s.indicator);
	});
	bind(IDM_SEARCH_ALLSTYLESTOCLIP, [](ScintillaEditBase &editor) {
		NppMark::copy(editor, {styles[0].indicator, styles[1].indicator, styles[2].indicator, styles[3].indicator, styles[4].indicator});
	});
}
}
