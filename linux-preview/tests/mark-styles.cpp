#include "menuCmdID.h"
#include "ScintillaEditBase.h"
#include "../../lexilla/include/SciLexer.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QGroupBox>
#include <QImage>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>
#include <utility>

namespace {
using Range = std::pair<sptr_t, sptr_t>;
using Ranges = QList<Range>;

struct Style
{
	int indicator, one, all, clear, next, previous, copy;
	QRgb light, dark;
};

constexpr Style styles[] = {
	{25, IDM_SEARCH_MARKONEEXT1, IDM_SEARCH_MARKALLEXT1, IDM_SEARCH_UNMARKALLEXT1, IDM_SEARCH_GONEXTMARKER1, IDM_SEARCH_GOPREVMARKER1, IDM_SEARCH_STYLE1TOCLIP, 0x00ffff, 0x88b090},
	{24, IDM_SEARCH_MARKONEEXT2, IDM_SEARCH_MARKALLEXT2, IDM_SEARCH_UNMARKALLEXT2, IDM_SEARCH_GONEXTMARKER2, IDM_SEARCH_GOPREVMARKER2, IDM_SEARCH_STYLE2TOCLIP, 0xff8000, 0xf8f893},
	{23, IDM_SEARCH_MARKONEEXT3, IDM_SEARCH_MARKALLEXT3, IDM_SEARCH_UNMARKALLEXT3, IDM_SEARCH_GONEXTMARKER3, IDM_SEARCH_GOPREVMARKER3, IDM_SEARCH_STYLE3TOCLIP, 0xffff00, 0xf18c96},
	{22, IDM_SEARCH_MARKONEEXT4, IDM_SEARCH_MARKALLEXT4, IDM_SEARCH_UNMARKALLEXT4, IDM_SEARCH_GONEXTMARKER4, IDM_SEARCH_GOPREVMARKER4, IDM_SEARCH_STYLE4TOCLIP, 0x8000ff, 0x408040},
	{21, IDM_SEARCH_MARKONEEXT5, IDM_SEARCH_MARKALLEXT5, IDM_SEARCH_UNMARKALLEXT5, IDM_SEARCH_GONEXTMARKER5, IDM_SEARCH_GOPREVMARKER5, IDM_SEARCH_STYLE5TOCLIP, 0x008000, 0x968cf1}
};

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Mark styles: %s", message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id && qobject_cast<QMenu *>(item->parent()))
		{
			if (!item->isEnabled())
				qFatal("Disabled style menu action %d", id);
			return *item;
		}
	qFatal("Missing style menu action %d", id);
}

void run(QMainWindow &window, int id) { action(window, id).trigger(); }

Ranges marks(const ScintillaEditBase &editor, int style)
{
	Ranges result;
	const auto length = editor.send(SCI_GETLENGTH);
	for (sptr_t i = 0; i < length; ++i)
		if (editor.send(SCI_INDICATORVALUEAT, style, i))
		{
			const auto start = i;
			while (i + 1 < length && editor.send(SCI_INDICATORVALUEAT, style, i + 1))
				++i;
			result.emplaceBack(start, i + 1);
		}
	return result;
}

void reset(ScintillaEditBase &editor, const QByteArray &text)
{
	editor.send(SCI_SETSELECTIONMODE, SC_SEL_STREAM);
	editor.send(SCI_CLEARALL);
	editor.sends(SCI_ADDTEXT, text.size(), text.constData());
	editor.send(SCI_SETSEL, 0, 0);
	editor.send(SCI_EMPTYUNDOBUFFER);
	editor.send(SCI_SETSAVEPOINT);
}

void copy(QMainWindow &window, int id, const QByteArray &expected)
{
	run(window, id);
	const auto actual = QApplication::clipboard()->text().toUtf8();
	if (actual != expected)
		qFatal("Menu copy %d: expected %s, got %s", id, expected.toHex(' ').constData(), actual.toHex(' ').constData());
}

void markFind(QMainWindow &window)
{
	run(window, IDM_SEARCH_MARK);
	auto *dialog = window.findChild<QDialog *>("findDialog");
	auto *button = dialog ? dialog->findChild<QPushButton *>("markAll") : nullptr;
	check(button, "opened real Mark dialog from Search menu");
	button->click();
	dialog->hide();
}

void preferences(QMainWindow &window, bool restart)
{
	bool visited = false;
	QTimer::singleShot(0, &window, [&] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		auto *list = dialog ? dialog->findChild<QListWidget *>() : nullptr;
		check(list, "Preferences opened from the Settings menu");
		const auto items = list->findItems("Подсветка", Qt::MatchExactly);
		check(items.size() == 1, "native highlighting category");
		const int row = list->row(items.first());
		const auto newDocument = list->findItems("Новый Документ", Qt::MatchExactly);
		const auto backup = list->findItems("Резервное Копирование", Qt::MatchExactly);
		check(newDocument.size() == 1 && backup.size() == 1 && list->row(newDocument.first()) < row
			&& row < list->row(backup.first()), "highlighting follows new document preferences and precedes backup");
		list->setCurrentItem(items.first());
		auto *match = dialog->findChild<QCheckBox *>("markAllMatchCase");
		auto *word = dialog->findChild<QCheckBox *>("markAllWholeWordOnly");
		auto *group = word ? qobject_cast<QGroupBox *>(word->parentWidget()) : nullptr;
		check(match && word && group && group->title() == "Пометить все Совпадения", "localized settings group");
		check(match->isVisible() && word->isVisible() && match->parentWidget() == group
			&& match->text() == "Учитывать регистр" && word->text() == "Только целые слова", "both original settings");
		check(match->isChecked() == restart && word->isChecked() != restart, "default or restored options");
		if (!restart)
		{
			match->click();
			word->click();
		}
		visited = true;
		dialog->accept();
	});
	run(window, IDM_SETTING_PREFERENCE);
	check(visited, "highlighting preferences opened");
	QSettings settings(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	check(settings.value("MarkAll/matchCase").toBool() && !settings.value("MarkAll/wholeWordOnly", true).toBool(), "chosen menu options in QSettings");
}

void colours(QMainWindow &window, ScintillaEditBase &editor)
{
	const auto original = qApp->palette();
	for (Qt::GlobalColor base : {Qt::black, Qt::white})
	{
		auto palette = original;
		palette.setColor(QPalette::Base, base);
		qApp->setPalette(palette);
		QCoreApplication::processEvents();
		QCoreApplication::processEvents(); // Palette propagation schedules the window's deferred editor update.
		for (const auto &style : styles)
		{
			const auto rgb = QColor::fromRgb(base == Qt::white ? style.light : style.dark);
			const auto expected = rgb.red() | rgb.green() << 8 | rgb.blue() << 16;
			const auto actual = editor.send(SCI_INDICGETFORE, style.indicator);
			if (actual != expected)
				qFatal("Style %d has colour %06lx, expected %06x (editor base %s)", style.indicator,
					static_cast<unsigned long>(actual), expected, qPrintable(editor.palette().color(QPalette::Base).name()));
			check(editor.send(SCI_INDICGETSTYLE, style.indicator) == INDIC_ROUNDBOX && editor.send(SCI_INDICGETALPHA, style.indicator) == 100
				&& editor.send(SCI_INDICGETUNDER, style.indicator), "upstream rounded translucent indicator under text");
			for (int id : {style.one, style.all, style.clear, style.next, style.previous, style.copy})
			{
				const auto swatch = action(window, id).icon().pixmap(16, 16).toImage();
				check(!swatch.isNull() && swatch.pixelColor(1, 1) == rgb && swatch.pixelColor(0, 0) == Qt::black,
					"every per-style menu item has its matching coloured square");
			}
		}
	}
	qApp->setPalette(original);
	QCoreApplication::processEvents();
}

void tokens(QMainWindow &window, ScintillaEditBase &editor)
{
	reset(editor, "| zip ZIP zipper zip |");
	int digit = 0;
	for (const auto &style : styles)
	{
		++digit;
		check(action(window, style.next).shortcut() == QKeySequence(QString("Ctrl+%1").arg(digit))
			&& action(window, style.previous).shortcut() == QKeySequence(QString("Ctrl+Shift+%1").arg(digit)), "stock navigation shortcuts");
		editor.send(SCI_SETSEL, 3, 3);
		run(window, style.one);
		check(marks(editor, style.indicator) == Ranges{{2, 5}} && editor.send(SCI_GETSELECTIONEMPTY)
			&& editor.send(SCI_GETCURRENTPOS) == 3, "style one leaves the caret inside the word");
		run(window, style.all);
		check(marks(editor, style.indicator) == Ranges{{2, 5}, {6, 9}, {17, 20}}, "default whole-word insensitive style all");
		check(editor.send(SCI_GETANCHOR) == 2 && editor.send(SCI_GETCURRENTPOS) == 5, "style all selects the word under the caret");
		copy(window, style.copy, "zip\r\nZIP\r\nzip\r\n");
		editor.send(SCI_SETSEL, 0, 0);
		run(window, style.next);
		check(editor.send(SCI_GETANCHOR) == 2 && editor.send(SCI_GETCURRENTPOS) == 5, "next menu selects the first mark forwards");
		editor.send(SCI_SETSEL, 16, 16);
		run(window, style.previous);
		check(editor.send(SCI_GETANCHOR) == 9 && editor.send(SCI_GETCURRENTPOS) == 6, "previous menu selects the preceding mark backwards");
		editor.send(SCI_SETSEL, 12, 12);
		run(window, style.all);
		check(marks(editor, style.indicator) == Ranges{{2, 5}, {6, 9}, {10, 16}, {17, 20}}, "a later token accumulates in the same colour");
		run(window, style.clear);
		check(marks(editor, style.indicator).isEmpty(), "clear one colour");
	}
	editor.send(SCI_SETSEL, 2, 5);
	run(window, styles[1].one);
	markFind(window);
	const auto ordinary = marks(editor, SCE_UNIVERSAL_FOUND_STYLE);
	preferences(window, false);
	check(!ordinary.isEmpty() && marks(editor, SCE_UNIVERSAL_FOUND_STYLE) == ordinary && marks(editor, 24) == Ranges{{2, 5}},
		"changing preferences preserves both ordinary marks and existing coloured marks");
	editor.send(SCI_SETSEL, 5, 2);
	run(window, styles[0].all);
	check(marks(editor, 25) == Ranges{{2, 5}, {10, 13}, {17, 20}}, "per-style settings select case-sensitive substrings");
	check(editor.send(SCI_GETANCHOR) == 5 && editor.send(SCI_GETCURRENTPOS) == 2, "direction of nonempty selection survives search");

	const auto withNul = QByteArrayLiteral("foo\0bar");
	const auto withSlash = QByteArrayLiteral("foo\\n\0bar");
	reset(editor, "foo " + withNul + " " + withSlash);
	editor.send(SCI_SETSEL, 4, 4 + withNul.size());
	run(window, styles[0].all);
	check(marks(editor, 25) == Ranges{{4, 4 + withNul.size()}}, "literal NUL distinguishes foo from foo followed by NUL and bar");
	const auto last = editor.send(SCI_GETLENGTH);
	editor.send(SCI_SETSEL, last - withSlash.size(), last);
	run(window, styles[1].all);
	copy(window, styles[1].copy, withSlash);

	const QByteArray multi("bb aa # aa\nbb\n # bb\naa\n");
	reset(editor, multi);
	editor.send(SCI_SETEOLMODE, SC_EOL_LF);
	editor.send(SCI_SETSEL, 3, 5);
	editor.send(SCI_ADDSELECTION, 2, 0);
	run(window, styles[2].all);
	const auto match = multi.indexOf("aa\nbb\n");
	check(marks(editor, 23) == Ranges{{match, match + 6}}, "multiple selection uses creation order and trailing document EOL");
	run(window, styles[3].one);
	check(marks(editor, 22) == Ranges{{0, 2}}, "style one uses only the main stream selection");

	const QByteArray columns("00aa00\r\n00bb00\r\n aa\r\nbb\r\n");
	reset(editor, columns);
	editor.send(SCI_SETEOLMODE, SC_EOL_CRLF);
	editor.send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE);
	editor.send(SCI_SETRECTANGULARSELECTIONANCHOR, editor.send(SCI_POSITIONFROMLINE, 1) + 4);
	editor.send(SCI_SETRECTANGULARSELECTIONCARET, 2);
	run(window, styles[2].all);
	const auto rows = columns.indexOf("aa\r\nbb\r\n");
	check(marks(editor, 23) == Ranges{{rows, rows + 8}}, "upwards rectangle searches rows in document order with CRLF separators");

	reset(editor, "fox fox");
	editor.send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE);
	editor.send(SCI_SETRECTANGULARSELECTIONANCHOR, 1);
	editor.send(SCI_SETRECTANGULARSELECTIONCARET, 1);
	run(window, styles[0].all);
	check(marks(editor, 25).isEmpty(), "an empty rectangle cannot expand to a stream selection for style all");
	run(window, styles[0].one);
	check(marks(editor, 25) == Ranges{{0, 3}}, "style one still marks the word under the rectangular caret");

	const QByteArray word(1100, 'k');
	reset(editor, word + " " + word);
	editor.send(SCI_SETSEL, 0, word.size());
	run(window, styles[0].all);
	check(marks(editor, 25) == Ranges{{0, 1100}, {1101, 2201}}, "selection search is independent of the Find field length limit");
}

void overlapping(QMainWindow &window, ScintillaEditBase &editor)
{
	reset(editor, "leftABCDE right\nend");
	editor.send(SCI_SETSEL, 0, 4);
	markFind(window);
	check(marks(editor, SCE_UNIVERSAL_FOUND_STYLE) == Ranges{{0, 4}}, "normal Find indicator is present");
	const Range selections[]{{4, 7}, {4, 6}, {5, 8}, {4, 7}, {14, 18}};
	for (int i = 0; i < 5; ++i)
	{
		editor.send(SCI_SETSEL, selections[i].first, selections[i].second);
		run(window, styles[i].one);
	}
	copy(window, IDM_SEARCH_ALLSTYLESTOCLIP, "AB\r\n----\r\nABC\r\n----\r\nABC\r\n----\r\nBCD\r\n----\r\nt\nen\r\n");
	run(window, styles[0].clear);
	copy(window, IDM_SEARCH_ALLSTYLESTOCLIP, "AB\r\n----\r\nABC\r\n----\r\nBCD\r\n----\r\nt\nen\r\n");
	run(window, IDM_SEARCH_CLEARALLMARKS);
	for (const auto &style : styles)
		check(marks(editor, style.indicator).isEmpty(), "clear all removed every custom colour");
	check(marks(editor, SCE_UNIVERSAL_FOUND_STYLE) == Ranges{{0, 4}}, "clear all preserves the ordinary Find marks");
	QApplication::clipboard()->setText("unchanged");
	copy(window, IDM_SEARCH_ALLSTYLESTOCLIP, "unchanged");
	copy(window, IDM_SEARCH_MARKEDTOCLIP, "left");
	check(!editor.send(SCI_GETMODIFY) && !editor.send(SCI_CANUNDO), "none of these menu operations edits the document");
}

void verify()
{
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(widget))
		{
			auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
			auto *editor = tabs ? qobject_cast<ScintillaEditBase *>(tabs->currentWidget()) : nullptr;
			check(editor, "real main editor");
			if (qEnvironmentVariableIsSet("PREVIEW_TEST_RESTART"))
			{
				preferences(*window, true);
				reset(*editor, "seed SEED seedling");
				editor->send(SCI_SETSEL, 0, 4);
				run(*window, styles[0].all);
				check(marks(*editor, 25) == Ranges{{0, 4}, {10, 14}}, "restarted editor searches using persisted settings");
				std::puts("PASS highlighting preferences and case-sensitive substring matching after restart");
				qApp->quit();
				return;
			}
			colours(*window, *editor);
			tokens(*window, *editor);
			overlapping(*window, *editor);
			std::puts("PASS all 32 colour-style commands, shortcuts, themes, literal searches, overlapping ranges and clipboard");
			qApp->quit();
			return;
		}
	qFatal("Missing main editor window");
}

void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
