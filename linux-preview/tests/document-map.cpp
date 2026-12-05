#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QListWidget>
#include <QDockWidget>
#include <QMainWindow>
#include <QScrollBar>
#include <QSettings>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <cstdio>

namespace {
void check(bool condition, const char *message)
{
	if (!condition)
		qFatal("Document Map: %s", message);
}

void settle(int ms = 120)
{
	QTest::qWait(ms);
}

// Wrapped display-line geometry converges asynchronously in Scintilla after
// a width or wrap change: line layouts are computed on demand, so pixel
// positions of deep positions shift while the reflow is in flight. Poll a
// deep position until two consecutive reads agree — convergence proof, not a
// fixed delay.
void stableLayout(ScintillaEditBase *page)
{
	const sptr_t end = page->send(SCI_GETLENGTH);
	sptr_t previous = -1;
	for (int round = 0; round < 60; ++round)
	{
		QTest::qWait(30);
		const sptr_t now = page->send(SCI_POINTYFROMPOSITION, 0, end);
		if (now == previous && round > 1)
			return;
		previous = now;
	}
}

QByteArray content(ScintillaEditBase *page)
{
	return {reinterpret_cast<const char *>(page->send(SCI_GETCHARACTERPOINTER)), qsizetype(page->send(SCI_GETLENGTH))};
}

QAction *command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id)
			return action;
	return nullptr;
}

QAction &action(QMainWindow &window, int id)
{
	auto *found = command(window, id);
	check(found != nullptr, "menu command exists");
	return *found;
}

void run(QAction &item)
{
	check(item.isEnabled(), ("expected available command " + item.text()).toUtf8().constData());
	item.trigger();
	QApplication::processEvents();
}

void exercise(QMainWindow &window)
{
	QElapsedTimer exerciseClock;
	exerciseClock.start();
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	auto *toggle = command(window, IDM_VIEW_DOC_MAP);
	check(toggle && toggle->isEnabled() && toggle->isCheckable(), "localized View menu command");
	const bool russian = qgetenv("NPP_UI_LANGUAGE") == "russian";
	const auto title = russian ? QStringLiteral("Карта Документа") : QStringLiteral("Document Map");
	check(toggle->text().remove('&').section('\t', 0, 0) == title, "menu caption matches the native language resource");
	auto findDock = [&]() -> QDockWidget * {
		for (auto *dock : window.findChildren<QDockWidget *>())
			if (dock->isVisible() && dock->windowTitle().remove('&') == title)
				return dock;
		return nullptr;
	};

	// Layout stages of the original docking boundary: an ordinary session
	// saves and restores the visible panel, a -nosession window hides it by
	// default unless its keep-state is on — and never rewrites the stored
	// layout either way, except that the first-ever run of a fresh profile
	// records what the temporary window itself had.
	const QByteArray stage = qgetenv("PREVIEW_MAP_STAGE");
	if (stage != "operate")
	{
		const bool expectVisible = stage == "layoutverify" || stage == "tempon";
		check((findDock() != nullptr) == expectVisible && toggle->isChecked() == expectVisible,
			stage == "tempoff" ? "temporary window hides the stored-visible map with keep off"
				: stage == "tempon" ? "temporary window shows the stored-visible map with keep on"
				: stage == "layoutopen" || stage == "freshtemp" ? "map hidden before the user opens it"
				: "visible map dock restored in the ordinary session");
		if (stage == "layoutopen" || stage == "freshtemp")
		{
			toggle->trigger();
			settle(90);
			check(findDock() && toggle->isChecked(), "map opened by the user");
		}
		if (stage == "layoutverify" && qEnvironmentVariableIsSet("PREVIEW_MAP_SET_KEEP"))
		{
			// Turn the keep-state on through the real Preferences page — this
			// also proves the localized Document Map checkbox of the original
			// Multi-Instance & Date section exists in both languages.
			const auto category = russian ? QStringLiteral("Режим Откр. и Дата") : QStringLiteral("Multi-Instance & Date");
			QTimer::singleShot(0, [category, title] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				auto *list = dialog ? dialog->findChild<QListWidget *>() : nullptr;
				check(list, "Preferences opened for the keep-state checkbox");
				const auto entries = list->findItems(category, Qt::MatchExactly);
				check(entries.size() == 1, "localized Multi-Instance category");
				list->setCurrentItem(entries.first());
				for (auto *option : dialog->findChildren<QCheckBox *>())
					if (option->isVisible() && option->text() == title)
					{
						check(!option->isChecked(), "Document Map keep-state starts off");
						option->click();
						dialog->accept();
						return;
					}
				qFatal("Document Map: missing localized keep-state checkbox 6188");
			});
			run(action(window, IDM_SETTING_PREFERENCE));
			settle(90);
			QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
			check(prefs.value("Panels/KeepDocumentMap", false).toBool(), "keep-state persisted through the Preferences dialog");
		}
		check(window.close(), "normal close of the layout stage");
		std::printf("PASS document map %s %s\n", stage.constData(), russian ? "russian" : "english");
		return;
	}
	check(tabs && tabs->count() == 5, "two plain documents, one C++ source and two wrap fixtures");

	tabs->setCurrentIndex(0);
	auto *source = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	auto *other = qobject_cast<ScintillaEditBase *>(tabs->widget(1));
	check(source && other && !source->send(SCI_GETMODIFY) && !other->send(SCI_GETMODIFY), "both editors clean initially");
	const auto original = content(source), untouched = content(other);
	window.activateWindow();
	source->setFocus();
	source->send(SCI_SETSEL, 3, 9);
	check(!findDock() && !toggle->isChecked(), "map hidden at startup");
	toggle->trigger();
	settle(200);
	auto *dock = findDock();
	check(dock && toggle->isChecked(), "open dock and checked command");
	check(dock->widget()->findChild<ScintillaEditBase *>() != nullptr, "map hosts its own Scintilla widget");

	auto clickMap = [&](int fraction) {
		auto *body = dock->widget();
		const QPoint local(body->width() / 2, body->height() * fraction / 100);
		auto *target = body->childAt(local);
		if (!target)
			target = body;
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, target->mapFromGlobal(body->mapToGlobal(local)));
		settle(110);
	};
	const auto first = source->send(SCI_GETFIRSTVISIBLELINE);
	clickMap(78);
	check(source->send(SCI_GETFIRSTVISIBLELINE) > first + 2, "click on map scrolled active editor down");
	check(source->send(SCI_GETANCHOR) == 3 && source->send(SCI_GETCURRENTPOS) == 9
		&& !source->send(SCI_GETMODIFY) && content(source) == original, "navigation kept selection and data intact");

	// A drag across the map keeps scrolling the editor.
	const auto beforeDrag = source->send(SCI_GETFIRSTVISIBLELINE);
	{
		auto *body = dock->widget();
		const QPoint from(body->width() / 2, body->height() * 78 / 100);
		const QPoint to(body->width() / 2, body->height() * 20 / 100);
		auto *target = body->childAt(from);
		if (!target)
			target = body;
		QTest::mousePress(target, Qt::LeftButton, Qt::NoModifier, target->mapFromGlobal(body->mapToGlobal(from)));
		for (int step = 1; step <= 6; ++step)
		{
			QPoint at = from + (to - from) * step / 6;
			QMouseEvent move(QEvent::MouseMove, target->mapFromGlobal(body->mapToGlobal(at)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(target, &move);
			QApplication::processEvents();
		}
		QTest::mouseRelease(target, Qt::LeftButton, Qt::NoModifier, target->mapFromGlobal(body->mapToGlobal(to)));
		settle(110);
	}
	check(source->send(SCI_GETFIRSTVISIBLELINE) < beforeDrag, "drag upwards scrolls the editor back");

	// A physical editor navigation repaints the visible part of the map.
	const auto before = dock->widget()->grab().toImage();
	source->setFocus();
	QTest::keyClick(source, Qt::Key_End, Qt::ControlModifier);
	settle(140);
	const auto after = dock->widget()->grab().toImage();
	check(!before.isNull() && !after.isNull() && before != after, "map visually follows editor navigation");

	const bool clone = qgetenv("PREVIEW_MAP_CLONE") == "yes";
	ScintillaEditBase *active = nullptr;
	if (clone)
	{
		auto *create = command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
		check(create && create->isEnabled(), "clone entry");
		create->trigger();
		settle(130);
		auto *sub = window.findChild<QTabWidget *>("subDocumentTabs");
		active = sub ? qobject_cast<ScintillaEditBase *>(sub->currentWidget()) : nullptr;
		check(active && active != source && active->send(SCI_GETDOCPOINTER) == source->send(SCI_GETDOCPOINTER), "shared document in second view");
	}
	else
	{
		tabs->setCurrentIndex(1);
		settle(100);
		active = other;
	}
	active->setFocus();
	QTest::keyClick(active, Qt::Key_Home, Qt::ControlModifier);
	settle(120);
	const auto ownText = content(active);
	QTest::keyClicks(active, "Z");
	settle(80);
	check(active->send(SCI_GETMODIFY) && content(active) == "Z" + ownText, "one user edit before map navigation");
	clickMap(73);
	check(active->send(SCI_GETFIRSTVISIBLELINE) > 1 && active->send(SCI_GETMODIFY)
		&& content(active) == "Z" + ownText, "map follows the newly focused document or clone without modifying it");
	active->setFocus();
	QTest::keyClick(active, Qt::Key_Z, Qt::ControlModifier);
	settle(100);
	check(content(source) == original && content(other) == untouched && !active->send(SCI_GETMODIFY), "one Undo removed exactly the user edit");

	// Hidden lines of the shared contraction state show up in the map: folding
	// the editor reflows the miniature without any document edit.
	if (!clone)
	{
		tabs->setCurrentIndex(0);
		source->setFocus();
		source->send(SCI_GOTOLINE, 0);
		settle(80);
		check(!source->send(SCI_GETMODIFY), "still no modification after map navigation");
	}

	// Fold state and syntax styling of the active document must be mirrored:
	// both live in the view, not in the shared document. Drive the real menu
	// commands on the C++ source and compare the two views line by line.
	tabs->setCurrentIndex(2);
	auto *code = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(code && dock->widget()->findChild<ScintillaEditBase *>(), "C++ tab active with the map open");
	auto *mapView = dock->widget()->findChild<ScintillaEditBase *>();
	code->setFocus();
	settle(150);
	const QByteArray listing = content(code);
	auto lineOf = [&](const QByteArray &needle) {
		const int at = listing.indexOf(needle);
		check(at >= 0, "fixture token present");
		return static_cast<sptr_t>(code->send(SCI_LINEFROMPOSITION, at));
	};
	const sptr_t innerLine = lineOf("\xD0\xBF\xD0\xBE\xD0\xBB\xD0\xB5 = 7");  // поле = 7
	const sptr_t nestedLine = lineOf("class ");
	auto foldCmd = command(window, IDM_VIEW_FOLDALL);
	check(foldCmd && foldCmd->isEnabled(), "Fold All command");
	foldCmd->trigger();
	settle(160);
	check(code->send(SCI_GETLINEVISIBLE, innerLine) == 0, "editor really hides the folded class body");
	check(mapView->send(SCI_GETLINEVISIBLE, innerLine) == 0, "map mirrors the contracted fold state");
	check(mapView->send(SCI_GETLINEVISIBLE, nestedLine) == 1, "fold header itself stays visible in the map");
	auto unfoldCmd = command(window, IDM_VIEW_UNFOLDALL);
	check(unfoldCmd && unfoldCmd->isEnabled(), "Unfold All command");
	unfoldCmd->trigger();
	settle(160);
	check(code->send(SCI_GETLINEVISIBLE, innerLine) == 1 && mapView->send(SCI_GETLINEVISIBLE, innerLine) == 1,
		"expanding in the editor expands the map without touching the document");
	check(!code->send(SCI_GETMODIFY), "fold synchronisation never modifies the document");

	// Style ids and colours: comment, keyword, number and string must carry
	// the editor's real colours into the miniature.
	struct { const char *token; const char *what; } tokens[] = {
		{"// ", "comment"}, {"class", "keyword"}, {"42", "number"}, {"\"\xD1\x81\xD1\x82\xD1\x80\xD0\xBE\xD0\xBA\xD0\xB0\"", "string"},
	};
	int fores[4] = {};
	int index = 0;
	for (const auto &probe : tokens)
	{
		const int found = listing.indexOf(probe.token);
		check(found >= 0, "token present for styling");
		const int at = found + (probe.token[0] == '\"' ? 1 : 0);
		const auto styleE = code->send(SCI_GETSTYLEAT, at);
		const auto styleM = mapView->send(SCI_GETSTYLEAT, at);
		check(styleE == styleM, "same style index in both views");
		const auto foreE = code->send(SCI_STYLEGETFORE, styleE);
		const auto foreM = mapView->send(SCI_STYLEGETFORE, styleM);
		check(foreE != 0 && foreE == foreM, "map carries the editor's syntax colours");
		fores[index++] = static_cast<int>(foreE);
	}
	check(fores[0] != fores[1] && fores[1] != fores[2] && fores[2] != fores[3], "distinct token colours are distinct");

	// Switching the document language restyles the miniature to match.
	auto *text = command(window, IDM_LANG_TEXT);
	check(text && text->isEnabled(), "Normal Text language command");
	text->trigger();
	settle(180);
	{
		const int at = listing.indexOf("class");
		const auto styleE = code->send(SCI_GETSTYLEAT, at);
		const auto styleM = mapView->send(SCI_GETSTYLEAT, at);
		check(styleE == styleM && code->send(SCI_STYLEGETFORE, styleE) == mapView->send(SCI_STYLEGETFORE, styleM),
			"map follows the new active language");
	}
	check(!code->send(SCI_GETMODIFY) && content(code) == listing, "language restyling keeps bytes and savepoint");

	// Word-wrap navigation: the miniature and the editor share the document
	// but never the width, so the same logical line wraps into different
	// subline counts in the two views. The clicked fragment must still land in
	// the visible area of the editor — verified through the exact document
	// position under the cursor, never through logical-line arithmetic.
	tabs->setCurrentIndex(3);
	settle(150);
	auto *wrapped = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(wrapped && content(wrapped).contains("line-0200"), "wrap fixture active");
	auto *wrapCmd = command(window, IDM_VIEW_WRAP);
	check(wrapCmd && wrapCmd->isEnabled(), "word wrap command");
	check(wrapped->send(SCI_GETWRAPMODE) == SC_WRAP_NONE && mapView->send(SCI_GETWRAPMODE) == SC_WRAP_NONE,
		"both views start unwrapped");
	wrapped->setFocus();
	wrapCmd->trigger();
	settle(180);
	check(wrapped->send(SCI_GETWRAPMODE) != SC_WRAP_NONE, "editor wraps after the live menu command");
	check(mapView->send(SCI_GETWRAPMODE) == wrapped->send(SCI_GETWRAPMODE),
		"open map mirrors the live wrap toggle");
	check(content(wrapped).contains("line-0200") && !wrapped->send(SCI_GETMODIFY), "wrap toggle kept bytes and savepoint");
	// The fixture really wraps in the editor — more display than logical lines.
	check(wrapped->send(SCI_WRAPCOUNT, 5) > 1, "fixture lines really wrap in the editor");

	// Clicks at two depths of the miniature, each verified in the editor's own
	// layout: the exact document position that was under the cursor must end
	// up inside the editor viewport — for every width combination.
	auto clickWrap = [&](int xpct, int ypct, const char *what) {
		// Independent case: the editor starts at the document top, so the
		// pre-check proves the click targets a genuinely distant fragment.
		wrapped->send(SCI_LINESCROLL, 0, -wrapped->send(SCI_GETFIRSTVISIBLELINE));
		stableLayout(wrapped);
		auto *viewport = mapView->viewport();
		const int xv = viewport->width() * xpct / 100;
		const int yv = viewport->height() * ypct / 100;
		const sptr_t clicked = mapView->send(SCI_POSITIONFROMPOINT, xv, yv);
		const sptr_t beforeY = wrapped->send(SCI_POINTYFROMPOSITION, 0, clicked);
		check(beforeY < 0 || beforeY >= wrapped->height(), "wrap click targets a fragment outside the initial viewport");
		QWidget *target = viewport->childAt(xv, yv);
		if (!target)
			target = viewport;
		const QPoint inTarget = target->mapFrom(viewport, QPoint(xv, yv));
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, inTarget);
		settle(140);
		const sptr_t visY = wrapped->send(SCI_POINTYFROMPOSITION, 0, clicked);
		if (visY < 0 || visY >= wrapped->height())
			qFatal("Document Map: %s — clicked position %lld at viewport y %lld of %d",
				what, static_cast<long long>(clicked), static_cast<long long>(visY), wrapped->height());
		check(visY >= 0 && visY < wrapped->height(), what);
		check(!wrapped->send(SCI_GETMODIFY) && content(wrapped).contains("line-0200"), "wrap navigation keeps bytes and savepoint");
	};
	clickWrap(50, 78, "wrapped click lands the clicked fragment in the editor viewport");
	clickWrap(50, 55, "second wrapped click lands its fragment in the viewport");
	// A wider editor wraps the fixture into fewer sublines: the conversion
	// must still be exact because it is position-based, not width-based.
	const QSize before_resize = window.size();
	window.resize(window.width() + 420, window.height());
	stableLayout(wrapped);
	clickWrap(50, 80, "wider-editor wrapped click lands the fragment in the viewport");
	window.resize(before_resize);
	stableLayout(wrapped);

	// Deferred intent of the independent review: a click landing inside the
	// reflow window right after a resize is computed against a layout that is
	// still shifting, and the correction must catch up once Scintilla finishes
	// — with ONE click and no waiting before it. The verification polls the
	// outcome instead of sleeping blindly.
	wrapped->send(SCI_LINESCROLL, 0, -wrapped->send(SCI_GETFIRSTVISIBLELINE));
	stableLayout(wrapped);
	window.resize(qMax(window.width() - 260, 480), window.height());
	sptr_t intentClicked = -1;
	{
		auto *viewport = mapView->viewport();
		const int xv = viewport->width() / 2;
		const int yv = viewport->height() * 80 / 100;
		intentClicked = mapView->send(SCI_POSITIONFROMPOINT, xv, yv);
		QWidget *target = viewport->childAt(xv, yv);
		if (!target)
			target = viewport;
		// The click follows the resize immediately — the reflow is in flight.
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, target->mapFrom(viewport, QPoint(xv, yv)));
	}
	bool delivered = false;
	for (int round = 0; round < 50 && !delivered; ++round)
	{
		QTest::qWait(100);
		const sptr_t visY = wrapped->send(SCI_POINTYFROMPOSITION, 0, intentClicked);
		delivered = visY >= 0 && visY < wrapped->height();
	}
	if (!delivered)
		qFatal("Document Map: single post-resize click never delivered its fragment — position %lld at viewport y %lld of %d",
			static_cast<long long>(intentClicked), static_cast<long long>(wrapped->send(SCI_POINTYFROMPOSITION, 0, intentClicked)), wrapped->height());
	check(delivered, "single post-resize click delivers its fragment once the layout settles");
	check(!wrapped->send(SCI_GETMODIFY), "deferred correction never modifies the document");
	window.resize(before_resize);
	stableLayout(wrapped);

	// Explicit user navigation wins over the pending intent: scroll to the end
	// right after the click — the deferred correction must not yank the view
	// back to the clicked fragment.
	wrapped->send(SCI_LINESCROLL, 0, -wrapped->send(SCI_GETFIRSTVISIBLELINE));
	stableLayout(wrapped);
	sptr_t overrideClicked = -1;
	{
		auto *viewport = mapView->viewport();
		const int xv = viewport->width() / 2;
		const int yv = viewport->height() * 80 / 100;
		overrideClicked = mapView->send(SCI_POSITIONFROMPOINT, xv, yv);
		QWidget *target = viewport->childAt(xv, yv);
		if (!target)
			target = viewport;
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, target->mapFrom(viewport, QPoint(xv, yv)));
	}
	wrapped->setFocus();
	QTest::keyClick(wrapped, Qt::Key_End, Qt::ControlModifier);
	for (int round = 0; round < 8; ++round)
		QTest::qWait(100); // several intent ticks pass
	{
		const sptr_t visY = wrapped->send(SCI_POINTYFROMPOSITION, 0, overrideClicked);
		check(visY < 0 || visY >= wrapped->height(), "manual navigation after the click is not overridden by the intent");
		check(wrapped->send(SCI_GETCURRENTPOS) == wrapped->send(SCI_GETLENGTH), "the user caret move itself is intact");
	}

	// The editor's own scrollbar is user input too: a page step right after
	// the map click must retire the pending intent mid-reflow — the deferred
	// correction may never yank the view back to the clicked fragment. The
	// click goes onto the real vertical scrollbar widget below the slider.
	wrapped->send(SCI_LINESCROLL, 0, -wrapped->send(SCI_GETFIRSTVISIBLELINE));
	stableLayout(wrapped);
	window.resize(qMax(window.width() - 260, 480), window.height());
	sptr_t barClicked = -1;
	{
		auto *viewport = mapView->viewport();
		const int xv = viewport->width() / 2;
		const int yv = viewport->height() * 80 / 100;
		barClicked = mapView->send(SCI_POSITIONFROMPOINT, xv, yv);
		QWidget *target = viewport->childAt(xv, yv);
		if (!target)
			target = viewport;
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, target->mapFrom(viewport, QPoint(xv, yv)));
	}
	auto *vbar = wrapped->verticalScrollBar();
	check(vbar && vbar->isVisible(), "the editor shows a real vertical scrollbar");
	{
		const sptr_t beforeScroll = wrapped->send(SCI_GETFIRSTVISIBLELINE);
		QTest::mouseClick(vbar, Qt::LeftButton, Qt::NoModifier, QPoint(vbar->width() / 2, vbar->height() - 3));
		settle(120);
		check(wrapped->send(SCI_GETFIRSTVISIBLELINE) != beforeScroll, "the real scrollbar click paged the editor");
	}
	for (int round = 0; round < 8; ++round)
		QTest::qWait(100); // several intent ticks pass while the reflow settles
	{
		const sptr_t visY = wrapped->send(SCI_POINTYFROMPOSITION, 0, barClicked);
		if (visY >= 0 && visY < wrapped->height())
			qFatal("Document Map: scrollbar override ignored — intent yanked back to position %lld at viewport y %lld of %d",
				static_cast<long long>(barClicked), static_cast<long long>(visY), wrapped->height());
		check(visY < 0 || visY >= wrapped->height(), "scrollbar paging after the click is not overridden by the intent");
	}
	window.resize(before_resize);
	stableLayout(wrapped);

	// A pending intent must not reach into another tab: arm it, switch away
	// and prove the other editor's scroll position is untouched.
	wrapped->send(SCI_LINESCROLL, 0, -wrapped->send(SCI_GETFIRSTVISIBLELINE));
	stableLayout(wrapped);
	{
		auto *viewport = mapView->viewport();
		const int xv = viewport->width() / 2;
		const int yv = viewport->height() * 80 / 100;
		QWidget *target = viewport->childAt(xv, yv);
		if (!target)
			target = viewport;
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, target->mapFrom(viewport, QPoint(xv, yv)));
	}
	tabs->setCurrentIndex(0);
	settle(120);
	auto *plainTab = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(plainTab && plainTab != wrapped, "switched to the other tab with a pending intent");
	const sptr_t otherFirst = plainTab->send(SCI_GETFIRSTVISIBLELINE);
	for (int round = 0; round < 6; ++round)
		QTest::qWait(100);
	check(plainTab->send(SCI_GETFIRSTVISIBLELINE) == otherFirst, "pending intent never scrolls another tab");
	tabs->setCurrentIndex(3);
	settle(150);

	// The single huge logical line: logical-line arithmetic is vacuous here —
	// the line number is zero everywhere — so only the exact position verifies
	// anything. Positions deep inside the wrapped mass must become visible.
	tabs->setCurrentIndex(4);
	settle(150);
	auto *single = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(single && single->send(SCI_GETLINECOUNT) == 1, "single-line fixture is one logical line");
	// Wrap is per editor widget in this port: the toggle of the wrap fixture
	// tab does not reach this one, so drive the live menu command again.
	single->setFocus();
	wrapCmd->trigger();
	stableLayout(single);
	check(single->send(SCI_GETWRAPMODE) != SC_WRAP_NONE, "single-line editor wraps after the live command");
	check(mapView->send(SCI_GETWRAPMODE) != SC_WRAP_NONE, "map mirrors the single-line wrap");
	if (single->send(SCI_WRAPCOUNT, 0) <= 20)
		qFatal("Document Map: single line spans only %lld sublines", static_cast<long long>(single->send(SCI_WRAPCOUNT, 0)));
	check(single->send(SCI_WRAPCOUNT, 0) > 20, "the single line spans many sublines in the editor");
	single->setFocus();
	single->send(SCI_LINESCROLL, 0, -single->send(SCI_GETFIRSTVISIBLELINE));
	stableLayout(single);
	{
		auto *viewport = mapView->viewport();
		const int xv = viewport->width() / 2;
		const int yv = viewport->height() * 70 / 100;
		const sptr_t clicked = mapView->send(SCI_POSITIONFROMPOINT, xv, yv);
		check(clicked > 1000, "single-line click lands deep inside the huge line");
		const sptr_t beforeY = single->send(SCI_POINTYFROMPOSITION, 0, clicked);
		check(beforeY < 0 || beforeY >= single->height(), "deep fragment outside the initial viewport");
		QWidget *target = viewport->childAt(xv, yv);
		if (!target)
			target = viewport;
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, target->mapFrom(viewport, QPoint(xv, yv)));
		settle(140);
		const sptr_t visY = single->send(SCI_POINTYFROMPOSITION, 0, clicked);
		if (visY < 0 || visY >= single->height())
			qFatal("Document Map: single-line fragment invisible — position %lld viewport y %lld of %d",
				static_cast<long long>(clicked), static_cast<long long>(visY), single->height());
		check(visY >= 0 && visY < single->height(), "single-line clicked fragment lands in the editor viewport");
		check(!single->send(SCI_GETMODIFY), "single-line navigation never modifies");
	}

	// Toggling wrap back off is mirrored live as well.
	wrapCmd->trigger();
	settle(180);
	check(single->send(SCI_GETWRAPMODE) == SC_WRAP_NONE && mapView->send(SCI_GETWRAPMODE) == SC_WRAP_NONE,
		"open map mirrors the live unwrap");

	tabs->setCurrentIndex(0);
	settle(120);

	// Lifetime of the deferred binding: arm an intent on the wrap fixture and
	// close that very tab while the intent is still pending. The widget dies
	// through deleteLater — the intent must die with it instead of dereferencing
	// a stale pointer, and a fresh unsaved tab must accept input unaffected.
	tabs->setCurrentIndex(3);
	settle(150);
	{
		auto *viewport = mapView->viewport();
		const int xv = viewport->width() / 2;
		const int yv = viewport->height() * 80 / 100;
		QWidget *target = viewport->childAt(xv, yv);
		if (!target)
			target = viewport;
		QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, target->mapFrom(viewport, QPoint(xv, yv)));
	}
	{
		auto *closeCmd = command(window, IDM_FILE_CLOSE);
		check(closeCmd, "close command available");
		closeCmd->trigger();
	}
	for (int round = 0; round < 8; ++round)
		QTest::qWait(100); // deleteLater runs, several intent ticks pass — survival is the proof
	check(tabs->count() == 4, "the wrap fixture tab is closed");
	{
		auto *newCmd = command(window, IDM_FILE_NEW);
		check(newCmd, "new command available");
		newCmd->trigger();
		settle(150);
		auto *fresh = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
		check(fresh, "a fresh unsaved tab is active");
		fresh->setFocus();
		QTest::keyClick(fresh, Qt::Key_X);
		settle(80);
		check(fresh->send(SCI_GETMODIFY) && fresh->send(SCI_GETLENGTH) == 1, "the fresh unsaved tab accepts input after the armed editor died");
		fresh->send(SCI_UNDO); // the scratch edit reverts to the savepoint: the draft is clean and closes silently
		settle(60);
		check(!fresh->send(SCI_GETMODIFY) && fresh->send(SCI_GETLENGTH) == 0, "the undone scratch tab is clean again");
		auto *closeCmd = command(window, IDM_FILE_CLOSE);
		closeCmd->trigger();
		settle(150);
		check(tabs->count() == 4, "the scratch tab is dismissed");
	}

	dock->close();
	settle(80);
	check(!findDock() && !toggle->isChecked(), "closing the dock resets the menu checkbox");
	toggle->trigger();
	settle(90);
	check(findDock() && toggle->isChecked(), "reopened before shutdown");
	check(window.close(), "normal editor shutdown");
	std::printf("PASS document map %s %s\n", clone ? "clone" : "tabs", russian ? "russian" : "english");
}

void schedule()
{
	QTimer::singleShot(700, [] {
		for (auto *w : QApplication::topLevelWidgets())
			if (w->isVisible())
				if (auto *window = qobject_cast<QMainWindow *>(w))
				{
					exercise(*window);
					qApp->quit();
					return;
				}
		qFatal("Document Map: main window not found");
	});
	QTimer::singleShot(26000, [] {
		for (auto *w : QApplication::topLevelWidgets())
			if (w->isVisible())
				std::fprintf(stderr, "TIMEOUT-VISIBLE %s modal=%d title=%s\n", w->metaObject()->className(),
					int(w->isModal()), qobject_cast<QWidget*>(w)->windowTitle().toUtf8().constData());
		qFatal("Document Map: timeout");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
