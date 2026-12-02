#pragma once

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
// specification: double quoting, backslash escapes inside quotes and field codes.
inline QStringList desktopExec(const QString &service)
{
	const auto desktop = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
		QStringLiteral("applications/") + service, QStandardPaths::LocateFile);
	if (desktop.isEmpty())
		return {};
	const QSettings settings(desktop, QSettings::IniFormat);
	const auto exec = settings.value(QStringLiteral("Desktop Entry/Exec")).toString();
	if (exec.isEmpty())
		return {};
	QStringList tokens;
	QString current;
	bool quoted = false, started = false;
	for (int index = 0; index < exec.size(); ++index)
	{
		const QChar ch = exec.at(index);
		if (quoted && ch == '\\' && index + 1 < exec.size())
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
	if (started || !current.isEmpty())
		tokens << current;
	QStringList result;
	for (auto token : tokens)
	{
		QString cleaned;
		for (int index = 0; index < token.size(); ++index)
		{
			if (token.at(index) == '%' && index + 1 < token.size())
			{
				const QChar code = token.at(index + 1);
				if (code == '%')
					cleaned += '%';
				// Every field code expands to nothing for a plain launch.
				++index;
				continue;
			}
			cleaned += token.at(index);
		}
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
