#include "../find-file-paths.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <cstdio>
#include <future>
#include <poll.h>
#include <sys/inotify.h>
#include <unistd.h>

namespace
{
using NppFindFiles::Request;

void check(bool ok, const char *message)
{
	if (!ok)
		qFatal("Find in Files paths: %s", message);
}

void create(const QDir &dir, const QString &name)
{
	const QFileInfo info(dir.filePath(name));
	check(dir.mkpath(info.absolutePath()), "create a fixture directory");
	QFile file(info.absoluteFilePath());
	check(file.open(QIODevice::WriteOnly) && file.write(name.toUtf8()) == name.toUtf8().size(), "create a fixture file");
}

void expect(const Request &request, QStringList expected)
{
	const auto result = NppFindFiles::candidates(request, std::atomic_bool{false});
	check(result.validDirectory && !result.cancelled, "valid directory completed");
	QStringList actual;
	for (const auto &path : result.files)
	{
		const QFileInfo info(path);
		check(info.isAbsolute() && info.isFile(), "absolute path of regular file");
		actual.append(QDir(request.directory.trimmed()).relativeFilePath(path));
	}
	actual.sort();
	expected.sort();
	if (expected != actual)
		qFatal("Mask [%s]: expected %s, got %s", qPrintable(request.filters),
			qPrintable(expected.join(" | ")), qPrintable(actual.join(" | ")));
}

void filters(const QDir &dir)
{
	const QStringList files{"README", ".env", "old.log", "a.rs", "[ab].rs", "Cargo.toml", "!", "я.txt", "📝.txt", "two words", "thin space"};
	for (const auto &name : files)
		create(dir, name);
	Request request{dir.absolutePath(), {}, false, false};
	for (const auto &mask : {"", " \t\r\n", "*", "*.*", "!", "!\\ !+\\"})
	{
		request.filters = mask;
		expect(request, files);
	}
	for (const auto &mask : {"*.RS *.TOML", "*.rs;*.toml", "*.rs\t*.toml\f*.rs"})
	{
		request.filters = mask;
		expect(request, {"a.rs", "[ab].rs", "Cargo.toml"});
	}
	request.filters = "!*.rs;*.toml !old*";
	expect(request, {"README", ".env", "!", "я.txt", "📝.txt", "two words", "thin space"});
	request.filters = "*.*;*.rs";
	expect(request, {".env", "old.log", "a.rs", "[ab].rs", "Cargo.toml", "я.txt", "📝.txt"});
	request.filters = "[ab].rs";
	expect(request, {"[ab].rs"});
	request.filters = "?.txt";
	expect(request, {"я.txt"});
	request.filters = "??.txt";
	expect(request, {"📝.txt"});
	request.filters = "thin space";
	expect(request, {"thin space"});
	request.filters = "! *.toml";
	expect(request, {"!", "Cargo.toml"});
	for (const auto &mask : {";", "*.rs,*.toml", "\"two words\"", "* !* *.rs", "[a-z]*.toml"})
	{
		request.filters = mask;
		expect(request, {});
	}
}

void directories(const QDir &dir)
{
	for (const auto &name : {"root.RS", "Cargo.toml", ".draft.rs", "old-driver.rs", "old/main.rs", "target/first.rs",
		"src/main.rs", "src/target/inner.rs", "CACHE-main/skip.rs", "src/cache2/skip.rs", ".secret/hidden.rs"})
		create(dir, name);
	Request request{dir.absolutePath(), "*.rs *.toml !old* !\\Target !+\\cache*"};
	QStringList wanted{".draft.rs", "Cargo.toml", "root.RS", "old/main.rs", "src/main.rs", "src/target/inner.rs"};
	expect(request, wanted);
	request.hidden = true;
	wanted.append(".secret/hidden.rs");
	expect(request, wanted);
	request.recursive = false;
	expect(request, {".draft.rs", "Cargo.toml", "root.RS"});
	request.hidden = false;
	request.directory = "  " + dir.filePath(".secret") + " ";
	expect(request, {"hidden.rs"});
}

void links(const QDir &root, const QDir &outside)
{
	create(root, "original.txt");
	create(outside, "nested/view.txt");
	check(QFile::link(outside.absolutePath(), root.filePath("alias")), "directory symlink");
	check(QFile::link(root.absolutePath(), outside.filePath("nested/back")), "symlink cycle");
	check(QFile::link(root.filePath("original.txt"), root.filePath("same.txt")), "file symlink");
	check(QFile::link(root.filePath("missing"), root.filePath("broken.txt")), "dangling symlink");
	check(::mkfifo(QFile::encodeName(root.filePath("pipe.txt")).constData(), 0600) == 0, "FIFO fixture");
	check(::link(QFile::encodeName(root.filePath("original.txt")).constData(),
		QFile::encodeName(root.filePath("hard.txt")).constData()) == 0, "distinct name for the same file");
	const auto fileNames = QStringList{"original.txt", "same.txt", "hard.txt"};
	expect({root.absolutePath(), "*.txt", false}, fileNames);
	expect({root.absolutePath(), "*.txt"}, fileNames + QStringList{"alias/nested/view.txt"});
}

void cancellation(const QDir &root, const QDir &branches)
{
	// A small symlink DAG gives the worker many distinct paths without creating
	// thousands of files. Wait until it opens the root before sending cancellation.
	check(QDir().mkpath(root.absolutePath()), "cancellation root");
	QString child;
	for (int i = 0; i != 20; ++i)
	{
		QDir next(branches.filePath(QString::number(i)));
		create(next, "match.rs");
		if (!child.isEmpty())
			check(QFile::link(child, next.filePath("a")) && QFile::link(child, next.filePath("b")), "branches for cancellation");
		child = next.absolutePath();
	}
	check(QFile::link(child, root.filePath("branch")), "open the first branch");
	const int fd = ::inotify_init1(IN_CLOEXEC);
	check(fd >= 0 && ::inotify_add_watch(fd, QFile::encodeName(root.absolutePath()).constData(), IN_OPEN) >= 0,
		"observe directory discovery");
	std::atomic_bool cancel{false};
	auto worker = std::async(std::launch::async, [&] { return NppFindFiles::candidates({root.absolutePath(), "*.*"}, cancel); });
	struct pollfd ready{fd, POLLIN, 0};
	const bool started = ::poll(&ready, 1, 5000) == 1;
	cancel.store(true);
	const auto result = worker.get();
	::close(fd);
	check(started && result.validDirectory && result.cancelled && result.files.isEmpty(), "cancel running discovery and discard partial candidates");
	check(NppFindFiles::candidates({root.absolutePath(), "*"}, cancel).cancelled, "cancel before walking");
}
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir scratch;
	check(scratch.isValid(), "create temporary tree");
	const QDir dir(scratch.path());
	filters(QDir(dir.filePath("flat")));
	directories(QDir(dir.filePath("tree")));
	links(QDir(dir.filePath("links")), QDir(dir.filePath("external")));
	cancellation(QDir(dir.filePath("cancel")), QDir(dir.filePath("branches")));
	const QStringList invalid{QString(), QStringLiteral("   "), dir.filePath("missing"), dir.filePath("flat/README")};
	for (const auto &path : invalid)
	{
		const auto result = NppFindFiles::candidates({path, "*"}, std::atomic_bool{false});
		check(!result.validDirectory && !result.cancelled && result.files.isEmpty(), "missing or non-directory root");
	}
	puts("PASS Find in Files masks, exclusions by folder depth, hidden entries, symlink cycles and cancellation");
}
