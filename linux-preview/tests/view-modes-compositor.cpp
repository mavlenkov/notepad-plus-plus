// Compositor-stage probe: activates one display mode given by
// PREVIEW_VM_STAGE, prints a readiness marker and idles so the driver can
// measure the real window state from outside (xprop / KWin scripting).
#include "menuCmdID.h"
#include <QAction>
#include <QApplication>
#include <QMainWindow>
#include <QMenu>
#include <QProcessEnvironment>
#include <QTimer>
#include <QWindow>
#include <cstdio>

namespace {
void run()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	// Fire only once the window is truly exposed to the window manager: a
	// fullscreen/state request issued before the first map can be lost.
	if (!window || !window->isVisible() || !window->windowHandle() || !window->windowHandle()->isExposed())
	{
		QTimer::singleShot(300, run);
		return;
	}
	const auto stage = qgetenv("PREVIEW_VM_STAGE");
	// Tag the caption with the stage so the outside observer can tell the
	// windows of consecutive stages apart; re-applied because the editor
	// rewrites its title on document events. The "baseline" stage only tags,
	// it must not trigger any mode command.
	// alwaysontop and its twin carry a BYTE-IDENTICAL caption on purpose:
	// the compositor tells the windows apart by pid, the product must too.
	// The caption is deliberately exercise-irrelevant: matching never uses
	// the document title (a real file «Отчёт [*].txt» collapses through the
	// Qt "[*]" placeholder mechanics the same way), only the stable
	// application fragment enters the runner query at all.
	const QString tag = (stage == "alwaysontop" || stage == "twin")
		? QStringLiteral(" [vm-twin-test]")
		: QStringLiteral(" [vm-") + QString::fromUtf8(stage) + QStringLiteral("]");
	auto *tagger = new QTimer(window);
	tagger->setInterval(400);
	QObject::connect(tagger, &QTimer::timeout, window, [window, tag]() {
		if (!window->windowTitle().endsWith(tag))
			window->setWindowTitle(window->windowTitle() + tag);
	});
	tagger->start();
	if (stage == "baseline" || stage == "twin")
	{
		std::printf("STAGE baseline ACTIVE\n");
		std::fflush(stdout);
		return;
	}
	int id = 0;
	if (stage == "fullscreen") id = IDM_VIEW_FULLSCREENTOGGLE;
	else if (stage == "postit") id = IDM_VIEW_POSTIT;
	else if (stage == "alwaysontop" || stage == "alwaystoggle" || stage == "reflect" || stage == "absent") id = IDM_VIEW_ALWAYSONTOP;
	else if (stage == "distractionfree") id = IDM_VIEW_DISTRACTIONFREE;
	else qFatal("vm-compositor: unknown stage");
	for (auto *a : window->findChildren<QAction *>())
		if (a->data().toInt() == id)
		{
			if (stage == "alwaystoggle")
			{
				// One click pins, the second click of the same user command
				// must remove the pin again — the compositor measures both.
				a->trigger();
				std::printf("STAGE alwaystoggle FIRST\n");
				std::fflush(stdout);
				QTimer::singleShot(3500, window, [a]() {
					a->trigger();
					std::printf("STAGE alwaystoggle SECOND\n");
					std::fflush(stdout);
				});
				return;
			}
			if (stage == "absent")
			{
				// No session bus: the click must never leave a misleading
				// checkbox behind — the final state is reported honestly.
				a->trigger();
				std::printf("STAGE absent CLICKED\n");
				std::fflush(stdout);
				QTimer::singleShot(4500, window, [a]() {
					std::printf("STAGE absent CHECKED=%d\n", a->isChecked() ? 1 : 0);
					std::fflush(stdout);
				});
				return;
			}
			if (stage == "reflect")
			{
				// The compositor script pins the window externally first. The
				// View menu opened afterwards must show the command checked
				// (like the original reading its own window style), and the
				// first click on it must then unpin.
				QTimer::singleShot(3500, window, [window, a]() {
					if (auto *menu = qobject_cast<QMenu *>(a->parent()))
					{
						menu->popup(window->rect().center());
						QTimer::singleShot(1800, window, [menu, a]() {
							std::printf("STAGE reflect CHECKED=%d\n", a->isChecked() ? 1 : 0);
							std::fflush(stdout);
							menu->close();
							a->trigger();
							std::printf("STAGE reflect UNPINNED\n");
							std::fflush(stdout);
						});
					}
				});
				return;
			}
			a->trigger();
			std::printf("STAGE %s ACTIVE\n", stage.constData());
			std::fflush(stdout);
			return;
		}
	qFatal("vm-compositor: missing command");
}
void schedule() { QTimer::singleShot(900, run); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
