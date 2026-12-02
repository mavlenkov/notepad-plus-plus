#pragma once

// Port of the "?" menu commands: the four official links, the command line
// arguments dialog, Debug Info and About with the quote easter egg, after
// PowerEditor/src/NppCommands.cpp, WinControls/AboutDlg/AboutDlg.cpp and the
// quotes table of PowerEditor/src/Notepad_plus.cpp in this tree.
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSysInfo>
#include <QRegularExpression>

#include "ui-language.h"
#include "quotes-data.inc"
#include "about-licence.inc"

#ifndef NPP_VERSION_TEXT
#define NPP_VERSION_TEXT "unknown"
#endif
#ifndef NPP_SCINTILLA_TEXT
#define NPP_SCINTILLA_TEXT "unknown"
#endif
#ifndef NPP_LEXILLA_TEXT
#define NPP_LEXILLA_TEXT "unknown"
#endif

namespace NppAbout
{
inline constexpr const char *homeUrl = "https://notepad-plus-plus.org/";
inline constexpr const char *projectUrl = "https://github.com/notepad-plus-plus/notepad-plus-plus/";
inline constexpr const char *docsUrl = "https://npp-user-manual.org/";
inline constexpr const char *forumUrl = "https://community.notepad-plus-plus.org/";

// Opens the address with the desktop service, like upstream ShellExecute "open".
// NPP_URL_INTERCEPTOR names an executable that receives the address as its only
// argument instead; it exists so acceptance tests can intercept the desktop call
// without ever launching the user's browser. The interceptor runs without the
// dynamic linker injection variables, because the instrumented test probes are
// preloaded into the application and cannot load inside a plain shell.
inline void openUrl(const QString &url)
{
	const QString interceptor = qEnvironmentVariable("NPP_URL_INTERCEPTOR");
	if (!interceptor.isEmpty())
	{
		auto *process = new QProcess;
		auto environment = QProcessEnvironment::systemEnvironment();
		environment.remove(QStringLiteral("LD_PRELOAD"));
		environment.remove(QStringLiteral("LD_LIBRARY_PATH"));
		process->setProcessEnvironment(environment);
		process->setProgram(interceptor);
		process->setArguments({url});
		QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), process, &QObject::deleteLater);
		QObject::connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
		process->start();
		return;
	}
	QDesktopServices::openUrl(QUrl(url));
}

// The exact options the Linux binary accepts, shared by the --help output and
// the Command Line Arguments dialog so both always agree.
inline QString helpText()
{
	return QStringLiteral(
		"Usage: npp-linux-preview [options] [--] [file ...]\n"
		"\n"
		"Options accepted by this Linux binary:\n"
		"  --version                  print the version and exit (only before \"--\")\n"
		"  --help                     print this help and exit (only before \"--\")\n"
		"  -nosession                 start without restoring the previous session\n"
		"  -openSession               treat file arguments as session files to load\n"
		"  -openFoldersAsWorkspace    open folder arguments in the workspace panel\n"
		"  -monitor                   open files in monitoring (tail) mode\n"
		"  --demo                     start in demo mode without touching the session\n"
		"  --                         end of options; the rest are literal file names\n"
		"\n"
		"Every remaining argument is a file path to open.\n"
		"The Win32-only switches of upstream Notepad++ (-multiInst, -notepadStyleCmdline,\n"
		"-pluginMessage, -x/-y/-c/-n/-l, -systemtray, -loadingTime, -alwaysOnTop,\n"
		"-opengl and the like) are not implemented by the Linux port and are rejected\n"
		"as plain file names.\n");
}

inline QString bitness()
{
	return QSysInfo::buildCpuArchitecture().contains(QLatin1String("64")) ? QStringLiteral("64-bit") : QStringLiteral("32-bit");
}

// Facts about the actually running Linux build, in the spirit of the upstream
// Debug Info dialog; Win32-only facts are replaced by their Linux counterparts.
inline QString debugInfoText()
{
	QString text;
	text += QStringLiteral("Notepad++ Linux preview %1   (%2)\n").arg(QLatin1String(NPP_VERSION_TEXT), bitness());
	text += QStringLiteral("Build time: %1 - %2\n").arg(QLatin1String(__DATE__), QLatin1String(__TIME__));
#if defined(__GNUC__)
	text += QStringLiteral("Built with: GCC %1\n").arg(QLatin1String(__VERSION__));
#endif
	text += QStringLiteral("Qt version: %1 (running %2)\n").arg(QLatin1String(QT_VERSION_STR), QLatin1String(qVersion()));
	text += QStringLiteral("Scintilla/Lexilla included: %1/%2\n").arg(QLatin1String(NPP_SCINTILLA_TEXT), QLatin1String(NPP_LEXILLA_TEXT));
	text += QStringLiteral("Path: %1\n").arg(QCoreApplication::applicationFilePath());
	text += QStringLiteral("Command Line: %1\n").arg(QCoreApplication::arguments().mid(1).join(u' '));
	text += QStringLiteral("Qt platform: %1\n").arg(qEnvironmentVariable("QT_QPA_PLATFORM"));
	const QString sessionType = qEnvironmentVariable("XDG_SESSION_TYPE");
	text += QStringLiteral("Session type: %1\n").arg(sessionType.isEmpty() ? QStringLiteral("unknown") : sessionType);
	text += QStringLiteral("OS: %1 %2 (%3)\n").arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
	text += QStringLiteral("CPU: %1\n").arg(QSysInfo::currentCpuArchitecture());
	const QString display = qEnvironmentVariable("DISPLAY");
	const QString wayland = qEnvironmentVariable("WAYLAND_DISPLAY");
	QString server;
	if (!wayland.isEmpty())
		server = QStringLiteral("Wayland (%1)").arg(wayland);
	else if (!display.isEmpty())
		server = QStringLiteral("X11 (%1)").arg(display);
	else
		server = QStringLiteral("none");
	text += QStringLiteral("Display server: %1\n").arg(server);
	return text;
}

class AboutDialog : public QDialog
{
public:
	explicit AboutDialog(QWidget *parent, int aboutCommandId) : QDialog(parent)
	{
		setObjectName(QStringLiteral("AboutDlg"));
		setWindowTitle(NppUiLanguage::commandCaption(aboutCommandId));
		auto *layout = new QVBoxLayout(this);
		auto *version = new QLabel(QStringLiteral("Notepad++ Linux preview %1\n(%2)").arg(QLatin1String(NPP_VERSION_TEXT), bitness()), this);
		layout->addWidget(version);
		auto *buildTime = new QLabel(QStringLiteral("Build time: %1 - %2").arg(QLatin1String(__DATE__), QLatin1String(__TIME__)), this);
		buildTime->setObjectName(QStringLiteral("buildTime"));
		layout->addWidget(buildTime);
		auto *home = new QLabel(QStringLiteral("Home: <a href=\"%1\">%1</a>").arg(QLatin1String(homeUrl)), this);
		home->setObjectName(QStringLiteral("homeLink"));
		connect(home, &QLabel::linkActivated, this, [](const QString &link) { openUrl(link); });
		layout->addWidget(home);
		auto *licence = new QPlainTextEdit(aboutLicenceText, this);
		licence->setObjectName(QStringLiteral("licenceText"));
		licence->setReadOnly(true);
		layout->addWidget(licence, 1);
		auto *ok = new QPushButton(NppUiLanguage::dialog("DebugInfo", 1, QStringLiteral("OK")), this);
		ok->setObjectName(QStringLiteral("okButton"));
		ok->setDefault(true);
		connect(ok, &QPushButton::clicked, this, &QDialog::accept);
		auto *buttons = new QHBoxLayout;
		buttons->addStretch(1);
		buttons->addWidget(ok);
		layout->addLayout(buttons);
		resize(520, 420);
	}
};

class DebugInfoDialog : public QDialog
{
public:
	explicit DebugInfoDialog(QWidget *parent) : QDialog(parent)
	{
		setObjectName(QStringLiteral("DebugInfoDlg"));
		setWindowTitle(NppUiLanguage::attribute("DebugInfo", "title"));
		auto *layout = new QVBoxLayout(this);
		_info = new QPlainTextEdit(debugInfoText(), this);
		_info->setObjectName(QStringLiteral("debugInfoText"));
		_info->setReadOnly(true);
		layout->addWidget(_info, 1);
		auto *copy = new QPushButton(NppUiLanguage::dialog("DebugInfo", 1752), this);
		copy->setObjectName(QStringLiteral("copyButton"));
		connect(copy, &QPushButton::clicked, this, [this] {
			if (!_info->toPlainText().isEmpty())
				QApplication::clipboard()->setText(_info->toPlainText());
		});
		auto *ok = new QPushButton(NppUiLanguage::dialog("DebugInfo", 1), this);
		ok->setObjectName(QStringLiteral("okButton"));
		ok->setDefault(true);
		connect(ok, &QPushButton::clicked, this, &QDialog::accept);
		auto *buttons = new QHBoxLayout;
		buttons->addWidget(copy);
		buttons->addStretch(1);
		buttons->addWidget(ok);
		layout->addLayout(buttons);
		resize(560, 360);
	}
private:
	QPlainTextEdit *_info = nullptr;
};

class CmdLineArgsDialog : public QDialog
{
public:
	explicit CmdLineArgsDialog(QWidget *parent) : QDialog(parent)
	{
		setObjectName(QStringLiteral("CmdLineArgsDlg"));
		setWindowTitle(NppUiLanguage::attribute("CommandLineArgs", "title", QStringLiteral("Command Line Arguments")));
		auto *layout = new QVBoxLayout(this);
		auto *text = new QPlainTextEdit(helpText(), this);
		text->setObjectName(QStringLiteral("cmdLineArgsText"));
		text->setReadOnly(true);
		layout->addWidget(text, 1);
		auto *ok = new QPushButton(NppUiLanguage::dialog("DebugInfo", 1, QStringLiteral("OK")), this);
		ok->setObjectName(QStringLiteral("okButton"));
		ok->setDefault(true);
		connect(ok, &QPushButton::clicked, this, &QDialog::accept);
		auto *buttons = new QHBoxLayout;
		buttons->addStretch(1);
		buttons->addWidget(ok);
		layout->addLayout(buttons);
		resize(620, 480);
	}
};

// The quote easter egg of the upstream About handler: the current selection is
// compared case-insensitively with the quoter names. Returns the quote index,
// -2 for "Get them all!!!", or -1 when nothing matches (a plain About dialog).
inline int quoteIndexFromSelection(const QString &selection)
{
	const QString trimmed = selection;
	if (trimmed.compare(QLatin1String("Get them all!!!"), Qt::CaseInsensitive) == 0)
		return -2;
	static bool seeded = false;
	if (trimmed.compare(QLatin1String("random"), Qt::CaseInsensitive) == 0)
	{
		if (!seeded)
		{
			seeded = true;
			std::srand(static_cast<unsigned>(std::time(nullptr)));
		}
		return std::rand() % int(sizeof(quotes) / sizeof(quotes[0]));
	}
	for (int i = 0; i < int(sizeof(quotes) / sizeof(quotes[0])); ++i)
	{
		if (trimmed.compare(QLatin1String(quotes[i].quoter), Qt::CaseInsensitive) == 0)
			return i;
	}
	return -1;
}

inline const char *quoteText(int index)
{
	return quotes[index].quote;
}

// Upstream skips the easter egg when noEasterEggs.xml sits next to the binary.
inline bool easterEggsDisabled()
{
	return QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/noEasterEggs.xml"));
}
}
