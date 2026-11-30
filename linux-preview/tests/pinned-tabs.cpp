#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include <QAbstractButton>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileDialog>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QSet>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

namespace {
void require(bool ok, const char *message)
{
	if (!ok)
		qFatal("Pin stage %s: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), message);
}

void xdo(const QStringList &args)
{
	require(!qgetenv("DISPLAY").isEmpty() && qgetenv("DISPLAY") == qgetenv("NPP_PIN_TEST_DISPLAY"),
		"input must be sent to the private test display");
	QProcess process;
	auto env = QProcessEnvironment::systemEnvironment();
	env.remove("LD_PRELOAD");
	process.setProcessEnvironment(env);
	process.start("xdotool", args);
	require(process.waitForFinished(5000) && process.exitCode() == 0, "xdotool input on private Xvfb");
	QCoreApplication::processEvents();
}

void moveMouse(QPoint at) { xdo({"mousemove", QString::number(at.x()), QString::number(at.y())}); }

QAction *named(QMenu &menu, const QString &text)
{
	for (auto *act : menu.actions())
	{
		if (act->text() == text)
			return act;
		if (act->menu())
			if (auto *nested = named(*act->menu(), text))
				return nested;
	}
	return nullptr;
}

struct Editor
{
	QMainWindow &window;
	QTabWidget &tabs;
	QTabBar &bar;
	QMenu &context;

	QString name(int index) const { return QFileInfo(tabs.tabToolTip(index)).fileName(); }
	int index(const QString &nameToFind) const
	{
		for (int i = 0; i < tabs.count(); ++i)
			if (name(i) == nameToFind)
				return i;
		qFatal("No tab named %s", qPrintable(nameToFind));
	}
	void order(const QStringList &expected, const char *operation = "document order")
	{
		QStringList observed;
		for (int i = 0; i < tabs.count(); ++i)
			observed.append(name(i));
		if (observed != expected)
			qFatal("Pin stage %s, %s: order %s, expected %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(),
				operation, qPrintable(observed.join(", ")), qPrintable(expected.join(", ")));
	}
	QAction &mainAction(int id)
	{
		for (auto *act : window.findChildren<QAction *>())
			if (act->data().toInt() == id && act->isEnabled())
				return *act;
		qFatal("No enabled menu command %d", id);
	}
	void select(const QString &file)
	{
		tabs.setCurrentIndex(index(file));
		QCoreApplication::processEvents();
	}
	void openContext(const QString &file)
	{
		const auto at = bar.tabRect(index(file)).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, at, bar.mapToGlobal(at));
		QApplication::sendEvent(&bar, &event);
		require(context.isVisible() && name(tabs.currentIndex()) == file, "context menu targets the requested tab");
	}
	void fromContext(const QString &file, const QString &label, bool expectIcon = false)
	{
		openContext(file);
		auto *act = named(context, label);
		if (!act || !act->isEnabled() || (expectIcon && act->icon().isNull()))
			qFatal("Context action unavailable or missing icon: %s", qPrintable(label));
		context.hide();
		act->trigger();
		QCoreApplication::processEvents();
	}
	void pinned(const QString &file, bool expected)
	{
		openContext(file);
		const auto *action = named(context, expected ? "Открепить Вкладку" : "Закрепить Вкладку");
		require(action && action->isEnabled() && action->shortcuts().isEmpty(), "localized pin state, no default shortcut");
		context.hide();
	}
	void button(const QString &file, const char *objectName)
	{
		select(file);
		auto *group = bar.tabButton(index(file), QTabBar::RightSide);
		auto *button = group ? group->findChild<QAbstractButton *>(objectName) : nullptr;
		require(button && button->isVisible() && button->isEnabled(), "visible button on the active tab");
		if (QString::fromLatin1(objectName) == QStringLiteral("tabPinButton"))
			require(button->accessibleName() == "Закрепить Вкладку" || button->accessibleName() == "Открепить Вкладку",
				"localized accessible name on the pin button");
		moveMouse(button->mapToGlobal(button->rect().center()));
		xdo({"click", "1"});
	}
	void drag(const QString &source, const QString &dest)
	{
		const auto start = bar.mapToGlobal(bar.tabRect(index(source)).center());
		const auto end = bar.mapToGlobal(bar.tabRect(index(dest)).center());
		moveMouse(start);
		xdo({"mousedown", "1"});
		for (int step = 1; step <= 6; ++step)
			moveMouse(start + (end - start) * step / 6);
		xdo({"mouseup", "1"});
	}
	QColor sample(const QString &file, bool active)
	{
		moveMouse(window.mapToGlobal(QPoint(3, window.height() - 3)));
		const auto r = bar.tabRect(index(file));
		const auto image = bar.grab(r).toImage();
		const int y = active ? 2 : r.height() - 5;
		return image.pixelColor(qRound(r.width() / 2 * image.devicePixelRatio()), qRound(y * image.devicePixelRatio()));
	}
	void answerClose(QMessageBox::ButtonRole role)
	{
		bool answered = false;
		QTimer timer;
		timer.setSingleShot(true);
		QObject::connect(&timer, &QTimer::timeout, [&] {
			auto *dlg = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			require(dlg, "unsaved unpinned document prompts before closing");
			for (auto *button : dlg->buttons())
				if (dlg->buttonRole(button) == role)
				{
					answered = true;
					button->click();
					return;
				}
			qFatal("No matching close choice");
		});
		timer.start(0);
		mainAction(IDM_FILE_CLOSEALL_BUT_PINNED).trigger();
		require(answered, "close confirmation received");
	}
	void chooseSession(int command, const QString &path)
	{
		QTimer::singleShot(0, [path] {
			auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
			require(dialog, "session file chooser");
			dialog->selectFile(QDir::current().absoluteFilePath(path));
			QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
		mainAction(command).trigger();
	}
};

const QString a = "A.txt", b = "B.txt", c = "C.txt", d = "D.txt";
const QString extra = "E.txt";
const QString pin = QStringLiteral("Закрепить Вкладку"), unpin = QStringLiteral("Открепить Вкладку");
QString colour(int id) { return id ? QStringLiteral("Применить цвет %1").arg(id) : QStringLiteral("Убрать Цвет"); }

void movesAndClose(Editor &ui)
{
	ui.fromContext(c, pin);
	ui.order({c, a, b, d});
	ui.button(d, "tabPinButton");
	ui.order({c, d, a, b});
	ui.pinned(d, true);
	ui.select(d);
	xdo({"key", "ctrl+shift+Page_Up"});
	ui.order({d, c, a, b}, "move within pinned group");
	xdo({"key", "ctrl+shift+Page_Up"});
	ui.order({d, c, a, b}, "move at start of pinned group");
	ui.pinned(d, true);
	ui.pinned(c, true);
	ui.select(c);
	xdo({"key", "ctrl+shift+Page_Down"});
	ui.order({d, c, a, b}, "keyboard at partition boundary");
	ui.drag(c, a);
	ui.order({d, c, a, b}, "drag across partition boundary");
	ui.drag(c, d);
	ui.order({c, d, a, b});
	ui.drag(b, a);
	ui.order({c, d, b, a});
	ui.select(a);
	ui.mainAction(IDM_VIEW_GOTO_START).trigger();
	ui.order({c, d, a, b});
	ui.fromContext(c, unpin);
	ui.order({d, c, a, b});
	ui.pinned(c, false);
	ui.fromContext(c, pin);
	ui.order({d, c, a, b});
	ui.select(a);
	ui.select(c);
	xdo({"key", "ctrl+w"});
	ui.order({d, a, b});
	require(ui.name(ui.tabs.currentIndex()) == a, "closing the pinned active file returns to the last visited file");
	moveMouse(ui.bar.mapToGlobal(ui.bar.tabRect(ui.index(d)).center()));
	xdo({"click", "2"});
	ui.order({a, b});
	require(ui.name(ui.tabs.currentIndex()) == a, "middle close preserves the active document");
	ui.button(b, "tabPinButton");
	ui.button(b, "tabCloseButton");
	ui.order({a});
	ui.button(a, "tabPinButton");
	ui.mainAction(IDM_FILE_CLOSEALL_BUT_PINNED).trigger();
	ui.order({a});
	ui.button(a, "tabPinButton");
	ui.mainAction(IDM_FILE_CLOSEALL_BUT_PINNED).trigger();
	ui.order({"новый 1"});
	ui.pinned("новый 1", false);
}

void groupClose(Editor &ui)
{
	ui.fromContext(a, pin);
	ui.fromContext(c, pin);
	ui.order({a, c, b, d});
	ui.select(b);
	auto *page = qobject_cast<ScintillaEditBase *>(ui.tabs.currentWidget());
	require(page, "named editor for pending edits");
	page->sends(SCI_APPENDTEXT, 7, "pending");
	ui.answerClose(QMessageBox::RejectRole);
	ui.order({a, c, b});
	require(ui.name(ui.tabs.currentIndex()) == b && ui.window.isWindowModified(), "cancel keeps pending edits and selected tab");
	ui.answerClose(QMessageBox::DestructiveRole);
	ui.order({a, c});
	ui.mainAction(IDM_FILE_CLOSEALL_BUT_PINNED).trigger();
	ui.order({a, c});
	ui.mainAction(IDM_FILE_CLOSEALL).trigger();
	ui.order({"новый 1"});
}

void colours(Editor &ui)
{
	ui.fromContext(c, pin);
	const auto baselineActive = ui.sample(c, true);
	ui.select(a);
	const auto baselineInactive = ui.sample(c, false);
	QSet<QRgb> stripes, fills;
	for (int n = 1; n <= 5; ++n)
	{
		require(!ui.mainAction(IDM_VIEW_TAB_COLOUR_NONE + n).icon().isNull(), "main menu colour icon");
		ui.fromContext(c, colour(n), true);
		stripes.insert(ui.sample(c, true).rgb());
		ui.select(a);
		fills.insert(ui.sample(c, false).rgb());
	}
	require(stripes.size() == 5 && fills.size() == 5 && !stripes.contains(baselineActive.rgb())
		&& !fills.contains(baselineInactive.rgb()), "five distinct active stripes and inactive tab fills");
	ui.fromContext(c, colour(0));
	require(ui.sample(c, true) == baselineActive, "remove restores the active tab colour");
	ui.select(a);
	require(ui.sample(c, false) == baselineInactive, "remove restores the inactive tab colour");
	ui.pinned(c, true);
}

void session(Editor &ui, const QByteArray &stage)
{
	if (stage == "pin-save")
	{
		ui.fromContext(c, pin);
		ui.fromContext(a, pin);
		ui.fromContext(c, colour(5));
		ui.fromContext(b, colour(2));
		ui.select(a);
		ui.chooseSession(IDM_FILE_SAVESESSION, "export.xml");
	}
	else if (stage == "pin-import")
		ui.chooseSession(IDM_FILE_LOADSESSION, "export.xml");
	ui.order({c, a, b});
	require(ui.name(ui.tabs.currentIndex()) == a, "active pinned file retained through session");
	ui.pinned(a, true);
	ui.pinned(c, true);
	ui.pinned(b, false);
	ui.select(a);
	const auto first = ui.sample(c, false), second = ui.sample(b, false);
	require(first != second, "individual colours stay with their respective background documents");
	QFile colours("session-colours");
	const auto pixels = first.name().toUtf8() + ' ' + second.name().toUtf8();
	if (stage == "pin-save")
		require(colours.open(QIODevice::WriteOnly) && colours.write(pixels) == pixels.size(), "record rendered colours");
	else
		require(colours.open(QIODevice::ReadOnly) && colours.readAll() == pixels, "reopened and imported colours match original pixels");
}

void mixedSession(Editor &ui, bool import)
{
	if (import)
	{
		for (const auto &file : {b, c, d})
			ui.fromContext(file, pin);
		ui.order({b, c, d, a});
		ui.fromContext(a, colour(1));
		ui.fromContext(b, colour(2));
		ui.fromContext(c, colour(3));
		ui.fromContext(d, colour(4));
		auto *original = qobject_cast<ScintillaEditBase *>(ui.tabs.widget(ui.index(b)));
		require(original, "pre-existing named editor");
		original->sends(SCI_APPENDTEXT, 5, "mixed");
		ui.chooseSession(IDM_FILE_LOADSESSION, "mixed.xml");
		require(ui.tabs.currentWidget() == original, "import retains the chosen live editor");
	}
	ui.order({d, a, extra, b, c});
	require(ui.name(ui.tabs.currentIndex()) == b && ui.window.isWindowModified(), "selected dirty document after repartition");
	ui.pinned(d, true);
	ui.pinned(a, true);
	ui.pinned(extra, true);
	ui.pinned(b, false);
	ui.pinned(c, false);
	ui.select(b);
	auto *edited = qobject_cast<ScintillaEditBase *>(ui.tabs.currentWidget());
	const auto size = edited->send(SCI_GETLENGTH);
	require(QByteArray(reinterpret_cast<const char *>(edited->send(SCI_GETCHARACTERPOINTER)), size) == "B.txt\nmixed",
		"manual import and autosession preserve the unsaved contents of the active document");
	if (import)
		ui.chooseSession(IDM_FILE_SAVESESSION, "after-import.xml");
}

void overflow(Editor &ui)
{
	ui.window.setGeometry(60, 60, 660, 500);
	QCoreApplication::processEvents();
	require(ui.tabs.count() == 18, "overflow fixture has eighteen documents");
	const auto first = ui.name(0), clean = ui.name(10), dirty = ui.name(11), toPin = ui.name(12);
	QStringList expected;
	for (int i = 0; i < ui.tabs.count(); ++i)
		expected.append(ui.name(i));
	auto *back = ui.bar.findChild<QToolButton *>("ScrollLeftButton");
	auto *forward = ui.bar.findChild<QToolButton *>("ScrollRightButton");
	require(back && forward && back->isVisible() && forward->isVisible(), "narrow tab bar shows both scroll arrows");
	const auto visible = [&](int index) {
		const QRect rect = ui.bar.tabRect(index);
		return rect.left() >= 0 && rect.right() < qMin(back->geometry().left(), forward->geometry().left());
	};
	auto clickButton = [](QAbstractButton &button) {
		const auto at = button.mapToGlobal(button.rect().center());
		moveMouse(at);
		require(QApplication::widgetAt(at) == &button, "pointer reached the visible button");
		xdo({"click", "1"});
	};
	const auto scrollTo = [&](const QString &file) {
		const auto previous = ui.tabs.currentWidget();
		for (int count = 0; !visible(ui.index(file)) && count < ui.tabs.count() + 2; ++count)
		{
			auto *arrow = ui.bar.tabRect(ui.index(file)).left() < 0 ? back : forward;
			require(arrow->isEnabled(), "target file is reachable by the scroll arrows");
			clickButton(*arrow);
		}
		require(visible(ui.index(file)) && ui.tabs.currentWidget() == previous, "manual scrolling keeps the active document");
	};
	auto backgroundButton = [&](const QString &file, const char *id) {
		require(visible(ui.index(file)) && ui.name(ui.tabs.currentIndex()) != file, "target is a visible background tab");
		auto *group = ui.bar.tabButton(ui.index(file), QTabBar::RightSide);
		auto *button = group ? group->findChild<QAbstractButton *>(id) : nullptr;
		require(button && button->isEnabled(), "tab action exists after scrolling");
		clickButton(*button);
	};

	ui.select(first);
	int last = 0;
	while (last + 1 < ui.tabs.count() && visible(last + 1))
		++last;
	require(last > 0 && last < 10, "several tabs are on screen and many are off screen");
	const auto dragged = ui.name(last);
	const auto neighbour = ui.name(last - 1);
	ui.drag(neighbour, dragged);
	require(ui.index(neighbour) == last && ui.index(dragged) == last - 1, "drag can reach the last fully visible tab");
	ui.drag(neighbour, dragged);
	ui.order(expected, "drag back within the visible strip");
	const auto rect = ui.bar.tabRect(last);
	const auto start = ui.bar.mapToGlobal(QPoint(rect.left() + 24, rect.center().y()));
	require(QApplication::widgetAt(start) == &ui.bar, "drag begins on the visible tab label");
	// The bar still receives grabbed mouse moves over its arrows and outside its visible bounds.
	auto dragTo = [&](QPoint at, const char *where) {
		moveMouse(start);
		xdo({"mousedown", "1"});
		moveMouse(start + QPoint(QApplication::startDragDistance() + 2, 0));
		moveMouse(at);
		xdo({"mouseup", "1"});
		if (ui.index(dragged) != last)
			qFatal("Overflow drag %s moved %s from %d to invisible index %d", where, qPrintable(dragged), last, ui.index(dragged));
	};
	dragTo(forward->mapToGlobal(forward->rect().center()), "over the scroll arrow");
	dragTo(ui.bar.mapToGlobal(QPoint(ui.bar.width() + 2 * rect.width(), rect.center().y())), "outside the bar");

	ui.select(dirty);
	auto *edited = qobject_cast<ScintillaEditBase *>(ui.tabs.currentWidget());
	require(edited, "background edit fixture");
	edited->sends(SCI_APPENDTEXT, 7, "pending");
	ui.select(first);
	scrollTo(clean);
	backgroundButton(clean, "tabCloseButton");
	expected.removeOne(clean);
	ui.order(expected, "close the named background tab after scrolling");
	require(ui.name(ui.tabs.currentIndex()) == first && ui.tabs.count() == 17, "closing a scrolled clean tab preserves the active file");

	scrollTo(dirty);
	bool cancelled = false;
	QTimer answer;
	QObject::connect(&answer, &QTimer::timeout, [&] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!dialog)
			return;
		require(dialog->text().contains(dirty) && ui.tabs.currentWidget() == edited, "dirty background close identifies and activates its file");
		for (auto *button : dialog->buttons())
			if (dialog->buttonRole(button) == QMessageBox::RejectRole)
			{
				cancelled = true;
				answer.stop();
				button->click();
				return;
			}
		qFatal("No cancellation button");
	});
	answer.start(10);
	backgroundButton(dirty, "tabCloseButton");
	ui.order(expected, "cancelling background close keeps the strip in order");
	require(cancelled && ui.tabs.count() == 17 && ui.window.isWindowModified(), "cancel keeps the edited file");
	scrollTo(toPin);
	backgroundButton(toPin, "tabPinButton");
	require(ui.index(toPin) == 0 && ui.name(ui.tabs.currentIndex()) == toPin && visible(0),
		"pinning the visible background file moves and reveals it at the start");
	ui.pinned(toPin, true);
	ui.select(ui.name(ui.tabs.count() - 1));
	scrollTo(first);
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	require(window, "main window");
	auto *tabs = qobject_cast<QTabWidget *>(window->centralWidget());
	auto *context = tabs ? tabs->findChild<QMenu *>("tabContext") : nullptr;
	require(context, "tab context menu");
	Editor ui{*window, *tabs, *tabs->tabBar(), *context};
	xdo({"windowfocus", "--sync", QString::number(window->winId())});
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (stage == "pin-moves")
		movesAndClose(ui);
	else if (stage == "pin-group")
		groupClose(ui);
	else if (stage == "pin-colours")
		colours(ui);
	else if (stage == "pin-mixed" || stage == "pin-mixed-reopen")
		mixedSession(ui, stage == "pin-mixed");
	else if (stage == "pin-overflow")
		overflow(ui);
	else
		session(ui, stage);
	require(window->close(), "normal exit after tab checks");
}
void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
