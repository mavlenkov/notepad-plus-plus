// Compositor-stage probe: activates one display mode given by
// PREVIEW_VM_STAGE, prints a readiness marker and idles so the driver can
// measure the real window state from outside (xprop / KWin scripting).
#include "menuCmdID.h"
#include <QAction>
#include <QApplication>
#include <QMainWindow>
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
	const QString tag = QStringLiteral(" [vm-") + QString::fromUtf8(stage) + QStringLiteral("]");
	auto *tagger = new QTimer(window);
	tagger->setInterval(400);
	QObject::connect(tagger, &QTimer::timeout, window, [window, tag]() {
		if (!window->windowTitle().endsWith(tag))
			window->setWindowTitle(window->windowTitle() + tag);
	});
	tagger->start();
	if (stage == "baseline")
	{
		std::printf("STAGE baseline ACTIVE\n");
		std::fflush(stdout);
		return;
	}
	int id = 0;
	if (stage == "fullscreen") id = IDM_VIEW_FULLSCREENTOGGLE;
	else if (stage == "postit") id = IDM_VIEW_POSTIT;
	else if (stage == "alwaysontop") id = IDM_VIEW_ALWAYSONTOP;
	else if (stage == "distractionfree") id = IDM_VIEW_DISTRACTIONFREE;
	else qFatal("vm-compositor: unknown stage");
	for (auto *a : window->findChildren<QAction *>())
		if (a->data().toInt() == id)
		{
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
