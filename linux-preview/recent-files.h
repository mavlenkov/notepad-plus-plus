#pragma once

#include <algorithm>
#include <functional>
#include <utility>

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QLockFile>
#include <QSettings>

#include "upstream-menu.h"

class RecentFiles final : public QObject
{
public:
	RecentFiles(UpstreamMenu &menus, QSettings &settings, std::function<void(const QStringList &)> open) :
		QObject(&menus), _settings(settings), _open(std::move(open)),
		_restore(menus.activate(IDM_FILE_RESTORELASTCLOSEDFILE)),
		_openAll(menus.activate(IDM_OPEN_ALL_RECENT_FILE)), _clear(menus.activate(IDM_CLEAN_RECENT_FILE_LIST)),
		_menu(qobject_cast<QMenu *>(_restore->parent()))
	{
		// The static menu already carries separators around the recent-files
		// block — reuse them instead of inserting duplicates that would stack
		// whenever the block becomes visible.
		const auto initial = _menu->actions();
		const int restoreAt = initial.indexOf(_restore);
		_beforeCommands = restoreAt > 0 && initial[restoreAt - 1]->isSeparator()
			? initial[restoreAt - 1] : _menu->insertSeparator(_restore);
		auto *exit = menus.command(IDM_FILE_EXIT);
		const int exitAt = initial.indexOf(exit);
		_afterCommands = exitAt > 0 && initial[exitAt - 1]->isSeparator()
			? initial[exitAt - 1] : _menu->insertSeparator(exit);
		connect(_restore, &QAction::triggered, this, [this] {
			refresh();
			if (!_paths.isEmpty())
				_open({_paths.first()});
		});
		connect(_openAll, &QAction::triggered, this, [this] {
			refresh();
			// Opening a path removes it. Iterate a snapshot from oldest to newest.
			auto paths = _paths;
			std::reverse(paths.begin(), paths.end());
			_open(paths);
		});
		connect(_clear, &QAction::triggered, this, [this] { change(Change::Clear, {}); });
		connect(_menu, &QMenu::aboutToShow, this, &RecentFiles::refresh);
		connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
			if (!_pending.isEmpty())
				refresh();
		});
		_menu->parentWidget()->window()->installEventFilter(this);
		refresh();
	}

	void closed(const QString &path)
	{
		if (!path.isEmpty() && QFileInfo(path).isFile())
			change(Change::Add, QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
	}

	void opened(const QString &path)
	{
		if (!path.isEmpty())
			change(Change::Remove, QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
	}

private:
	enum class Change { Add, Remove, Clear };
	struct Edit { Change operation; QString path; };
	static constexpr auto historyKey = "History/Files";
	QSettings &_settings;
	std::function<void(const QStringList &)> _open;
	QAction *_restore, *_openAll, *_clear;
	QMenu *_menu;
	QAction *_beforeCommands, *_afterCommands;
	QList<QAction *> _rows;
	QStringList _paths;
	QList<Edit> _pending;

	bool eventFilter(QObject *object, QEvent *event) override
	{
		if (event->type() == QEvent::WindowActivate)
			refresh();
		return QObject::eventFilter(object, event);
	}

	int limit() const { return std::clamp(_settings.value("History/nbMaxFile", 10).toInt(), 0, 30); }

	QStringList stored() const
	{
		auto paths = _settings.value(historyKey).toStringList();
		paths.removeAll(QString());
		paths.removeDuplicates();
		return paths.mid(0, limit());
	}

	void refresh()
	{
		if (_pending.isEmpty())
		{
			_settings.sync();
			render(stored());
			return;
		}
		// Multiple editor processes share a settings file. Protect the complete read/modify/write.
		const QFileInfo config(_settings.fileName());
		QLockFile lock(config.absoluteFilePath() + ".history.lock");
		const bool locked = QDir().mkpath(config.absolutePath()) && lock.tryLock(250);
		if (locked)
			_settings.sync();
		auto paths = stored();
		for (const auto &edit : _pending)
			apply(paths, edit);
		if (locked)
		{
			if (paths != _settings.value(historyKey).toStringList())
			{
				_settings.setValue(historyKey, paths);
				_settings.sync();
			}
			if (_settings.status() == QSettings::NoError)
				_pending.clear();
		}
		// Pending changes remain usable locally and are merged when the lock becomes available.
		render(paths);
	}

	void change(Change operation, const QString &path)
	{
		_pending.append({operation, path});
		refresh();
	}

	void apply(QStringList &paths, const Edit &edit) const
	{
		if (edit.operation == Change::Clear)
			paths.clear();
		else
		{
			const auto canonical = QFileInfo(edit.path).canonicalFilePath();
			paths.removeIf([&](const QString &entry) {
				return entry == edit.path || (!canonical.isEmpty() && QFileInfo(entry).canonicalFilePath() == canonical);
			});
			if (edit.operation == Change::Add && limit() > 0)
			{
				paths.prepend(edit.path);
				paths = paths.mid(0, limit());
			}
		}
	}

	static QString label(int row, QString path)
	{
		auto number = QString::number(row + 1);
		number.insert(number.size() - 1, '&');
		// BuildMenuFileName keeps the two ends of names at least 260 UTF-16 units long.
		if (path.size() >= 260)
			path = path.left(127) + "..." + path.right(130);
		path.replace('&', "&&").replace('\t', "\\t").replace('\r', "\\r").replace('\n', "\\n");
		return number + ": " + path;
	}

	void render(const QStringList &paths)
	{
		_paths = paths;
		while (_rows.size() < paths.size())
		{
			const int row = static_cast<int>(_rows.size());
			auto *item = new QAction(_menu);
			item->setData(IDM_FILEMENU_LASTONE + 1 + row);
			_menu->insertAction(_beforeCommands, item);
			_rows.append(item);
			connect(item, &QAction::triggered, this, [this, row] {
				if (row < _paths.size())
					_open({_paths.at(row)});
			});
		}
		for (int row = 0; row < _rows.size(); ++row)
		{
			auto *item = _rows.at(row);
			if (row < paths.size())
			{
				item->setText(label(row, paths.at(row)));
				item->setToolTip(paths.at(row));
			}
			item->setVisible(row < paths.size());
		}
		for (auto *action : {_beforeCommands, _restore, _openAll, _clear, _afterCommands})
			action->setVisible(!paths.isEmpty());
	}
};
