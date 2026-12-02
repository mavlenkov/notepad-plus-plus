#include <QApplication>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QTimer>
#include <cstdio>

// Dump the real runtime menu: numeric id, depth, path, label (with the legend
// part after '\t' kept, tabs escaped), ALL shortcuts in portable form joined
// by ';', enabled state. Rows go to stdout for tests/menu-parity.py.
namespace
{
QString escape(QString text)
{
	return text.replace('\\', "\\\\").replace('\t', "\\t").replace('|', "\\p").replace('\n', "\\n");
}

void dump(QWidget *menu, const QString &path, int depth)
{
	for (auto *action : menu->actions())
	{
		if (action->isSeparator())
			continue;
		auto *sub = action->menu();
		const auto id = action->data().toInt();
		QStringList keys;
		for (const auto &sequence : action->shortcuts())
			keys << sequence.toString(QKeySequence::PortableText);
		const auto label = action->text();
		std::printf("%d|%d|%s|%s|%s|%d|%d\n", id, depth,
			path.toUtf8().constData(), escape(label).toUtf8().constData(),
			keys.join(';').toUtf8().constData(), action->isEnabled() ? 1 : 0,
			action->isVisible() ? 1 : 0);
		if (sub)
			dump(sub, path.isEmpty() ? label.section('\t', 0, 0) : path + QStringLiteral(" › ") + label.section('\t', 0, 0), depth + 1);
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
