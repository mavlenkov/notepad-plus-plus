// Compositor-stage probe: activates one display mode given by
// PREVIEW_VM_STAGE, prints a readiness marker and idles so the driver can
// measure the real window state from outside (xprop / KWin scripting).
#include "menuCmdID.h"
#include "ScintillaEditBase.h"
#include "Scintilla.h"
#include <QAction>
#include <QApplication>
#include <QMainWindow>
#include <QMenu>
#include <QProcessEnvironment>
#include <QTimer>
#include <QToolButton>
#include <QFile>
#include <functional>
#include <QWindow>
#include <cstdio>

namespace {
ScintillaEditBase *activeEditor(QMainWindow *window)
{
	// The measurement must happen at the actually used editing Scintilla:
	// the current page of the visible tab widget, never a hidden peer.
	ScintillaEditBase *best = nullptr;
	for (auto *page : window->findChildren<ScintillaEditBase *>())
		if (page->isVisible() && page->hasFocus())
			return page;
	for (auto *page : window->findChildren<ScintillaEditBase *>())
		if (page->isVisible() && (!best || page->width() > best->width()))
			best = page;
	return best;
}

void printMargins(QMainWindow *window, const char *mark)
{
	if (auto *page = activeEditor(window))
		std::printf("STAGE margins %s L=%ld R=%ld W=%d\n", mark,
		            long(page->send(SCI_GETMARGINLEFT)), long(page->send(SCI_GETMARGINRIGHT)), page->width());
	std::fflush(stdout);
}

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
	if (stage == "corekeys")
	{
		auto *lenTimer = new QTimer(window);
		lenTimer->setInterval(700);
		QObject::connect(lenTimer, &QTimer::timeout, window, [window]() {
			if (auto *page = activeEditor(window))
				std::printf("STAGE corekeys LEN=%ld TABS=%d\n", long(page->send(SCI_GETLENGTH)),
				            int(window->findChildren<ScintillaEditBase *>().size()));
			std::fflush(stdout);
		});
		lenTimer->start();
		std::printf("STAGE corekeys ACTIVE\n");
		std::fflush(stdout);
		return;
	}
	if (stage == "baseline" || stage == "twin" || stage == "physical")
	{
		// "physical" only tags: the driver itself types the real keys through
		// the window system — QAction::trigger would not be input at all.
		std::printf("STAGE %s ACTIVE\n", stage.constData());
		std::fflush(stdout);
		return;
	}
	if (stage == "settle" || stage == "rapid")
	{
		// Mode transition sequences driven exactly like the user acceptance:
		// every step of "settle" is fully settled (>=1.8s apart, matching the
		// external F11/F12/distraction-free round trip), while "rapid" enters
		// distraction-free immediately after the post-it exit — the window
		// manager truth is measured outside, the probe only performs commands.
		QAction *full = nullptr, *post = nullptr, *dfree = nullptr;
		for (auto *act : window->findChildren<QAction *>())
		{
			const int cmd = act->data().toInt();
			if (cmd == IDM_VIEW_FULLSCREENTOGGLE) full = act;
			else if (cmd == IDM_VIEW_POSTIT) post = act;
			else if (cmd == IDM_VIEW_DISTRACTIONFREE) dfree = act;
		}
		if (!full || !post || !dfree)
			qFatal("vm-compositor: mode actions missing");
		if (stage == "settle")
		{
			QTimer::singleShot(300, window, [full]() { full->trigger(); });
			QTimer::singleShot(2100, window, [full]() { full->trigger(); });
			QTimer::singleShot(3900, window, [post]() { post->trigger(); });
			QTimer::singleShot(5700, window, [post]() { post->trigger(); });
			QTimer::singleShot(7500, window, [dfree]() { dfree->trigger(); });
			QTimer::singleShot(9300, window, [dfree]() { dfree->trigger(); });
			QTimer::singleShot(11300, window, []() {
				std::printf("STAGE settle DONE\n");
				std::fflush(stdout);
			});
		}
		else
		{
			QTimer::singleShot(300, window, [post]() { post->trigger(); });
			QTimer::singleShot(1300, window, [post]() { post->trigger(); });
			// distraction-free immediately after the post-it exit: the stale
			// deferred pin work of the exit must never overwrite this entry.
			QTimer::singleShot(1600, window, [dfree]() { dfree->trigger(); });
			QTimer::singleShot(6600, window, [dfree]() { dfree->trigger(); });
			QTimer::singleShot(9200, window, []() {
				std::printf("STAGE rapid DONE\n");
				std::fflush(stdout);
			});
		}
		std::printf("STAGE %s ACTIVE\n", stage.constData());
		std::fflush(stdout);
		return;
	}
	int id = 0;
	if (stage == "fullscreen") id = IDM_VIEW_FULLSCREENTOGGLE;
	else if (stage == "postit") id = IDM_VIEW_POSTIT;
	else if (stage == "alwaysontop" || stage == "alwaystoggle" || stage == "reflect" || stage == "absent") id = IDM_VIEW_ALWAYSONTOP;
	else if (stage == "distractionfree" || stage == "margins") id = IDM_VIEW_DISTRACTIONFREE;
	else if (stage == "pinpair") id = IDM_VIEW_ALWAYSONTOP;
	else if (stage == "pinmode" || stage == "pinrelease") id = IDM_VIEW_POSTIT;
	else if (stage == "maxrestore") id = IDM_VIEW_DISTRACTIONFREE;
	else if (stage == "movedafter") id = IDM_VIEW_FULLSCREENTOGGLE;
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
				// The external pin lands on the compositor's own clock — the
				// menu is re-opened until it shows the real checked state
				// (aboutToShow re-reads the atom every time), then one click
				// must unpin. A bounded loop, never endless.
				auto *attempts = new int(0);
				auto *step = new std::function<void()>();
				*step = [window, a, attempts, step]() {
					if (++*attempts > 6)
					{
						std::printf("STAGE reflect CHECKED=0\n");
						std::fflush(stdout);
						delete step;
						delete attempts;
						return;
					}
					if (auto *menu = qobject_cast<QMenu *>(a->parent()))
					{
						menu->popup(window->rect().center());
						std::printf("STAGE reflect MENU-OPEN attempt=%d\n", *attempts);
						std::fflush(stdout);
						QTimer::singleShot(900, window, [window, menu, a, attempts, step]() {
							const bool checked = a->isChecked();
							menu->close();
							if (!checked)
							{
								QTimer::singleShot(600, window, *step);
								return;
							}
							std::printf("STAGE reflect CHECKED=1\n");
							std::fflush(stdout);
							a->trigger();
							std::printf("STAGE reflect UNPINNED\n");
							std::fflush(stdout);
							delete step;
							delete attempts;
						});
					}
				};
				QTimer::singleShot(3500, window, *step);
				return;
			}
			if (stage == "margins")
			{
				// Full distraction-free cycle measured at the real Scintilla:
				// baseline margins, entry padding near width/4 per side, exact
				// restoration — the compositor driver measures geometry too.
				printMargins(window, "baseline");
				a->trigger();
				std::printf("STAGE margins ENTERED\n");
				std::fflush(stdout);
				QTimer::singleShot(3000, window, [window, a]() {
					printMargins(window, "inside");
					a->trigger();
					std::printf("STAGE margins EXITED\n");
					std::fflush(stdout);
					QTimer::singleShot(2000, window, [window]() {
						printMargins(window, "restored");
					});
				});
				return;
			}
			if (stage == "pinpair")
			{
				// Two immediate activations of the same command in one event
				// loop turn — the asynchronous compositor must still converge
				// to the net direction; the delayed third one then applies.
				a->trigger();
				a->trigger();
				std::printf("STAGE pinpair PAIR\n");
				std::fflush(stdout);
				QTimer::singleShot(5000, window, [a]() {
					a->trigger();
					std::printf("STAGE pinpair THIRD\n");
					std::fflush(stdout);
				});
				return;
			}
			if (stage == "pinrelease")
			{
				// The exact user sequence: the window is pinned FROM THE
				// EDITOR first (the wish cache inside the product goes true),
				// and only afterwards the driver removes the pin through the
				// window manager itself. The capture at the mode entry must
				// then honor the fresh compositor false, not the stale wish.
				for (auto *pin : window->findChildren<QAction *>())
					if (pin->data().toInt() == IDM_VIEW_ALWAYSONTOP)
					{
						pin->trigger();
						break;
					}
				std::printf("STAGE pinrelease PINNED-FROM-EDITOR\n");
				std::fflush(stdout);
			}
			if (stage == "pinmode" || stage == "pinrelease")
			{
				// The driver pins the window externally first; the mode is
				// entered and left while the compositor measures that the
				// external pin survives the whole cycle. The entry itself is
				// gated on the driver's READY/ACK handshake: the compositor
				// script confirms the external pin FIRST and only then drops
				// the ack file — a fixed pause would either race the pin or
				// waste the proof. The fallback timeout keeps a broken driver
				// from hanging the stage forever.
				std::printf("STAGE %s WINID=%lx\n", stage.constData(), (unsigned long)window->winId());
				std::printf("STAGE %s READY\n", stage.constData());
				std::fflush(stdout);
				const QString ackPath = QString::fromUtf8(qgetenv("PREVIEW_VM_ACK"));
				auto *gate = new QTimer(window);
				gate->setInterval(150);
				auto *elapsed = new int(0);
				QObject::connect(gate, &QTimer::timeout, window, [gate, ackPath, elapsed, a, window, stage]() {
					*elapsed += 150;
					const bool acked = !ackPath.isEmpty() && QFile::exists(ackPath);
					if (!acked && *elapsed < 9000)
						return;
					gate->stop();
					gate->deleteLater();
					delete elapsed;
					a->trigger();
					std::printf("STAGE %s ENTERED\n", stage.constData());
					std::fflush(stdout);
					QTimer::singleShot(6000, window, [stage]() {
						std::printf("STAGE %s INSIDE\n", stage.constData());
						std::fflush(stdout);
					});
					QTimer::singleShot(8000, window, [a, window, stage]() {
						a->trigger();
						std::printf("STAGE %s EXITED\n", stage.constData());
						std::fflush(stdout);
						QTimer::singleShot(3500, window, [window, stage]() {
							std::printf("STAGE %s WINID-AFTER=%lx\n", stage.constData(), (unsigned long)window->winId());
							std::fflush(stdout);
						});
					});
				});
				gate->start();
				return;
			}
			if (stage == "maxrestore")
			{
				// The driver maximizes the window by a physical double click
				// on the real titlebar first, then drops the ack: the mode is
				// entered from the genuinely maximized state. Once inside, the
				// probe publishes the floating restore button position so the
				// driver can click the REAL button — the exit path a user has.
				if (qgetenv("PREVIEW_VM_BUTTON") == "auto")
				{
					// Client-initiated maximization: the compositor state is the
					// same maximized the user's titlebar double click produces,
					// and the client side of Qt is guaranteed to know it — a
					// scripting-driven maximize in the headless compositor does
					// not carry that guarantee. The maximize must wait for the
					// driver to measure the NORMAL geometry first — otherwise
					// the first observation can already be the maximized frame
					// and the harness mis-records it as the normal rect (the
					// width comparison can never hold afterwards). The gate
					// file is dropped by the driver once the measurement is in.
					const QString normalGate = QString::fromUtf8(qgetenv("PREVIEW_VM_ROOT")) + "/ack-normal-maxrestore";
					auto *maxGate = new QTimer(window);
					maxGate->setInterval(120);
					auto *maxElapsed = new int(0);
					QObject::connect(maxGate, &QTimer::timeout, window, [maxGate, normalGate, maxElapsed, window]() {
						*maxElapsed += 120;
						const bool go = QFile::exists(normalGate) || *maxElapsed >= 12000;
						if (!go)
							return;
						maxGate->stop();
						maxGate->deleteLater();
						delete maxElapsed;
						window->showMaximized();
						std::printf("STAGE maxrestore SELFMAX state=%d\n", int(window->windowState()));
						std::fflush(stdout);
					});
					maxGate->start();
				}
				std::printf("STAGE maxrestore READY\n");
				std::fflush(stdout);
				const QString ackPath = QString::fromUtf8(qgetenv("PREVIEW_VM_ACK"));
				const QString rootPath = QString::fromUtf8(qgetenv("PREVIEW_VM_ROOT"));
				auto *gate = new QTimer(window);
				gate->setInterval(150);
				auto *elapsed = new int(0);
				QObject::connect(gate, &QTimer::timeout, window, [gate, ackPath, rootPath, elapsed, a, window]() {
					*elapsed += 150;
					const bool acked = !ackPath.isEmpty() && QFile::exists(ackPath);
					if (!acked && *elapsed < 12000)
						return;
					gate->stop();
					gate->deleteLater();
					delete elapsed;
					std::printf("STAGE maxrestore PRESTATE state=%d\n", int(window->windowState()));
					std::fflush(stdout);
					a->trigger();
					std::printf("STAGE maxrestore ENTERED\n");
					std::fflush(stdout);
					QTimer::singleShot(2500, window, [window, rootPath]() {
						for (auto *button : window->findChildren<QToolButton *>())
							if (button->isVisible() && button->parent() == window)
							{
								const QPoint center = button->pos() + QPoint(button->width() / 2, button->height() / 2);
								QFile out(rootPath + "/restore-point.json");
								if (out.open(QIODevice::WriteOnly))
								{
									out.write(QString("{\"x\":%1,\"y\":%2}").arg(center.x()).arg(center.y()).toUtf8());
									out.close();
								}
								std::printf("STAGE maxrestore BUTTON x=%d y=%d\n", center.x(), center.y());
								std::fflush(stdout);
								// Headless Wayland has no pointer the driver could
								// move: there the probe presses the REAL button
								// itself — same button, same click handler, same
								// exit path — while X11 is clicked physically.
								if (qgetenv("PREVIEW_VM_BUTTON") == "auto")
									QTimer::singleShot(3000, button, [button]() { button->click(); });
							}
					});
				});
				gate->start();
				return;
			}
			if (stage == "movedafter")
			{
				// Enter and leave fullscreen with the probe's own command, then
				// hold still: the driver re-places the window exactly like the
				// user dragging the titlebar right after the exit, and the
				// restoration must not snap it back seconds later.
				a->trigger();
				std::printf("STAGE movedafter ENTERED\n");
				std::fflush(stdout);
				QTimer::singleShot(2500, window, [a]() {
					a->trigger();
					std::printf("STAGE movedafter EXITED\n");
					std::fflush(stdout);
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
