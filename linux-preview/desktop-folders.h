#pragma once

#include <gio/gio.h>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDesktopServices>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <functional>

namespace NppDesktopFolders
{
inline void revealFile(const QString &absoluteFile, QObject *context, std::function<void()> onError)
{
	const QFileInfo file(absoluteFile);
	if (!context || !file.isAbsolute() || absoluteFile.contains(QChar::Null))
	{
		if (context && onError)
			onError();
		return;
	}
	const auto openParent = [directory = file.absolutePath(), onError] {
		if ((!QFileInfo(directory).isDir() || !QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) && onError)
			onError();
	};
	auto bus = QDBusConnection::sessionBus();
	if (!bus.isConnected() || (!file.exists() && !file.isSymLink()))
	{
		openParent();
		return;
	}
	auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"),
		QStringLiteral("/org/freedesktop/FileManager1"), QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("ShowItems"));
	message << QStringList{QUrl::fromLocalFile(absoluteFile).toString(QUrl::FullyEncoded)} << QString();
	// The file manager can be D-Bus activated even when it is not running yet.
	auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), context);
	QObject::connect(watcher, &QDBusPendingCallWatcher::finished, context, [openParent](QDBusPendingCallWatcher *finished) {
		const QDBusPendingReply<> reply = *finished;
		finished->deleteLater();
		if (reply.isError())
			openParent();
	});
}

inline void openFolder(const QString &absoluteDir, QObject *context, std::function<void()> onError)
{
	const QFileInfo directory(absoluteDir);
	if (!context || !directory.isAbsolute() || absoluteDir.contains(QChar::Null) || !directory.isDir())
	{
		if (context && onError)
			onError();
		return;
	}
	const auto openFallback = [absoluteDir, onError] {
		if ((!QFileInfo(absoluteDir).isDir() || !QDesktopServices::openUrl(QUrl::fromLocalFile(absoluteDir))) && onError)
			onError();
	};
	auto bus = QDBusConnection::sessionBus();
	if (!bus.isConnected())
	{
		openFallback();
		return;
	}
	auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"),
		QStringLiteral("/org/freedesktop/FileManager1"), QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("ShowFolders"));
	message << QStringList{QUrl::fromLocalFile(absoluteDir).toString(QUrl::FullyEncoded)} << QString();
	auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), context);
	QObject::connect(watcher, &QDBusPendingCallWatcher::finished, context, [openFallback](QDBusPendingCallWatcher *finished) {
		const QDBusPendingReply<> reply = *finished;
		finished->deleteLater();
		if (reply.isError())
			openFallback();
	});
}

namespace detail
{
inline QString terminalProgram(const QString &name)
{
	if (name == QLatin1String("konsole") || name == QLatin1String("konsole.desktop") || name == QLatin1String("org.kde.konsole.desktop"))
		return QStringLiteral("konsole");
	if (name == QLatin1String("kgx") || name == QLatin1String("org.gnome.Console.desktop"))
		return QStringLiteral("kgx");
	if (name == QLatin1String("gnome-terminal") || name == QLatin1String("gnome-terminal.desktop") || name == QLatin1String("org.gnome.Terminal.desktop"))
		return QStringLiteral("gnome-terminal");
	return {};
}

inline QString terminalForExecutable(const QString &program)
{
	const auto name = terminalProgram(QFileInfo(program).fileName());
	return !name.isEmpty() ? name : terminalProgram(QFileInfo(QFileInfo(program).canonicalFilePath()).fileName());
}

inline bool start(const QString &name, QStringList args, const QString &directory, const QString &commandToRun = {})
{
	const auto program = QStandardPaths::findExecutable(name);
	if (program.isEmpty())
		return false;
	const auto binary = terminalForExecutable(program);
	if (!commandToRun.isEmpty())
	{
		if (name == QLatin1String("xdg-terminal-exec"))
			args << QStringLiteral("--") << commandToRun;
		else if (name == QLatin1String("xdg-terminal"))
			args << commandToRun;
		else if (binary == QLatin1String("konsole"))
			args << QStringLiteral("-e") << commandToRun;
		else if (binary == QLatin1String("kgx") || binary == QLatin1String("gnome-terminal"))
			args << QStringLiteral("--") << commandToRun;
		else
			args << QStringLiteral("-e") << commandToRun;
	}
	if (binary == QLatin1String("konsole"))
	{
		args.prepend(directory);
		args.prepend(QStringLiteral("--workdir"));
	}
	else if (!binary.isEmpty())
		args.prepend(QStringLiteral("--working-directory=") + directory);
	return QProcess::startDetached(program, args, directory);
}

// The program and fixed arguments of a desktop service, per the desktop entry
// specification: the raw Exec value keeps its double quoting (a QSettings INI
// read would strip the quotes and merge arguments), backslash escapes and the
// documented field codes. An entry using an unknown code is rejected.
inline QStringList desktopExec(const QString &service)
{
	const auto desktop = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
		QStringLiteral("applications/") + service, QStandardPaths::LocateFile);
	if (desktop.isEmpty())
		return {};
	g_autoptr(GKeyFile) keys = g_key_file_new();
	if (!g_key_file_load_from_file(keys, QFile::encodeName(desktop).constData(), G_KEY_FILE_NONE, nullptr))
		return {};
	g_autofree gchar *raw = g_key_file_get_string(keys, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, nullptr);
	if (!raw || !*raw)
		return {};
	g_autofree gchar *rawName = g_key_file_get_locale_string(keys, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, nullptr, nullptr);
	g_autofree gchar *rawIcon = g_key_file_get_string(keys, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_ICON, nullptr);
	const QString name = rawName ? QString::fromUtf8(rawName) : QString();
	const QString icon = rawIcon ? QString::fromUtf8(rawIcon) : QString();
	const QString exec = QString::fromUtf8(raw);
	QStringList tokens;
	QString current;
	bool quoted = false, started = false, valid = true;
	for (int index = 0; index < exec.size() && valid; ++index)
	{
		const QChar ch = exec.at(index);
		if (ch == '\\' && index + 1 < exec.size())
		{
			current += exec.at(++index);
			continue;
		}
		if (ch == '"')
		{
			quoted = !quoted;
			started = true;
			continue;
		}
		if (!quoted && ch.isSpace())
		{
			if (started || !current.isEmpty())
			{
				tokens << current;
				current.clear();
				started = false;
			}
			continue;
		}
		current += ch;
	}
	if (quoted)
		valid = false;
	if (started || !current.isEmpty())
		tokens << current;
	if (!valid || tokens.isEmpty())
		return {};
	QStringList result;
	for (const auto &token : tokens)
	{
		// A field code standing alone may expand to zero, one or two arguments.
		if (token.size() == 2 && token.at(0) == '%')
		{
			const QChar code = token.at(1);
			if (code == QLatin1Char('i'))
			{
				if (!icon.isEmpty())
					result << QStringLiteral("--icon") << icon;
				continue;
			}
			if (code == QLatin1Char('c'))
			{
				if (!name.isEmpty())
					result << name;
				continue;
			}
			if (code == QLatin1Char('k'))
			{
				result << desktop;
				continue;
			}
			if (QStringLiteral("fFuUdDnNvVm").contains(code))
				continue; // File arguments do not apply here; the deprecated codes are suppressed.
			if (code != QLatin1Char('%'))
				return {}; // An unknown field code invalidates the entry.
		}
		QString cleaned;
		for (int index = 0; index < token.size() && valid; ++index)
		{
			if (token.at(index) != '%')
			{
				cleaned += token.at(index);
				continue;
			}
			if (index + 1 >= token.size())
			{
				valid = false;
				break;
			}
			const QChar code = token.at(++index);
			if (code == QLatin1Char('%'))
				cleaned += '%';
			else if (code == QLatin1Char('c'))
				cleaned += name;
			else if (code == QLatin1Char('k'))
				cleaned += desktop;
			else if (code == QLatin1Char('i'))
				cleaned += icon.isEmpty() ? QString() : QStringLiteral("--icon ") + icon;
			else if (!QStringLiteral("fFuUdDnNvVm").contains(code))
				valid = false;
		}
		if (!valid)
			return {};
		if (!cleaned.isEmpty())
			result << cleaned;
	}
	return result;
}

inline QString kdePreference(const QString &reader, const QString &key)
{
	if (!reader.isEmpty())
	{
		QProcess process;
		process.start(reader, {QStringLiteral("--file"), QStringLiteral("kdeglobals"), QStringLiteral("--group"),
			QStringLiteral("General"), QStringLiteral("--key"), key}, QIODevice::ReadOnly);
		if (process.waitForFinished(1000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0)
			return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
		if (process.state() != QProcess::NotRunning)
		{
			process.kill();
			process.waitForFinished(100);
		}
	}
	for (const auto &file : QStandardPaths::locateAll(QStandardPaths::GenericConfigLocation, QStringLiteral("kdeglobals")))
	{
		// QSettings represents the INI [General] section as ungrouped keys.
		QSettings settings(file, QSettings::IniFormat);
		if (settings.contains(key))
			return settings.value(key).toString().trimmed();
	}
	return {};
}
}

inline bool openTerminal(const QString &directory, const QString &commandToRun = {})
{
	if (directory.contains(QChar::Null) || commandToRun.contains(QChar::Null) || !QFileInfo(directory).isAbsolute() || !QFileInfo(directory).isDir())
		return false;
	if (detail::start(QStringLiteral("xdg-terminal-exec"), {QStringLiteral("--dir=") + directory}, directory, commandToRun))
		return true;
	const auto desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':', Qt::SkipEmptyParts);
	if (desktops.contains(QStringLiteral("KDE"), Qt::CaseInsensitive))
	{
		auto reader = QStandardPaths::findExecutable(QStringLiteral("kreadconfig6"));
		if (reader.isEmpty())
			reader = QStandardPaths::findExecutable(QStringLiteral("kreadconfig5"));
		const auto service = detail::kdePreference(reader, QStringLiteral("TerminalService"));
		const auto selected = detail::terminalProgram(service);
		// KDE uses TerminalApplication only when no desktop service was selected.
		if (service.isEmpty())
		{
			auto command = QProcess::splitCommand(detail::kdePreference(reader, QStringLiteral("TerminalApplication")));
			if (!command.isEmpty())
			{
				const auto program = command.takeFirst();
				return detail::start(program, command, directory, commandToRun);
			}
		}
		// D-Bus activated terminal windows may otherwise inherit the older process's cwd.
		if (!selected.isEmpty() && detail::start(selected, {}, directory, commandToRun))
			return true;
		if (!service.isEmpty() && selected.isEmpty())
		{
			// A third-party terminal desktop service: run its entry program directly so
			// the working directory and the command reach it, instead of assuming Konsole.
			auto command = detail::desktopExec(service);
			if (!command.isEmpty())
			{
				const auto program = command.takeFirst();
				if (detail::start(program, command, directory, commandToRun))
					return true;
			}
		}
		// KDE also falls back to Konsole if its configured desktop service is no longer installed.
		if (detail::start(QStringLiteral("konsole"), {}, directory, commandToRun))
			return true;
	}
	if (desktops.contains(QStringLiteral("GNOME"), Qt::CaseInsensitive) &&
		(detail::start(QStringLiteral("kgx"), {}, directory, commandToRun) || detail::start(QStringLiteral("gnome-terminal"), {}, directory, commandToRun)))
		return true;
	// xdg-utils knows how to launch these desktops' configured terminals. Its generic
	// branch only guesses an emulator from $TERM, which is often just a terminal type.
	for (const auto *desktop : {"XFCE", "MATE", "X-Cinnamon", "LXDE", "LXQt", "Enlightenment", "Deepin"})
		if (desktops.contains(QLatin1String(desktop), Qt::CaseInsensitive) && detail::start(QStringLiteral("xdg-terminal"), {}, directory, commandToRun))
			return true;
	const auto terminal = qEnvironmentVariable("TERMINAL");
	if (!terminal.isEmpty() && (!terminal.contains('/') || QFileInfo(terminal).isAbsolute()) && detail::start(terminal, {}, directory, commandToRun))
		return true;
	return detail::start(QStringLiteral("x-terminal-emulator"), {}, directory, commandToRun) ||
		detail::start(QStringLiteral("xterm"), {}, directory, commandToRun);
}

inline bool openPowerShell(const QString &directory)
{
	const auto shell = QStandardPaths::findExecutable(QStringLiteral("pwsh"));
	return !shell.isEmpty() && openTerminal(directory, shell);
}
}
