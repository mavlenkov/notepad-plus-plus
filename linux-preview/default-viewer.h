#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>

// GDBusInterfaceInfo has a member named signals, which is also a Qt keyword.
#pragma push_macro("signals")
#undef signals
#include <gio/gio.h>
#pragma pop_macro("signals")

#include <cerrno>
#include <optional>
#include <sys/stat.h>

namespace NppDefaultViewer
{
enum class Source { Document, Workspace };
struct Error
{
	QString message;
	int code;
};

namespace detail
{
inline void setFileError(GError **error, int number)
{
	g_set_error_literal(error, G_IO_ERROR, g_io_error_from_errno(number), g_strerror(number));
}

inline GFile *localFile(const QString &path, GError **error)
{
	if (!QDir::isAbsolutePath(path) || path.contains(QChar::Null))
	{
		setFileError(error, EINVAL);
		return nullptr;
	}
	const auto name = QFile::encodeName(path);
	struct stat status{};
	if (::stat(name.constData(), &status) < 0)
	{
		setFileError(error, errno);
		return nullptr;
	}
	if (!S_ISREG(status.st_mode))
	{
		setFileError(error, S_ISDIR(status.st_mode) ? EISDIR : ENOTSUP);
		return nullptr;
	}
	return g_file_new_for_path(name.constData());
}

inline bool isOwnExecutable(GAppInfo *application)
{
	// GDesktopAppInfo's executable getter can truncate a quoted command at its first space.
	g_auto(GStrv) arguments = nullptr;
	const auto *command = g_app_info_get_commandline(application);
	QString program;
	if (command && g_shell_parse_argv(command, nullptr, &arguments, nullptr))
		program = QFile::decodeName(arguments[0]).replace(QLatin1String("%%"), QLatin1String("%"));
	else
		program = QFile::decodeName(g_app_info_get_executable(application));
	if (program.isEmpty())
		return false;
	const auto resolved = QStandardPaths::findExecutable(program);
	struct stat handler{};
	if (resolved.isEmpty() || ::stat(QFile::encodeName(resolved).constData(), &handler) != 0)
		return false;
	for (const auto &ours : {QCoreApplication::applicationFilePath(), QFile::decodeName(qgetenv("NPP_PREVIEW_LAUNCHER"))})
	{
		struct stat candidate{};
		if (QDir::isAbsolutePath(ours) && ::stat(QFile::encodeName(ours).constData(), &candidate) == 0 &&
			handler.st_dev == candidate.st_dev && handler.st_ino == candidate.st_ino)
			return true;
	}
	return false;
}

inline bool isOwnDesktopId(const QString &id)
{
	if (id.isEmpty())
		return false;
	auto own = QGuiApplication::desktopFileName();
	if (!own.isEmpty())
	{
		if (!own.endsWith(QLatin1String(".desktop")))
			own += QStringLiteral(".desktop");
		if (own == id)
			return true;
	}
	// Launches started from another GUI program can inherit its desktop file.
	if (qgetenv("GIO_LAUNCHED_DESKTOP_FILE_PID").toLongLong() != QCoreApplication::applicationPid())
		return false;
	const auto desktop = QFile::decodeName(qgetenv("GIO_LAUNCHED_DESKTOP_FILE"));
	if (!QDir::isAbsolutePath(desktop))
		return false;
	for (const auto &directory : QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation))
	{
		auto relative = QDir(directory).relativeFilePath(desktop);
		if (relative.startsWith(QLatin1String("../")) || QDir::isAbsolutePath(relative))
			continue;
		// The XDG desktop file ID joins subdirectory components with hyphens.
		if (relative.replace('/', '-') == id)
			return true;
	}
	return false;
}

inline GAppInfo *handlerFor(GFile *file, Source source, GError **error)
{
	if (!file)
		return nullptr;
	auto *handler = g_file_query_default_handler(file, nullptr, error);
	if (handler && source == Source::Document &&
		(isOwnDesktopId(QString::fromUtf8(g_app_info_get_id(handler))) || isOwnExecutable(handler)))
	{
		g_object_unref(handler);
		setFileError(error, ENOTSUP);
		return nullptr;
	}
	return handler;
}
}

inline bool available(const QString &path)
{
	g_autoptr(GFile) file = detail::localFile(path, nullptr);
	g_autoptr(GAppInfo) handler = detail::handlerFor(file, Source::Document, nullptr);
	return handler != nullptr;
}

inline std::optional<Error> open(const QString &path, Source source = Source::Document)
{
	g_autoptr(GError) error = nullptr;
	g_autoptr(GFile) file = detail::localFile(path, &error);
	g_autoptr(GAppInfo) handler = detail::handlerFor(file, source, &error);
	if (handler)
	{
		// Pass the chosen document as one GFile to the registered application.
		GList files{file, nullptr, nullptr};
		if (g_app_info_launch(handler, &files, nullptr, &error))
			return std::nullopt;
	}
	return error ? Error{QString::fromUtf8(error->message), error->code} :
		Error{QString::fromUtf8(g_strerror(EIO)), G_IO_ERROR_FAILED};
}
}
