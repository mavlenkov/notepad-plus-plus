#pragma once

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QFile>
#include <QCryptographicHash>
#include <QRegularExpression>

namespace NppFileStatus
{
enum class State { Present, Missing, Inaccessible };

struct Entry
{
	struct stat info{};
	int error = 0;
	bool exists() const { return info.st_mode != 0; }
};

// File commands act on the directory entry itself, including a dangling symbolic link.
inline Entry inspectEntry(const QString &path)
{
	Entry entry;
	if (path.isEmpty() || path.contains(QChar::Null))
		entry.error = EINVAL;
	else if (::lstat(QFile::encodeName(path).constData(), &entry.info) < 0)
	{
		const int error = errno;
		entry.info = {};
		entry.error = error == ENOENT ? 0 : error;
	}
	else if (!S_ISREG(entry.info.st_mode) && !S_ISLNK(entry.info.st_mode))
		entry.error = S_ISDIR(entry.info.st_mode) ? EISDIR : EINVAL;
	return entry;
}

struct Observation
{
	State state = State::Inaccessible;
	QString stamp;
	bool readOnly = false;
	int error = 0;
	QByteArray digest{};
};

inline QString contentStamp(const QString &stamp)
{
	// The session format stores dev, ino, size, mtime (s/ns), and ctime (s/ns).
	// chmod changes ctime even when all the bytes are identical.
	static const QRegularExpression format(QStringLiteral(
		R"(\A([0-9]+:[0-9]+:[0-9]+:-?[0-9]+:[0-9]{1,9}):-?[0-9]+:[0-9]{1,9}\z)"));
	return format.match(stamp.section(':', 0, 6)).captured(1);
}

inline QString stampWithDigest(const QString &stamp, const QByteArray &digest)
{
	return digest.isEmpty() || stamp.isEmpty() ? stamp : stamp + ':' + QString::fromLatin1(digest.toHex());
}

inline QString stampFromStat(const struct stat &info)
{
	return QStringLiteral("%1:%2:%3:%4:%5:%6:%7").arg(info.st_dev).arg(info.st_ino).arg(info.st_size)
		.arg(info.st_mtim.tv_sec).arg(info.st_mtim.tv_nsec).arg(info.st_ctim.tv_sec).arg(info.st_ctim.tv_nsec);
}

inline QByteArray diskDigest(const QString &path, const QString &expectedStamp)
{
	const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return {};
	QFile file;
	if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))
	{
		::close(fd);
		return {};
	}
	struct stat info{};
	if (::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || stampFromStat(info) != expectedStamp)
		return {};
	QCryptographicHash hash(QCryptographicHash::Sha256);
	if (!hash.addData(&file) || ::fstat(fd, &info) != 0 || stampFromStat(info) != expectedStamp)
		return {};
	return hash.result();
}

inline QString revision(const QString &path, Observation &disk)
{
	if (disk.state != State::Present)
		return disk.state == State::Missing ? QStringLiteral("missing") : QString();
	if (disk.digest.isEmpty())
		disk.digest = diskDigest(path, disk.stamp);
	return stampWithDigest(disk.stamp, disk.digest);
}

inline bool matchesRevision(const QString &path, Observation &disk, QString &known)
{
	if (disk.state != State::Present)
		return disk.state == State::Missing && known == QLatin1String("missing");
	if (disk.stamp == known.section(':', 0, 6))
		return true;
	// A ctime-only change can be chmod or an in-place rewrite that preserved mtime.
	// Read the file only when metadata alone cannot distinguish the two.
	const auto digest = known.section(':', 7);
	if (digest.isEmpty() || contentStamp(disk.stamp) != contentStamp(known))
		return false;
	const auto observed = revision(path, disk);
	if (observed.section(':', 7) != digest)
		return false;
	known = observed;
	return true;
}

inline Observation inspect(const QString &path)
{
	if (path.contains(QChar::Null))
		return {State::Inaccessible, {}, false, EINVAL};
	const auto name = QFile::encodeName(path);
	// O_PATH pins the inode across the metadata and access checks without opening devices or FIFOs.
	const int fd = ::open(name.constData(), O_PATH | O_CLOEXEC);
	if (fd < 0)
	{
		const int error = errno;
		return {error == ENOENT || error == ENOTDIR ? State::Missing : State::Inaccessible, {}, false, error};
	}
	const auto accessError = [fd, &name](int mode) {
		if (::faccessat(fd, "", mode, AT_EMPTY_PATH | AT_EACCESS) == 0)
			return 0;
		const int error = errno;
		if (error != EINVAL && error != ENOSYS)
			return error;
		// Older kernels support effective-ID checks by path only.
		return ::faccessat(AT_FDCWD, name.constData(), mode, AT_EACCESS) == 0 ? 0 : errno;
	};
	struct stat info{};
	Observation result;
	if (::fstat(fd, &info) != 0)
		result.error = errno;
	else if (!S_ISREG(info.st_mode))
		result.error = S_ISDIR(info.st_mode) ? EISDIR : EINVAL;
	else if ((result.error = accessError(R_OK)) == 0)
	{
		const int writeError = accessError(W_OK);
		if (writeError && writeError != EACCES && writeError != EPERM && writeError != EROFS)
			result.error = writeError;
		else
		{
			result.state = State::Present;
			result.readOnly = writeError != 0 || !(info.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH));
			result.stamp = stampFromStat(info);
		}
	}
	::close(fd);
	return result;
}
}
