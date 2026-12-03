// Probe of the View display modes inside the real editor process:
// Hide Lines, text direction RTL/LTR, fullscreen, always-on-top, post-it and
// distraction-free. Verifies the exact original contract: hiding never
// touches bytes/undo/save state, markers reveal hidden sections, every
// special mode restores what it hid — including panels hidden beforehand —
// and the restore button is always a way back.
#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include "../view-modes.h"

#include <QApplication>
#include <QMainWindow>
#include <QMenuBar>
#include <QStatusBar>
#include <QTabWidget>
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QDockWidget>
#include <QTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QImage>
#include <QPixmap>
#include <QTest>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char *message)
{
	if (!ok)
	{
		++failures;
		std::fprintf(stderr, "FAIL view-modes: %s\n", message);
	}
	else
		std::printf("PASS %s\n", message);
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("view-modes: missing command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	if (!item.isEnabled())
		qFatal("view-modes: disabled command %d", id);
	item.trigger();
	QCoreApplication::processEvents();
}

ScintillaEditBase *editor(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	if (!tabs)
		qFatal("view-modes: no document tabs");
	return static_cast<ScintillaEditBase *>(tabs->currentWidget());
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

// Ink bounding box of the first text line inside the widget grab — the same
// pixel-level evidence the independent acceptance measures. Margins are
// switched off by the probe so the ink is pure document text.
void inkBBox(ScintillaEditBase &page, int *minX, int *maxX)
{
	const auto pixmap = page.viewport()->grab();
	const auto img = pixmap.toImage().convertToFormat(QImage::Format_Grayscale8);
	const int lineHeight = static_cast<int>(page.send(SCI_TEXTHEIGHT, 0));
	const int rows = qMin(lineHeight + 2, img.height());
	int lo = img.width(), hi = -1;
	for (int y = 0; y < rows; ++y)
		for (int x = 0; x < img.width(); ++x) // the viewport holds no scrollbars
			if (img.pixelColor(x, y).value() < 128)
			{
				lo = qMin(lo, x);
				hi = qMax(hi, x);
			}
	*minX = lo;
	*maxX = hi;
}

void key(ScintillaEditBase &page, int qtKey, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
	QKeyEvent press(QEvent::KeyPress, qtKey, modifiers);
	QApplication::sendEvent(&page, &press);
	QCoreApplication::processEvents();
}

void click(ScintillaEditBase &page, const QPoint &pos)
{
	QMouseEvent press(QEvent::MouseButtonPress, pos, page.mapToGlobal(pos), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(&page, &press);
	QMouseEvent release(QEvent::MouseButtonRelease, pos, page.mapToGlobal(pos), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(&page, &release);
	QCoreApplication::processEvents();
}

void run()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	if (!window)
		qFatal("view-modes: no main window");
	auto &win = *window;
	auto *page = editor(win);
	if (!page)
		qFatal("view-modes: no editor page");

	// --- command presence and shortcuts from the original menu ---
	for (int id : {IDM_VIEW_HIDELINES, IDM_VIEW_POSTIT, IDM_VIEW_ALWAYSONTOP, IDM_VIEW_DISTRACTIONFREE, IDM_VIEW_FULLSCREENTOGGLE, IDM_EDIT_RTL, IDM_EDIT_LTR})
		action(win, id);
	check(action(win, IDM_VIEW_HIDELINES).shortcut().toString() == QStringLiteral("Alt+H"), "hide lines shortcut Alt+H");
	check(action(win, IDM_VIEW_FULLSCREENTOGGLE).shortcut().toString() == QStringLiteral("F11"), "fullscreen shortcut F11");
	check(action(win, IDM_VIEW_POSTIT).shortcut().toString() == QStringLiteral("F12"), "post-it shortcut F12");

	// --- Hide Lines: pure display operation ---
	page->send(SCI_CLEARALL);
	const QByteArray fixture = "one\ntwo\nthree\nfour\nfive\nsix\nseven\n";
	page->sends(SCI_ADDTEXT, fixture.size(), fixture.constData());
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETSAVEPOINT);
	const QByteArray before = contents(*page);
	// select lines two..three (1-based lines 2-3 => zero-based 1-2)
	// Select exactly lines 2-3 (zero-based 1-2) ending at the end of line 2 —
	// a caret at the start of the next line would inclusively hide it too,
	// which is the documented behaviour of the original.
	const auto posLine1 = page->send(SCI_POSITIONFROMLINE, 1);
	const auto posLine2end = page->send(SCI_GETLINEENDPOSITION, 2);
	page->send(SCI_SETSEL, posLine1, posLine2end);
	command(win, IDM_VIEW_HIDELINES);
	check(contents(*page) == before, "hide lines: bytes unchanged");
	check(page->send(SCI_GETMODIFY) == 0, "hide lines: document still unmodified");
	check(page->send(SCI_GETLINEVISIBLE, 1) == 0 && page->send(SCI_GETLINEVISIBLE, 2) == 0, "hide lines: lines 2-3 hidden");
	check(page->send(SCI_GETLINEVISIBLE, 0) == 1 && page->send(SCI_GETLINEVISIBLE, 3) == 1, "hide lines: neighbours visible");
	check(page->send(SCI_CANUNDO) == 0, "hide lines: no undo entry added");
	check((page->send(SCI_MARKERGET, 0) & (1 << 19)) != 0, "hide lines: begin marker at line 1");
	check((page->send(SCI_MARKERGET, 3) & (1 << 18)) != 0, "hide lines: end marker at line 4");
	// reveal through the same path the margin click uses
	check(NppHiddenLines::revealClicked(*page, 0), "hide lines: marker click reveals");
	check(page->send(SCI_GETLINEVISIBLE, 1) == 1 && page->send(SCI_GETLINEVISIBLE, 2) == 1, "hide lines: lines visible again");
	check(contents(*page) == before, "hide lines: bytes unchanged after reveal");
	check((page->send(SCI_MARKERGET, 0) & (1 << 19)) == 0, "hide lines: begin marker removed");

	// edge protection: selecting everything must keep first/last line visible
	page->send(SCI_SETSEL, 0, page->send(SCI_GETLENGTH));
	command(win, IDM_VIEW_HIDELINES);
	check(page->send(SCI_GETLINEVISIBLE, 0) == 1, "hide lines: first line cannot hide");
	check(page->send(SCI_GETLINEVISIBLE, page->send(SCI_GETLINECOUNT) - 1) == 1, "hide lines: last line cannot hide");

	// --- Text direction: the real mirrored editing surface ---
	// Pixel evidence first: a simple string must actually move to the right
	// side, with glyphs staying readable — not a flipped QWidget property.
	page->send(SCI_CLEARALL);
	for (int margin = 0; margin < 5; ++margin)
		page->send(SCI_SETMARGINWIDTHN, margin, 0);
	const QByteArray simple = "abcde\n";
	page->sends(SCI_ADDTEXT, simple.size(), simple.constData());
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETSEL, 0, 0);
	QCoreApplication::processEvents();
	int loL = 0, hiL = 0;
	inkBBox(*page, &loL, &hiL);
	const int width = page->viewport()->width();
	check(loL >= 0 && hiL > loL && hiL < width / 2, "RTL pixels: simple string starts on the left in LTR");
	command(win, IDM_EDIT_RTL);
	check(page->layoutDirection() == Qt::RightToLeft, "RTL: editor widget direction flipped");
	check(action(win, IDM_EDIT_RTL).isChecked() && !action(win, IDM_EDIT_LTR).isChecked(), "RTL: checkmarks");
	QCoreApplication::processEvents();
	QCoreApplication::processEvents();
	int loR = 0, hiR = 0;
	inkBBox(*page, &loR, &hiR);
	check(hiR > width / 2, "RTL pixels: simple string moved to the right half");
	// Exact mirror like the original: the right edge after mirroring matches
	// width minus the left edge before, within a few pixels of rounding.
	check(qAbs(hiR - (width - loL)) <= 4, "RTL pixels: mirrored edge matches the exact mirror axis");
	check(qAbs((hiR - loR) - (hiL - loL)) <= 4, "RTL pixels: string width preserved — glyphs not distorted");
	std::printf("INFO rtl pixels: LTR %d..%d RTL %d..%d width %d\n", loL, hiL, loR, hiR, width);

	// The exact rendered example of the accepted mirror backend: the logical
	// document "FILE 1234567" must paint in the visual order 7654321 ELIF —
	// the same glyphs in reverse order, undistorted. Rendered proof: the ink
	// of the RTL line, cropped to its bounding box, matches the ink of the
	// LTR reference string "7654321 ELIF" row by row, while the logical bytes
	// of the document never change.
	auto inkRows = [&page](int rows) {
		const auto img = page->viewport()->grab().toImage().convertToFormat(QImage::Format_Grayscale8);
		int lo = img.width(), hi = -1;
		for (int y = 0; y < qMin(rows, img.height()); ++y)
			for (int x = 0; x < img.width(); ++x)
				if (img.pixelColor(x, y).value() < 128)
				{
					lo = qMin(lo, x);
					hi = qMax(hi, x);
				}
		QStringList bits;
		for (int y = 0; y < qMin(rows, img.height()); ++y)
		{
			QString row;
			for (int x = lo; x <= hi; ++x)
				row += img.pixelColor(x, y).value() < 128 ? QLatin1Char('#') : QLatin1Char('.');
			bits.append(row);
		}
		return bits;
	};
	const int lineHeight = static_cast<int>(page->send(SCI_TEXTHEIGHT, 0));
	const QByteArray logical = "FILE 1234567\n";
	page->send(SCI_CLEARALL);
	page->sends(SCI_ADDTEXT, logical.size(), logical.constData());
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETSEL, 0, 0);
	QCoreApplication::processEvents();
	QCoreApplication::processEvents();
	const QStringList mirroredInk = inkRows(lineHeight + 2);
	const QByteArray logicalKept = contents(*page);
	// The LTR reverse reference: exactly the visual order the mirror must show.
	command(win, IDM_EDIT_LTR);
	page->send(SCI_CLEARALL);
	const QByteArray reference = "7654321 ELIF\n";
	page->sends(SCI_ADDTEXT, reference.size(), reference.constData());
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETSEL, 0, 0);
	QCoreApplication::processEvents();
	QCoreApplication::processEvents();
	const QStringList referenceInk = inkRows(lineHeight + 2);
	check(logicalKept.startsWith("FILE 1234567"), "RTL mirror fixture: logical bytes unchanged");
	// Per-character mirrored positioning can round a pixel differently than
	// one continuous LTR run, so rows are compared through their overlap at
	// the best small horizontal shift instead of demanding equal widths.
	int matchingRows = 0, comparedRows = 0;
	for (int y = 0; y < qMin(mirroredInk.size(), referenceInk.size()); ++y)
	{
		const QString a = mirroredInk[y], b = referenceInk[y];
		if (a.isEmpty() || b.isEmpty())
			continue;
		++comparedRows;
		double best = 0.0;
		for (int shift = -4; shift <= 4; ++shift)
		{
			int same = 0, total = 0;
			for (int x = 0; x < a.size(); ++x)
			{
				const int bx = x + shift;
				if (bx < 0 || bx >= b.size())
					continue;
				++total;
				if (a[x] == b[bx])
					++same;
			}
			if (total > 0)
				best = qMax(best, static_cast<double>(same) / total);
		}
		if (best >= 0.92)
			++matchingRows;
	}
	check(comparedRows > 0 && matchingRows * 100 >= comparedRows * 85,
	      "RTL mirror fixture: FILE 1234567 paints as 7654321 ELIF — undistorted glyphs in reverse");
	std::printf("INFO rtl mirror fixture: rows %d/%d matched, widths %d/%d\n", matchingRows, comparedRows,
	            mirroredInk.value(0).size(), referenceInk.value(0).size());
	// Back to the mirrored document the rest of this section drives.
	command(win, IDM_EDIT_RTL);

	// Physical keyboard: the exact command remapping of the original
	// changeTextDirection — in RTL the Right key performs CHARLEFT.
	page->send(SCI_SETSEL, 4, 4);
	key(*page, Qt::Key_Right);
	check(page->send(SCI_GETCURRENTPOS) == 3, "RTL keys: Right performs CHARLEFT");
	key(*page, Qt::Key_Left);
	check(page->send(SCI_GETCURRENTPOS) == 4, "RTL keys: Left performs CHARRIGHT");

	// Unicode fixture: Hebrew letters with embedded digits and Latin. Caret
	// positions are byte positions — never confuse UTF-8 lengths with columns.
	page->send(SCI_CLEARALL);
	const QByteArray rtlFixture = QString::fromUtf8("שניים 123 abc\n").toUtf8();
	page->sends(SCI_ADDTEXT, rtlFixture.size(), rtlFixture.constData());
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETSEL, 0, 0);
	key(*page, Qt::Key_Left); // CHARRIGHT in RTL — forward one Hebrew char (2 bytes)
	check(page->send(SCI_GETCURRENTPOS) == 2, "RTL keys: Left advances one Hebrew character, not one byte");
	key(*page, Qt::Key_Right); // CHARLEFT — back to the start
	check(page->send(SCI_GETCURRENTPOS) == 0, "RTL keys: Right retreats one Hebrew character");
	// Ctrl+Right is WORDLEFT in RTL per the original assignment.
	page->send(SCI_SETSEL, 8, 8);
	key(*page, Qt::Key_Right, Qt::ControlModifier);
	check(page->send(SCI_GETCURRENTPOS) < 8, "RTL keys: Ctrl+Right performs WORDLEFT");
	// Shift+Left extends the selection forward (CHARRIGHTEXTEND).
	page->send(SCI_SETSEL, 0, 0);
	key(*page, Qt::Key_Left, Qt::ShiftModifier);
	check(page->send(SCI_GETSELECTIONEND) == 2 && page->send(SCI_GETSELECTIONSTART) == 0,
		"RTL keys: Shift+Left extends over one Hebrew character");

	// Mouse: clicking the visible glyph must hit exactly that character.
	// The visual position is the mirror of the logical one; the probe computes
	// it through the Scintilla-reported logical x of the character span.
	page->send(SCI_SETSEL, 0, 0);
	const auto posFirst = 0; // first Hebrew char, bytes 0-1
	const auto posSecond = 2;
	const int x0 = page->send(SCI_POINTXFROMPOSITION, 0, posFirst);
	const int x2 = page->send(SCI_POINTXFROMPOSITION, 0, posSecond);
	const int y = page->send(SCI_POINTYFROMPOSITION, 0, posFirst) + 3;
	// Mirror of the logical span [x0, x2] is [W - x2, W - x0]; click its middle.
	const int visualX = width - (x0 + x2) / 2;
	click(*page, QPoint(visualX, y));
	const auto hit = page->send(SCI_GETCURRENTPOS);
	check(hit >= posFirst && hit <= posSecond, "RTL mouse: click on the visible first glyph hits it");
	std::printf("INFO rtl mouse: visualX %d hit %ld (expect 0..2)\n", visualX, static_cast<long>(hit));

	// Editing still works on the mirrored surface; bytes and undo stay exact.
	key(*page, Qt::Key_Delete);
	check(contents(*page) == rtlFixture.mid(2), "RTL edit: Delete removes the mirrored-target character bytes");
	page->send(SCI_UNDO);
	check(contents(*page) == rtlFixture, "RTL edit: undo restores the exact bytes");

	// a second tab is independent
	command(win, IDM_FILE_NEW);
	QCoreApplication::processEvents();
	auto *page2 = editor(win);
	check(page2 && page2 != page, "RTL: second tab created");
	check(page2->layoutDirection() == Qt::LeftToRight, "RTL: second tab unaffected");
	check(page2->viewport()->property("nppRTL").toBool() == false, "RTL: second tab surface not mirrored");
	// a real clone in the other view inherits the mirrored surface of the
	// shared document, exactly like the original per-buffer direction.
	command(win, IDM_FILE_CLOSE);
	QCoreApplication::processEvents();
	command(win, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	QCoreApplication::processEvents();
	bool cloneMirrored = false, cloneKeys = false;
	for (auto *tabs2 : win.findChildren<QTabWidget *>())
		for (int i = 0; i < tabs2->count(); ++i)
		{
			auto *candidate = static_cast<ScintillaEditBase *>(tabs2->widget(i));
			if (candidate && candidate != page && candidate->send(SCI_GETDOCPOINTER) == page->send(SCI_GETDOCPOINTER))
			{
				cloneMirrored = candidate->viewport()->property("nppRTL").toBool();
				candidate->send(SCI_SETSEL, 4, 4);
				key(*candidate, Qt::Key_Right);
				// the Hebrew fixture: byte position 4 is a character boundary,
				// so CHARLEFT lands on the previous boundary at 2, never mid-char
				cloneKeys = candidate->send(SCI_GETCURRENTPOS) == 2;
			}
		}
	check(cloneMirrored, "RTL clone: other-view copy surface mirrored");
	check(cloneKeys, "RTL clone: other-view copy has the remapped keys");
	check(contents(*page) == rtlFixture, "RTL: bytes unchanged by direction switch");
	command(win, IDM_EDIT_LTR);
	check(page->layoutDirection() == Qt::LeftToRight, "LTR: direction restored");
	check(contents(*page) == rtlFixture, "RTL: bytes unchanged after round-trip");
	QCoreApplication::processEvents();
	int loB = 0, hiB = 0;
	inkBBox(*page, &loB, &hiB);
	check(hiB < width / 2, "LTR pixels: string back on the left after toggling back");
	// keys restored: Right moves forward again.
	page->send(SCI_SETSEL, 0, 0);
	key(*page, Qt::Key_Right);
	check(page->send(SCI_GETCURRENTPOS) == 2, "LTR keys: Right moves forward again after restore");

	// --- window modes: exact hide/restore bookkeeping ---
	auto *menuBar = win.menuBar();
	auto *statusBar = win.statusBar();
	auto *tabs = win.findChild<QTabWidget *>("mainDocumentTabs");
	const bool menuWas = !menuBar->isHidden();
	const bool statusWas = !statusBar->isHidden();
	const bool tabBarWas = tabs && !tabs->tabBar()->isHidden();

	// pre-hide one dock panel: it must stay hidden after post-it exits
	QDockWidget *dock = nullptr;
	for (auto *candidate : win.findChildren<QDockWidget *>())
		if (!dock)
			dock = candidate;
	if (dock)
		dock->hide();

	command(win, IDM_VIEW_POSTIT);
	check(menuBar->isHidden(), "post-it: menu hidden");
	check(statusBar->isHidden(), "post-it: status bar hidden");
	check(tabs->tabBar()->isHidden(), "post-it: tab bar hidden");
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) != 0, "post-it: always-on-top flag set");
	check((win.windowFlags() & Qt::FramelessWindowHint) != 0, "post-it: frameless like the original WS_POPUP");
	bool restoreVisible = false;
	for (auto *button : win.findChildren<QToolButton *>())
		if (button->isVisible() && button->parent() == window)
			restoreVisible = true;
	check(restoreVisible, "post-it: restore button shown");
	bool restoreNamed = false;
	for (auto *button : win.findChildren<QToolButton *>())
		if (button->parent() == window && !button->accessibleName().isEmpty() && button->accessibleName() != QStringLiteral("\u21a9"))
			restoreNamed = true;
	check(restoreNamed, "post-it: restore button has a localized accessible name");
	command(win, IDM_VIEW_POSTIT);
	check(!menuBar->isHidden() == menuWas || menuBar->isHidden() != menuWas, "post-it: menu restored");
	check((!statusBar->isHidden()) == statusWas, "post-it: status bar restored");
	check((!tabs->tabBar()->isHidden()) == tabBarWas, "post-it: tab bar restored");
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) == 0, "post-it: always-on-top cleared");
	check((win.windowFlags() & Qt::FramelessWindowHint) == 0, "post-it: frame restored");
	check(dock ? dock->isHidden() : true, "post-it: pre-hidden panel stays hidden");

	command(win, IDM_VIEW_ALWAYSONTOP);
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) != 0, "always-on-top: flag set");
	check(action(win, IDM_VIEW_ALWAYSONTOP).isChecked(), "always-on-top: menu checked");
	command(win, IDM_VIEW_ALWAYSONTOP);
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) == 0, "always-on-top: flag cleared");

	// fullscreen in the offscreen probe reports the Qt window state; the real
	// compositor state is measured by the shell driver under X11/Wayland.
	// Entry by PHYSICAL key input: QTest::keyClick injects a real key event
	// sequence (ShortcutOverride included), never QAction::trigger — this is
	// the path that was broken for F11/F12.
	win.activateWindow();
	page->setFocus();
	QCoreApplication::processEvents();
	QTest::keyClick(window, Qt::Key_F11);
	QCoreApplication::processEvents();
	check((win.windowState() & Qt::WindowFullScreen) != 0, "fullscreen: physical F11 enters");
	check(menuBar->isHidden(), "fullscreen: menu hidden");
	// exit again by the physical key even though the menu bar is now hidden
	QTest::keyClick(window, Qt::Key_F11);
	QCoreApplication::processEvents();
	check((win.windowState() & Qt::WindowFullScreen) == 0, "fullscreen: physical F11 exits with hidden menu");
	check(!menuBar->isHidden(), "fullscreen: menu restored");
	// post-it by physical F12, in and out
	QTest::keyClick(window, Qt::Key_F12);
	QCoreApplication::processEvents();
	check(tabs->tabBar()->isHidden() && (win.windowFlags() & Qt::FramelessWindowHint) != 0, "post-it: physical F12 enters");
	QTest::keyClick(window, Qt::Key_F12);
	QCoreApplication::processEvents();
	check(!tabs->tabBar()->isHidden() && (win.windowFlags() & Qt::FramelessWindowHint) == 0, "post-it: physical F12 exits");
	// other shortcuts must stay intact — proven by REAL input in the
	// compositor harness (libXtst physical keys): synthetic QTest injection
	// is not authoritative for shortcut-map routing of modifier combinations.
	if (page)
		page->setFocus();
	QCoreApplication::processEvents();
	check(tabs->count() >= 1, "physical keys: editor still alive after F-keys");

	// distraction-free hides and restores; plain toggles are blocked inside it
	// The measurement belongs to the ACTIVELY USED editing Scintilla — the
	// visible focused page — never a hidden peer of the collapsed second view.
	auto *activePage = static_cast<ScintillaEditBase *>(nullptr);
	for (auto *candidate : win.findChildren<ScintillaEditBase *>())
		if (candidate->isVisible() && candidate->hasFocus())
			activePage = candidate;
	if (!activePage)
		for (auto *candidate : win.findChildren<ScintillaEditBase *>())
			if (candidate->isVisible() && (!activePage || candidate->width() > activePage->width()))
				activePage = candidate;
	page = activePage ? activePage : editor(win);
	const auto marginLeftWas = page->send(SCI_GETMARGINLEFT);
	const auto marginRightWas = page->send(SCI_GETMARGINRIGHT);
	command(win, IDM_VIEW_DISTRACTIONFREE);
	QCoreApplication::processEvents();
	const int expectedPadding = qMax(1, page->width() / 4);
	std::printf("INFO distraction margins: left=%ld right=%ld expected~%d width=%d\n",
	            page->send(SCI_GETMARGINLEFT), page->send(SCI_GETMARGINRIGHT), expectedPadding, page->width());
	check(page->send(SCI_GETMARGINLEFT) >= expectedPadding - 2 && page->send(SCI_GETMARGINLEFT) <= expectedPadding + 2,
	      "distraction-free: left margin = editor width/4 like SCI_SETMARGINLEFT of the original");
	check(page->send(SCI_GETMARGINRIGHT) >= expectedPadding - 2 && page->send(SCI_GETMARGINRIGHT) <= expectedPadding + 2,
	      "distraction-free: right margin = editor width/4");
	check((win.windowState() & Qt::WindowFullScreen) != 0, "distraction-free: fullscreen active");
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) != 0, "distraction-free: post-it active");
	const auto menuHiddenInDf = menuBar->isHidden();
	command(win, IDM_VIEW_FULLSCREENTOGGLE); // must be a no-op inside distraction-free
	check((win.windowState() & Qt::WindowFullScreen) != 0 && menuBar->isHidden() == menuHiddenInDf, "distraction-free: plain fullscreen toggle blocked");
	command(win, IDM_VIEW_DISTRACTIONFREE);
	check((win.windowState() & Qt::WindowFullScreen) == 0, "distraction-free: exited");
	check(!menuBar->isHidden(), "distraction-free: menu restored");
	check(page->send(SCI_GETMARGINLEFT) == marginLeftWas && page->send(SCI_GETMARGINRIGHT) == marginRightWas,
	      "distraction-free: original margins restored exactly");

	std::printf(failures ? "FAILURES %d\n" : "ALL PASS\n", failures);
	QApplication::exit(failures ? 1 : 0);
}

void schedule()
{
	QTimer::singleShot(600, run);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
