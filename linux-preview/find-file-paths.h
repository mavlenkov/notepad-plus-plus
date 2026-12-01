#pragma once

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <atomic>
#include <dirent.h>
#include <memory>
#include <sys/stat.h>

namespace NppFindFiles
{
struct Request
{
	QString directory, filters;
	bool recursive = true, hidden = false;
};

struct Result
{
	QStringList files;
	bool validDirectory = false, cancelled = false;
};

namespace detail
{
// PathMatchSpec matches whole names case-insensitively. Only '*' and '?' are
// wildcards; '?' consumes one Windows wchar_t (one UTF-16 code unit).
inline bool wildcard(QStringView pattern, QStringView name)
{
	qsizetype token = 0, letter = 0, afterStar = -1, retry = 0;
	while (letter < name.size())
	{
		if (token < pattern.size() && pattern[token] == '*')
		{
			afterStar = ++token;
			retry = letter;
		}
		else if (token < pattern.size() && (pattern[token] == '?' || pattern[token].toUpper() == name[letter].toUpper()))
		{
			++token;
			++letter;
		}
		else if (afterStar >= 0)
		{
			token = afterStar;
			letter = ++retry;
		}
		else
			return false;
	}
	while (token < pattern.size() && pattern[token] == '*')
		++token;
	return token == pattern.size();
}

class Masks
{
public:
	explicit Masks(const QString &filters)
	{
		// cutString uses the whitespace characters from std::locale::classic().
		static const QRegularExpression spaces(QStringLiteral("[\\x09-\\x0d ]+"));
		const auto tokens = filters.section(QChar::Null, 0, 0).split(spaces, Qt::SkipEmptyParts);
		bool allExclusions = true;
		for (const auto &token : tokens)
		{
			if (!token.startsWith('!'))
				allExclusions = false;
			if (token.size() == 1 || !token.startsWith('!'))
			{
				add(include_, token);
				continue;
			}
			add(exclude_, token.mid(1));
			if (token.size() > 3 && token.startsWith(QLatin1String("!+\\")))
				add(allFolders_, token.mid(3));
			else if (token.size() > 2 && token.startsWith(QLatin1String("!\\")))
				add(rootFolders_, token.mid(2));
		}
		if (allExclusions)
			include_.append(QStringLiteral("*"));
	}

	bool file(const QString &name) const { return matches(include_, name) && !matches(exclude_, name); }
	bool folder(const QString &name, bool atRoot) const
	{
		return !matches(allFolders_, name) && !(atRoot && matches(rootFolders_, name));
	}

private:
	static void add(QStringList &patterns, const QString &mask)
	{
		// A complete *.* mask also matches extensionless names in PathMatchSpec.
		if (mask == QLatin1String("*.*"))
			patterns.append(QStringLiteral("*"));
		else
			patterns.append(mask.split(';', Qt::SkipEmptyParts));
	}
	static bool matches(const QStringList &patterns, const QString &name)
	{
		for (const auto &pattern : patterns)
			if (wildcard(pattern, name))
				return true;
		return false;
	}
	QStringList include_, exclude_, rootFolders_, allFolders_;
};

using Identity = QPair<quint64, quint64>;
struct CloseDirectory
{
	void operator()(DIR *dir) const { ::closedir(dir); }
};

inline void visit(const QString &path, const Request &request, const Masks &masks, const std::atomic_bool &cancel,
	QSet<Identity> &ancestors, QStringList &files)
{
	std::unique_ptr<DIR, CloseDirectory> directory(::opendir(QFile::encodeName(path).constData()));
	if (!directory)
		return;
	const int fd = ::dirfd(directory.get());
	struct stat status{};
	if (::fstat(fd, &status) != 0)
		return;
	const Identity id{status.st_dev, status.st_ino};
	if (ancestors.contains(id))
		return;
	const bool atRoot = ancestors.isEmpty();
	ancestors.insert(id);
	const QString prefix = path.endsWith('/') ? path : path + '/';
	while (!cancel.load(std::memory_order_relaxed))
	{
		const auto *entry = ::readdir(directory.get());
		if (!entry)
			break;
		const QString name = QFile::decodeName(entry->d_name);
		if (name == QLatin1String(".") || name == QLatin1String(".."))
			continue;
		const bool needsStat = entry->d_type == DT_UNKNOWN || entry->d_type == DT_LNK;
		const bool folder = (needsStat || entry->d_type == DT_DIR) && request.recursive &&
			(request.hidden || !name.startsWith('.')) && masks.folder(name, atRoot);
		const bool file = (needsStat || entry->d_type == DT_REG) && masks.file(name);
		if ((!folder && !file) || QFile::encodeName(name) != entry->d_name)
			continue;
		if (needsStat && ::fstatat(fd, entry->d_name, &status, 0) != 0)
			continue;
		if (folder && (!needsStat || S_ISDIR(status.st_mode)))
			visit(prefix + name, request, masks, cancel, ancestors, files);
		else if (file && (!needsStat || S_ISREG(status.st_mode)))
			files.append(prefix + name);
	}
	ancestors.remove(id);
}
}

inline Result candidates(const Request &request, const std::atomic_bool &cancel)
{
	Result result;
	QStringView directory(request.directory);
	while (directory.startsWith(' '))
		directory = directory.sliced(1);
	while (directory.endsWith(' '))
		directory.chop(1);
	if (!cancel.load(std::memory_order_relaxed) && !directory.isEmpty() && !directory.contains(QChar::Null))
	{
		const QString absolute = QDir(directory.toString()).absolutePath();
		struct stat status{};
		result.validDirectory = ::stat(QFile::encodeName(absolute).constData(), &status) == 0 && S_ISDIR(status.st_mode);
		if (result.validDirectory)
		{
			QSet<detail::Identity> ancestors;
			detail::visit(absolute, request, detail::Masks(request.filters), cancel, ancestors, result.files);
		}
	}
	result.cancelled = cancel.load(std::memory_order_relaxed);
	if (result.cancelled)
		result.files.clear();
	return result;
}
}
