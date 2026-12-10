// Behavioural probe of the Shortcut Mapper inside the real editor binary.
// The harness seeds an isolated, trusted shortcuts.xml with macros, user
// commands and foreign XML; this probe drives the real modal dialogs in EN/RU,
// verifies live QAction/menu/Scintilla persistence and then a separate process
// verifies restart restoration. Nothing is simulated outside the real profile.
#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QApplication>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QtTest/QTest>
#include <QtXml/QDomDocument>
#include <cstdio>

namespace {

void check(bool passed, const char *message)
{
	if (!passed)
		qFatal("shortcut-mapper: %s", message);
}

void check(bool passed, const QString &message)
{
	if (!passed)
		qFatal("shortcut-mapper: %s", message.toUtf8().constData());
}

void pump(int ms = 30)
{
	QApplication::processEvents();
	if (ms)
		QTest::qWait(ms);
	QApplication::processEvents();
}

bool russian() { return qEnvironmentVariable("NPP_UI_LANGUAGE") == "russian"; }
QString stage() { return qEnvironmentVariable("PREVIEW_SM_STAGE"); }

QString configDir()
{
	return qEnvironmentVariable("XDG_CONFIG_HOME") + QStringLiteral("/notepad-plus-plus");
}

QString shortcutsPath() { return configDir() + QStringLiteral("/shortcuts.xml"); }

QByteArray shortcutsBytes()
{
	QFile file(shortcutsPath());
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return file.readAll();
}

QDomDocument shortcutsDom()
{
	QFile file(shortcutsPath());
	check(file.open(QIODevice::ReadOnly), "shortcuts.xml is readable");
	QDomDocument doc;
	const auto parsed = doc.setContent(&file);
	check(static_cast<bool>(parsed), "shortcuts.xml remains valid XML: " + parsed.errorMessage);
	return doc;
}

QDomElement childByAttribute(QDomElement parent, const QString &tag, const QString &attribute, const QString &value)
{
	for (auto node = parent.firstChildElement(tag); !node.isNull(); node = node.nextSiblingElement(tag))
		if (node.attribute(attribute) == value)
			return node;
	return {};
}

QDomElement xmlSection(const QString &name)
{
	return shortcutsDom().documentElement().firstChildElement(name);
}

void expectStroke(const QDomElement &node, bool ctrl, bool alt, bool shift, int key, const QString &what)
{
	check(!node.isNull(), what + " node exists");
	const auto yesNo = [](bool value) { return value ? QStringLiteral("yes") : QStringLiteral("no"); };
	check(node.attribute(QStringLiteral("Ctrl")) == yesNo(ctrl)
		&& node.attribute(QStringLiteral("Alt")) == yesNo(alt)
		&& node.attribute(QStringLiteral("Shift")) == yesNo(shift)
		&& node.attribute(QStringLiteral("Key")).toInt() == key,
		what + " stroke attributes are Ctrl=" + node.attribute(QStringLiteral("Ctrl"))
		+ " Alt=" + node.attribute(QStringLiteral("Alt")) + " Shift=" + node.attribute(QStringLiteral("Shift"))
		+ " Key=" + node.attribute(QStringLiteral("Key")));
}

void expectInternalStroke(bool ctrl, bool alt, bool shift, int key)
{
	const auto section = xmlSection(QStringLiteral("InternalCommands"));
	const auto node = childByAttribute(section, QStringLiteral("Shortcut"), QStringLiteral("id"), QString::number(IDM_EDIT_SELECTALL));
	expectStroke(node, ctrl, alt, shift, key, QStringLiteral("InternalCommands Select All"));
}

void expectMacro(const QString &name, bool present, bool ctrl = false, bool alt = false, bool shift = false, int key = 0)
{
	const auto node = childByAttribute(xmlSection(QStringLiteral("Macros")), QStringLiteral("Macro"), QStringLiteral("name"), name);
	check(node.isNull() != present, "macro XML presence of " + name);
	if (present)
	{
		expectStroke(node, ctrl, alt, shift, key, "macro " + name);
		check(node.attribute(QStringLiteral("custom")) == QStringLiteral("keep"), "custom macro attribute survives rewrite of " + name);
	}
}

void expectRun(const QString &name, bool present, bool ctrl = false, bool alt = false, bool shift = false, int key = 0)
{
	const auto node = childByAttribute(xmlSection(QStringLiteral("UserDefinedCommands")), QStringLiteral("Command"), QStringLiteral("name"), name);
	check(node.isNull() != present, "run XML presence of " + name);
	if (present)
	{
		expectStroke(node, ctrl, alt, shift, key, "run command " + name);
		check(node.attribute(QStringLiteral("custom")) == QStringLiteral("keep"), "custom run attribute survives rewrite of " + name);
		check(node.text() == QStringLiteral("/bin/echo fixture"), "run command text survives rewrite of " + name);
	}
}

void expectPlugin(bool ctrl, bool alt, bool shift, int key)
{
	const auto section = xmlSection(QStringLiteral("PluginCommands"));
	QDomElement node;
	for (auto candidate = section.firstChildElement(QStringLiteral("PluginCommand")); !candidate.isNull();
		candidate = candidate.nextSiblingElement(QStringLiteral("PluginCommand")))
		if (candidate.attribute(QStringLiteral("moduleName")).compare(QStringLiteral("xmltools"), Qt::CaseInsensitive) == 0
			&& candidate.attribute(QStringLiteral("internalID")).toInt() == 1)
			node = candidate;
	expectStroke(node, ctrl, alt, shift, key, QStringLiteral("XML Tools Pretty print"));
}

void expectScintilla(bool ctrl, bool alt, bool shift, int key)
{
	const auto section = xmlSection(QStringLiteral("ScintillaKeys"));
	QDomElement node;
	for (auto candidate = section.firstChildElement(QStringLiteral("ScintillaKey")); !candidate.isNull();
		candidate = candidate.nextSiblingElement(QStringLiteral("ScintillaKey")))
		if (candidate.attribute(QStringLiteral("ScintID")).toInt() == SCI_LINEDELETE
			&& candidate.attribute(QStringLiteral("menuCmdID")).toInt() == 0)
			node = candidate;
	expectStroke(node, ctrl, alt, shift, key, QStringLiteral("SCI_LINEDELETE"));
}

void expectForeignXml()
{
	const auto bytes = shortcutsBytes();
	check(bytes.contains("<!--root-comment-->"), "root comment survives shortcuts.xml rewrites");
	const auto doc = shortcutsDom();
	const auto root = doc.documentElement();
	check(root.attribute(QStringLiteral("foreignRoot")) == QStringLiteral("kept"), "foreign root attribute survives");
	const auto foreign = root.firstChildElement(QStringLiteral("ForeignSection"));
	check(!foreign.isNull() && foreign.attribute(QStringLiteral("keep")) == QStringLiteral("yes")
		&& foreign.firstChildElement(QStringLiteral("Nested")).attribute(QStringLiteral("answer")) == QStringLiteral("42"),
		"foreign section, nested node and attributes survive");
}

QMainWindow *mainWindow()
{
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(widget))
			return window;
	return nullptr;
}

QAction *commandAction(QMainWindow &window, int id)
{
	for (auto *candidate : window.findChildren<QAction *>())
		if (candidate->data().toInt() == id && qobject_cast<QMenu *>(candidate->parent()))
			return candidate;
	return nullptr;
}

QAction *namedAction(QMainWindow &window, const QString &text)
{
	for (auto *candidate : window.findChildren<QAction *>())
		if (candidate->text() == text)
			return candidate;
	return nullptr;
}

ScintillaEditBase &editor(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	check(tabs && tabs->currentWidget(), "document editor exists");
	return *static_cast<ScintillaEditBase *>(tabs->currentWidget());
}

template <typename T> T *control(QWidget &parent, const char *name)
{
	auto *widget = parent.findChild<T *>(QString::fromLatin1(name));
	check(widget, QStringLiteral("control %1 exists").arg(QString::fromLatin1(name)));
	return widget;
}

QDialog *visibleDialog(const char *objectName)
{
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *dialog = qobject_cast<QDialog *>(widget))
			if (dialog->objectName() == QLatin1String(objectName) && dialog->isVisible())
				return dialog;
	return nullptr;
}

QTableWidget *tableAt(QDialog &mapper, int index)
{
	auto *tabs = control<QTabWidget>(mapper, "shortcutMapperTabs");
	check(index >= 0 && index < tabs->count(), "mapper tab index valid");
	auto *table = tabs->widget(index)->findChild<QTableWidget *>();
	check(table, "mapper tab table exists");
	return table;
}

void chooseTab(QDialog &mapper, int index)
{
	control<QTabWidget>(mapper, "shortcutMapperTabs")->setCurrentIndex(index);
	pump(10);
}

void setFilter(QDialog &mapper, const QString &text)
{
	control<QLineEdit>(mapper, "shortcutMapperFilter")->setText(text);
	pump(10);
}

int findExactRow(QTableWidget &table, const QString &text, int column)
{
	for (int row = 0; row < table.rowCount(); ++row)
		if (auto *item = table.item(row, column); item && item->text() == text)
			return row;
	return -1;
}

void selectExactRow(QDialog &mapper, int tab, const QString &text, int column = 0)
{
	auto *table = tableAt(mapper, tab);
	const int row = findExactRow(*table, text, column);
	check(row >= 0, QStringLiteral("row [%1] exists in tab %2").arg(text).arg(tab));
	table->setCurrentCell(row, column);
	table->selectRow(row);
	pump(10);
}

void clickAccept(QDialog &dialog)
{
	auto *buttons = dialog.findChild<QDialogButtonBox *>();
	check(buttons, "sub-dialog button box exists");
	for (auto *button : buttons->buttons())
		if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
		{
			button->click();
			return;
		}
	qFatal("shortcut-mapper: no accept-role button");
}

void setStroke(QDialog &subdialog, bool ctrl, bool alt, bool shift, const QString &keyLabel, bool scintillaApply = false)
{
	control<QCheckBox>(subdialog, "shortcutEditCtrl")->setChecked(ctrl);
	control<QCheckBox>(subdialog, "shortcutEditAlt")->setChecked(alt);
	control<QCheckBox>(subdialog, "shortcutEditShift")->setChecked(shift);
	auto *keys = control<QComboBox>(subdialog, "shortcutEditKey");
	const int index = keys->findText(keyLabel);
	check(index >= 0, "key choice exists: " + keyLabel);
	keys->setCurrentIndex(index);
	pump(10);
	if (scintillaApply)
	{
		auto *apply = control<QPushButton>(subdialog, "shortcutEditApply");
		check(apply->isEnabled(), "Scintilla Apply is enabled for " + keyLabel);
		apply->click();
		pump(10);
	}
}

// Clicking Modify enters another nested exec(). A repeating watcher is therefore
// armed before the click; it fills and accepts the sub-dialog from inside that
// nested event loop, exactly like a user at the keyboard.
template <typename Fill>
void modifySelected(QDialog &mapper, Fill &&fill, bool expectRefusal = false)
{
	bool filled = false;
	bool warningSeen = false;
	QTimer watcher;
	watcher.setInterval(10);
	QObject::connect(&watcher, &QTimer::timeout, [&] {
		if (filled)
			return;
		auto *subdialog = visibleDialog("shortcutEditDialog");
		if (!subdialog)
			return;
		filled = true;
		fill(*subdialog);
		clickAccept(*subdialog);
	});
	QTimer refusalWatcher;
	refusalWatcher.setInterval(10);
	if (expectRefusal)
	{
		QObject::connect(&refusalWatcher, &QTimer::timeout, [&] {
			if (warningSeen)
				return;
			if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
			{
				warningSeen = true;
				box->accept();
			}
		});
		refusalWatcher.start();
	}
	watcher.start();
	control<QPushButton>(mapper, "shortcutMapperModify")->click();
	pump(120);
	watcher.stop();
	refusalWatcher.stop();
	check(filled, "Modify opened the shortcut sub-dialog");
	if (expectRefusal)
		check(warningSeen, "corrupt XML refusal warning was shown");
}

void deleteSelected(QDialog &mapper)
{
	bool answered = false;
	QTimer watcher;
	watcher.setInterval(10);
	QObject::connect(&watcher, &QTimer::timeout, [&] {
		if (answered)
			return;
		if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
		{
			auto *yes = box->button(QMessageBox::Yes);
			check(yes, "delete confirmation has Yes");
			answered = true;
			yes->click();
		}
	});
	watcher.start();
	control<QPushButton>(mapper, "shortcutMapperDelete")->click();
	pump(120);
	watcher.stop();
	check(answered, "Delete opened its confirmation");
}

void closeMapper(QDialog &mapper)
{
	control<QPushButton>(mapper, "shortcutMapperClose")->click();
	pump(50);
}

template <typename Body>
void openMapper(QMainWindow &window, Body &&body)
{
	auto *item = commandAction(window, IDM_SETTING_SHORTCUT_MAPPER);
	check(item && item->isEnabled(), "Settings > Shortcut Mapper command exists and is enabled");
	bool ran = false;
	QTimer watcher;
	watcher.setInterval(10);
	QObject::connect(&watcher, &QTimer::timeout, [&] {
		if (ran)
			return;
		auto *dialog = visibleDialog("shortcutMapperDialog");
		if (!dialog)
			return;
		ran = true;
		watcher.stop();
		body(*dialog);
	});
	watcher.start();
	item->trigger();
	pump(80);
	watcher.stop();
	check(ran, "Shortcut Mapper modal dialog opened");
	check(!visibleDialog("shortcutMapperDialog"), "Shortcut Mapper was closed at the end of its scenario");
}

QString localized(const char *english, const char *russianText)
{
	return russian() ? QString::fromUtf8(russianText) : QString::fromLatin1(english);
}

void verifyStaticUi(QDialog &mapper)
{
	check(mapper.isModal(), "mapper dialog is modal");
	check(mapper.windowTitle() == localized("Shortcut Mapper", "Управление Клавишами Быстрого Доступа"), "nativeLang dialog title");
	auto *tabs = control<QTabWidget>(mapper, "shortcutMapperTabs");
	const QStringList expectedTabs = russian()
		? QStringList{QStringLiteral("Основные"), QStringLiteral("Макросы"), QStringLiteral("Команды Запуска"), QStringLiteral("Плагины"), QStringLiteral("Scintilla")}
		: QStringList{QStringLiteral("Main menu"), QStringLiteral("Macros"), QStringLiteral("Run commands"), QStringLiteral("Plugin commands"), QStringLiteral("Scintilla commands")};
	check(tabs->count() == 5, "five mapper tabs");
	for (int i = 0; i < expectedTabs.size(); ++i)
		check(tabs->tabText(i) == expectedTabs[i], "nativeLang tab title " + tabs->tabText(i));
	check(control<QPushButton>(mapper, "shortcutMapperModify")->text() == localized("Modify", "Изменить"), "Modify button nativeLang text");
	check(control<QPushButton>(mapper, "shortcutMapperClear")->text() == localized("Clear", "Очистить"), "Clear button nativeLang text");
	check(control<QPushButton>(mapper, "shortcutMapperDelete")->text() == localized("Delete", "Удалить"), "Delete button nativeLang text");
	check(control<QPushButton>(mapper, "shortcutMapperClose")->text() == localized("Close", "За&крыть"), "Close button nativeLang text");
	check(control<QToolButton>(mapper, "shortcutMapperFilterClear")->text() == QStringLiteral("✕"), "filter clear button");
	const QStringList mainHeaders = russian()
		? QStringList{QStringLiteral("Имя"), QStringLiteral("Клавиши"), QStringLiteral("Категория")}
		: QStringList{QStringLiteral("Name"), QStringLiteral("Shortcut"), QStringLiteral("Category")};
	auto *mainTable = tableAt(mapper, 0);
	check(mainTable->columnCount() == 3, "main menu has a category column");
	for (int column = 0; column < 3; ++column)
		check(mainTable->horizontalHeaderItem(column)->text() == mainHeaders[column], "main column nativeLang title");
	auto *pluginTable = tableAt(mapper, 3);
	check(pluginTable->columnCount() == 3 && pluginTable->horizontalHeaderItem(2)->text() == localized("Plugin", "Плагины"), "plugin column nativeLang title");
	check(tableAt(mapper, 1)->columnCount() == 2 && tableAt(mapper, 2)->columnCount() == 2 && tableAt(mapper, 4)->columnCount() == 2,
		"macro/run/scintilla tabs have name+shortcut columns");
	check(mainTable->rowCount() > 300, "main menu rows are listed");
	check(tableAt(mapper, 1)->rowCount() == 3, "fixture macro rows are listed");
	check(tableAt(mapper, 2)->rowCount() == 3, "fixture run rows are listed");
	check(pluginTable->rowCount() == 5, "XML Tools plugin rows are listed");
	check(tableAt(mapper, 4)->rowCount() > 80, "Scintilla rows are listed");
}

void verifyKeyTriggeredSelectAll(QMainWindow &window)
{
	auto &page = editor(window);
	const sptr_t length = page.send(SCI_GETLENGTH);
	check(length > 0, "mapper fixture document is non-empty");
	page.send(SCI_SETSEL, 0, 0);
	window.activateWindow();
	page.setFocus();
	pump(10);
	QTest::keyClick(&window, Qt::Key_F7, Qt::KeyboardModifiers(Qt::ControlModifier | Qt::ShiftModifier));
	pump(80);
	const sptr_t start = page.send(SCI_GETSELECTIONSTART);
	const sptr_t end = page.send(SCI_GETSELECTIONEND);
	check(start == 0 && end == length, "Ctrl+Shift+F7 live shortcut triggers Select All");
	page.send(SCI_SETSEL, 0, 0);
}

void verifyLiveStateAfterMainEdits(QMainWindow &window)
{
	auto *selectAll = commandAction(window, IDM_EDIT_SELECTALL);
	check(selectAll, "Select All menu action exists");
	check(selectAll->shortcut().toString(QKeySequence::PortableText) == QStringLiteral("Ctrl+Shift+F7"),
		"Select All QAction received the live custom shortcut: " + selectAll->shortcut().toString());
	verifyKeyTriggeredSelectAll(window);

	auto *macro = namedAction(window, QStringLiteral("Macro Renamed"));
	check(macro && macro->shortcut().toString(QKeySequence::PortableText) == QStringLiteral("Ctrl+Shift+F8"),
		"renamed macro is live in the Macro menu with its custom shortcut");
	auto *macroClear = namedAction(window, QStringLiteral("Macro Clear"));
	check(macroClear && macroClear->shortcut().isEmpty(), "cleared macro remains in the menu without a shortcut");
	check(!namedAction(window, QStringLiteral("Macro Delete")), "deleted macro disappeared from the menu");

	auto *run = namedAction(window, QStringLiteral("Run Renamed"));
	check(run && run->shortcut().toString(QKeySequence::PortableText) == QStringLiteral("Ctrl+Shift+F6"),
		"renamed run command is live in the Run menu with its custom shortcut");
	auto *runClear = namedAction(window, QStringLiteral("Run Clear"));
	check(runClear && runClear->shortcut().isEmpty(), "cleared run command remains in the menu without a shortcut");
	check(!namedAction(window, QStringLiteral("Run Delete")), "deleted run command disappeared from the menu");

	auto *pretty = namedAction(window, QStringLiteral("Pretty print"));
	check(pretty && pretty->shortcut().isEmpty(), "XML Tools Pretty print was cleared live after its modified state was proven");
}

void verifyXmlAfterMainEdits()
{
	expectInternalStroke(true, false, true, 0x76); // VK_F7
	expectMacro(QStringLiteral("Macro Renamed"), true, true, false, true, 0x77); // VK_F8
	expectMacro(QStringLiteral("Macro Clear"), true, false, false, false, 0);
	expectMacro(QStringLiteral("Macro Delete"), false);
	expectRun(QStringLiteral("Run Renamed"), true, true, false, true, 0x75); // VK_F6
	expectRun(QStringLiteral("Run Clear"), true, false, false, false, 0);
	expectRun(QStringLiteral("Run Delete"), false);
	expectPlugin(false, false, false, 0);
	expectScintilla(false, false, false, 0);
	expectForeignXml();
}

void editMacrosAndRunCommands(QDialog &mapper)
{
	chooseTab(mapper, 1);
	// The filter both narrows this tab and is remembered independently of the
	// other tabs; the ✕ button restores the complete fixture list.
	setFilter(mapper, QStringLiteral("Macro Edit"));
	check(tableAt(mapper, 1)->rowCount() == 1, "filter narrows macro rows");
	control<QToolButton>(mapper, "shortcutMapperFilterClear")->click();
	pump(10);
	check(tableAt(mapper, 1)->rowCount() == 3 && control<QLineEdit>(mapper, "shortcutMapperFilter")->text().isEmpty(),
		"✕ clears the filter and restores macro rows");
	setFilter(mapper, QStringLiteral("Macro Edit"));
	selectExactRow(mapper, 1, QStringLiteral("Macro Edit"));
	auto *nameCell = tableAt(mapper, 1)->item(0, 0);
	check(nameCell && nameCell->background().color() == QColor(255, 218, 218), "cross-tab conflicting macro row is highlighted");
	const QString okText = localized("No shortcut conflicts for this item.", "Конфликта клавиш — не обнаружено.");
	const QString info = control<QLabel>(mapper, "shortcutMapperInfo")->text();
	check(info != okText && info.contains(QStringLiteral("Pretty print")), "conflict info box names the cross-tab plugin conflict");
	modifySelected(mapper, [](QDialog &subdialog) {
		auto *conflict = control<QLabel>(subdialog, "shortcutEditConflict");
		const QString expected = russian() ? QStringLiteral("!!! НАЙДЕН КОНФЛИКТ !!!") : QStringLiteral("CONFLICT FOUND!");
		check(!conflict->isHidden() && conflict->text() == expected, "sub-dialog shows the localized live conflict warning");
		control<QLineEdit>(subdialog, "shortcutEditName")->setText(QStringLiteral("Macro Renamed"));
		setStroke(subdialog, true, false, true, QStringLiteral("F8"));
		check(conflict->isHidden(), "changing to Ctrl+Shift+F8 clears the live conflict warning");
	});
	expectMacro(QStringLiteral("Macro Renamed"), true, true, false, true, 0x77);

	setFilter(mapper, QStringLiteral("Macro Clear"));
	selectExactRow(mapper, 1, QStringLiteral("Macro Clear"));
	control<QPushButton>(mapper, "shortcutMapperClear")->click();
	pump(80);
	expectMacro(QStringLiteral("Macro Clear"), true, false, false, false, 0);

	setFilter(mapper, QStringLiteral("Macro Delete"));
	selectExactRow(mapper, 1, QStringLiteral("Macro Delete"));
	deleteSelected(mapper);
	expectMacro(QStringLiteral("Macro Delete"), false);

	chooseTab(mapper, 2);
	setFilter(mapper, QStringLiteral("Run Edit"));
	selectExactRow(mapper, 2, QStringLiteral("Run Edit"));
	modifySelected(mapper, [](QDialog &subdialog) {
		control<QLineEdit>(subdialog, "shortcutEditName")->setText(QStringLiteral("Run Renamed"));
		setStroke(subdialog, true, false, true, QStringLiteral("F6"));
	});
	expectRun(QStringLiteral("Run Renamed"), true, true, false, true, 0x75);

	setFilter(mapper, QStringLiteral("Run Clear"));
	selectExactRow(mapper, 2, QStringLiteral("Run Clear"));
	control<QPushButton>(mapper, "shortcutMapperClear")->click();
	pump(80);
	expectRun(QStringLiteral("Run Clear"), true, false, false, false, 0);

	setFilter(mapper, QStringLiteral("Run Delete"));
	selectExactRow(mapper, 2, QStringLiteral("Run Delete"));
	deleteSelected(mapper);
	expectRun(QStringLiteral("Run Delete"), false);
}

void editMainMenuCommand(QDialog &mapper)
{
	chooseTab(mapper, 0);
	setFilter(mapper, QStringLiteral("Ctrl+A"));
	selectExactRow(mapper, 0, QStringLiteral("Ctrl+A"), 1);
	modifySelected(mapper, [](QDialog &subdialog) {
		check(control<QLineEdit>(subdialog, "shortcutEditName")->isReadOnly(), "main-menu command name is read-only");
		setStroke(subdialog, true, false, true, QStringLiteral("F7"));
	});
	expectInternalStroke(true, false, true, 0x76);
}

void editPluginCommand(QDialog &mapper, QMainWindow &window)
{
	chooseTab(mapper, 3);
	setFilter(mapper, QStringLiteral("Pretty print"));
	selectExactRow(mapper, 3, QStringLiteral("Pretty print"));
	modifySelected(mapper, [](QDialog &subdialog) {
		setStroke(subdialog, true, true, true, QStringLiteral("F9"));
	});
	expectPlugin(true, true, true, 0x78);
	auto *pretty = namedAction(window, QStringLiteral("Pretty print"));
	check(pretty && pretty->shortcut().toString(QKeySequence::PortableText) == QStringLiteral("Ctrl+Alt+Shift+F9"),
		"XML Tools Pretty print QAction received its modified shortcut live");
	selectExactRow(mapper, 3, QStringLiteral("Pretty print"));
	control<QPushButton>(mapper, "shortcutMapperClear")->click();
	pump(80);
	expectPlugin(false, false, false, 0);
	check(pretty->shortcut().isEmpty(), "XML Tools Pretty print Clear removes the live QAction shortcut");
}

void editScintillaCommand(QDialog &mapper)
{
	chooseTab(mapper, 4);
	setFilter(mapper, QStringLiteral("SCI_LINEDELETE"));
	selectExactRow(mapper, 4, QStringLiteral("SCI_LINEDELETE"));
	modifySelected(mapper, [](QDialog &subdialog) {
		check(control<QListWidget>(subdialog, "shortcutEditKeyList")->count() == 1, "Scintilla sub-dialog lists its current key");
		setStroke(subdialog, true, false, true, QStringLiteral("U"), true);
	});
	expectScintilla(true, false, true, int('U'));
	selectExactRow(mapper, 4, QStringLiteral("SCI_LINEDELETE"));
	control<QPushButton>(mapper, "shortcutMapperClear")->click();
	pump(80);
	expectScintilla(false, false, false, 0);
}

void mainStage()
{
	auto *window = mainWindow();
	check(window, "main window exists");
	check(namedAction(*window, QStringLiteral("Macro Edit")), "fixture macro loaded into the menu");
	check(namedAction(*window, QStringLiteral("Run Edit")), "fixture run command loaded into the menu");
	check(namedAction(*window, QStringLiteral("Pretty print")), "XML Tools plugin loaded");
	openMapper(*window, [&](QDialog &mapper) {
		verifyStaticUi(mapper);
		editMacrosAndRunCommands(mapper);
		editMainMenuCommand(mapper);
		editPluginCommand(mapper, *window);
		editScintillaCommand(mapper);
		closeMapper(mapper);
	});
	verifyLiveStateAfterMainEdits(*window);
	verifyXmlAfterMainEdits();
	std::printf("PASS %s shortcut mapper main-stage UI, live bindings, XML persistence and foreign-node preservation\n",
		russian() ? "Russian" : "English");
	qApp->quit();
}

void restartStage()
{
	auto *window = mainWindow();
	check(window, "main window exists after restart");
	auto *selectAll = commandAction(*window, IDM_EDIT_SELECTALL);
	check(selectAll && selectAll->shortcut().toString(QKeySequence::PortableText) == QStringLiteral("Ctrl+Shift+F7"),
		"Select All custom shortcut was restored after the real process restart");
	verifyKeyTriggeredSelectAll(*window);
	check(namedAction(*window, QStringLiteral("Macro Renamed")), "renamed macro restored after restart");
	check(!namedAction(*window, QStringLiteral("Macro Delete")), "deleted macro stayed deleted after restart");
	check(namedAction(*window, QStringLiteral("Run Renamed")), "renamed run command restored after restart");
	check(!namedAction(*window, QStringLiteral("Run Delete")), "deleted run command stayed deleted after restart");

	openMapper(*window, [&](QDialog &mapper) {
		chooseTab(mapper, 0);
		setFilter(mapper, QStringLiteral("Ctrl+Shift+F7"));
		selectExactRow(mapper, 0, QStringLiteral("Ctrl+Shift+F7"), 1);
		control<QPushButton>(mapper, "shortcutMapperClear")->click();
		pump(80);
		closeMapper(mapper);
	});
	check(selectAll->shortcut().isEmpty(), "Clear on the restored main-menu binding removes the live QAction shortcut");
	expectInternalStroke(false, false, false, 0);
	std::printf("PASS %s shortcut mapper restart restoration and Clear persistence\n", russian() ? "Russian" : "English");
	qApp->quit();
}

void corruptStage()
{
	auto *window = mainWindow();
	check(window, "main window exists for corrupt XML stage");
	const QByteArray before = shortcutsBytes();
	check(before == "<<< broken xml not a document", "corrupt fixture is in place");
	openMapper(*window, [&](QDialog &mapper) {
		chooseTab(mapper, 0);
		setFilter(mapper, QStringLiteral("Ctrl+A"));
		selectExactRow(mapper, 0, QStringLiteral("Ctrl+A"), 1);
		modifySelected(mapper, [](QDialog &subdialog) {
			setStroke(subdialog, true, false, true, QStringLiteral("F7"));
		}, true);
		closeMapper(mapper);
	});
	check(shortcutsBytes() == before, "corrupt shortcuts.xml bytes remain byte-for-byte identical after the refused edit");
	std::printf("PASS %s shortcut mapper corrupt-file refusal without overwrite\n", russian() ? "Russian" : "English");
	qApp->quit();
}

void schedule()
{
	QTimer::singleShot(50, [] {
		pump(50);
		const QString mode = stage();
		if (mode == QStringLiteral("main"))
			mainStage();
		else if (mode == QStringLiteral("restart"))
			restartStage();
		else if (mode == QStringLiteral("corrupt"))
			corruptStage();
		else
			qFatal("shortcut-mapper: unknown PREVIEW_SM_STAGE [%s]", qPrintable(mode));
	});
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(schedule)
