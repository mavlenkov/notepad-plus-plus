#pragma once

#include "file-status.h"

#include <cerrno>
#include <sys/inotify.h>
#include <utility>

#include <QFileInfo>
#include <QTimer>

// Renaming a log away ends monitoring. Renaming a temporary save onto the
// same log is a normal content update. A stat alone cannot distinguish them.
class LogMonitor final : public QTimer
{
public:
	explicit LogMonitor(const QString &path, QObject *parent) : QTimer(parent)
	{
		setPath(path);
		setInterval(250);
	}
	~LogMonitor() override { reset(); }

	void setPath(const QString &path)
	{
		reset();
		++generation;
		pending = false;
		failedStamp.clear();
		lastError.clear();
		const QFileInfo file(path);
		_path = QFile::encodeName(file.absoluteFilePath());
		_pin = ::open(_path.constData(), O_PATH | O_CLOEXEC);
		_identity = fileIdentity(_pin);
		_canonical = file.canonicalFilePath();
		if (_identity.isEmpty() || _canonical.isEmpty())
			return;
		_fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
		if (_fd >= 0)
		{
			_requested = watch(file);
			_target = file.absoluteFilePath() == _canonical ? _requested : watch(QFileInfo(_canonical));
			if (_requested.wd < 0 || _target.wd < 0)
				dropNotifications();
		}
	}

	bool nameRemoved(const NppFileStatus::Observation &disk)
	{
		if (readRemovals() || disk.state == NppFileStatus::State::Missing)
			return true;
		if (disk.state != NppFileStatus::State::Present)
			return false;
		if (!_arrived)
			return _identity != disk.stamp.section(':', 0, 1);

		// MOVED_TO can be newer than the caller's observation. Pin the
		// replacement before dropping the old inode, even if the poll saw it.
		int replacement = ::open(_path.constData(), O_PATH | O_CLOEXEC);
		if (replacement < 0)
			return errno == ENOENT || errno == ENOTDIR;
		const auto id = fileIdentity(replacement);
		_arrived = false;
		const bool changedTarget = id.isEmpty() || (id != _identity &&
			(QFileInfo(QFile::decodeName(_path)).canonicalFilePath() != _canonical ||
			 !_requested.sameDirectory() || !_target.sameDirectory()));
		if (!changedTarget)
		{
			std::swap(_pin, replacement);
			_identity = id;
		}
		::close(replacement);
		return changedTarget;
	}

	QString failedStamp;
	QString lastError;
	bool pending = false;
	quint64 generation = 0;

private:
	struct WatchedName
	{
		int wd = -1;
		QByteArray parent, name;
		dev_t device{};
		ino_t inode{};
		bool matches(const inotify_event &event) const { return wd == event.wd && event.len && name == event.name; }
		bool sameDirectory() const
		{
			struct stat info{};
			return ::stat(parent.constData(), &info) == 0 && device == info.st_dev && inode == info.st_ino;
		}
	};

	int _fd = -1, _pin = -1;
	QByteArray _path;
	QString _identity, _canonical;
	WatchedName _requested, _target;
	bool _arrived = false;

	static QString fileIdentity(int fd)
	{
		struct stat info{};
		if (fd < 0 || ::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode))
			return {};
		return QStringLiteral("%1:%2").arg(info.st_dev).arg(info.st_ino);
	}

	WatchedName watch(const QFileInfo &file) const
	{
		WatchedName item;
		item.parent = QFile::encodeName(file.absolutePath());
		item.name = QFile::encodeName(file.fileName());
		struct stat info{};
		if (::stat(item.parent.constData(), &info) == 0)
		{
			item.device = info.st_dev;
			item.inode = info.st_ino;
			item.wd = ::inotify_add_watch(_fd, item.parent.constData(),
				IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR);
		}
		return item;
	}

	bool readRemovals()
	{
		if (_fd < 0)
			return false;
		alignas(inotify_event) char events[4096];
		for (;;)
		{
			const auto size = ::read(_fd, events, sizeof(events));
			if (size < 0 && errno == EINTR)
				continue;
			if (size < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
				return false;
			if (size <= 0)
				break;
			for (ssize_t pos = 0; pos < size;)
			{
				const auto *event = reinterpret_cast<const inotify_event *>(events + pos);
				if ((event->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT)) ||
					((event->mask & (IN_DELETE | IN_MOVED_FROM)) && (_requested.matches(*event) || _target.matches(*event))))
					return true;
				if (event->mask & (IN_Q_OVERFLOW | IN_IGNORED))
				{
					dropNotifications();
					return false;
				}
				if ((event->mask & IN_MOVED_TO) && _target.matches(*event))
					_arrived = true;
				pos += sizeof(inotify_event) + event->len;
			}
		}
		dropNotifications();
		return false;
	}

	void dropNotifications()
	{
		// Without a complete name history, only the pinned inode is still trusted.
		if (_fd >= 0)
			::close(_fd);
		_fd = -1;
		_arrived = false;
	}
	void reset()
	{
		dropNotifications();
		if (_pin >= 0)
			::close(_pin);
		_pin = -1;
	}
};
