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
#include <QGuiApplication>
#include <QDialog>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSysInfo>
#include <QRegularExpression>

#include "ui-language.h"
#include "quotes-data.inc"
#include "about-licence.inc"
#include <help-text.inc>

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
inline void openUrl(const QString &url)
{
	QDesktopServices::openUrl(QUrl(url));
}

// The exact options the Linux binary accepts. The text lives in help-text.txt,
// which the Rust entry point prints for --help before Qt even starts; the build
// wraps the same file into help-text.inc for this dialog, so CLI and GUI agree
// by construction.
inline QString helpText()
{
	return QString::fromUtf8(nppHelpTextBytes);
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
	// The platform actually selected by Qt, not the environment variable that
	// may have been overridden by -platform or absent during autodetection.
	const QString platform = QGuiApplication::platformName();
	text += QStringLiteral("Qt platform: %1\n").arg(platform);
	const QString sessionType = qEnvironmentVariable("XDG_SESSION_TYPE");
	text += QStringLiteral("Session type: %1\n").arg(sessionType.isEmpty() ? QStringLiteral("unknown") : sessionType);
	text += QStringLiteral("OS: %1 %2 (%3)\n").arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
	text += QStringLiteral("CPU: %1\n").arg(QSysInfo::currentCpuArchitecture());
	// The display endpoint is reported for the backend actually in use: a stray
	// WAYLAND_DISPLAY next to a working xcb connection must not mislead diagnostics.
	QString server;
	if (platform == QLatin1String("xcb"))
	{
		const QString display = qEnvironmentVariable("DISPLAY");
		server = display.isEmpty() ? QStringLiteral("X11") : QStringLiteral("X11 (%1)").arg(display);
	}
	else if (platform == QLatin1String("wayland"))
	{
		const QString wayland = qEnvironmentVariable("WAYLAND_DISPLAY");
		server = wayland.isEmpty() ? QStringLiteral("Wayland") : QStringLiteral("Wayland (%1)").arg(wayland);
	}
	else if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal") || platform == QLatin1String("minimalegl"))
		server = QStringLiteral("none (%1 platform)").arg(platform);
	else
		server = QStringLiteral("unknown (%1 platform)").arg(platform);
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
