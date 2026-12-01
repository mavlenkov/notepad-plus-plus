#pragma once

#include "file-status.h"

#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <array>
#include <climits>
#include <cstdio>
#include <cstring>
#include <sys/xattr.h>

namespace NppFileRename
{
struct Entry
{
	struct stat info{};
	int error = 0;
	bool exists() const { return info.st_mode != 0; }
};

// The approval concerns the directory entry itself, including a dangling symlink.
inline Entry inspect(const QString &path)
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

struct Result
{
	int error = 0;
	bool copyLeft = false;
	QString sourceStamp, destinationStamp;
	QString retainedSource;  // Only needed if a competing writer occupied the old name during rollback.
};

namespace detail
{
inline bool sameObject(const struct stat &a, const struct stat &b)
{
	return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

inline int targetError(const QString &path, const Entry &approved)
{
	if (approved.error)
		return approved.error;
	const auto current = inspect(path);
	if (current.error)
		return current.error;
	if (!approved.exists())
		return current.exists() ? EEXIST : 0;
	if (!current.exists() || NppFileStatus::stampFromStat(current.info) != NppFileStatus::stampFromStat(approved.info))
		return ESTALE;
	return S_ISREG(current.info.st_mode) && !(current.info.st_mode & 0222) ? EACCES : 0;
}

inline int publish(const QByteArray &source, const QString &target, const Entry &approved)
{
	if (const int error = targetError(target, approved))
		return error;
	const auto name = QFile::encodeName(target);
	// RENAME_NOREPLACE also protects the instant between the last lookup and publication.
	return ::renameat2(AT_FDCWD, source.constData(), AT_FDCWD, name.constData(),
		approved.exists() ? 0 : RENAME_NOREPLACE) == 0 ? 0 : errno;
}

inline int linkText(const QByteArray &path, QByteArray &text)
{
	std::array<char, PATH_MAX + 1> bytes;
	const auto size = ::readlink(path.constData(), bytes.data(), bytes.size());
	if (size < 0)
		return errno;
	if (static_cast<size_t>(size) == bytes.size())
		return ENAMETOOLONG;
	text = QByteArray(bytes.data(), size);
	return 0;
}

inline QByteArray relativeToLink(const QByteArray &name, const QByteArray &text)
{
	return text.startsWith('/') ? text : name.left(name.lastIndexOf('/') + 1) + text;
}

// A literal Unix symlink must still reach the same file after the move. A chain through
// either of the names being changed could become a loop or lose its only real file.
inline int checkLink(const QByteArray &target, const QByteArray &text, const struct stat &link,
	const struct stat &referent, const Entry &approved)
{
	struct stat item{};
	if (approved.exists() && S_ISLNK(approved.info.st_mode) && ::stat(target.constData(), &item) == 0 && S_ISDIR(item.st_mode))
		return EISDIR;
	auto next = relativeToLink(target, text);
	for (int hops = 0; hops < 40; ++hops)
	{
		if (::lstat(next.constData(), &item) < 0)
			return errno;
		if (sameObject(item, link) || (approved.exists() && sameObject(item, approved.info)))
			return ELOOP;
		if (!S_ISLNK(item.st_mode))
			return sameObject(item, referent) ? 0 : EXDEV;
		QByteArray nextLink;
		if (const int error = linkText(next, nextLink))
			return error;
		next = relativeToLink(next, nextLink);
	}
	return ELOOP;
}

inline int copyAttributes(int source, int destination)
{
	const auto size = ::flistxattr(source, nullptr, 0);
	if (size < 0)
		return errno == ENOTSUP ? 0 : errno;
	if (!size)
		return 0;
	QByteArray names(size, Qt::Uninitialized);
	const auto used = ::flistxattr(source, names.data(), size);
	if (used < 0)
		return errno;
	for (const char *name = names.constData(); name < names.constData() + used; name += std::strlen(name) + 1)
	{
		const QByteArrayView key(name);
		if (!key.startsWith("user.") && key != "system.posix_acl_access" && key != "security.capability")
			continue;
		const auto length = ::fgetxattr(source, name, nullptr, 0);
		if (length < 0)
			return errno;
		QByteArray bytes(length, Qt::Uninitialized);
		const auto read = ::fgetxattr(source, name, bytes.data(), length);
		if (read < 0 || ::fsetxattr(destination, name, bytes.constData(), read, 0) < 0)
			return errno;
	}
	return 0;
}

inline int copyRegular(const QByteArray &source, const QByteArray &temporary, const struct stat &original, QString &stamp)
{
	const int input = ::open(source.constData(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
	if (input < 0)
		return errno;
	const auto closeInput = qScopeGuard([input] { ::close(input); });
	const int output = ::open(temporary.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (output < 0)
		return errno;
	const auto closeOutput = qScopeGuard([output] { ::close(output); });
	struct stat info{};
	const auto originalStamp = NppFileStatus::stampFromStat(original);
	if (::fstat(input, &info) < 0)
		return errno;
	if (NppFileStatus::stampFromStat(info) != originalStamp)
		return ESTALE;
	std::array<char, 128 * 1024> bytes;
	for (;;)
	{
		const auto count = TEMP_FAILURE_RETRY(::read(input, bytes.data(), bytes.size()));
		if (count < 0)
			return errno;
		if (!count)
			break;
		for (ssize_t written = 0; written < count;)
		{
			const auto chunk = TEMP_FAILURE_RETRY(::write(output, bytes.data() + written, count - written));
			if (chunk <= 0)
				return chunk == 0 ? EIO : errno;
			written += chunk;
		}
	}
	if (::fstat(output, &info) < 0)
		return errno;
	if ((info.st_uid != original.st_uid || info.st_gid != original.st_gid) &&
		::fchown(output, original.st_uid, original.st_gid) < 0)
		return errno;
	// A default ACL on the destination directory may grant access the source never had.
	if (::fremovexattr(output, "system.posix_acl_access") < 0 && errno != ENODATA && errno != ENOTSUP)
		return errno;
	if (::fchmod(output, original.st_mode & 07777) < 0)
		return errno;
	if (const int error = copyAttributes(input, output))
		return error;
	const timespec times[]{original.st_atim, original.st_mtim};
	if (::futimens(output, times) < 0 || TEMP_FAILURE_RETRY(::fsync(output)) < 0 || ::fstat(output, &info) < 0)
		return errno;
	stamp = NppFileStatus::stampFromStat(info);
	if (::fstat(input, &info) < 0)
		return errno;
	return NppFileStatus::stampFromStat(info) == originalStamp ? 0 : ESTALE;
}

inline int copyLink(const QByteArray &text, const QByteArray &temporary, const struct stat &original)
{
	if (::symlink(text.constData(), temporary.constData()) < 0)
		return errno;
	struct stat info{};
	if (::lstat(temporary.constData(), &info) < 0)
		return errno;
	if ((info.st_uid != original.st_uid || info.st_gid != original.st_gid) &&
		::lchown(temporary.constData(), original.st_uid, original.st_gid) < 0)
		return errno;
	const timespec times[]{original.st_atim, original.st_mtim};
	return ::utimensat(AT_FDCWD, temporary.constData(), times, AT_SYMLINK_NOFOLLOW) == 0 ? 0 : errno;
}
}

inline Result move(const QString &source, const QString &target, const Entry &approved)
{
	using NppFileStatus::stampFromStat;
	Result result;
	const auto original = inspect(source);
	if ((result.error = original.error) || !original.exists())
	{
		if (!result.error)
			result.error = ENOENT;
		return result;
	}
	if ((result.error = detail::targetError(target, approved)))
		return result;
	if (approved.exists() && detail::sameObject(original.info, approved.info))
	{
		result.error = EEXIST; // rename(2) would claim success and leave both hard links in place.
		return result;
	}
	const auto from = QFile::encodeName(source), to = QFile::encodeName(target);
	const bool symlink = S_ISLNK(original.info.st_mode);
	struct stat referent = original.info;
	QByteArray link;
	if (symlink)
	{
		if (::stat(from.constData(), &referent) < 0)
			result.error = errno;
		else if (!S_ISREG(referent.st_mode))
			result.error = S_ISDIR(referent.st_mode) ? EISDIR : EINVAL;
		else if (!(result.error = detail::linkText(from, link)))
			result.error = detail::checkLink(to, link, original.info, referent, approved);
		if (result.error)
			return result;
	}
	result.sourceStamp = result.destinationStamp = stampFromStat(referent);
	result.error = detail::publish(from, target, approved);
	if (result.error != EXDEV)
		return result;

	// QSaveFile::commit replaces an existing name. Stage privately so the same
	// no-replace operation works across filesystems, including for symbolic links.
	const auto temporaryName = QStringLiteral("/.npp-rename-XXXXXX");
	const auto targetDirectory = QFileInfo(target).absolutePath();
	QTemporaryDir staging(targetDirectory + temporaryName);
	QTemporaryDir retiring(QFileInfo(source).absolutePath() + temporaryName);
	if (!staging.isValid() || !retiring.isValid())
	{
		result.error = errno ? errno : EACCES;
		return result;
	}
	constexpr int directoryFlags = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
	int directory = ::open(QFile::encodeName(targetDirectory).constData(), directoryFlags);
	const bool syncMount = directory < 0 && (errno == EACCES || errno == EPERM);
	if (syncMount)
		directory = ::open(QFile::encodeName(staging.path()).constData(), directoryFlags);
	if (directory < 0)
	{
		result.error = errno;
		return result;
	}
	const auto closeDirectory = qScopeGuard([directory] { ::close(directory); });
	const auto fresh = QFile::encodeName(staging.filePath("data"));
	result.error = symlink ? detail::copyLink(link, fresh, original.info) :
		detail::copyRegular(from, fresh, original.info, result.destinationStamp);
	if (result.error)
		return result;
	struct stat staged{};
	if (::lstat(fresh.constData(), &staged) < 0)
	{
		result.error = errno;
		return result;
	}
	const auto unchanged = [&] {
		const auto current = inspect(source);
		return !current.error && current.exists() && stampFromStat(current.info) == stampFromStat(original.info);
	};
	if (!unchanged())
	{
		result.error = ESTALE;
		return result;
	}
	if ((result.error = detail::publish(fresh, target, approved)))
		return result;
	result.copyLeft = true;
	// A write/search-only destination cannot be opened for fsync. Its private
	// staging directory gives syncfs a descriptor on the same mount.
	if (TEMP_FAILURE_RETRY(syncMount ? ::syncfs(directory) : ::fsync(directory)) < 0)
	{
		result.error = errno;
		return result;
	}
	struct stat published{};
	if (::lstat(to.constData(), &published) < 0 || !detail::sameObject(staged, published) || !unchanged())
	{
		result.error = ESTALE;
		return result;
	}
	// Isolate the old name before unlinking. If another writer replaced it at the
	// last instant, return it without ever unlinking that writer's file.
	const auto heldPath = retiring.filePath("original");
	const auto held = QFile::encodeName(heldPath);
	if (::renameat2(AT_FDCWD, from.constData(), AT_FDCWD, held.constData(), RENAME_NOREPLACE) < 0)
	{
		result.error = errno;
		return result;
	}
	struct stat captured{};
	if (::lstat(held.constData(), &captured) < 0)
		result.error = errno;
	else if (NppFileStatus::contentStamp(stampFromStat(captured)) != NppFileStatus::contentStamp(stampFromStat(original.info)))
		result.error = ESTALE; // Renaming our own inode legitimately changes ctime.
	else if (::unlink(held.constData()) < 0)
		result.error = errno;
	if (result.error)
	{
		if (::renameat2(AT_FDCWD, held.constData(), AT_FDCWD, from.constData(), RENAME_NOREPLACE) < 0)
		{
			retiring.setAutoRemove(false);
			result.retainedSource = heldPath;
		}
		return result;
	}
	result.copyLeft = false;
	return result;
}
}
