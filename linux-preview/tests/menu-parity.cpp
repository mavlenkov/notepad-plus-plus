#include <QApplication>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QTimer>
#include <cstdio>

// Dump the real runtime menu: numeric id, depth, path, label, shortcut, enabled state.
// Rows go to stdout as id|depth|path|label|shortcut|enabled for tests/menu-parity.py.
namespace
{
void dump(QWidget *menu, const QString &path, int depth)
{
	for (auto *action : menu->actions())
	{
		if (action->isSeparator())
			continue;
		auto *sub = action->menu();
		const auto id = action->data().toInt();
		const auto label = action->text().section('\t', 0, 0);
		std::printf("%d|%d|%s|%s|%s|%d\n", id, depth,
			path.toUtf8().constData(), label.toUtf8().constData(),
			action->shortcut().toString().toUtf8().constData(), action->isEnabled() ? 1 : 0);
		if (sub)
			dump(sub, path.isEmpty() ? label : path + QStringLiteral(" › ") + label, depth + 1);
	}
}

void schedule()
{
	QTimer::singleShot(0, [] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					ready->stop();
					dump(window->menuBar(), {}, 0);
					std::fflush(stdout);
					window->close();
					qApp->quit();
					return;
				}
		});
		ready->start(30);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
