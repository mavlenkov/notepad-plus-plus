#include "../file-rename.h"

#include <QCoreApplication>
#include <QDir>
#include <csignal>
#include <sys/resource.h>

namespace {
void require(bool passed, const char *message)
{
	if (!passed)
		qFatal("file rename: %s", message);
}

void write(const QString &path, const QByteArray &data)
{
	QFile file(path);
	require(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size(), "write fixture");
}

QByteArray read(const QString &path)
{
	QFile file(path);
	require(file.open(QIODevice::ReadOnly), "read fixture");
	return file.readAll();
}

void link(const QByteArray &text, const QString &path)
{
	require(::symlink(text.constData(), QFile::encodeName(path).constData()) == 0, "create symlink");
}

void conflicts(const QDir &dir)
{
	using namespace NppFileRename;
	const auto from = dir.filePath("исходник"), to = dir.filePath("новое имя");
	const QByteArray binary("A\0\xff\r\n", 5);
	write(from, binary);
	const auto empty = inspect(to);
	require(!empty.error && !empty.exists(), "new name initially available");
	write(to, "first");
	require(move(from, to, empty).error == EEXIST && read(to) == "first" && read(from) == binary,
		"do not overwrite an unconfirmed new occupant");
	const auto approved = inspect(to);
	require(QFile::rename(to, to + ".old"), "replace confirmed name independently");
	write(to, "second");
	require(move(from, to, approved).error == ESTALE && read(to) == "second" && read(from) == binary,
		"do not overwrite a different destination inode");
	const auto earlier = inspect(to);
	write(to, "a different revision");
	require(move(from, to, earlier).error == ESTALE && read(to) == "a different revision", "do not overwrite a revised destination");
	require(::chmod(QFile::encodeName(to).constData(), 0444) == 0, "make destination read-only");
	require(move(from, to, inspect(to)).error == EACCES && read(from) == binary, "a read-only destination is protected");
	require(::chmod(QFile::encodeName(to).constData(), 0600) == 0 && ::chmod(QFile::encodeName(from).constData(), 0444) == 0,
		"make only the source read-only");
	const auto before = inspect(from);
	const auto done = move(from, to, inspect(to));
	require(!done.error && !done.copyLeft && !inspect(from).exists() && read(to) == binary, "confirmed regular-file replacement");
	require(inspect(to).info.st_ino == before.info.st_ino && done.sourceStamp == NppFileStatus::stampFromStat(before.info) &&
		done.destinationStamp == done.sourceStamp, "same-filesystem move preserves the inode and in-memory revision baseline");

	require(::link(QFile::encodeName(to).constData(), QFile::encodeName(from).constData()) == 0, "create hard link");
	require(::chmod(QFile::encodeName(to).constData(), 0600) == 0, "make the hard-linked file writable");
	require(move(from, to, inspect(to)).error == EEXIST && read(from) == binary && read(to) == binary,
		"a second name for the same inode is not a completed move");
}

void links(const QDir &dir)
{
	using namespace NppFileRename;
	const auto from = dir.filePath("alias"), to = dir.filePath("new-link"), data = dir.filePath("data");
	write(data, "original");
	link("data", from);
	require(move(from, data, inspect(data)).error && read(data) == "original" && QFileInfo(from).isSymLink(),
		"never overwrite the symlink's own backing file");
	require(dir.mkdir("sub"), "create directory for relative link");
	const auto other = dir.filePath("sub/link");
	write(dir.filePath("sub/data"), "unrelated");
	require(move(from, other, inspect(other)).error && !inspect(other).exists() && read(from) == "original",
		"moving the relative symlink cannot attach a different file");
	require(!move(from, to, inspect(to)).error && read(to) == "original" && QFileInfo(to).isSymLink() && !inspect(from).exists(),
		"move relative symlink as a symlink in the same directory");
	link("middle", from);
	const auto middle = dir.filePath("middle");
	link("data", middle);
	require(move(from, middle, inspect(middle)).error && read(from) == "original", "do not turn a chain into a self-reference");
	const auto dangling = dir.filePath("dangling");
	link("missing-referent", dangling);
	require(inspect(dangling).exists() && !inspect(dangling).error && !QFileInfo::exists(dangling), "dangling symlink needs confirmation");
	require(!move(to, dangling, inspect(dangling)).error && QFileInfo(dangling).isSymLink() && read(dangling) == "original",
		"replace only the confirmed dangling link");
	const auto regular = dir.filePath("plain");
	write(regular, "replacement");
	require(!move(regular, middle, inspect(middle)).error && !QFileInfo(middle).isSymLink() && read(middle) == "replacement" &&
		read(data) == "original", "replacing a symlink does not write to its referent");
}

void crossDevice(const QDir &first, const QDir &second)
{
	using namespace NppFileRename;
	const auto from = first.filePath("cross-source"), to = second.filePath("cross-target");
	const auto raw = QFile::encodeName(from);
	QByteArray sample = QByteArray("binary\0\x81\r\n", 10).repeated(70000);
	write(from, sample);
	write(to, "previous destination");
	const timespec times[]{{1650000000, 500000000}, {1650000001, 123456789}};
	require(::chmod(raw.constData(), 0750) == 0 && ::utimensat(AT_FDCWD, raw.constData(), times, 0) == 0, "source mode and mtime");
	const bool withAttribute = ::setxattr(raw.constData(), "user.npp-test", "tag", 3, 0) == 0;
	require(withAttribute || errno == ENOTSUP, "configure metadata supported by the source filesystem");
	const auto initial = inspect(from), approved = inspect(to);
	require(initial.info.st_dev != approved.info.st_dev, "requested fixture is on another filesystem");

	struct rlimit original{};
	require(::getrlimit(RLIMIT_FSIZE, &original) == 0, "read file-size limit");
	auto limited = original;
	limited.rlim_cur = 32768;
	const auto previous = std::signal(SIGXFSZ, SIG_IGN);
	require(::setrlimit(RLIMIT_FSIZE, &limited) == 0, "limit only the test process's staged copy");
	const auto failed = move(from, to, approved);
	require(::setrlimit(RLIMIT_FSIZE, &original) == 0, "restore file-size limit");
	std::signal(SIGXFSZ, previous);
	require(failed.error == EFBIG && !failed.copyLeft && read(from) == sample && read(to) == "previous destination",
		"partial copy leaves the source and previously confirmed destination intact");

	const auto done = move(from, to, approved);
	const auto now = inspect(to);
	require(!done.error && !done.copyLeft && !inspect(from).exists() && read(to) == sample &&
		done.sourceStamp == NppFileStatus::stampFromStat(initial.info), "cross-device move preserves the exact original bytes");
	require((now.info.st_mode & 07777) == 0750 && now.info.st_uid == initial.info.st_uid && now.info.st_gid == initial.info.st_gid &&
		now.info.st_mtim.tv_sec == times[1].tv_sec && now.info.st_mtim.tv_nsec == times[1].tv_nsec &&
		NppFileStatus::contentStamp(done.destinationStamp) == NppFileStatus::contentStamp(NppFileStatus::stampFromStat(now.info)),
		"cross-device move preserves mode, owner and nanosecond mtime and records the new inode");
	if (withAttribute)
	{
		char tag[3]{};
		require(::getxattr(QFile::encodeName(to).constData(), "user.npp-test", tag, sizeof(tag)) == 3 && !std::memcmp(tag, "tag", 3),
			"cross-device move preserves user attributes");
	}
	const auto alias = first.filePath("cross-link"), moved = second.filePath("cross-link");
	link(QFile::encodeName(to), alias);
	require(!move(alias, moved, inspect(moved)).error && !inspect(alias).exists() && QFileInfo(moved).isSymLink() && read(moved) == sample,
		"cross-device symlink keeps its original referent");
	const auto drop = second.filePath("drop"), delivered = drop + "/delivered";
	require(second.mkdir("drop") && ::chmod(QFile::encodeName(drop).constData(), 0300) == 0, "create a write/search-only destination");
	write(from, "delivery");
	const auto delivery = move(from, delivered, inspect(delivered));
	require(::chmod(QFile::encodeName(drop).constData(), 0700) == 0, "restore directory access before checking the result");
	require(!delivery.error && !inspect(from).exists() && read(delivered) == "delivery",
		"cross-device move into a write/search-only directory does not require listing it");
	for (const auto &directory : {first, second})
		require(directory.entryList({".npp-rename-*"}, QDir::Hidden | QDir::Dirs).isEmpty(), "clean up private staging directories");
}
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir files;
	require(files.isValid(), "create private test directory");
	conflicts(QDir(files.path()));
	links(QDir(files.path()));
	std::puts("PASS file rename, overwrite decisions and revised targets, permissions, hard links and symbolic links");
	const auto mount = qEnvironmentVariable("NPP_RENAME_OTHER_FS");
	if (!mount.isEmpty())
	{
		QTemporaryDir other(mount + "/rename-XXXXXX");
		require(other.isValid(), "create cross-device fixture");
		crossDevice(QDir(files.path()), QDir(other.path()));
		std::puts("PASS cross-filesystem move, failed partial copy, bytes, metadata, symlinks and a write/search-only destination");
	}
}
