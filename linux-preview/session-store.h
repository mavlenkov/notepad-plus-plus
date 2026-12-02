#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <optional>
#include <tuple>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <QUuid>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include "session-file.h"
#include "encodings.h"

// Owns a private directory, for one editor process. The original documents are
// never opened here. File positions and unsaved text use the editor's UTF-8.
class SessionStore final
{
public:
	static constexpr int maxContentTitleLength = 63;
	static const QRegularExpression &tabNamePattern()
	{
		static const QRegularExpression pattern(QRegularExpression::anchoredPattern(
			QStringLiteral(R"re([^<>:"/\\|?*\x00-\x1f\x{fffe}\x{ffff}]*)re")));
		return pattern;
	}
	enum class Kind { Example, Untitled, File };
	enum class Status { Empty, Loaded, Recovered, Busy, Error };
	struct Entry : NppSession::File
	{
		QString id, endings, diskStamp, acknowledgedChange;
		Kind kind = Kind::File;
		int number = 0, language = 0, currentEncoding = 0, savedEncoding = 0, eolMode = 2;
		int diskEncoding = -1, nonRoundtripEncoding = 0;
		bool contentNamed = false, tabRenamed = false, ansiMode = false, manualLanguage = false, dirty = false, textDirty = false;
		// Absent on an unchanged dirty tab reuses its last committed generation.
		// An engaged, zero-size value represents an edit deleting the entire text.
		std::optional<QByteArray> contents;
		// Serialized original byte spellings of ambiguous multibyte characters,
		// empty when the document has none. Exact recovery data, not a guess.
		QByteArray spellings;
	};
	struct View { QList<Entry> files; int activeIndex = 0; };
	struct Snapshot { std::array<View, 2> views; int activeView = 0; };

	explicit SessionStore(const QString &directory) : _root(QDir(directory).absolutePath()), _configured(!directory.isEmpty()) {}
	SessionStore(const SessionStore &) = delete;
	SessionStore &operator=(const SessionStore &) = delete;
	~SessionStore()
	{
		if (_lock >= 0)
			::close(_lock);
		if (_dir >= 0)
			::close(_dir);
	}
	bool writable() const { return _writable; }

	std::optional<timespec> backupModified(const QString &documentId) const
	{
		const auto ref = _refs.constFind(documentId);
		struct stat info{};
		if (ref == _refs.cend() || ::fstatat(_dir, ref.value().constData(), &info, AT_SYMLINK_NOFOLLOW) != 0 ||
			!S_ISREG(info.st_mode))
			return std::nullopt;
		return info.st_mtim;
	}

	Status open(Snapshot &out, QString &message)
	{
		message.clear();
		if (!_configured || _dir >= 0 || _root == QDir::rootPath() || _root == QDir::homePath())
		{
			message = NppSession::diagnostic("session.invalid-directory");
			return Status::Error;
		}
		const auto rootPath = QFile::encodeName(_root);
		if (!QDir().mkpath(QFileInfo(_root).absolutePath()) ||
			(::mkdir(rootPath.constData(), 0700) && errno != EEXIST))
			return failure(message, "session.directory-create");
		_dir = ::open(rootPath.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		struct stat dirInfo{};
		if (_dir < 0 || ::fstat(_dir, &dirInfo) || dirInfo.st_uid != ::geteuid() ||
			((dirInfo.st_mode & 0777) != 0700 && ::fchmod(_dir, 0700)))
			return failure(message, "session.directory-open");
		_lock = ::openat(_dir, ".lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
		struct stat lockInfo{};
		if (_lock < 0 || !privateFile(_lock, lockInfo))
			return failure(message, "session.lock-open");
		if (::flock(_lock, LOCK_EX | LOCK_NB))
		{
			if (errno != EWOULDBLOCK)
				return failure(message, "session.lock-error");
			message = NppSession::diagnostic("session.busy");
			return Status::Busy;
		}
		if ((lockInfo.st_mode & 0777) != 0600 && ::fchmod(_lock, 0600))
			return failure(message, "session.lock-permissions");
		QByteArray reset;
		bool found = false;
		if (!readBytes(resetName, reset, found, message))
			return Status::Error;
		if (found)
		{
			if (reset != resetContent)
			{
				message = NppSession::diagnostic("session.invalid-reset-marker");
				return Status::Error;
			}
			if (!finishReset(message))
				return Status::Error;
		}
		QByteArray current, previous;
		bool sawCurrent = false, sawPrevious = false;
		QString primaryError, secondaryError;
		Snapshot loaded;
		QMap<QString, QByteArray> refs;
		QByteArray checkpoint;
		if (!readBytes(checkpointName, checkpoint, found, message))
			return Status::Error;
		if (found)
		{
			if (!decode(checkpoint, loaded, refs, message))
				return Status::Error;
			out = std::move(loaded);
			if (!finishCheckpoint(checkpoint, message))
			{
				_recoverySource = checkpointName;
				_xml = std::move(checkpoint);
				_refs = std::move(refs);
				return Status::Recovered;
			}
			collectUnused(refs, {});
			_xml = std::move(checkpoint);
			_refs = std::move(refs);
			_writable = true;
			return Status::Loaded;
		}
		if (readBytes(currentName, current, sawCurrent, primaryError) && sawCurrent &&
			decode(current, loaded, refs, primaryError))
		{
			_xml = std::move(current);
			_refs = std::move(refs);
			out = std::move(loaded);
			_writable = true;
			return Status::Loaded;
		}
		if (readBytes(previousName, previous, sawPrevious, secondaryError) && sawPrevious &&
			decode(previous, loaded, refs, secondaryError))
		{
			out = std::move(loaded);
			_recoverySource = previousName;
			_xml = std::move(previous);
			_refs = std::move(refs);
			_primaryWasPresent = sawCurrent;
			_primaryAtRecovery = std::move(current);
			message = NppSession::diagnostic("session.previous-loaded")
				.arg(primaryError.isEmpty() ? NppSession::diagnostic("session.missing-manifest") : primaryError);
			return Status::Recovered;
		}
		if (!sawCurrent && !sawPrevious && primaryError.isEmpty() && secondaryError.isEmpty() && backupFiles().isEmpty())
		{
			out = {};
			_writable = true;
			return Status::Empty;
		}
		message = NppSession::diagnostic("session.recovery-failed")
			.arg(_root, primaryError, secondaryError).trimmed();
		return Status::Error;
	}

	// Called only after the user explicitly chooses the recovered generation.
	bool acceptRecovered(QString &archivePath, QString &error)
	{
		archivePath.clear();
		error.clear();
		if (_recoverySource.isEmpty() || _writable)
		{
			error = NppSession::diagnostic("session.no-recovery");
			return false;
		}
		const auto validate = [&] {
			QByteArray source, primary;
			bool exists = false;
			if (!readBytes(_recoverySource, source, exists, error))
				return false;
			bool changed = !exists || source != _xml;
			if (_recoverySource == previousName)
			{
				if (!readBytes(currentName, primary, exists, error))
					return false;
				changed |= exists != _primaryWasPresent || primary != _primaryAtRecovery;
			}
			if (changed)
			{
				error = NppSession::diagnostic("session.recovery-changed");
				return false;
			}
			for (const auto &name : _refs)
				if (!ensureBackup(name, std::nullopt, error))
					return false;
			return true;
		};
		if (!validate() || !archiveRecovery(archivePath, error))
			return false;
		if (!validate() || (_recoverySource == checkpointName ? !finishCheckpoint(_xml, error) : !atomicWrite(currentName, _xml, error)))
		{
			error += u' ' + NppSession::diagnostic("session.originals-preserved").arg(archivePath);
			return false;
		}
		collectUnused(_refs, {});
		_recoverySource.clear();
		_primaryAtRecovery.clear();
		_writable = true;
		return true;
	}

	bool save(const Snapshot &snapshot, QString &error, bool retirePrevious = false)
	{
		if (!unchanged(error))
			return false;
		if (!validIndex(snapshot.activeView, snapshot.views.size()))
			return invalid(error);
		QMap<QString, const Entry *> documents;
		for (const auto &view : snapshot.views)
		{
			if (!validIndex(view.activeIndex, view.files.size()))
				return invalid(error);
			QSet<QString> ids;
			for (const auto &entry : view.files)
			{
				if (!validEntry(entry) || ids.contains(entry.id))
					return invalid(error);
				ids.insert(entry.id);
				const auto *first = documents.value(entry.id);
				if (first && (!sameDocument(*first, entry) ||
					(first->contents && entry.contents && first->contents != entry.contents)))
					return invalid(error);
				if (!first || entry.contents)
					documents.insert(entry.id, &entry);
			}
		}
		QMap<QString, QByteArray> refs;
		for (const auto *entry : documents)
		{
			if (!entry->dirty)
				continue;
			const auto &text = entry->contents;
			if (text && !text->isValidUtf8())
				return invalid(error);
			const auto name = text ? backupName(*text) : _refs.value(entry->id);
			if (!validName(name))
			{
				error = NppSession::diagnostic("session.missing-tab-backup").arg(entry->filename);
				return false;
			}
			if (!ensureBackup(name, text, error))
				return false;
			refs.insert(entry->id, name);
		}

		QByteArray xml;
		QXmlStreamWriter writer(&xml);
		writer.setAutoFormatting(true);
		writer.writeStartDocument();
		writer.writeStartElement(QStringLiteral("NotepadPlus"));
		writer.writeStartElement(QStringLiteral("Session"));
		writer.writeAttribute(QStringLiteral("activeView"), QString::number(snapshot.activeView));
		writer.writeAttribute(QStringLiteral("linuxSnapshotVersion"), QStringLiteral("2"));
		for (int i = 0; i < 2; ++i)
		{
			const auto &view = snapshot.views[i];
			writer.writeStartElement(i ? QStringLiteral("subView") : QStringLiteral("mainView"));
			writer.writeAttribute(QStringLiteral("activeIndex"), QString::number(view.activeIndex));
			for (const auto &entry : view.files)
			{
				NppSession::File file = entry;
				auto &a = file.extraAttributes;
				a["linuxId"] = entry.id;
				a["linuxKind"] = QString::number(static_cast<int>(entry.kind));
				a["linuxNumber"] = QString::number(entry.number);
				if (entry.contentNamed)
					a["linuxContentNamed"] = "yes";
				if (entry.tabRenamed)
					a["untitleTabRenamed"] = "yes";
				a["linuxLanguage"] = QString::number(entry.language);
				a["linuxCurrentEncoding"] = QString::number(entry.currentEncoding);
				a["linuxSavedEncoding"] = QString::number(entry.savedEncoding);
				if (entry.diskEncoding >= 0)
					a["linuxDiskEncoding"] = QString::number(entry.diskEncoding);
				if (entry.nonRoundtripEncoding)
					a["linuxNonRoundtripEncoding"] = QString::number(entry.nonRoundtripEncoding);
				if (entry.ansiMode)
					a["linuxAnsiMode"] = "yes";
				a["linuxEolMode"] = QString::number(entry.eolMode);
				a["linuxEndings"] = entry.endings;
				a["linuxManualLanguage"] = entry.manualLanguage ? "yes" : "no";
				a["linuxDirty"] = entry.dirty ? "yes" : "no";
				a["linuxTextDirty"] = entry.textDirty ? "yes" : "no";
				a["linuxDiskStamp"] = entry.diskStamp;
				if (!entry.acknowledgedChange.isEmpty())
					a["linuxAcknowledgedChange"] = entry.acknowledgedChange;
				if (!entry.spellings.isEmpty())
					a["linuxSpellings"] = QString::fromLatin1(entry.spellings.toBase64());
				a["backupFilePath"] = QString::fromLatin1(refs.value(entry.id));
				NppSession::writeFile(writer, file);
			}
			writer.writeEndElement();
		}
		writer.writeEndElement(); // Session
		writer.writeEndElement(); // NotepadPlus
		writer.writeEndDocument();
		if (writer.hasError())
			return invalid(error);
		// QXmlStreamWriter versions prior to Qt 6.10 may emit illegal XML control characters.
		QXmlStreamReader verify(xml);
		while (!verify.atEnd())
			verify.readNext();
		if (verify.hasError())
			return invalid(error);
		if (xml == _xml && !retirePrevious)
			return true;
		if (retirePrevious)
		{
			QByteArray previous;
			bool exists = false;
			if (xml == _xml && readBytes(previousName, previous, exists, error) && exists && previous == xml)
				return true;
			error.clear();
			// An explicit save/discard must retire obsolete unsaved text in both manifests.
			// If the process stops between their renames, the journal finishes that decision.
			if (!atomicWrite(checkpointName, xml, error))
				return false;
			if (!finishCheckpoint(xml, error))
			{
				_writable = false;
				return false;
			}
			collectUnused(refs, {});
			_refs = std::move(refs);
			_xml = std::move(xml);
			return true;
		}
		// Do not rotate away a usable older generation when a backup referenced
		// by the current manifest has since disappeared or been damaged.
		for (const auto &name : _refs)
			if (!ensureBackup(name, std::nullopt, error))
				return false;
		if ((!_xml.isEmpty() && !atomicWrite(previousName, _xml, error)) || !atomicWrite(currentName, xml, error))
			return false;
		collectUnused(refs, _refs);
		_xml = std::move(xml);
		_refs = std::move(refs);
		return true;
	}

	bool clear(QString &error)
	{
		if (!unchanged(error))
			return false;
		for (const auto &name : resetFiles())
		{
			struct stat st{};
			if (::fstatat(_dir, name.constData(), &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode))
			{
				error = NppSession::diagnostic("session.directory-instead-of-file").arg(QString::fromLatin1(name));
				return false;
			}
		}
		if (!atomicWrite(resetName, resetContent, error))
			return false;
		// A durable reset marker is the commit point. After a crash open() finishes
		// the same operation instead of resurrecting a previous-generation manifest.
		if (!finishReset(error))
		{
			_writable = false;
			return false;
		}
		_refs.clear();
		_xml.clear();
		_verified.clear();
		return true;
	}

private:
	static constexpr char currentName[] = "session.xml", previousName[] = "session.xml.bak", checkpointName[] = ".checkpoint-pending",
		resetName[] = ".clear-pending", resetContent[] = "Notepad++ Linux clear v1\n";
	QString _root;
	bool _configured, _writable = false;
	int _dir = -1, _lock = -1;
	QByteArray _xml;
	QByteArray _recoverySource, _primaryAtRecovery;
	bool _primaryWasPresent = false;
	QMap<QString, QByteArray> _refs;
	struct Fingerprint { ino_t inode; off_t size; timespec mtime, ctime; };
	QMap<QByteArray, Fingerprint> _verified;

	Status failure(QString &error, const char *key) const
	{
		const auto reason = QString::fromLocal8Bit(std::strerror(errno));
		error = QStringLiteral("%1 (%2): %3").arg(NppSession::diagnostic(key), _root, reason);
		return Status::Error;
	}
	static bool invalid(QString &error)
	{
		error = NppSession::diagnostic("session.invalid-data");
		return false;
	}
	static bool sameDocument(const Entry &a, const Entry &b)
	{
		// These fields describe one logical buffer; caret, scroll and folds belong to each view.
		const auto fields = [](const Entry &e) {
			return std::tie(e.filename, e.kind, e.number, e.language, e.currentEncoding, e.savedEncoding,
				e.diskEncoding, e.nonRoundtripEncoding, e.contentNamed, e.tabRenamed, e.ansiMode, e.eolMode, e.endings, e.manualLanguage, e.dirty, e.textDirty, e.diskStamp, e.acknowledgedChange);
		};
		return fields(a) == fields(b);
	}
	static bool validIndex(int index, qsizetype count) { return count ? index >= 0 && index < count : index == 0; }
	static bool validEntry(const Entry &e)
	{
		const int kind = static_cast<int>(e.kind);
		return kind >= 0 && kind <= 2 && !e.id.isEmpty() && !e.filename.isEmpty() &&
			(e.kind != Kind::File || QDir::isAbsolutePath(e.filename)) && e.number >= 0 &&
			(!e.contentNamed || e.kind == Kind::Untitled) &&
			(!e.tabRenamed || (e.kind != Kind::File && tabNamePattern().match(e.filename).hasMatch())) &&
			(!(e.contentNamed || e.tabRenamed) || (e.filename.size() <= maxContentTitleLength &&
				!e.filename.contains('/') && !e.filename.contains('\\'))) &&
			NppEncodings::supported(e.currentEncoding) && NppEncodings::supported(e.savedEncoding) &&
			(e.diskEncoding == -1 || NppEncodings::supported(e.diskEncoding)) &&
			(e.nonRoundtripEncoding == 0 || (e.nonRoundtripEncoding > 3 && NppEncodings::supported(e.nonRoundtripEncoding))) &&
			e.eolMode >= 0 && e.eolMode <= 2 && e.startPos >= 0 && e.endPos >= 0 && (!e.textDirty || e.dirty);
	}
	static QByteArray backupName(const QByteArray &bytes)
	{
		return "buffer-" + QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() + ".utf8";
	}
	static bool validName(const QByteArray &name)
	{
		if (name.size() != 76 || !name.startsWith("buffer-") || !name.endsWith(".utf8"))
			return false;
		return std::all_of(name.cbegin() + 7, name.cend() - 5, [](char c) {
			return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
		});
	}
	QString anchored() const { return QStringLiteral("/proc/self/fd/%1").arg(_dir); }
	QList<QByteArray> backupFiles() const
	{
		QList<QByteArray> result;
		for (const auto &entry : QDir(anchored()).entryList({QStringLiteral("buffer-*.utf8")}, QDir::AllEntries | QDir::System))
		{
			const auto name = entry.toLatin1();
			if (validName(name))
				result.append(name);
		}
		return result;
	}
	static bool privateFile(int fd, struct stat &st)
	{
		if (::fstat(fd, &st))
			return false;
		if (!S_ISREG(st.st_mode) || st.st_uid != ::geteuid() || st.st_nlink != 1)
		{
			errno = EPERM;
			return false;
		}
		return true;
	}
	static bool matches(const Fingerprint &old, const struct stat &st)
	{
		return old.inode == st.st_ino && old.size == st.st_size && old.mtime.tv_sec == st.st_mtim.tv_sec &&
			old.mtime.tv_nsec == st.st_mtim.tv_nsec && old.ctime.tv_sec == st.st_ctim.tv_sec && old.ctime.tv_nsec == st.st_ctim.tv_nsec;
	}
	static Fingerprint fingerprint(const struct stat &st) { return {st.st_ino, st.st_size, st.st_mtim, st.st_ctim}; }
	bool archiveRecovery(QString &path, QString &error) const
	{
		const auto stamp = QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss");
		QTemporaryDir archive(anchored() + "/recovery-" + stamp + "-XXXXXX"); // Creates a new directory, mode 0700.
		if (!archive.isValid())
		{
			error = NppSession::diagnostic("session.create-archive").arg(archive.errorString());
			return false;
		}
		QList<QByteArray> names = resetFiles();
		names.append(resetName);
		QMap<QByteArray, Fingerprint> copied;
		auto problem = [&](const QByteArray &name, const QString &reason) {
			error = NppSession::diagnostic("session.copy-file").arg(QString::fromLatin1(name), reason);
			return false;
		};
		for (const auto &name : names)
		{
			const int fd = ::openat(_dir, name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
			if (fd < 0 && errno == ENOENT && !validName(name))
				continue; // An absent manifest is itself part of the recovery state.
			if (fd < 0)
				return problem(name, QString::fromLocal8Bit(std::strerror(errno)));
			QFile in;
			if (!in.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))
			{
				::close(fd);
				return problem(name, in.errorString());
			}
			struct stat before{}, after{};
			if (!privateFile(fd, before))
				return problem(name, NppSession::diagnostic("session.expected-private-file"));
			// Do not validate damaged contents as text: preserve their exact original bytes.
			QFile out(archive.filePath(QString::fromLatin1(name)));
			if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
				return problem(name, out.errorString());
			if (::fchmod(out.handle(), 0600))
				return problem(name, QString::fromLocal8Bit(std::strerror(errno)));
			char buffer[64 * 1024];
			qint64 size;
			while ((size = in.read(buffer, sizeof(buffer))) > 0)
				if (out.write(buffer, size) != size)
					return problem(name, out.errorString());
			if (size < 0)
				return problem(name, in.errorString());
			if (!out.flush() || ::fsync(out.handle()))
				return problem(name, NppSession::diagnostic("session.sync-copy"));
			if (!privateFile(fd, after) || !matches(fingerprint(before), after))
				return problem(name, NppSession::diagnostic("session.file-changed-during-copy"));
			copied.insert(name, fingerprint(after));
		}
		auto now = resetFiles();
		now.append(resetName);
		if (now != names)
			return problem("session.xml", NppSession::diagnostic("session.files-changed-during-copy"));
		for (const auto &name : now)
		{
			struct stat current{};
			const auto it = copied.constFind(name);
			if (::fstatat(_dir, name.constData(), &current, AT_SYMLINK_NOFOLLOW) == 0)
			{
				if (it == copied.cend() || !matches(*it, current))
					return problem(name, NppSession::diagnostic("session.source-changed"));
			}
			else if (errno != ENOENT || it != copied.cend())
				return problem(name, QString::fromLocal8Bit(std::strerror(errno)));
		}
		const auto leaf = QFileInfo(archive.path()).fileName();
		const int dir = ::openat(_dir, QFile::encodeName(leaf).constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (dir < 0)
			return problem("session.xml", QString::fromLocal8Bit(std::strerror(errno)));
		const bool durable = ::fsync(dir) == 0 && ::fsync(_dir) == 0;
		::close(dir);
		if (!durable)
			return problem("session.xml", NppSession::diagnostic("session.sync-archive-directory"));
		archive.setAutoRemove(false); // Later saves and an explicit reset leave recovery archives intact.
		path = QDir(_root).filePath(leaf);
		return true;
	}
	void collectUnused(const QMap<QString, QByteArray> &current, const QMap<QString, QByteArray> &previous)
	{
		QSet<QByteArray> keep;
		for (const auto &name : current)
			keep.insert(name);
		for (const auto &name : previous)
			keep.insert(name);
		for (const auto &name : backupFiles())
			if (!keep.contains(name) && ::unlinkat(_dir, name.constData(), 0) == 0)
				_verified.remove(name);
	}
	bool readBytes(const QByteArray &name, QByteArray &bytes, bool &exists, QString &error, Fingerprint *verified = nullptr) const
	{
		exists = false;
		const int fd = ::openat(_dir, name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
		if (fd < 0 && errno == ENOENT)
			return true;
		exists = true;
		if (fd >= 0)
		{
			QFile file;
			struct stat before{}, after{};
			if (privateFile(fd, before) && file.open(fd, QIODevice::ReadOnly))
			{
				bytes = file.readAll();
				if (file.error() == QFileDevice::NoError && privateFile(fd, after) && matches(fingerprint(before), after))
				{
					if (verified)
						*verified = fingerprint(after);
					file.close();
					::close(fd);
					return true;
				}
				errno = EIO;
			}
			const int saved = errno;
			file.close();
			::close(fd);
			errno = saved;
		}
		const auto reason = QString::fromLocal8Bit(std::strerror(errno));
		error = NppSession::diagnostic("session.read-error").arg(QString::fromLatin1(name), reason);
		return false;
	}
	bool atomicWrite(const QByteArray &name, const QByteArray &bytes, QString &error)
	{
		// QSaveFile follows an existing destination symlink. Give it a fresh staging
		// name, then renameat() replaces the final directory entry without following it.
		const auto stage = ".write-" + QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
		QSaveFile file(anchored() + '/' + QString::fromLatin1(stage));
		file.setDirectWriteFallback(false);
		auto failed = [&](const QString &reason) {
			error = NppSession::diagnostic("session.write-error").arg(QString::fromLatin1(name), reason);
			return false;
		};
		if (!file.open(QIODevice::WriteOnly))
			return failed(file.errorString());
		if (::fchmod(file.handle(), 0600))
			return failed(QString::fromLocal8Bit(std::strerror(errno)));
		if (file.write(bytes) != bytes.size() || !file.flush())
			return failed(file.errorString());
		if (::fsync(file.handle()))
			return failed(QString::fromLocal8Bit(std::strerror(errno)));
		if (!file.commit())
			return failed(file.errorString());
		if (::renameat(_dir, stage.constData(), _dir, name.constData()) || ::fsync(_dir))
		{
			const auto reason = QString::fromLocal8Bit(std::strerror(errno));
			::unlinkat(_dir, stage.constData(), 0);
			error = NppSession::diagnostic("session.commit-error").arg(QString::fromLatin1(name), reason);
			return false;
		}
		return true;
	}
	bool unchanged(QString &error)
	{
		error.clear();
		if (!_writable)
		{
			error = NppSession::diagnostic("session.write-unavailable");
			return false;
		}
		QByteArray now;
		bool exists = false;
		if (!readBytes(currentName, now, exists, error) || exists != !_xml.isEmpty() || now != _xml)
		{
			if (error.isEmpty())
				error = NppSession::diagnostic("session.manifest-changed");
			_writable = false;
			return false;
		}
		return true;
	}
	bool finishCheckpoint(const QByteArray &xml, QString &error)
	{
		if (!atomicWrite(currentName, xml, error) || !atomicWrite(previousName, xml, error))
			return false;
		if (::unlinkat(_dir, checkpointName, 0) || ::fsync(_dir))
		{
			failure(error, "session.commit-session");
			return false;
		}
		return true;
	}
	QList<QByteArray> resetFiles() const
	{
		auto files = backupFiles();
		const auto staged = QDir(anchored()).entryList({QStringLiteral(".write-*")}, QDir::AllEntries | QDir::Hidden | QDir::System);
		for (const auto &name : staged)
		{
			// Also covers a QSaveFile temporary name left by SIGKILL before rename.
			if ((name.size() == 43 || (name.size() > 43 && name[43] == '.')) &&
				!QUuid::fromString(name.sliced(7, 36)).isNull())
				files.append(name.toLatin1());
		}
		files.prepend(checkpointName);
		files.prepend(previousName);
		files.prepend(currentName);
		return files;
	}
	bool finishReset(QString &error)
	{
		for (const auto &name : resetFiles())
		{
			if (::unlinkat(_dir, name.constData(), 0) && errno != ENOENT)
			{
				const auto reason = QString::fromLocal8Bit(std::strerror(errno));
				error = NppSession::diagnostic("session.clear-file").arg(QString::fromLatin1(name), reason);
				return false;
			}
		}
		if (::fsync(_dir) || ::unlinkat(_dir, resetName, 0) || ::fsync(_dir))
		{
			failure(error, "session.clear-store");
			return false;
		}
		return true;
	}
	bool ensureBackup(const QByteArray &name, const std::optional<QByteArray> &text, QString &error)
	{
		struct stat st{};
		if (::fstatat(_dir, name.constData(), &st, AT_SYMLINK_NOFOLLOW) && errno == ENOENT && text)
			return atomicWrite(name, *text, error);
		const auto old = _verified.constFind(name);
		if (old != _verified.cend() && S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_uid == ::geteuid() && matches(*old, st))
			return true;
		QByteArray existing;
		return readBackup(name, existing, error);
	}
	bool readBackup(const QByteArray &name, QByteArray &text, QString &error)
	{
		bool exists = false;
		if (!validName(name))
		{
			error = NppSession::diagnostic("session.invalid-backup-reference");
			return false;
		}
		Fingerprint observed{};
		if (!readBytes(name, text, exists, error, &observed))
			return false;
		if (!exists || backupName(text) != name || !text.isValidUtf8())
		{
			error = NppSession::diagnostic("session.damaged-backup").arg(QString::fromLatin1(name));
			return false;
		}
		_verified.insert(name, observed);
		return true;
	}
	bool decode(const QByteArray &xml, Snapshot &out, QMap<QString, QByteArray> &refs, QString &error);
};

inline bool SessionStore::decode(const QByteArray &xml, Snapshot &out, QMap<QString, QByteArray> &refs, QString &error)
{
	QXmlStreamReader reader(xml);
	Snapshot result;
	QMap<QString, QByteArray> backups;
	QMap<QString, qsizetype> mainEntries;
	auto reject = [&] {
		error = reader.hasError() ? NppSession::diagnostic("session.xml-error-line").arg(reader.lineNumber()).arg(reader.errorString())
			: NppSession::diagnostic("session.invalid-manifest");
		return false;
	};
	if (!reader.readNextStartElement() || reader.name() != QLatin1String("NotepadPlus") ||
		!reader.readNextStartElement() || reader.name() != QLatin1String("Session"))
		return reject();
	const auto version = reader.attributes().value("linuxSnapshotVersion").toString();
	if (version != QLatin1String("1") && version != QLatin1String("2"))
		return reject();
	bool valid = true;
	if (version == QLatin1String("2"))
	{
		result.activeView = reader.attributes().value("activeView").toInt(&valid);
		if (!valid || !validIndex(result.activeView, result.views.size()))
			return reject();
	}
	for (int i = 0; i < 2; ++i)
	{
		if (!reader.readNextStartElement() || reader.name() != (i ? QLatin1String("subView") : QLatin1String("mainView")))
			return reject();
		auto &view = result.views[i];
		const bool legacySub = i && version == QLatin1String("1");
		if (!legacySub)
			view.activeIndex = reader.attributes().value("activeIndex").toInt(&valid);
		if (!valid)
			return reject();
		QSet<QString> ids;
		while (reader.readNextStartElement())
		{
			if (legacySub || reader.name() != QLatin1String("File"))
				return reject();
			Entry entry;
			NppSession::readFile(reader, entry);
			auto &a = entry.extraAttributes;
			auto integer = [&](const char *key) {
				bool ok = false;
				const int number = a.take(QLatin1String(key)).toInt(&ok);
				valid &= ok;
				return number;
			};
			auto flag = [&](const char *key) {
				const auto value = a.take(QLatin1String(key));
				valid &= value == QLatin1String("yes") || value == QLatin1String("no");
				return value == QLatin1String("yes");
			};
			entry.id = a.take("linuxId");
			entry.kind = static_cast<Kind>(integer("linuxKind"));
			entry.number = integer("linuxNumber");
			if (a.contains("linuxContentNamed"))
				entry.contentNamed = flag("linuxContentNamed");
			if (a.contains("untitleTabRenamed"))
				entry.tabRenamed = flag("untitleTabRenamed");
			entry.language = integer("linuxLanguage");
			entry.currentEncoding = integer("linuxCurrentEncoding");
			entry.savedEncoding = integer("linuxSavedEncoding");
			if (a.contains("linuxDiskEncoding"))
				entry.diskEncoding = integer("linuxDiskEncoding");
			if (a.contains("linuxNonRoundtripEncoding"))
				entry.nonRoundtripEncoding = integer("linuxNonRoundtripEncoding");
			if (a.contains("linuxAnsiMode"))
				entry.ansiMode = flag("linuxAnsiMode");
			entry.eolMode = integer("linuxEolMode");
			entry.endings = a.take("linuxEndings");
			entry.diskStamp = a.take("linuxDiskStamp");
			entry.acknowledgedChange = a.take("linuxAcknowledgedChange");
			entry.manualLanguage = flag("linuxManualLanguage");
			entry.dirty = flag("linuxDirty");
			entry.textDirty = flag("linuxTextDirty");
			entry.spellings = QByteArray::fromBase64(a.take("linuxSpellings").toLatin1());
			const auto name = a.take("backupFilePath").toLatin1();
			if (!valid || reader.hasError() || !validEntry(entry) || ids.contains(entry.id) || entry.dirty == name.isEmpty())
				return reject();
			ids.insert(entry.id);
			if (i && mainEntries.contains(entry.id))
			{
				const auto &first = result.views[0].files.at(mainEntries.value(entry.id));
				if (!sameDocument(entry, first) || name != backups.value(entry.id))
					return reject();
				entry.contents = first.contents;
				entry.spellings = first.spellings;
			}
			else if (entry.dirty)
			{
				QByteArray text;
				if (!readBackup(name, text, error))
					return false;
				entry.contents = std::move(text);
				backups.insert(entry.id, name);
			}
			if (!i)
				mainEntries.insert(entry.id, view.files.size());
			view.files.append(std::move(entry));
		}
		if (!validIndex(view.activeIndex, view.files.size()))
			return reject();
	}
	if (reader.readNextStartElement() || reader.readNextStartElement())
		return reject();
	while (!reader.atEnd())
		reader.readNext();
	if (reader.hasError())
		return reject();
	out = std::move(result);
	refs = std::move(backups);
	return true;
}
