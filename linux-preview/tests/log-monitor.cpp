#include "../log-monitor.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <cstdio>
#include <sys/resource.h>

namespace {
void check(bool passed, const char *message)
{
	if (!passed)
		qFatal("Log monitor: %s", message);
}

void writeFile(const QString &path)
{
	QFile file(path);
	check(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write("log\n") == 4, "write test log");
}

void renameFile(const QString &from, const QString &to)
{
	check(::rename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0, "rename test path");
}

void replaceFile(const QString &path)
{
	const auto temporary = path + ".tmp";
	writeFile(temporary);
	renameFile(temporary, path);
}

bool removed(LogMonitor &monitor, const QString &path)
{
	return monitor.nameRemoved(NppFileStatus::inspect(path));
}

void checkNames(const QDir &dir)
{
	check(dir.mkdir("first") && dir.mkdir("second"), "create directories for rotation");
	const auto first = dir.filePath("first/tail.log"), second = dir.filePath("second/tail.log");
	writeFile(first);
	writeFile(second);
	LogMonitor monitor(first, nullptr);
	writeFile(first);
	check(!removed(monitor, first), "in-place write preserves monitoring");
	const auto before = NppFileStatus::inspect(first);
	replaceFile(first);
	check(!monitor.nameRemoved(before) && !removed(monitor, first), "ordinary atomic save survives a pending older poll");
	renameFile(first, first + ".1");
	writeFile(first);
	check(removed(monitor, first), "rename and recreation between polls ends monitoring");

	const auto alias = dir.filePath("link.log");
	check(QFile::link(first, alias), "create a symlink to a file in another directory");
	monitor.setPath(alias);
	replaceFile(first);
	check(!removed(monitor, alias), "atomic save of the symlink target keeps monitoring");
	renameFile(first, first + ".2");
	writeFile(first);
	check(removed(monitor, alias), "rotation of the target is detected while the symlink stays intact");

	const auto current = dir.filePath("current"), active = current + "/tail.log";
	check(QFile::link(dir.filePath("first"), current), "create symlink to the active log directory");
	monitor.setPath(active);
	check(QFile::link(dir.filePath("second"), current + ".new"), "create replacement directory symlink");
	renameFile(current + ".new", current);
	check(removed(monitor, active), "switching the directory symlink cannot attach another log");
	monitor.setPath(second);
	renameFile(first, first + ".3");
	check(!removed(monitor, second), "changing the monitored path retires the old watches");
}

void checkNoWatch(const QString &path)
{
	writeFile(path);
	// Leave this test process one free descriptor: pinning the log succeeds
	// and opening an inotify instance fails, including when the test runs as root.
	struct rlimit previous{};
	check(::getrlimit(RLIMIT_NOFILE, &previous) == 0, "read descriptor limit");
	const int reserved = ::open("/dev/null", O_RDONLY | O_CLOEXEC); // lowest available descriptor
	check(reserved >= 0, "reserve the remaining descriptor");
	auto limited = previous;
	limited.rlim_cur = static_cast<rlim_t>(reserved) + 1;
	check(::setrlimit(RLIMIT_NOFILE, &limited) == 0, "bound descriptor use in this test");
	::close(reserved);
	LogMonitor monitor(path, nullptr);
	check(::setrlimit(RLIMIT_NOFILE, &previous) == 0, "restore descriptor limit");

	writeFile(path);
	check(!removed(monitor, path), "without notifications, the pinned inode can still be tailed");
	replaceFile(path);
	check(removed(monitor, path), "without name history, a different inode ends monitoring");
}
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir files;
	check(files.isValid(), "create a private working directory");
	checkNames(QDir(files.path()));
	checkNoWatch(files.filePath("fallback.log"));
	std::puts("PASS log monitoring identities, atomic saves, rotation, symbolic links and unavailable notifications");
}
