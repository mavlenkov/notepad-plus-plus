#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QFile>
#include <QMainWindow>
#include <QProcess>
#include <QTest>

#include "../recent-files.h"

static void require(bool ok, const char *message)
{
	if (!ok)
	{
		std::fprintf(stderr, "FAIL %s\n", message);
		std::exit(1);
	}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	const auto args = app.arguments();
	const auto config = args.at(1);
	QSettings settings(config, QSettings::IniFormat);
	QMainWindow window;
	UpstreamMenu menus(window.menuBar());
	QStringList requested;
	RecentFiles history(menus, settings, [&](const QStringList &paths) {
		requested = paths;
		for (const auto &path : paths)
			history.opened(path);
	});
	if (args.size() > 2)
	{
		for (const auto &path : args.mid(2))
			history.closed(path);
		return 0;
	}

	auto *restore = menus.command(IDM_FILE_RESTORELASTCLOSEDFILE);
	auto *openAll = menus.command(IDM_OPEN_ALL_RECENT_FILE);
	auto *clear = menus.command(IDM_CLEAN_RECENT_FILE_LIST);
	auto *exit = menus.command(IDM_FILE_EXIT);
	auto *menu = qobject_cast<QMenu *>(exit->parent());
	auto rows = [&] {
		QList<QAction *> result;
		for (auto *action : menu->actions())
		{
			const int id = action->data().toInt();
			if (action->isVisible() && id > IDM_FILEMENU_LASTONE && id <= IDM_FILEMENU_LASTONE + 30)
				result.append(action);
		}
		return result;
	};
	window.show();
	app.processEvents();
	require(rows().isEmpty() && !restore->isVisible() && !openAll->isVisible() && !clear->isVisible(), "empty menu");
	require(restore->shortcut() == QKeySequence("Ctrl+Shift+T") && restore->text() == "Открыть последний закрытый файл"
		&& openAll->text() == "Открыть все недавние файлы" && clear->text() == "Очистить список недавних файлов",
		"localized upstream commands and shortcut");
	const QDir directory(QFileInfo(config).absolutePath());
	QStringList files;
	for (int i = 0; i < 12; ++i)
	{
		auto path = directory.absoluteFilePath(QString("вкладка &%1.txt").arg(i));
		QFile file(path);
		require(file.open(QIODevice::WriteOnly), "create private fixture");
		file.write("document");
		file.close();
		files.append(path);
		history.closed(path);
	}
	history.closed({});
	history.closed(directory.absoluteFilePath("missing"));
	auto items = rows();
	require(items.size() == 10 && items.first()->toolTip() == files.last() && items.last()->toolTip() == files[2],
		"ten existing files, newest first");
	require(items.first()->text().startsWith("&1: ") && items.last()->text().startsWith("1&0: ")
		&& items.first()->text().endsWith("&&11.txt"), "number mnemonics and literal ampersand");
	QList<QAction *> visible;
	for (auto *action : menu->actions())
		if (action->isVisible())
			visible.append(action);
	const auto base = visible.indexOf(items.first());
	require(base > 0 && visible[base-1]->isSeparator() && visible[base+10]->isSeparator()
		&& visible[base+11] == restore && visible[base+12] == openAll && visible[base+13] == clear
		&& visible[base+14]->isSeparator() && visible[base+15] == exit, "file menu order and separators");
	history.closed(files[5]);
	require(rows().size() == 10 && rows().first()->toolTip() == files[5], "close bumps duplicate");
	QTest::keyClick(&window, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
	require(requested == QStringList{files[5]} && rows().size() == 9, "Ctrl+Shift+T reopens latest");
	const auto selected = rows()[2]->toolTip();
	rows()[2]->trigger();
	require(requested == QStringList{selected} && rows().size() == 8, "numbered action opens its full path");
	QStringList expected;
	for (auto *action : rows())
		expected.prepend(action->toolTip());
	openAll->trigger();
	require(requested == expected && rows().isEmpty() && !clear->isVisible(), "open all uses a stable oldest-first snapshot");
	history.closed(files[4]);
	const QString link = directory.absoluteFilePath("ссылка");
	require(QFile::link(files[4], link), "fixture symbolic link");
	history.opened(link);
	require(rows().isEmpty(), "opening an alias removes the real file from history");
	history.closed(files.last());
	require(QFile::remove(files.last()), "remove obsolete private file");
	restore->trigger();
	require(requested == QStringList{files.last()} && rows().isEmpty(), "obsolete paths disappear on open attempt");

	const auto sub = directory.absoluteFilePath(QString(115, QChar('a')) + '/' + QString(115, QChar('b')));
	require(QDir().mkpath(sub), "long directory");
	const auto longPath = QDir(sub).absoluteFilePath("длинное имя.txt");
	QFile longFile(longPath);
	require(longFile.open(QIODevice::WriteOnly), "long file");
	longFile.close();
	history.closed(longPath);
	require(longPath.size() > 260 && rows()[0]->text().contains("...") && rows()[0]->toolTip() == longPath, "full long path retained");
	rows()[0]->trigger();
	require(requested == QStringList{longPath}, "elided path opens in full");
	settings.setValue("History/nbMaxFile", 0);
	history.closed(files.first());
	require(rows().isEmpty(), "zero history size");
	settings.setValue("History/nbMaxFile", 10);
	settings.sync();
	QProcess first, second;
	first.start(app.applicationFilePath(), QStringList{config} + files.mid(0, 4));
	second.start(app.applicationFilePath(), QStringList{config} + files.mid(4, 4));
	require(first.waitForFinished() && !first.exitCode() && second.waitForFinished() && !second.exitCode(), "two editor processes record closes");
	QMetaObject::invokeMethod(menu, "aboutToShow");
	expected = files.mid(0, 8);
	QStringList actual;
	for (auto *action : rows())
		actual.append(action->toolTip());
	actual.sort();
	expected.sort();
	require(actual == expected, "persisted concurrent history reloads in another window");
	clear->trigger();
	QSettings onDisk(config, QSettings::IniFormat);
	require(rows().isEmpty() && onDisk.value("History/Files").toStringList().isEmpty(), "clear survives restart");
	QLockFile competing(config + ".history.lock");
	require(competing.tryLock(), "hold history transaction");
	history.closed(files[1]);
	QMetaObject::invokeMethod(menu, "aboutToShow");
	require(rows().size() == 1 && rows()[0]->toolTip() == files[1], "contended change remains usable");
	competing.unlock();
	QMetaObject::invokeMethod(menu, "aboutToShow");
	onDisk.sync();
	require(onDisk.value("History/Files").toStringList() == QStringList{files[1]}, "pending history is persisted after contention");
	std::puts("PASS recent file menu, 10-item limit, shortcuts, newest/oldest order, alias and long paths, persistence and concurrent editors");
}
