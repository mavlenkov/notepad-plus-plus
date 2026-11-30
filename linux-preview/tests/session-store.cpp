#include <cstdio>
#include <stdexcept>

#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>

#include "session-store.h"

namespace
{
using Status = SessionStore::Status;
using Snapshot = SessionStore::Snapshot;

void check(bool ok, const QString &message)
{
	if (!ok)
		throw std::runtime_error(message.toStdString());
}
QByteArray data(const QString &path)
{
	QFile file(path);
	check(file.open(QIODevice::ReadOnly), file.errorString());
	return file.readAll();
}
void put(const QString &path, const QByteArray &text)
{
	QFile file(path);
	check(file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.flush(), file.errorString());
}
QStringList backups(const QString &dir) { return QDir(dir).entryList({"buffer-*.utf8"}, QDir::Files); }
int mode(const QString &path)
{
	struct stat st{};
	check(::lstat(QFile::encodeName(path).constData(), &st) == 0, path);
	return st.st_mode & 0777;
}
Snapshot sample(const QString &source)
{
	SessionStore::Entry named, draft;
	named.id = "live-file";
	named.filename = source;
	named.lang = "Rust";
	named.language = 77;
	named.tabPinned = true;
	named.tabColourId = 0;
	named.diskStamp = "inode:size:mtime:ctime";
	named.marks = {1, 3};
	named.folds = {2};
	draft.id = "draft";
	draft.kind = SessionStore::Kind::Untitled;
	draft.filename = "новый 4";
	draft.number = 4;
	draft.currentEncoding = 2;
	draft.savedEncoding = 3;
	draft.manualLanguage = true;
	draft.dirty = draft.textDirty = true;
	draft.eolMode = 0;
	draft.tabColourId = 4;
	draft.endings = "CRLF";
	draft.startPos = 9;
	draft.endPos = 1;
	draft.firstVisibleLine = 2;
	draft.xOffset = 12;
	draft.contents = QByteArray("ё\r\n", 4) + '\0' + QByteArray("🚀");
	Snapshot snapshot;
	snapshot.views[0] = {{named, draft}, 1};
	return snapshot;
}
void metadata(const QString &dir, const QString &source)
{
	QString err;
	Snapshot empty;
	auto snapshot = sample(source);
	const auto text = *snapshot.views[0].files[1].contents;
	QByteArray first;
	QString oldRef;
	{
		SessionStore store(dir);
		check(store.open(empty, err) == Status::Empty && store.writable(), err);
		check(QProcess::execute(QCoreApplication::applicationFilePath(), {"--busy", dir}) == 0, "concurrent process acquired lock");
		check(store.save(snapshot, err), err);
		const auto files = backups(dir);
		check(files.size() == 1 && data(dir + '/' + files.first()) == text, "dirty-only backup bytes");
		oldRef = files.first();
		first = data(dir + "/session.xml");
		check(first.contains("<NotepadPlus>") && first.contains("<Session ") && first.contains("<mainView activeIndex=\"1\"") &&
			first.contains("backupFilePath=") && first.contains("<Mark ") && first.contains("<Fold "), "upstream hierarchy");
		check(mode(dir) == 0700 && mode(dir + "/.lock") == 0600 && mode(dir + "/session.xml") == 0600 && mode(dir + '/' + oldRef) == 0600, "session permissions");
		// Make a rewrite visible even on filesystems with coarse clock resolution.
		const timespec times[2] = {{123, 0}, {123, 0}};
		for (const auto &name : {QStringLiteral("session.xml"), oldRef})
			check(::utimensat(AT_FDCWD, QFile::encodeName(dir + '/' + name).constData(), times, 0) == 0, name);
		snapshot.views[0].files[1].contents.reset();
		check(store.save(snapshot, err), err);
		for (const auto &name : {QStringLiteral("session.xml"), oldRef})
		{
			struct stat st{};
			check(::stat(QFile::encodeName(dir + '/' + name).constData(), &st) == 0 && st.st_mtim.tv_sec == 123, "unchanged data rewritten");
		}
		auto invalid = snapshot;
		invalid.views[0].files[1].id = "unknown draft";
		check(!store.save(invalid, err) && !err.isEmpty() && first == data(dir + "/session.xml"), "missing dirty contents lost old manifest");
		snapshot.views[0].files[1].contents = QByteArray("другая версия");
		check(store.save(snapshot, err), err);
		check(backups(dir).size() == 2 && data(dir + '/' + oldRef) == text && data(dir + "/session.xml.bak") == first, "previous generation not readable");
	}
	{
		SessionStore restore(dir);
		Snapshot loaded;
		check(restore.open(loaded, err) == Status::Loaded && restore.writable(), err);
		const auto &a = loaded.views[0].files[0], &b = loaded.views[0].files[1];
		check(loaded.views[0].files.size() == 2 && loaded.views[0].activeIndex == 1 && a.filename == source && !a.contents && a.tabPinned && a.tabColourId == 0 &&
			a.marks == QList<qint64>{1,3} && a.folds == QList<qint64>{2} && a.diskStamp == "inode:size:mtime:ctime" && a.lang == "Rust", "named document metadata");
		check(b.kind == SessionStore::Kind::Untitled && b.number == 4 && b.contents == snapshot.views[0].files[1].contents &&
			b.textDirty && b.dirty && b.manualLanguage && !b.tabPinned && b.tabColourId == 4 &&
			b.startPos == 9 && b.endPos == 1 && b.firstVisibleLine == 2 &&
			b.xOffset == 12 && b.currentEncoding == 2 && b.savedEncoding == 3 && b.endings == "CRLF" && b.eolMode == 0, "draft metadata");
		// Zero-length edited buffers still carry a backup. Removed entries cease to
		// protect generations only after both current and previous manifests rotate.
		loaded.views[0].files[1].contents = QByteArray();
		check(restore.save(loaded, err), err);
		check(backups(dir).size() == 2 && !QFileInfo::exists(dir + '/' + oldRef), "old generation not collected");
		loaded.views[0].files[1].dirty = loaded.views[0].files[1].textDirty = false;
		loaded.views[0].files[1].contents.reset();
		check(restore.save(loaded, err), err);
		check(backups(dir).size() == 1 && data(dir + '/' + backups(dir).first()).isEmpty(), "empty backup should still belong to previous generation");
		put(dir + "/leave-me.txt", "independent file");
		check(restore.clear(err), err);
		check(backups(dir).isEmpty() && !QFileInfo::exists(dir + "/session.xml") && !QFileInfo::exists(dir + "/session.xml.bak") &&
			data(dir + "/leave-me.txt") == "independent file", "clear removed unrelated data or retained a manifest");
	}
	SessionStore fresh(dir);
	check(fresh.open(empty, err) == Status::Empty, err);
	check(data(source) == "исходный файл", "storage changed an original");
}
void twoViews(const QString &dir, const QString &source)
{
	auto state = sample(source);
	auto &left = state.views[0];
	state.activeView = 1;
	auto &right = state.views[1];
	auto other = left.files[1];
	other.startPos = 0;
	other.endPos = 3;
	other.firstVisibleLine = 17;
	other.folds = {4};
	right.files = {other, left.files[0]};
	left.files[1].contents.reset(); // The caller may supply the changed bytes from either view.
	const QString path = dir + "/session.xml";
	QString error;
	Snapshot loaded;
	QByteArray xml;
	{
		SessionStore store(dir);
		check(store.open(loaded, error) == Status::Empty && store.save(state, error), error);
		xml = data(path);
		const auto files = backups(dir);
		check(files.size() == 1 && xml.count(files.first().toUtf8()) == 2 && xml.count("linuxId=\"draft\"") == 2,
			"two cloned entries share one physical backup");
		auto invalid = state;
		invalid.views[1].files.append(other);
		check(!store.save(invalid, error) && data(path) == xml, "duplicate within a view was published");
		invalid = state;
		invalid.views[0].files[1].contents = QByteArray("contradictory text");
		check(!store.save(invalid, error) && data(path) == xml, "conflicting unsaved versions were published");
		invalid = state;
		invalid.views[1].files[0].filename = "другое имя";
		check(!store.save(invalid, error) && data(path) == xml, "contradictory clone identity was published");
	}
	{
		SessionStore store(dir);
		check(store.open(loaded, error) == Status::Loaded && loaded.activeView == 1, error);
		const auto &l = loaded.views[0], &r = loaded.views[1];
		check(l.activeIndex == 1 && r.activeIndex == 0 && l.files.size() == 2 && r.files.size() == 2 &&
			l.files[1].id == r.files[0].id && l.files[0].id == r.files[1].id &&
			l.files[1].startPos == 9 && l.files[1].endPos == 1 && r.files[0].startPos == 0 &&
			r.files[0].endPos == 3 && r.files[0].firstVisibleLine == 17 && r.files[0].folds == QList<qint64>{4} &&
			l.files[1].folds.isEmpty() && r.files[0].contents == other.contents &&
			l.files[1].contents->constData() == r.files[0].contents->constData(), "two independent views of one dirty buffer");
		loaded.views[0].files.removeLast();
		loaded.views[0].activeIndex = 0;
		loaded.views[1].files[0].contents.reset();
		check(store.save(loaded, error, true) && backups(dir).size() == 1, "closing one clone lost shared backup");
	}
	{
		SessionStore store(dir);
		check(store.open(loaded, error) == Status::Loaded && loaded.views[0].files.size() == 1 &&
			loaded.views[1].files[0].contents == other.contents, "single surviving clone lost its contents");
	}
	// Without a usable earlier generation, conflicting copies must remain available for recovery.
	xml.replace(xml.indexOf("<subView"), xml.size(), xml.mid(xml.indexOf("<subView")).replace("linuxId=\"draft\"", "linuxId=\"live-file\""));
	put(path, xml);
	check(QFile::remove(dir + "/session.xml.bak"), "remove test fallback");
	SessionStore corrupt(dir);
	check(corrupt.open(loaded, error) == Status::Error && !corrupt.writable() && data(path) == xml && backups(dir).size() == 1,
		"corrupt clone declaration was accepted or destroyed");
}

void legacy(const QString &dir, const QString &source)
{
	const auto original = sample(source);
	const QString path = dir + "/session.xml";
	QString error;
	Snapshot loaded;
	{
		SessionStore store(dir);
		check(store.open(loaded, error) == Status::Empty && store.save(original, error), error);
	}
	auto xml = data(path);
	xml.replace("linuxSnapshotVersion=\"2\"", "linuxSnapshotVersion=\"1\"");
	put(path, xml);
	SessionStore store(dir);
	check(store.open(loaded, error) == Status::Loaded && loaded.activeView == 0 && loaded.views[0].activeIndex == 1 &&
		loaded.views[1].files.isEmpty() && loaded.views[0].files[1].contents == original.views[0].files[1].contents, "legacy snapshot");
	check(store.save(loaded, error) && data(path).contains("linuxSnapshotVersion=\"2\"") && data(path + ".bak") == xml,
		"lossless upgrade from one view");
}
void failedCommit(const QString &dir, const QString &source)
{
	SessionStore writer(dir);
	Snapshot blank;
	QString err;
	check(writer.open(blank, err) == Status::Empty, err);
	auto snapshot = sample(source);
	check(writer.save(snapshot, err), err);
	const auto original = data(dir + "/session.xml");
	const auto backup = backups(dir).first();
	const auto content = data(dir + '/' + backup);
	check(QDir().mkdir(dir + "/session.xml.bak"), "failed to prepare manifest failure");
	check(!writer.clear(err) && !err.isEmpty() && data(dir + "/session.xml") == original &&
		data(dir + '/' + backup) == content && !QFileInfo::exists(dir + "/.clear-pending"), "failed clear lost working state");
	snapshot.views[0].files[1].contents = QByteArray("новая редакция");
	check(!writer.save(snapshot, err) && !err.isEmpty() && original == data(dir + "/session.xml") &&
		content == data(dir + '/' + backup), "partial transaction lost a committed reference");
	check(QDir().rmdir(dir + "/session.xml.bak") && writer.save(snapshot, err), "retry after failed commit");
	const auto changed = data(dir + "/session.xml") + "external replacement";
	put(dir + "/session.xml", changed);
	check(!writer.save(snapshot, err) && !writer.clear(err) && changed == data(dir + "/session.xml"), "overwrote external change");
}
void corruption(const QString &dir, const QString &source, bool damageXml)
{
	QString err, oldName;
	Snapshot blank;
	auto snapshot = sample(source);
	const auto expected = snapshot.views[0].files[1].contents;
	{
		SessionStore store(dir);
		check(store.open(blank, err) == Status::Empty && store.save(snapshot, err), err);
		oldName = backups(dir).first();
		snapshot.views[0].files[1].contents = QByteArray("last version");
		check(store.save(snapshot, err), err);
	}
	auto files = backups(dir);
	files.removeAll(oldName);
	check(files.size() == 1, "expected two generations");
	const auto damaged = dir + '/' + (damageXml ? QStringLiteral("session.xml") : files.first());
	put(damaged, "BROKEN");
	SessionStore reopened(dir);
	Snapshot recovered;
	check(reopened.open(recovered, err) == Status::Recovered && !err.isEmpty() && !reopened.writable(), "no usable recovery for corrupt current data");
	check(recovered.views[0].files.size() == 2 && recovered.views[0].files[1].contents == expected, "wrong recovered draft");
	check(!reopened.save(snapshot, err) && !reopened.clear(err) && data(damaged) == "BROKEN", "automatic overwrite of recovery evidence");
}
void unsafeBackup(const QString &dir, const QString &source, int problem)
{
	QString err;
	Snapshot blank;
	auto snapshot = sample(source);
	{
		SessionStore store(dir);
		check(store.open(blank, err) == Status::Empty && store.save(snapshot, err), err);
	}
	const auto name = backups(dir).first();
	const auto outside = QFileInfo(dir).absolutePath() + "/outside.utf8";
	put(outside, *snapshot.views[0].files[1].contents); // The digest would match if a link were followed.
	if (problem == 0)
	{
		auto xml = data(dir + "/session.xml");
		xml.replace(name.toLatin1(), "../outside.utf8");
		put(dir + "/session.xml", xml);
	}
	else
	{
		const auto path = dir + '/' + name;
		check(QFile::remove(path), "cannot simulate missing backup");
		if (problem == 1)
			check(QFile::link(outside, path), "cannot simulate backup symlink");
		else if (problem == 3)
			check(::link(QFile::encodeName(outside).constData(), QFile::encodeName(path).constData()) == 0, "cannot simulate backup hard link");
	}
	const auto original = data(dir + "/session.xml");
	SessionStore rejected(dir);
	Snapshot kept = sample(source);
	kept.views[0].activeIndex = 0;
	check(rejected.open(kept, err) == Status::Error && !err.isEmpty() && kept.views[0].activeIndex == 0 && kept.views[0].files.size() == 2, "partial or unsafe restoration");
	check(!rejected.clear(err) && data(dir + "/session.xml") == original && data(source) == "исходный файл", "corrupt session discarded");
}
void checkpoint(const QString &dir, const QString &source, bool interrupt)
{
	QString err;
	Snapshot blank;
	auto snapshot = sample(source);
	{
		SessionStore writer(dir);
		check(writer.open(blank, err) == Status::Empty && writer.save(snapshot, err), err);
		snapshot.views[0].files.removeLast(); // The user explicitly closed the dirty draft.
		snapshot.views[0].activeIndex = 0;
		if (interrupt)
		{
			check(QDir().mkdir(dir + "/session.xml.bak"), "cannot prepare checkpoint failure");
			check(!writer.save(snapshot, err, true) && !writer.writable() && QFileInfo::exists(dir + "/.checkpoint-pending"),
				"partial explicit checkpoint lost its journal");
			check(QDir().rmdir(dir + "/session.xml.bak"), "cannot release failure fixture");
		}
		else
		{
			check(writer.save(snapshot, err, true), err);
			check(data(dir + "/session.xml") == data(dir + "/session.xml.bak") && backups(dir).isEmpty(), "explicit checkpoint kept discarded text");
		}
	}
	put(dir + "/session.xml", "BROKEN");
	{
		SessionStore reader(dir);
		const auto status = reader.open(blank, err);
		check(status == (interrupt ? Status::Loaded : Status::Recovered) && blank.views[0].files.size() == 1 &&
			blank.views[0].files.first().id == "live-file" && backups(dir).isEmpty(), "discarded draft reappeared on recovery");
	}
	if (interrupt)
	{
		check(data(dir + "/session.xml") == data(dir + "/session.xml.bak") && !QFileInfo::exists(dir + "/.checkpoint-pending"), "journal not finished");
		// The durable reset marker is the boundary for a crash during preference changes.
		put(dir + "/.clear-pending", "Notepad++ Linux clear v1\n");
		SessionStore fresh(dir);
		check(fresh.open(blank, err) == Status::Empty && !QFileInfo::exists(dir + "/session.xml") &&
			!QFileInfo::exists(dir + "/session.xml.bak") && !QFileInfo::exists(dir + "/.clear-pending"), "interrupted clear restored old session");
	}
}

void acceptRecovery(const QString &dir, const QString &source, bool damageXml)
{
	QString error, archive, oldBackup;
	Snapshot state;
	{
		SessionStore writer(dir);
		check(writer.open(state, error) == Status::Empty && !writer.acceptRecovered(archive, error) && archive.isEmpty(), "accepted a fresh session");
		state = sample(source);
		check(writer.save(state, error), error);
		oldBackup = backups(dir).first();
		state.views[0].files[1].contents = QByteArray("последние изменения");
		check(writer.save(state, error), error);
	}
	QStringList newer = backups(dir);
	newer.removeAll(oldBackup);
	check(newer.size() == 1, "expected one newer generation");
	put(dir + '/' + (damageXml ? QStringLiteral("session.xml") : newer.first()), QByteArray("bad\0\xff", 5));
	put(dir + "/личный файл", "обычный файл");
	QMap<QString, QByteArray> evidence;
	auto names = backups(dir);
	names << "session.xml" << "session.xml.bak";
	for (const auto &name : names)
		evidence.insert(name, data(dir + '/' + name));
	{
		SessionStore reader(dir);
		check(reader.open(state, error) == Status::Recovered && !reader.writable(), error);
		// A matching filename can be an unsafe object, even when it is orphaned
		// and the selected fallback snapshot does not reference it.
		const QString unsafe = dir + "/buffer-" + QString(64, 'a') + ".utf8";
		check(QFile::link(source, unsafe), "cannot prepare unsafe recovery archive");
		check(!reader.acceptRecovered(archive, error) && !error.isEmpty() && !reader.writable() && archive.isEmpty() &&
			QDir(dir).entryList({"recovery-*"}, QDir::Dirs).isEmpty() && QFileInfo(unsafe).isSymLink(), "unsafe archive accepted or left partial copies");
		for (auto it = evidence.cbegin(); it != evidence.cend(); ++it)
			check(data(dir + '/' + it.key()) == it.value(), "failed archive changed a source");
		check(QFile::remove(unsafe), "unsafe fixture");
		check(reader.acceptRecovered(archive, error) && reader.writable() && error.isEmpty(), error);
		check(QFileInfo(archive).absolutePath() == dir && mode(archive) == 0700, "archive directory/permissions");
		for (auto it = evidence.cbegin(); it != evidence.cend(); ++it)
			check(data(archive + '/' + it.key()) == it.value() && mode(archive + '/' + it.key()) == 0600, "archive is not a private, byte-exact copy");
		check(!QFileInfo::exists(archive + "/личный файл") && data(dir + "/session.xml") == evidence["session.xml.bak"], "wrong repaired baseline");
		state.views[0].files[1].contents = QByteArray("новые правки после восстановления");
		check(reader.save(state, error), error);
	}
	{
		SessionStore next(dir);
		Snapshot again;
		check(next.open(again, error) == Status::Loaded && next.writable() && again.views[0].files[1].contents == state.views[0].files[1].contents,
			"new edits after confirmed recovery were not restored");
		check(next.clear(error), error);
	}
	for (auto it = evidence.cbegin(); it != evidence.cend(); ++it)
		check(data(archive + '/' + it.key()) == it.value(), "later clear damaged the accepted recovery archive");
	check(data(dir + "/личный файл") == "обычный файл" && data(source) == "исходный файл", "user files changed");
}
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	try
	{
		const auto args = app.arguments();
		if (args.size() == 3 && args[1] == "--busy")
		{
			SessionStore second(args[2]);
			Snapshot s;
			QString err;
			QString archive;
			check(second.open(s, err) == Status::Busy && !err.isEmpty() && !second.writable() && !second.clear(err) &&
				!second.acceptRecovered(archive, err) && archive.isEmpty(), "incorrect lock state");
			return 0;
		}
		check(args.size() == 2, "supply a project-local test directory");
		QTemporaryDir run(QDir(args[1]).filePath("run-XXXXXX"));
		check(run.isValid(), run.errorString());
		const auto source = run.filePath("исходник.rs");
		put(source, "исходный файл");
		metadata(run.filePath("normal"), source);
		twoViews(run.filePath("views"), source);
		legacy(run.filePath("legacy"), source);
		std::puts("PASS two views, shared dirty buffer, distinct positions, last-clone recovery, inconsistent clones and v1 upgrade");
		failedCommit(run.filePath("failure"), source);
		corruption(run.filePath("corrupt-xml"), source, true);
		corruption(run.filePath("corrupt-data"), source, false);
		for (int n = 0; n < 4; ++n)
			unsafeBackup(run.filePath(QString::number(n)), source, n);
		checkpoint(run.filePath("explicit"), source, false);
		checkpoint(run.filePath("interrupted-explicit"), source, true);
		acceptRecovery(run.filePath("accepted-xml"), source, true);
		acceptRecovery(run.filePath("accepted-buffer"), source, false);
		std::puts("PASS session metadata, previous generations, empty and unchanged backups, ownership, process lock, interrupted commit, fallback, traversal, symlink, missing data, explicit discard and interrupted reset");
		std::puts("PASS explicit recovery, byte-exact private archive, refusal of unsafe files, resumed autosaves and retained evidence across reset");
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "FAIL %s\n", error.what());
		return 1;
	}
}
