// Behavioural probe of User Defined Languages inside the real editor binary.
// It uses the isolated profile prepared by documents.sh: real UDL XML files,
// the real Language menu, the Lexilla user lexer, Define your language, and
// the shipped Function List overrideMap associations. No code under
// scintilla/, lexilla/ or PowerEditor/ is modified for the probe.
#include "menuCmdID.h"
#include "languages.h"
#include "user-defined-languages.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QMessageBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QComboBox>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <algorithm>
#include <cstdio>
#include <vector>

namespace {
void need(bool value, const char *message) { if (!value) qFatal("UDL: %s", message); }
void settle(int ms = 120) { QTest::qWait(ms); QApplication::processEvents(); }

QByteArray bytes(ScintillaEditBase &editor)
{
	const auto length = editor.send(SCI_GETLENGTH);
	QByteArray out(static_cast<int>(length) + 1, '\0');
	editor.send(SCI_GETTEXT, length + 1, reinterpret_cast<sptr_t>(out.data()));
	out.chop(1);
	return out;
}

QMainWindow *mainWindow()
{
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(widget))
			return window;
	return nullptr;
}

QAction *udlAction(QMainWindow &window, const QString &name)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->text() == name)
			return action;
	return nullptr;
}

QJsonObject treeShape(QTreeWidget &tree)
{
	QJsonObject result;
	QJsonArray leaves, nodes;
	auto *root = tree.topLevelItem(0);
	if (!root)
		return result;
	result.insert(QStringLiteral("root"), root->text(0));
	for (int i = 0; i < root->childCount(); ++i)
	{
		auto *child = root->child(i);
		if (child->childCount())
		{
			QJsonObject node;
			node.insert(QStringLiteral("name"), child->text(0));
			QJsonArray nodeLeaves;
			for (int j = 0; j < child->childCount(); ++j)
				nodeLeaves.append(child->child(j)->text(0));
			node.insert(QStringLiteral("leaves"), nodeLeaves);
			nodes.append(node);
		}
		else
			leaves.append(child->text(0));
	}
	result.insert(QStringLiteral("leaves"), leaves);
	result.insert(QStringLiteral("nodes"), nodes);
	return result;
}

QJsonObject normalized(QJsonObject object)
{
	auto cleanText = [](QString text) { text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")); return text; };
	auto cleanLeaves = [&](QJsonArray leaves) {
		QJsonArray out;
		for (const auto &leaf : leaves) out.append(cleanText(leaf.toString()));
		return out;
	};
	object.insert(QStringLiteral("leaves"), cleanLeaves(object.value(QStringLiteral("leaves")).toArray()));
	QJsonArray nodes = object.value(QStringLiteral("nodes")).toArray();
	for (int i = 0; i < nodes.size(); ++i)
	{
		auto node = nodes[i].toObject();
		node.insert(QStringLiteral("leaves"), cleanLeaves(node.value(QStringLiteral("leaves")).toArray()));
		node.insert(QStringLiteral("name"), cleanText(node.value(QStringLiteral("name")).toString()));
		nodes[i] = node;
	}
	std::vector<QJsonObject> ordered;
	for (const auto &node : nodes) ordered.push_back(node.toObject());
	std::sort(ordered.begin(), ordered.end(), [](const QJsonObject &a, const QJsonObject &b) {
		return a.value(QStringLiteral("name")).toString() < b.value(QStringLiteral("name")).toString();
	});
	QJsonArray outNodes;
	for (const auto &node : ordered) outNodes.append(node);
	object.insert(QStringLiteral("nodes"), outNodes);
	for (const auto &key : {QStringLiteral("nodes"), QStringLiteral("leaves")})
		if (object.value(key).toArray().isEmpty()) object.remove(key);
	return object;
}

void checkFunctionList(QMainWindow &window)
{
	QDockWidget *dock = nullptr;
	for (auto *candidate : window.findChildren<QDockWidget *>())
		if (candidate->objectName() == QStringLiteral("functionList")) dock = candidate;
	need(dock, "function list dock");
	dock->show();
	if (auto *reload = dock->findChild<QAction *>(QStringLiteral("functionListReload"))) reload->trigger();
	settle(450);
	auto *tree = dock->findChild<QTreeWidget *>(QStringLiteral("functionListTree"));
	need(tree, "function list tree");
	need(tree->topLevelItemCount() == 1, "function root");
	const QString expectedPath = QString::fromUtf8(qgetenv("PREVIEW_UDL_EXPECTED"));
	need(!expectedPath.isEmpty(), "expected fixture path");
	QFile file(expectedPath);
	need(file.open(QIODevice::ReadOnly), "expected fixture opens");
	const auto expected = QJsonDocument::fromJson(file.readAll()).object();
	const auto actual = normalized(treeShape(*tree));
	if (actual != normalized(expected))
		qFatal("UDL Function List mismatch\nactual:   %s\nexpected: %s",
			QJsonDocument(actual).toJson(QJsonDocument::Compact).constData(),
			QJsonDocument(normalized(expected)).toJson(QJsonDocument::Compact).constData());
}

void finish(ScintillaEditBase *editor)
{
	if (editor)
	{
		while (editor->send(SCI_CANUNDO)) editor->send(SCI_UNDO);
		editor->send(SCI_SETSAVEPOINT);
	}
	qApp->quit();
}

void lexerStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	auto *action = udlAction(*window, QStringLiteral("regexGlobalTest"));
	need(action, "dynamic menu item");
	const int lang = action->data().toInt();
	need(lang > IDM_LANG_USER && lang < IDM_LANG_USER_LIMIT, "dynamic command range");
	need(action->isChecked(), "extension detection checked menu item");
	const auto text = bytes(*editor);
	const int keyword = text.indexOf("alpha"), comment = text.indexOf("note"), delimiter = text.indexOf("inner");
	need(keyword >= 0 && editor->send(SCI_GETSTYLEINDEXAT, keyword) == SCE_USER_STYLE_KEYWORD1, "keyword token style");
	need(comment >= 0 && editor->send(SCI_GETSTYLEINDEXAT, comment) == SCE_USER_STYLE_COMMENTLINE, "comment token style");
	need(delimiter >= 0 && editor->send(SCI_GETSTYLEINDEXAT, delimiter) == SCE_USER_STYLE_DELIMITER1, "delimiter token style");
	need(editor->send(SCI_STYLEGETFORE, SCE_USER_STYLE_KEYWORD1) == 0x0000ff, "XML keyword colour");
	// Manual selection of the same real menu entry must never rewrite bytes or
	// consume undo. The appended word is then undone before the process exits,
	// avoiding a close confirmation while still proving preservation.
	const auto before = bytes(*editor);
	editor->sends(SCI_APPENDTEXT, 4, "more");
	const auto dirty = bytes(*editor);
	action->trigger(); settle();
	need(bytes(*editor) == dirty && editor->send(SCI_CANUNDO), "manual switch changed bytes or undo");
	editor->send(SCI_UNDO);
	need(bytes(*editor) == before, "undo did not restore exact bytes");
	// Clone to the second view: the shared Scintilla document keeps the same
	// user lexer and token styles in both editor surfaces.
	for (auto *candidate : window->findChildren<QAction *>())
		if (candidate->data().toInt() == IDM_VIEW_CLONE_TO_ANOTHER_VIEW) { candidate->trigger(); break; }
	settle(250);
	int styledViews = 0;
	for (auto *view : window->findChildren<ScintillaEditBase *>())
		if (view->send(SCI_GETLENGTH) == editor->send(SCI_GETLENGTH) && keyword >= 0 && view->send(SCI_GETSTYLEINDEXAT, keyword) == SCE_USER_STYLE_KEYWORD1)
			++styledViews;
	need(styledViews >= 2, "clone view lost UDL highlighting");
	std::puts("PASS UDL extension detection, dynamic menu, clone views and LexUser token styles");
	finish(editor);
}

void functionStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	const QString name = QString::fromUtf8(qgetenv("PREVIEW_UDL_NAME"));
	auto *action = udlAction(*window, name);
	need(action, "dynamic menu item for command-line UDL");
	need(action->isChecked(), "-udl selection checked menu item");
	checkFunctionList(*window);
	need(!editor->send(SCI_GETMODIFY), "function parse modified document");
	std::puts("PASS UDL command-line selection and exact Function List fixture");
	finish(editor);
}

void restartStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	auto *action = udlAction(*window, QStringLiteral("regexGlobalTest"));
	need(action && action->isChecked(), "edited UDL extension was not selected after restart");
	const auto text = bytes(*editor);
	const int keyword = text.indexOf("alpha");
	need(keyword >= 0 && editor->send(SCI_GETSTYLEINDEXAT, keyword) == SCE_USER_STYLE_KEYWORD1, "edited UDL keyword not styled after restart");
	need(editor->send(SCI_STYLEGETFORE, SCE_USER_STYLE_KEYWORD1) == 0x00ff00, "edited XML keyword colour not active after restart");
	const auto *def = NppUdl::Store::instance().byName(QStringLiteral("regexGlobalTest"));
	need(def && def->extensions.contains(QStringLiteral("rgx")) && def->keywords[SCE_USER_KWLIST_KEYWORDS1].contains(QStringLiteral("gamma")), "edited fields missing after restart");
	std::puts("PASS UDL real edit persists through process restart");
	finish(editor);
}

void editorStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	auto &store = NppUdl::Store::instance();
	// Store-level destructive boundary: a duplicate is a hard refusal before any write.
	const auto *existing = store.byName(QStringLiteral("regexGlobalTest"));
	need(existing, "regexGlobalTest store entry");
	NppUdl::Definition duplicate = *existing;
	QString error;
	need(!store.add(duplicate, &error), "duplicate add accepted");
	// Real GUI route: open Define your language, edit keyword/extension fields,
	// edit a style cell and close. exec() is modal, so the interaction itself is
	// scheduled before the menu action is triggered.
	QTimer::singleShot(250, [] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		need(dialog && dialog->objectName() == QStringLiteral("userDefineDialog"), "define dialog did not open");
		need(dialog->findChild<QTabWidget *>(QStringLiteral("udlTabs")), "keyword/style tabs missing");
		auto *styleTable = dialog->findChild<QTableWidget *>(QStringLiteral("udlStyleTable"));
		need(styleTable, "style table missing");
		auto *combo = dialog->findChild<QComboBox *>(QStringLiteral("udlLanguageCombo"));
		need(combo, "language combo missing");
		const int row = combo->findText(QStringLiteral("regexGlobalTest"));
		need(row >= 0, "regexGlobalTest row missing");
		combo->setCurrentIndex(row);
		auto *keywords = dialog->findChild<QLineEdit *>(QStringLiteral("udlKeywords1"));
		auto *extensions = dialog->findChild<QLineEdit *>(QStringLiteral("udlExtensions"));
		auto *close = dialog->findChild<QPushButton *>(QStringLiteral("udlClose"));
		need(keywords && extensions && close, "dialog controls missing");
		keywords->setText(QStringLiteral("alpha beta gamma"));
		if (styleTable->item(SCE_USER_STYLE_KEYWORD1, 0)) styleTable->item(SCE_USER_STYLE_KEYWORD1, 0)->setText(QStringLiteral("00FF00"));
		extensions->setText(QStringLiteral("rgt rgx"));
		close->click();
	});
	for (auto *action : window->findChildren<QAction *>())
		if (action->data().toInt() == IDM_LANG_USER_DLG) { action->trigger(); break; }
	settle(150);
	const auto *edited = store.byName(QStringLiteral("regexGlobalTest"));
	need(edited && edited->extensions.contains(QStringLiteral("rgx")), "dialog close did not save fields");
	need(edited && edited->styles[SCE_USER_STYLE_KEYWORD1].foreground == NppUdl::colour(QStringLiteral("00FF00")), "dialog close did not save style colour");
	QFile separateFile(edited->sourcePath);
	need(separateFile.open(QIODevice::ReadOnly), "edited separate XML unreadable");
	const QByteArray mergedXml = separateFile.readAll();
	need(mergedXml.contains("rootKeep=") && mergedXml.contains("root-comment") && mergedXml.contains("ForeignRoot") &&
		mergedXml.contains("inside-language-comment") && mergedXml.contains("ForeignInLang") && mergedXml.contains("nested value="),
		"real edit dropped foreign XML nodes or comments");
	auto *action = udlAction(*window, QStringLiteral("regexGlobalTest"));
	need(action && action->isChecked(), "menu did not retain active UDL after dialog edit");
	// Import/export is a real XML round trip: the exported file is read back
	// after restart-equivalent Store::reload, and the shipped preinstalled
	// markdown definition exercises the upstream 2.1 format including comments.
	const int regexIndex = store.indexOfName(QStringLiteral("regexGlobalTest"));
	need(store.exportDefinition(regexIndex, QStringLiteral("udl-roundtrip.xml"), &error), qPrintable("export failed: " + error));
	QFile roundtrip(QStringLiteral("udl-roundtrip.xml"));
	need(roundtrip.open(QIODevice::ReadOnly), "roundtrip export unreadable");
	QString exported = QString::fromUtf8(roundtrip.readAll());
	roundtrip.close();
	exported.replace(QStringLiteral("name=\"regexGlobalTest\""), QStringLiteral("name=\"regexRoundtrip\""));
	exported.replace(QStringLiteral("ext=\"rgt rgx\""), QStringLiteral("ext=\"rrt\""));
	need(QFile::remove(QStringLiteral("udl-roundtrip-import.xml")) || !QFile::exists(QStringLiteral("udl-roundtrip-import.xml")), "roundtrip cleanup");
	QFile importCopy(QStringLiteral("udl-roundtrip-import.xml"));
	need(importCopy.open(QIODevice::WriteOnly), "roundtrip import copy unwritable");
	importCopy.write(exported.toUtf8()); importCopy.close();
	int added = 0;
	need(store.importFile(QStringLiteral("udl-roundtrip-import.xml"), &added, &error) && added == 1, qPrintable("roundtrip import failed: " + error));
	need(store.importFile(QStringLiteral("markdown-import.xml"), &added, &error) && added == 1, qPrintable("markdown import failed: " + error));
	store.reload();
	need(store.byName(QStringLiteral("regexRoundtrip")) && store.byName(QStringLiteral("Markdown (preinstalled)")), "imported definitions missing after reload");
	std::puts("PASS UDL Define dialog live edit, menu refresh, duplicate refusal and XML round trip");
	finish(editor);
}

void safetyStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	auto &store = NppUdl::Store::instance();
	const QByteArray kind = qgetenv("PREVIEW_UDL_SAFETY");
	auto readFile = [](const QString &path) {
		QFile file(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	};
	const QString defaultPath = store.defaultPath();
	const QByteArray before = readFile(defaultPath);
	NppUdl::Definition def;
	def.name = QStringLiteral("SafetyProbe");
	def.extensions = QStringLiteral("sfp");
	def.keywords[SCE_USER_KWLIST_KEYWORDS1] = QStringLiteral("alpha");
	QString error;
	if (kind == "malformed")
	{
		need(!store.add(def, &error), "malformed default XML was overwritten by add");
		need(readFile(defaultPath) == before, "malformed default XML bytes changed");
		int added = 0;
		need(!store.importFile(QStringLiteral("invalid-import.xml"), &added, &error) && added == 0, "invalid import partially applied");
		need(readFile(defaultPath) == before, "invalid import changed malformed XML");
	}
	else if (kind == "nowrite")
	{
		need(!store.add(def, &error), "unwritable default XML accepted add");
		need(store.indexOfName(def.name) < 0, "failed write left language in memory");
		need(readFile(defaultPath) == before, "unwritable target bytes changed");
	}
	else
		need(false, "unknown safety kind");
	std::puts("PASS UDL destructive XML safety");
	finish(editor);
}

QByteArray fileBytes(const QString &path)
{
	QFile file(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void triggerUdlDialog(QMainWindow &window)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == IDM_LANG_USER_DLG) { action->trigger(); return; }
	need(false, "UDL dialog command missing");
}

void selectUdl(QDialog *dialog, const QString &name)
{
	need(dialog && dialog->objectName() == QStringLiteral("userDefineDialog"), "define dialog did not open");
	auto *combo = dialog->findChild<QComboBox *>(QStringLiteral("udlLanguageCombo"));
	need(combo, "language combo missing");
	const int row = combo->findText(name);
	need(row >= 0, "language row missing");
	combo->setCurrentIndex(row);
}

void preservationStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	auto &store = NppUdl::Store::instance();
	const QString defaultPath = store.defaultPath();
	const QString separatePath = store.byName(QStringLiteral("regexGlobalTest"))->sourcePath;
	const QString sparsePath = store.byName(QStringLiteral("Sparse"))->sourcePath;
	const QByteArray defaultBefore = fileBytes(defaultPath), separateBefore = fileBytes(separatePath), sparseBefore = fileBytes(sparsePath);
	need(defaultBefore.contains("ForeignRoot") && separateBefore.contains("ForeignInLang"), "foreign fixture missing");

	// Open + Close with no edits: byte-for-byte no write at all. Sparse first
	// proves that absent optional style nodes do not count as a synthetic edit.
	for (const QString &name : {QStringLiteral("Sparse"), QStringLiteral("regexGlobalTest")})
	{
		QTimer::singleShot(250, [name] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			selectUdl(dialog, name);
			dialog->findChild<QPushButton *>(QStringLiteral("udlClose"))->click();
		});
		triggerUdlDialog(*window);
		settle(150);
	}
	need(fileBytes(defaultPath) == defaultBefore && fileBytes(separatePath) == separateBefore && fileBytes(sparsePath) == sparseBefore, "unchanged close rewrote profile");

	// Export + cancel before any filename is accepted: still no profile write.
	QTimer::singleShot(250, [] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		selectUdl(dialog, QStringLiteral("regexGlobalTest"));
		auto *save = dialog->findChild<QPushButton *>(QStringLiteral("udlSaveAs"));
		need(save, "export button missing");
		QTimer::singleShot(250, [] {
			if (auto *fileDialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()))
				fileDialog->reject();
			else if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()); modal && modal->objectName() != QStringLiteral("userDefineDialog"))
				modal->reject();
		});
		save->click();
		dialog->findChild<QPushButton *>(QStringLiteral("udlClose"))->click();
	});
	triggerUdlDialog(*window);
	settle(250);
	need(fileBytes(defaultPath) == defaultBefore && fileBytes(separatePath) == separateBefore, "cancelled export rewrote profile");

	// A valid external insertion while this dialog is dirty is a freshness
	// conflict: explicit refusal, foreign bytes intact, user input still present.
	QTimer::singleShot(250, [defaultPath] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		selectUdl(dialog, QStringLiteral("DefaultLang"));
		auto *keywords = dialog->findChild<QLineEdit *>(QStringLiteral("udlKeywords1"));
		need(keywords, "keywords field missing");
		keywords->setText(QStringLiteral("stale-input-token"));
		QString xml = QString::fromUtf8(fileBytes(defaultPath));
		xml.replace(QStringLiteral("</NotepadPlus>"), QStringLiteral("<UserLang name=\"ExternalNew\" ext=\"exn\" udlVersion=\"2.1\"><Settings><Global /></Settings><KeywordLists /><Styles /></UserLang></NotepadPlus>"));
		QFile out(defaultPath); need(out.open(QIODevice::WriteOnly), "external write fixture failed");
		out.write(xml.toUtf8()); out.close();
		QTimer::singleShot(350, [dialog, keywords] {
			if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
				box->accept();
			QApplication::processEvents();
			need(QApplication::activeModalWidget() == dialog, "freshness failure did not keep editor dialog open");
			need(keywords->text() == QStringLiteral("stale-input-token"), "freshness failure discarded user input");
			dialog->reject();
		});
		dialog->findChild<QPushButton *>(QStringLiteral("udlClose"))->click();
	});
	triggerUdlDialog(*window);
	settle(250);
	const QByteArray externallyKept = fileBytes(defaultPath);
	need(externallyKept.contains("ExternalNew") && !externallyKept.contains("stale-input-token"), "external edit was overwritten or stale input committed");
	need(externallyKept.contains("ForeignRoot") && externallyKept.contains("root-comment"), "foreign default XML lost in freshness refusal");
	std::puts("PASS UDL XML preservation: unchanged close, cancelled export and external freshness refusal");
	finish(editor);
}

void writeMarker(const QString &path)
{
	QFile file(path); need(file.open(QIODevice::WriteOnly), "sync marker write failed"); file.write("1");
}
bool waitMarker(const QString &path, int timeoutMs)
{
	for (int elapsed = 0; elapsed < timeoutMs; elapsed += 100)
	{
		if (QFile::exists(path)) return true;
		QTest::qWait(100); QApplication::processEvents();
	}
	return false;
}

void operationSafetyStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	auto &store = NppUdl::Store::instance();
	const QString defaultPath = store.defaultPath();
	const QByteArray original = fileBytes(defaultPath);
	// Make a valid external edit after this process loaded the profile. Every
	// mutating Store route using that file must fail closed and byte-preserve it.
	QString external = QString::fromUtf8(original);
	external.replace(QStringLiteral("</NotepadPlus>"), QStringLiteral("<UserLang name=\"ExternalOperation\" ext=\"exo\" udlVersion=\"2.1\"><Settings><Global /></Settings><KeywordLists /><Styles /></UserLang></NotepadPlus>"));
	{
		QFile out(defaultPath); need(out.open(QIODevice::WriteOnly), "external fixture write failed");
		out.write(external.toUtf8());
	}
	const QByteArray externalBytes = fileBytes(defaultPath);
	QString error;
	NppUdl::Definition added;
	added.name = QStringLiteral("AddConflict");
	added.extensions = QStringLiteral("adc");
	need(!store.add(added, &error), "add overwrote externally changed XML");
	need(fileBytes(defaultPath) == externalBytes, "add changed bytes despite refusal");
	const int index = store.indexOfName(QStringLiteral("DefaultLang"));
	need(index >= 0, "DefaultLang missing");
	auto replacement = *store.at(index);
	replacement.name = QStringLiteral("RenamedConflict");
	need(!store.replace(index, replacement, &error), "rename overwrote externally changed XML");
	need(fileBytes(defaultPath) == externalBytes, "rename changed bytes despite refusal");
	need(!store.remove(index, &error), "remove overwrote externally changed XML");
	need(fileBytes(defaultPath) == externalBytes, "remove changed bytes despite refusal");
	int addedCount = 0;
	need(!store.importFile(QStringLiteral("markdown-import.xml"), &addedCount, &error), "import overwrote externally changed XML");
	need(fileBytes(defaultPath) == externalBytes, "import changed bytes despite refusal");
	need(externalBytes.contains("ForeignRoot") && externalBytes.contains("root-comment") && externalBytes.contains("ExternalOperation"), "operation refusals lost foreign or external data");
	std::puts("PASS UDL create/rename/remove/import freshness refusals");
	finish(editor);
}

void concurrentStage()
{
	auto *window = mainWindow(); need(window, "window");
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs")); need(tabs && tabs->count(), "tabs");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget()); need(editor, "editor");
	const QString sync = QString::fromUtf8(qgetenv("PREVIEW_UDL_SYNC"));
	const QByteArray role = qgetenv("PREVIEW_UDL_ROLE");
	const QString token = role == "a" ? QStringLiteral("process-alpha-token") : QStringLiteral("process-beta-token");
	QTimer::singleShot(300, [role, sync, token] {
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		selectUdl(dialog, QStringLiteral("DefaultLang"));
		auto *keywords = dialog->findChild<QLineEdit *>(QStringLiteral("udlKeywords1"));
		keywords->setText(token);
		if (role == "a")
		{
			writeMarker(sync + QStringLiteral("/a-ready"));
			need(waitMarker(sync + QStringLiteral("/b-done"), 15000), "second UDL process did not commit");
			QTimer::singleShot(350, [dialog] {
				if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) box->accept();
				QApplication::processEvents();
				QTimer::singleShot(150, [dialog] { dialog->reject(); });
			});
		}
		else
		{
			need(waitMarker(sync + QStringLiteral("/a-ready"), 15000), "first UDL process did not become ready");
		}
		dialog->findChild<QPushButton *>(QStringLiteral("udlClose"))->click();
		if (role == "b")
			writeMarker(sync + QStringLiteral("/b-done"));
	});
	triggerUdlDialog(*window);
	settle(300);
	if (role == "a")
	{
		const QByteArray xml = fileBytes(NppUdl::Store::instance().defaultPath());
		need(xml.contains("process-beta-token") && !xml.contains("process-alpha-token"), "stale concurrent process overwrote accepted edit");
		std::puts("PASS concurrent UDL stale writer refusal");
	}
	else
	{
		need(fileBytes(NppUdl::Store::instance().defaultPath()).contains("process-beta-token"), "first concurrent process did not save normal edit");
		std::puts("PASS concurrent UDL first writer save");
	}
	finish(editor);
}

void stage()
{
	const QByteArray mode = qgetenv("PREVIEW_UDL_MODE");
	if (mode == "function") functionStage();
	else if (mode == "editor") editorStage();
	else if (mode == "restart") restartStage();
	else if (mode == "safety") safetyStage();
	else if (mode == "preservation") preservationStage();
	else if (mode == "concurrent") concurrentStage();
	else if (mode == "operation-safety") operationSafetyStage();
	else lexerStage();
}
void schedule() { QTimer::singleShot(500, [] { stage(); }); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
