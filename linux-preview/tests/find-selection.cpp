#include "menuCmdID.h"
#include "ScintillaEditBase.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QMainWindow>
#include <QMenu>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>

namespace {
struct Command
{
	int id;
	const char *shortcut;
	bool backwards, storesQuery;
};

constexpr Command commands[]{
	{IDM_SEARCH_SETANDFINDNEXT, "Ctrl+F3", false, true},
	{IDM_SEARCH_SETANDFINDPREV, "Ctrl+Shift+F3", true, true},
	{IDM_SEARCH_VOLATILE_FINDNEXT, "Ctrl+Alt+F3", false, false},
	{IDM_SEARCH_VOLATILE_FINDPREV, "Ctrl+Alt+Shift+F3", true, false}
};

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Find selection: %s", message);
}

struct Editor
{
	QMainWindow &window;
	ScintillaEditBase &page;
	QDialog &dialog;
	QComboBox &field;

	QAction &action(int id) const
	{
		for (auto *item : window.findChildren<QAction *>())
			if (item->data().toInt() == id && qobject_cast<QMenu *>(item->parent()))
				return *item;
		qFatal("Missing Search menu action %d", id);
	}

	void run(int id) const
	{
		auto &item = action(id);
		if (!item.isEnabled())
			qFatal("Disabled Search menu action %d", id);
		item.trigger();
		QCoreApplication::processEvents();
	}

	QAbstractButton &button(const QString &label) const
	{
		for (auto *item : dialog.findChildren<QAbstractButton *>())
			if (item->text().remove('&') == label)
				return *item;
		qFatal("Missing Find control %s", qPrintable(label));
	}

	void select(sptr_t anchor, sptr_t caret) const { page.send(SCI_SETSEL, anchor, caret); }
	void caret(sptr_t pos) const { select(pos, pos); }

	void expect(sptr_t anchor, sptr_t caret, const char *what) const
	{
		const auto actualAnchor = page.send(SCI_GETANCHOR), actualCaret = page.send(SCI_GETCURRENTPOS);
		if (actualAnchor != anchor || actualCaret != caret)
			qFatal("%s: expected %lld..%lld, got %lld..%lld", what, qlonglong(anchor), qlonglong(caret),
				qlonglong(actualAnchor), qlonglong(actualCaret));
	}

	void reset(const QByteArray &text) const
	{
		page.send(SCI_CLEARALL);
		page.sends(SCI_ADDTEXT, text.size(), text.constData());
		caret(0);
		page.send(SCI_EMPTYUNDOBUFFER);
		page.send(SCI_SETSAVEPOINT);
	}

	QStringList history() const
	{
		QStringList items;
		for (int i = 0; i < field.count(); ++i)
			items.append(field.itemText(i));
		return items;
	}

	void seed(const QString &pattern, const QString &mode, bool whole = false) const
	{
		caret(1); // whitespace lets Ctrl+F retain the previous field
		run(IDM_SEARCH_FIND);
		check(dialog.isVisible(), "Find opens from its menu");
		button("Обычный").click();
		button("Только целые слова").setChecked(whole);
		button("Учитывать регистр").setChecked(true);
		button("Зациклить поиск").setChecked(false);
		button(mode).click();
		field.setEditText(pattern);
		button("Найти Далее").click();
		check(history().value(0) == pattern, "only an executed dialog query enters the history dropdown");
		dialog.reject();
		check(!dialog.isVisible(), "modeless dialog closed");
	}

	void unchanged(const QByteArray &text) const
	{
		const auto size = page.send(SCI_GETLENGTH);
		const auto *bytes = reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER));
		check(QByteArray(bytes, size) == text && !page.send(SCI_GETMODIFY) && !page.send(SCI_CANUNDO),
			"all selection search commands preserve the exact document and undo state");
	}
};

const QString normal = QStringLiteral("Обычный"), regex = QStringLiteral("Регуляр. выражен.");
const QString extended = QStringLiteral("Расширенный (\\n, \\r, \\t, \\0, \\x...)");

void plain(Editor &e)
{
	const QByteArray text("  OLD  Fox  foxes  FOX  Fox  OLD  Fox  ");
	e.reset(text);
	for (const auto &cmd : commands)
		check(e.action(cmd.id).isEnabled() && e.action(cmd.id).shortcut() == QKeySequence(cmd.shortcut), "four native keyboard bindings");
	check(e.action(IDM_SEARCH_FINDNEXT).shortcut() == QKeySequence("F3") && !e.action(IDM_SEARCH_FINDNEXT).isEnabled(), "fresh F3 has no previous query");
	e.select(7, 10);
	e.run(IDM_SEARCH_VOLATILE_FINDNEXT);
	e.expect(12, 15, "fresh volatile search includes a case-insensitive partial word");
	check(!e.dialog.isVisible() && e.field.currentText().isEmpty() && e.history().isEmpty()
		&& !e.action(IDM_SEARCH_FINDNEXT).isEnabled(), "volatile search leaves a fresh F3 and field empty");
	e.select(7, 10);
	e.run(IDM_SEARCH_SETANDFINDNEXT);
	e.expect(12, 15, "fresh set and find");
	e.caret(1);
	e.run(IDM_SEARCH_FINDNEXT);
	e.expect(7, 10, "fresh F3 repeats the stored selection");
	check(!e.dialog.isVisible() && e.field.currentText() == "Fox" && e.history().isEmpty(), "set and find fills the field without adding a history item");

	for (const auto &cmd : commands)
	{
		e.seed("OLD", normal, true);
		e.expect(2, 5, "seeded whole-word, case-sensitive query without wrap");
		const auto previousHistory = e.history();
		const sptr_t start = cmd.backwards ? 24 : 7;
		const sptr_t found = cmd.storesQuery ? (cmd.backwards ? 7 : 24) : (cmd.backwards ? 19 : 12);
		e.select(start, start + 3);
		e.run(cmd.id);
		e.expect(found, found + 3, "selected search respects direction and its effective flags");
		e.caret(start + 1);
		e.run(cmd.id);
		e.expect(found, found + 3, "the word under a bare caret is used");
		const QString expected = cmd.storesQuery ? "Fox" : "OLD";
		const sptr_t repeat = cmd.storesQuery ? 7 : 2;
		e.caret(1);
		e.run(IDM_SEARCH_FINDNEXT);
		e.expect(repeat, repeat + 3, "F3 uses the stored query after a selection command");
		e.caret(1);
		e.run(IDM_SEARCH_FIND);
		check(e.dialog.isVisible() && e.field.currentText() == expected && e.history() == previousHistory,
			"reopened Find shows the proper query and unchanged dropdown");
		check(e.button(normal).isChecked() && e.button("Учитывать регистр").isChecked()
			&& e.button("Только целые слова").isChecked() && !e.button("Зациклить поиск").isChecked(), "dialog options preserved");
		e.dialog.reject();
		e.caret(1);
		e.run(cmd.id);
		e.expect(1, 1, "caret on whitespace");
		check(e.field.currentText() == expected, "empty token preserves previous field");
		const sptr_t edge = cmd.backwards ? 7 : 34;
		e.select(edge, edge + 3);
		e.run(cmd.id);
		const auto wrapped = cmd.storesQuery ? edge : cmd.backwards ? 34 : 7;
		e.expect(wrapped, wrapped + 3, "only the volatile command forces wrap at the edge");
	}
	e.unchanged(text);
}

void modes(Editor &e)
{
	for (const auto &mode : {regex, extended})
	{
		const bool re = mode == regex;
		const QByteArray text = re ? QByteArray("  OLD1 p.q pXq p.q pZq OLD2 p.q  ") : QByteArray("  OLD1 \\n A\n B\\n C\n OLD2  ");
		const QByteArray token = re ? QByteArray("p.q") : QByteArray("\\n");
		const QString seed = re ? "OLD." : "OLD";
		e.reset(text);
		for (const auto &cmd : commands)
		{
			e.seed(seed, mode);
			const auto before = e.history();
			const auto first = text.indexOf(token), last = text.lastIndexOf(token);
			const auto start = cmd.backwards ? last : first;
			const auto literal = cmd.backwards ? text.lastIndexOf(token, last - 1) : text.indexOf(token, first + token.size());
			e.select(start, start + token.size());
			e.run(cmd.id);
			e.expect(literal, literal + token.size(), "immediate command searches literally even in regex and extended modes");
			e.caret(re ? 18 : 1);
			e.run(IDM_SEARCH_FINDNEXT);
			const sptr_t expected = re ? (cmd.storesQuery ? 19 : 23) : (cmd.storesQuery ? text.indexOf('\n') : 2);
			const sptr_t length = re ? (cmd.storesQuery ? 3 : 4) : (cmd.storesQuery ? 1 : 3);
			e.expect(expected, expected + length, "F3 reinterprets the last stored query using the dialog mode");
			check(e.button(mode).isChecked() && e.field.currentText() == (cmd.storesQuery ? QString::fromUtf8(token) : seed)
				&& e.history() == before && !e.dialog.isVisible(), "immediate searches do not change mode, history or dialog visibility");
		}
		e.unchanged(text);
	}
}

void lengths(Editor &e)
{
	const auto exact = QString::fromUtf8("🌍").repeated(1024).toUtf8();
	const auto over = QString::fromUtf8("Ж").repeated(1025).toUtf8();
	const QByteArray text = "  OLD " + exact + " " + exact + " " + over + " " + over + " ";
	e.reset(text);
	e.seed("OLD", normal);
	const auto before = e.history();
	const auto exact1 = text.indexOf(exact), exact2 = text.lastIndexOf(exact);
	const auto over1 = text.indexOf(over), over2 = text.lastIndexOf(over);
	for (const auto &cmd : commands)
	{
		const auto from = cmd.backwards ? exact2 : exact1, to = cmd.backwards ? exact1 : exact2;
		e.select(from, from + exact.size());
		e.run(cmd.id);
		e.expect(to, to + exact.size(), "1024 four-byte Unicode characters are accepted");
		const auto saved = e.field.currentText();
		if (cmd.storesQuery)
			check(saved.toUtf8() == exact, "the field receives the full 1024-character query");
		const auto source = cmd.backwards ? over2 : over1, other = cmd.backwards ? over1 : over2;
		e.select(source, source + over.size());
		e.run(cmd.id);
		const auto target = cmd.storesQuery ? source : other;
		e.expect(target, target + over.size(), "1025 characters exceed the field threshold and remain valid for a volatile search");
		check(e.field.currentText() == saved && e.history() == before, "over-threshold selection leaves field and history intact");
	}
	e.unchanged(text);
}

void folded(Editor &e)
{
	const QByteArray text(" // needle\nfn outer() {\n  if ready {\n    needle();\n  }\n"
		"  if later {\n    finish();\n  }\n}\n// needle\nfn other() {\n  untouched();\n}\n");
	e.reset(text);
	e.run(IDM_LANG_RUST);
	e.page.send(SCI_COLOURISE, 0, -1);
	const auto inside = text.indexOf("needle();");
	auto visible = [&](int line) { return e.page.send(SCI_GETLINEVISIBLE, line) != 0; };
	for (const auto &cmd : commands)
	{
		const auto source = cmd.backwards ? text.lastIndexOf("needle") : text.indexOf("needle");
		e.select(source, source + 6);
		e.run(IDM_VIEW_FOLDALL);
		check(!visible(3) && !visible(6) && !visible(11), "real Rust lexer folds both nested bodies and an unrelated function");
		e.run(cmd.id);
		e.expect(inside, inside + 6, "selection search reaches the nested match");
		check(visible(3) && !visible(6) && !visible(11), "a nested match opens its ancestors and leaves unrelated folds closed");
	}
	e.seed(QStringLiteral("needle\\(\\);[\\s\\S]+?finish"), regex);
	e.caret(0);
	e.run(IDM_VIEW_FOLDALL);
	check(!visible(3) && !visible(6), "both ends of the multiline result start inside closed sibling folds");
	e.run(IDM_SEARCH_FINDNEXT);
	e.expect(inside, text.indexOf("finish") + 6, "F3 selects the full multiline result");
	check(visible(3) && visible(6) && !visible(11), "F3 reveals both ends of the match and keeps other functions folded");
	e.unchanged(text);
}

void verify()
{
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(widget))
		{
			auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
			auto *page = tabs ? qobject_cast<ScintillaEditBase *>(tabs->currentWidget()) : nullptr;
			auto *dialog = window->findChild<QDialog *>("findDialog");
			check(page && dialog, "real editor and associated Find dialog");
			for (auto *field : dialog->findChildren<QComboBox *>())
				if (field->accessibleName() == "Найти")
				{
					Editor editor{*window, *page, *dialog, *field};
					plain(editor);
					modes(editor);
					lengths(editor);
					folded(editor);
					std::puts("PASS four selection search menu commands, F3, case, wrap, modes, history, Unicode length threshold and nested folds");
					qApp->quit();
					return;
				}
			qFatal("Missing editable Find field");
		}
	qFatal("Missing main editor window");
}

void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
