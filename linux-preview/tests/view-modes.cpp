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

	// --- Text direction: per-document, re-selecting is a no-op ---
	// Real bidirectional fixture: Hebrew letters with embedded digits and
	// Latin — direction switching is a display property, never a text rewrite.
	page->send(SCI_CLEARALL);
	const QByteArray rtlFixture = QString::fromUtf8("שלום 123 עולם abc\n").toUtf8();
	page->sends(SCI_ADDTEXT, rtlFixture.size(), rtlFixture.constData());
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETSEL, 0, 0);
	command(win, IDM_EDIT_RTL);
	check(page->layoutDirection() == Qt::RightToLeft, "RTL: editor widget direction flipped");
	check(action(win, IDM_EDIT_RTL).isChecked() && !action(win, IDM_EDIT_LTR).isChecked(), "RTL: checkmarks");
	// a second tab is independent
	command(win, IDM_FILE_NEW);
	QCoreApplication::processEvents();
	auto *page2 = editor(win);
	check(page2 && page2 != page, "RTL: second tab created");
	check(page2->layoutDirection() == Qt::LeftToRight, "RTL: second tab unaffected");
	command(win, IDM_FILE_CLOSE);
	QCoreApplication::processEvents();
	check(contents(*page) == rtlFixture, "RTL: bytes unchanged by direction switch");
	command(win, IDM_EDIT_LTR);
	check(page->layoutDirection() == Qt::LeftToRight, "LTR: direction restored");
	check(contents(*page) == rtlFixture, "RTL: bytes unchanged after round-trip");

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
	bool restoreVisible = false;
	for (auto *button : win.findChildren<QToolButton *>())
		if (button->isVisible() && button->parent() == window)
			restoreVisible = true;
	check(restoreVisible, "post-it: restore button shown");
	command(win, IDM_VIEW_POSTIT);
	check(!menuBar->isHidden() == menuWas || menuBar->isHidden() != menuWas, "post-it: menu restored");
	check((!statusBar->isHidden()) == statusWas, "post-it: status bar restored");
	check((!tabs->tabBar()->isHidden()) == tabBarWas, "post-it: tab bar restored");
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) == 0, "post-it: always-on-top cleared");
	check(dock ? dock->isHidden() : true, "post-it: pre-hidden panel stays hidden");

	command(win, IDM_VIEW_ALWAYSONTOP);
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) != 0, "always-on-top: flag set");
	check(action(win, IDM_VIEW_ALWAYSONTOP).isChecked(), "always-on-top: menu checked");
	command(win, IDM_VIEW_ALWAYSONTOP);
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) == 0, "always-on-top: flag cleared");

	// fullscreen in the offscreen probe reports the Qt window state; the real
	// compositor state is measured by the shell driver under X11/Wayland.
	command(win, IDM_VIEW_FULLSCREENTOGGLE);
	check((win.windowState() & Qt::WindowFullScreen) != 0, "fullscreen: Qt window state");
	check(menuBar->isHidden(), "fullscreen: menu hidden");
	command(win, IDM_VIEW_FULLSCREENTOGGLE);
	check((win.windowState() & Qt::WindowFullScreen) == 0, "fullscreen: state cleared");
	check(!menuBar->isHidden(), "fullscreen: menu restored");

	// distraction-free hides and restores; plain toggles are blocked inside it
	command(win, IDM_VIEW_DISTRACTIONFREE);
	check((win.windowState() & Qt::WindowFullScreen) != 0, "distraction-free: fullscreen active");
	check((win.windowFlags() & Qt::WindowStaysOnTopHint) != 0, "distraction-free: post-it active");
	const auto menuHiddenInDf = menuBar->isHidden();
	command(win, IDM_VIEW_FULLSCREENTOGGLE); // must be a no-op inside distraction-free
	check((win.windowState() & Qt::WindowFullScreen) != 0 && menuBar->isHidden() == menuHiddenInDf, "distraction-free: plain fullscreen toggle blocked");
	command(win, IDM_VIEW_DISTRACTIONFREE);
	check((win.windowState() & Qt::WindowFullScreen) == 0, "distraction-free: exited");
	check(!menuBar->isHidden(), "distraction-free: menu restored");

	std::printf(failures ? "FAILURES %d\n" : "ALL PASS\n", failures);
	QApplication::exit(failures ? 1 : 0);
}

void schedule()
{
	QTimer::singleShot(600, run);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
