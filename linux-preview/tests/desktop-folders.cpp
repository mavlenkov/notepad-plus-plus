#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMenuBar>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>

namespace {
const QString fileName = QStringLiteral("отчёт #2 %20.txt");
const QString filePath = QStringLiteral("Папка #1 100%/") + fileName;
const QString left = QStringLiteral("слева.txt"), right = QStringLiteral("справа.txt");
const QString service = QStringLiteral("org.freedesktop.FileManager1");
const QString dbusPath = QStringLiteral("/org/freedesktop/FileManager1");
const bool russian = qgetenv("NPP_UI_LANGUAGE") == "russian";

QString label(const char *en, const char *ru) { return QString::fromUtf8(russian ? ru : en); }
QString plain(QString caption) { return caption.remove('&'); }
QString absolute(const QString &name) { return QDir::current().absoluteFilePath(name); }

void check(bool value, const QString &reason)
{
	if (!value)
		qFatal("Desktop folder commands: %s", qPrintable(reason));
}

template <typename Condition>
void waitFor(Condition condition, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!condition())
	{
		check(clock.elapsed() < 3500, reason);
		QEventLoop turn;
		QTimer::singleShot(10, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

class FileManager final : public QDBusVirtualObject
{
public:
	QStringList calls;
	QStringList folderCalls;
	bool reject = false;

	QString introspect(const QString &) const override
	{
		return QStringLiteral("<interface name='org.freedesktop.FileManager1'>"
			"<method name='ShowItems'><arg type='as' direction='in'/><arg type='s' direction='in'/></method>"
			"<method name='ShowFolders'><arg type='as' direction='in'/><arg type='s' direction='in'/></method>"
			"</interface>");
	}

	bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
	{
		if (message.interface() != service)
			return false;
		const bool isItems = message.member() == "ShowItems";
		const bool isFolders = message.member() == "ShowFolders";
		check(message.path() == dbusPath && (isItems || isFolders) && message.signature() == "ass",
			"expected FileManager1.ShowItems/ShowFolders with an array of URLs and a startup ID");
		const auto args = message.arguments();
		const auto uris = qdbus_cast<QStringList>(args.at(0));
		check(uris.size() == 1 && args.at(1).toString().isEmpty(), "each request passes a single target URI");
		(isFolders ? folderCalls : calls).append(uris.first());
		const auto reply = reject ? message.createErrorReply(QDBusError::Failed, "test file manager declined") : message.createReply();
		check(connection.send(reply), "reply on isolated file manager bus");
		return true;
	}
};

QAction &command(QMainWindow &window, int id)
{
	for (auto *item : window.menuBar()->findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Desktop folder commands: missing command %d", id);
}

void focus(QTabWidget &view, int index)
{
	view.window()->activateWindow();
	QApplication::processEvents();
	view.setCurrentIndex(index);
	view.currentWidget()->setFocus();
	QApplication::processEvents();
}

QMenu &context(QTabWidget &view, int index)
{
	auto *bar = view.tabBar();
	const auto p = bar->tabRect(index).center();
	QContextMenuEvent request(QContextMenuEvent::Mouse, p, bar->mapToGlobal(p));
	QApplication::sendEvent(bar, &request);
	auto *menu = view.findChild<QMenu *>("tabContext");
	check(menu && menu->isVisible() && view.currentIndex() == index, "right click activates the intended tab");
	return *menu;
}

QAction &contextCommand(QMenu &menu, int position, const QString &text)
{
	for (auto *entry : menu.actions())
		if (auto *group = entry->menu(); group && plain(group->title()) == label("Open into", "Открыть папку файла"))
		{
			// The Russian submenu and its first action have the same caption.
			auto *item = group->actions().value(position);
			check(item && !item->menu() && plain(item->text()) == text, "localized tab submenu item and position");
			return *item;
		}
	qFatal("Desktop folder commands: missing tab item %s", qPrintable(text));
}

QAction &contextCommand(QMenu &menu, bool terminal)
{
	return contextCommand(menu, terminal ? 1 : 0, terminal ? label("Open Containing Folder in cmd", "Открыть папку файла в cmd")
		: label("Open Containing Folder in Explorer", "Открыть папку файла"));
}

QAction &contextPowerShell(QMenu &menu)
{
	return contextCommand(menu, 2, label("Open Containing Folder in PowerShell", "Открыть папку файла в PowerShell"));
}

QByteArray readBytes(const QString &path)
{
	QFile file(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
QByteArray contents(ScintillaEditBase *editor)
{
	return {reinterpret_cast<const char *>(editor->send(SCI_GETCHARACTERPOINTER)), editor->send(SCI_GETLENGTH)};
}

void verify(QMainWindow &window, QTabWidget &main, QTabWidget &sub)
{
	auto &reveal = command(window, IDM_FILE_OPEN_FOLDER);
	auto &terminal = command(window, IDM_FILE_OPEN_CMD);
	auto &powerShell = command(window, IDM_FILE_OPEN_POWERSHELL);
	auto *menu = qobject_cast<QMenu *>(reveal.parent());
	check(menu && terminal.parent() == menu && powerShell.parent() == menu && menu->actions().value(0) == &reveal &&
		menu->actions().value(1) == &terminal && menu->actions().value(2) == &powerShell
		&& plain(menu->title()) == label("Open Containing Folder", "Открыть папку файла"), "first three original items under File / Open Containing Folder");
	check(plain(reveal.text()) == label("Explorer", "Открыть папку файла") && plain(terminal.text()) == label("cmd", "Открыть папку в консоли cmd")
		&& plain(powerShell.text()) == label("PowerShell", "PowerShell")
		&& reveal.shortcuts().isEmpty() && terminal.shortcuts().isEmpty() && powerShell.shortcuts().isEmpty(),
		"localized main menu labels and default shortcuts");

	const auto address = qEnvironmentVariable("NPP_TEST_FOLDER_BUS");
	// The private bus lives on a filesystem socket unique to this run — the
	// npdbus- directory is created fresh per launch. An abstract socket would
	// work too, but a path socket is verifiable and never matches the session.
	check(address.startsWith("unix:path=") && address.contains("/npdbus-")
		&& !address.contains("/run/user") && qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS") == address,
		"the application is connected only to the private test bus");
	FileManager manager;
	auto server = QDBusConnection::connectToBus(address, "test-desktop-file-manager");
	check(server.isConnected() && server.baseService() != QDBusConnection::sessionBus().baseService()
		&& server.registerVirtualObject(dbusPath, &manager) && server.registerService(service), "register the stub as a separate bus peer");

	// A registered Qt URL signal captures fallback requests without launching a desktop.
	QTextBrowser receiver;
	QList<QUrl> fallbacks;
	QObject::connect(&receiver, &QTextBrowser::anchorClicked, [&](const QUrl &url) { fallbacks.append(url); });
	QDesktopServices::setUrlHandler("file", &receiver, "anchorClicked");

	const auto source = absolute(filePath);
	const auto parent = QFileInfo(source).absolutePath();
	const auto uri = qEnvironmentVariable("NPP_TEST_FILE_URI");
	const auto disk = readBytes(source);
	auto *first = static_cast<ScintillaEditBase *>(main.widget(1));
	auto *peer = static_cast<ScintillaEditBase *>(sub.widget(0));
	check(first && peer && first->send(SCI_GETDOCPOINTER) == peer->send(SCI_GETDOCPOINTER), "two views of the same file");
	first->sends(SCI_APPENDTEXT, 7, "unsaved");
	first->send(SCI_SETSEL, 8, 2);
	peer->send(SCI_SETSEL, 2, 6);

	focus(main, 0);
	check(reveal.isEnabled() && terminal.isEnabled() && window.windowFilePath() == absolute(left), "left-hand document is active");
	reveal.trigger();
	waitFor([&] { return manager.calls.size() == 1; }, "file manager receives the main menu action");
	check(manager.calls.first() == qEnvironmentVariable("NPP_TEST_LEFT_URI"), "main menu selects the active left file");
	auto &tabMenu = context(sub, 0);
	auto &tabReveal = contextCommand(tabMenu, false);
	check(tabReveal.isEnabled() && window.windowFilePath() == source, "context menu activated its background tab in the second pane");
	tabReveal.trigger();
	tabMenu.hide();
	waitFor([&] { return manager.calls.size() == 2; }, "tab context menu reaches FileManager1");
	check(manager.calls.last() == uri && uri.contains("%23") && uri.contains("%25") && uri.contains("%20")
		&& fallbacks.isEmpty(), "the fully encoded file URI selects the item without opening the fallback folder");

	focus(main, 0);
	auto &terminalMenu = context(sub, 0);
	auto &tabTerminal = contextCommand(terminalMenu, true);
	check(tabTerminal.isEnabled() && window.windowFilePath() == source, "secondary terminal action targets the same file");
	tabTerminal.trigger();
	terminalMenu.hide();
	const auto bytes = QFile::encodeName(parent);
	const auto expectedLog = bytes + '\0' + "1" + '\0' + "--dir=" + bytes + '\0';
	waitFor([&] { return readBytes(qEnvironmentVariable("NPP_TEST_TERMINAL_LOG")) == expectedLog; },
		"terminal runs in the exact containing directory and receives it as a single argument");
	check(contextPowerShell(terminalMenu).isEnabled(), "PowerShell keeps its third position in the tab submenu");
	terminalMenu.hide();
	const auto shell = QFile::encodeName(qEnvironmentVariable("NPP_TEST_PWSH"));
	const auto expectedPowerShell = bytes + '\0' + "3" + '\0' + "--dir=" + bytes + '\0' + "--" + '\0' + shell + '\0';
	check(QFile::remove(qEnvironmentVariable("NPP_TEST_TERMINAL_LOG")), "clear the terminal recorder before PowerShell");
	powerShell.trigger();
	waitFor([&] { return readBytes(qEnvironmentVariable("NPP_TEST_TERMINAL_LOG")) == expectedPowerShell; },
		"main menu PowerShell runs pwsh in a terminal with the document directory");
	check(QFile::remove(qEnvironmentVariable("NPP_TEST_TERMINAL_LOG")), "clear the terminal recorder before the tab PowerShell action");
	auto &powerMenu = context(sub, 0);
	contextPowerShell(powerMenu).trigger();
	powerMenu.hide();
	waitFor([&] { return readBytes(qEnvironmentVariable("NPP_TEST_TERMINAL_LOG")) == expectedPowerShell; },
		"tab PowerShell forwards to the same document command");

	auto &pluginsDir = command(window, IDM_SETTING_OPENPLUGINSDIR);
	check(pluginsDir.isEnabled() && plain(pluginsDir.text()) == label("Open Plugins Folder...", "Открыть папку плагинов..."),
		"Plugins / Open Plugins Folder... is localized and enabled");
	const QString expectedPluginsDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/plugins");
	QDir(expectedPluginsDir).removeRecursively();
	check(!QFileInfo::exists(expectedPluginsDir), "user plugins directory does not exist before trigger");
	pluginsDir.trigger();
	waitFor([&] { return manager.folderCalls.size() == 1; }, "Open Plugins Folder reaches FileManager1.ShowFolders");
	check(QFileInfo(expectedPluginsDir).isDir()
		&& manager.folderCalls.last() == QUrl::fromLocalFile(expectedPluginsDir).toString(QUrl::FullyEncoded),
		"Open Plugins Folder creates the user plugins directory and passes its URI to ShowFolders");

	manager.reject = true;
	pluginsDir.trigger();
	waitFor([&] { return fallbacks.size() == 1; }, "Open Plugins Folder falls back to QDesktopServices on D-Bus error");
	check(manager.folderCalls.size() == 2 && fallbacks.last() == QUrl::fromLocalFile(expectedPluginsDir),
		"fallback opens the exact user plugins directory");
	reveal.trigger();
	waitFor([&] { return fallbacks.size() == 2; }, "a D-Bus error falls back to the containing folder");
	check(manager.calls.size() == 3 && manager.calls.last() == uri && fallbacks.last().toLocalFile() == parent, "rejected file selection opens only its parent");
	check(server.unregisterService(service), "simulate a desktop without FileManager1");
	reveal.trigger();
	waitFor([&] { return fallbacks.size() == 3; }, "an absent file manager service also reaches the fallback");
	check(fallbacks.last() == QUrl::fromLocalFile(parent) && manager.calls.size() == 3, "both fallback paths agree");
	pluginsDir.trigger();
	waitFor([&] { return fallbacks.size() == 4; }, "Open Plugins Folder also falls back when FileManager1 is absent");
	check(fallbacks.last() == QUrl::fromLocalFile(expectedPluginsDir) && manager.folderCalls.size() == 2,
		"Open Plugins Folder fallback works without FileManager1");

	const auto hold = source + ".held";
	check(QFile::rename(source, hold), "external source temporarily unavailable");
	focus(main, 0);
	focus(sub, 0);
	check(!reveal.isEnabled() && !terminal.isEnabled() && !powerShell.isEnabled(), "commands disabled for a named file that has disappeared");
	auto &missing = context(sub, 0);
	check(!contextCommand(missing, false).isEnabled() && !contextCommand(missing, true).isEnabled() && !contextPowerShell(missing).isEnabled(), "tab context actions also disabled for the missing file");
	missing.hide();
	check(QFile::rename(hold, source), "source returned with original contents");
	command(window, IDM_FILE_NEW).trigger();
	check(!reveal.isEnabled() && !terminal.isEnabled() && !powerShell.isEnabled(), "an untitled document has no containing folder");
	command(window, IDM_FILE_CLOSE).trigger();
	check(readBytes(source) == disk && contents(first) == disk + "unsaved" && contents(peer) == contents(first)
		&& peer->send(SCI_GETMODIFY), "opening external helpers preserves pending edits and on-disk bytes");
	check(first->send(SCI_GETANCHOR) == 8 && first->send(SCI_GETCURRENTPOS) == 2
		&& peer->send(SCI_GETANCHOR) == 2 && peer->send(SCI_GETCURRENTPOS) == 6, "independent selections are unchanged");
	QDesktopServices::unsetUrlHandler("file");
	check(window.close(), "normal session close after checking desktop actions");
}

void schedule()
{
	QTimer::singleShot(0, [] {
		const bool kdeTerminal = qgetenv("NPP_SESSION_TEST_STAGE") == "kde-terminal";
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready, kdeTerminal] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					auto *main = window->findChild<QTabWidget *>("mainDocumentTabs");
					auto *sub = window->findChild<QTabWidget *>("subDocumentTabs");
					if (kdeTerminal && window->windowFilePath() == absolute(filePath))
					{
						ready->stop();
						const bool power = qgetenv("NPP_TEST_TERMINAL_COMMAND") == "powershell";
						auto &terminal = command(*window, power ? IDM_FILE_OPEN_POWERSHELL : IDM_FILE_OPEN_CMD);
						check(terminal.isEnabled(), "KDE terminal command enabled on the active file");
						// The failure dialog is modal, so the trigger call only returns after it closes.
						auto dialogSeen = std::make_shared<QString>();
						auto *closer = new QTimer(window);
						QObject::connect(closer, &QTimer::timeout, [dialogSeen] {
							if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
							{
								check(box->informativeText() == QDir::current().absoluteFilePath(QStringLiteral("Папка #1 100%")),
									"the terminal failure dialog names the containing folder");
								*dialogSeen = box->text();
								box->done(QDialog::Accepted);
							}
						});
						closer->start(25);
						QTimer::singleShot(0, qApp, [&terminal] { terminal.trigger(); });
						waitFor([dialogSeen] {
							return !readBytes(qEnvironmentVariable("NPP_TEST_TERMINAL_LOG")).isEmpty() || !dialogSeen->isEmpty();
						}, "KDE launched its preferred terminal or reported the failure");
						closer->stop();
						check(window->close(), "normal close after KDE terminal launch");
					}
					else if (!kdeTerminal && main && sub && main->count() == 2 && sub->count() == 2 && sub->tabText(1) == right)
					{
						ready->stop();
						verify(*window, *main, *sub);
					}
					return;
				}
		});
		ready->start(35);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
