#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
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

void exercise(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() == 2, "two open documents");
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

	if (qgetenv("PREVIEW_MAP_STAGE") == "reopen")
	{
		auto *dock = findDock();
		check(dock && toggle->isChecked(), "visible map dock restored after restart");
		check(dock->widget() && dock->widget()->isVisible() && dock->widget()->height() > 40, "map body visible after restart");
		toggle->trigger();
		settle(80);
		check(!findDock() && !toggle->isChecked(), "toggle hides the restored dock");
		check(window.close(), "normal close after restart");
		std::printf("PASS document map restart restore %s\n", russian ? "russian" : "english");
		return;
	}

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
	QTimer::singleShot(15000, [] { qFatal("Document Map: timeout"); });
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
