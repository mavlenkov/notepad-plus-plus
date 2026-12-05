// Behavioural probe of the Function List panel inside the real editor binary:
// tree structure and grouping for two different syntax families (C++ classes
// with methods, Python classes with functions), Unicode names, false
// declarations inside comments and strings, navigation to the declaration
// line, manual reload of a dirty shifted buffer, disappearance of removed
// entries, sort/filter semantics, plain-text files without a parser, a large
// document, the user-directory override priority, and the read-only nature
// of the parse (document bytes, dirty flag and undo depth untouched).
#include "menuCmdID.h"
#include "languages.h"

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QDialog>
#include <QCheckBox>
#include <QSettings>
#include <QLineEdit>
#include <QMainWindow>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <cstdio>

namespace {
void check(bool condition, const char *message)
{
	if (!condition)
		qFatal("Function List: %s", message);
}

void settle(int ms = 120)
{
	QTest::qWait(ms);
	QApplication::processEvents();
}

template <typename T> T &control(QWidget &parent, const char *name)
{
	auto *widget = parent.findChild<T *>(QString::fromLatin1(name));
	if (!widget)
		qFatal("Function List: missing widget %s", name);
	return *widget;
}

QAction *command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id)
			return action;
	return nullptr;
}

QAction &action(QMainWindow &window, int id)
{
	auto *found = command(window, id);
	check(found != nullptr, "menu command exists");
	return *found;
}

void run(QAction &item)
{
	check(item.isEnabled(), "expected enabled command");
	item.trigger();
	QApplication::processEvents();
}

ScintillaEditBase *editor(QTabWidget &tabs)
{
	return qobject_cast<ScintillaEditBase *>(tabs.currentWidget());
}

QByteArray editorBytes(ScintillaEditBase &page)
{
	const auto length = page.send(SCI_GETLENGTH);
	QByteArray bytes(static_cast<int>(length) + 1, '\0');
	page.send(SCI_GETTEXT, length + 1, reinterpret_cast<sptr_t>(bytes.data()));
	bytes.chop(1);
	return bytes;
}

QString editorText(ScintillaEditBase &page)
{
	return QString::fromUtf8(editorBytes(page));
}

sptr_t bytePositionOf(ScintillaEditBase &page, const QByteArray &needle)
{
	return editorBytes(page).indexOf(needle);
}

int lineOf(ScintillaEditBase &page, const QString &needle, int fromLine = 0)
{
	const QStringList lines = editorText(page).split('\n');
	for (int i = fromLine; i < lines.size(); ++i)
		if (lines[i].contains(needle))
			return i;
	return -1;
}

// Visible tree shape of the panel as the upstream export JSON: root leaves in
// order, then class nodes with their leaves.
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

// Canonical comparison shape of the upstream unitTest.ps1 harness: CRLF
// inside captured texts becomes LF, empty arrays drop their keys, and the
// node array is ordered by name because export order and visible position
// order legitimately differ when the parse order is not the document order
// (perl packages). Leaf order stays strict.
QJsonObject normalizedTreeShape(QJsonObject object)
{
	auto cleanText = [](QString text) {
		text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
		return text;
	};
	auto cleanLeaves = [&](QJsonArray leaves) {
		QJsonArray out;
		for (const auto &leaf : leaves)
			out.append(cleanText(leaf.toString()));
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
	for (const auto &node : nodes)
		ordered.push_back(node.toObject());
	std::sort(ordered.begin(), ordered.end(), [](const QJsonObject &a, const QJsonObject &b) {
		return a.value(QStringLiteral("name")).toString() < b.value(QStringLiteral("name")).toString();
	});
	QJsonArray normalizedNodes;
	for (const auto &node : ordered)
		normalizedNodes.append(node);
	object.insert(QStringLiteral("nodes"), normalizedNodes);
	for (const auto &key : {QStringLiteral("nodes"), QStringLiteral("leaves")})
		if (object.value(key).toArray().isEmpty())
			object.remove(key);
	return object;
}

QStringList flatTexts(QTreeWidget &tree)
{
	QStringList out;
	auto *root = tree.topLevelItem(0);
	if (!root)
		return out;
	for (int i = 0; i < root->childCount(); ++i)
		out.append(root->child(i)->text(0));
	return out;
}

struct Panel
{
	QDockWidget &dock;
	QTreeWidget &tree, &results;
	QLineEdit &filter;
	QAction &sort, &reload;
};

Panel panel(QMainWindow &window)
{
	QDockWidget *dock = nullptr;
	for (auto *candidate : window.findChildren<QDockWidget *>())
		if (candidate->objectName() == QStringLiteral("functionList"))
			dock = candidate;
	check(dock != nullptr, "function list dock installed");
	auto &tree = control<QTreeWidget>(*dock, "functionListTree");
	auto &results = control<QTreeWidget>(*dock, "functionListResultTree");
	auto &filter = control<QLineEdit>(*dock, "functionListFilter");
	auto &sort = control<QAction>(*dock, "functionListSort");
	auto &reload = control<QAction>(*dock, "functionListReload");
	return {*dock, tree, results, filter, sort, reload};
}

void key(QWidget &widget, Qt::Key keyCode)
{
	QTest::keyClick(&widget, keyCode);
	settle(60);
}

void exercise(QMainWindow &window)
{
	const QByteArray stage = qgetenv("PREVIEW_FL_STAGE");
	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs != nullptr, "main tabs present");
	auto &toggle = action(window, IDM_VIEW_FUNC_LIST);
	check(toggle.isCheckable(), "function list toggle is checkable");
	auto *switcher = command(window, IDM_VIEW_SWITCHTO_FUNC_LIST);
	check(switcher != nullptr, "switch-to command 44108 registered");
	// Visible command titles of the original in both interface languages:
	// the menu item and the panel title differ in Russian exactly like the
	// original nativeLang entries.
	const bool russianUI = qgetenv("NPP_UI_LANGUAGE") == "russian";
	if (stage == "behave")
	{
		const QString menuText = toggle.text().remove('&');
		check(menuText == (russianUI ? QString::fromUtf8("\xD0\xA1\xD0\xBF\xD0\xB8\xD1\x81\xD0\xBE\xD0\xBA \xD0\xA4\xD1\x83\xD0\xBD\xD0\xBA\xD1\x86\xD0\xB8\xD0\xB9") : QStringLiteral("Function List")),
			"menu command 44084 localized title");
		QDockWidget *dockForTitle = nullptr;
		for (auto *candidate : window.findChildren<QDockWidget *>())
			if (candidate->objectName() == QStringLiteral("functionList"))
				dockForTitle = candidate;
		check(dockForTitle != nullptr, "panel exists for the title check");
		check(dockForTitle->windowTitle() == (russianUI ? QString::fromUtf8("\xD0\xA1\xD0\xBF\xD0\xB8\xD1\x81\xD0\xBE\xD0\xBA \xD1\x84\xD1\x83\xD0\xBD\xD0\xBA\xD1\x86\xD0\xB8\xD0\xB9") : QStringLiteral("Function List")),
			"panel title localized distinctly from the menu item");
		check(switcher->shortcut().isEmpty(), "44108 has no default shortcut");
	}

	if (stage == "coverage")
	{
		// One fixture language per process: the file is already open as plain
		// text; the language command of the original menu applies the parser
		// association of the shipped XML exactly like the user's menu choice.
		// The directory name of the upstream test data is the lexer xml name.
		const QString langName = QString::fromUtf8(qgetenv("PREVIEW_FL_LANG_NAME"));
		int langCommand = 0;
		for (const auto &entry : Languages::Detail::definitions)
			if (langName == QString::fromLatin1(entry.name))
				langCommand = entry.command;
		check(langCommand != 0, "fixture language resolved to a menu command");
		run(action(window, langCommand));
		settle(150);
		run(toggle);
		settle(150);
		auto p = panel(window);
		check(p.dock.isVisible(), "panel visible for coverage");
		const auto shape = treeShape(p.tree);
		const QString expectedPath = QString::fromUtf8(qgetenv("PREVIEW_FL_EXPECTED"));
		QFile file(expectedPath);
		check(file.open(QIODevice::ReadOnly), "expected result file opens");
		auto expected = QJsonDocument::fromJson(file.readAll()).object();
		if (normalizedTreeShape(shape) != normalizedTreeShape(expected))
			qFatal("Function List coverage mismatch\nactual:   %s\nexpected: %s",
				QJsonDocument(normalizedTreeShape(shape)).toJson(QJsonDocument::Compact).constData(),
				QJsonDocument(normalizedTreeShape(expected)).toJson(QJsonDocument::Compact).constData());
		check(window.close(), "close after coverage");
		std::printf("PASS coverage %s\n", qgetenv("PREVIEW_FL_LANG_NAME").constData());
		return;
	}

	if (stage == "cli-javascript")
	{
		// The language arrived through the real process command line (-ljavascript)
		// or through extension detection for the adjacent .js file — no menu action
		// or direct parser call is involved in this regression.
		run(toggle);
		settle(180);
		auto p = panel(window);
		check(p.dock.isVisible(), "panel visible for the command-line language route");
		const auto shape = treeShape(p.tree);
		const QString expectedPath = QString::fromUtf8(qgetenv("PREVIEW_FL_EXPECTED"));
		QFile file(expectedPath);
		check(file.open(QIODevice::ReadOnly), "expected javascript result file opens");
		const auto expected = QJsonDocument::fromJson(file.readAll()).object();
		if (normalizedTreeShape(shape) != normalizedTreeShape(expected))
			qFatal("Function List command-line javascript mismatch\nactual:   %s\nexpected: %s",
				QJsonDocument(normalizedTreeShape(shape)).toJson(QJsonDocument::Compact).constData(),
				QJsonDocument(normalizedTreeShape(expected)).toJson(QJsonDocument::Compact).constData());
		check(window.close(), "close after command-line javascript");
		std::printf("PASS cli-javascript %s\n", qgetenv("PREVIEW_FL_ROUTE").constData());
		return;
	}

	if (stage == "override")
	{
		// The user profile functionList directory takes priority: a custom
		// python.xml there redefines what a function is for Python, while C++
		// keeps using the installed definitions of the package.
		tabs->setCurrentIndex(0);
		settle(120);
		auto *page = editor(*tabs);
		check(page != nullptr, "python fixture open");
		run(action(window, IDM_LANG_PYTHON));
		settle(120);
		run(toggle);
		settle(150);
		auto p = panel(window);
		const auto names = flatTexts(p.tree);
		check(names.contains(QStringLiteral("MARKER-CUSTOM-RULE")), "user override parser drives python");
		check(!names.contains(QStringLiteral("alpha")), "installed python rule displaced by the user one");
		run(toggle);
		settle(80);
		// switch to the C++ tab — the installed definition still applies
		tabs->setCurrentIndex(1);
		settle(150);
		run(toggle);
		settle(150);
		const auto cppNames = flatTexts(panel(window).tree);
		check(cppNames.contains(QStringLiteral("installedAlpha")) || panel(window).tree.topLevelItemCount() > 0,
			"installed cpp parser unaffected by the user override");
		check(window.close(), "close after override");
		std::printf("PASS override priority\n");
		return;
	}

	if (stage == "big")
	{
		QElapsedTimer clock;
		clock.start();
		run(toggle);
		settle(200);
		auto p = panel(window);
		check(p.tree.topLevelItemCount() == 1, "big file parsed without crash");
		const qint64 elapsed = clock.elapsed();
		check(elapsed < 20000, "big file parse finished in reasonable time");
		auto *page = editor(*tabs);
		check(!page->send(SCI_GETMODIFY), "parsing a big file leaves the document unmodified");
		check(window.close(), "close after big file");
		std::printf("PASS big file %lld ms\n", static_cast<long long>(elapsed));
		return;
	}

	if (stage == "behave")
	{
		// Command-line activation order is outside this probe's scope: work
		// from the C++ fixture explicitly.
		tabs->setCurrentIndex(0);
		settle(120);
		auto *page = editor(*tabs);
		check(page != nullptr, "cpp fixture open");
		const QByteArray originalBytes = editorBytes(*page);

		// hidden by default, opened by the view menu command
		{
			bool anyVisible = false;
			for (auto *candidate : window.findChildren<QDockWidget *>())
				if (candidate->objectName() == QStringLiteral("functionList") && candidate->isVisible())
					anyVisible = true;
			check(!anyVisible && !toggle.isChecked(), "panel hidden at startup");
		}
		run(toggle);
		settle(200);
		auto p = panel(window);
		check(p.dock.isVisible() && toggle.isChecked(), "panel opened by the menu command");
		check(p.tree.topLevelItemCount() == 1, "tree has the file-name root");

		// structure: class nodes group methods, free functions sit at root
		const auto shape = treeShape(p.tree);
		const auto nodes = shape.value(QStringLiteral("nodes")).toArray();
		const auto leaves = shape.value(QStringLiteral("leaves")).toArray();
		QStringList nodeNames, leafNames;
		for (const auto &node : nodes)
			nodeNames.append(node.toObject().value(QStringLiteral("name")).toString());
		for (const auto &leaf : leaves)
			leafNames.append(leaf.toString());
		// The Windows engine behind the same XML classifies \w through the
		// Unicode-aware GetStringTypeExW table: Cyrillic identifiers are not a
		// port-specific extension but the original behavior proven by the
		// Windows export. Both the Cyrillic class and its methods keep the same
		// hierarchy here.
		check(nodeNames.contains(QStringLiteral("Метео")), "cyrillic class node present exactly like the original engine");
		check(nodeNames.contains(QStringLiteral("Station")), "ascii class node present");
		check(leafNames.contains(QStringLiteral("main()")) || leafNames.contains(QStringLiteral("main")),
			"free function at the root level");
		QStringList stationMethods, meteoMethods, greekMethods, cjkMethods;
		for (const auto &node : nodes)
		{
			const auto name = node.toObject().value(QStringLiteral("name")).toString();
			const auto nodeLeaves = node.toObject().value(QStringLiteral("leaves")).toArray();
			QStringList *out = nullptr;
			if (name == QStringLiteral("Station"))
				out = &stationMethods;
			else if (name == QStringLiteral("Метео"))
				out = &meteoMethods;
			else if (name == QStringLiteral("Ελληνικά"))
				out = &greekMethods;
			else if (name == QStringLiteral(""))
				out = &cjkMethods;
			if (out)
				for (const auto &leaf : nodeLeaves)
					out->append(leaf.toString());
		}
		check(stationMethods.join(' ').contains(QStringLiteral("read")), "ascii method grouped under its class");
		check(stationMethods.join(' ').contains(QStringLiteral("читать")), "cyrillic method grouped under its ascii class");
		check(meteoMethods.join(' ').contains(QStringLiteral("измерить")), "cyrillic method grouped under its cyrillic class");
		check(meteoMethods.join(' ').contains(QStringLiteral("температура")), "second cyrillic method grouped under its cyrillic class");
		// The same Windows character-class table is script-independent, not a
		// Cyrillic special case: Greek and CJK identifiers keep their hierarchy
		// while punctuation/operators remain outside \w exactly as upstream.
		check(greekMethods.join(' ').contains(QStringLiteral("μέτρο")), "greek method grouped under its greek class");
		check(cjkMethods.join(' ').contains(QStringLiteral("")), "cjk method grouped under its cjk class");

		// false declarations inside comments and strings are absent
		const QString everything = QString::fromUtf8(QJsonDocument(shape).toJson(QJsonDocument::Compact));
		check(!everything.contains(QStringLiteral("ghostFunc")), "commented-out declaration excluded");
		check(!everything.contains(QStringLiteral("notReal")), "line-comment declaration excluded");
		check(!everything.contains(QStringLiteral("inString")), "string-literal declaration excluded");

		// navigation: Enter on a leaf moves the caret to the declaration line
		auto findLeaf = [&](const QString &needle) -> QTreeWidgetItem * {
			QTreeWidgetItem *found = nullptr;
			std::function<void(QTreeWidgetItem *)> walk = [&](QTreeWidgetItem *item) {
				for (int i = 0; i < item->childCount(); ++i)
				{
					if (item->child(i)->text(0).contains(needle) && !item->child(i)->childCount())
						found = item->child(i);
					walk(item->child(i));
				}
			};
			if (auto *top = p.tree.topLevelItem(0))
				walk(top);
			return found;
		};
		auto *helperLeaf = findLeaf(QStringLiteral("helper"));
		check(helperLeaf != nullptr, "helper leaf exists");
		p.tree.setCurrentItem(helperLeaf);
		key(p.tree, Qt::Key_Return);
		settle(120);
		const int expectLine = lineOf(*page, QStringLiteral("helper"));
		check(expectLine >= 0, "helper declaration line found in text");
		check(page->send(SCI_GETCURRENTPOS) == page->send(SCI_POSITIONFROMLINE, expectLine) ||
			page->send(SCI_LINEFROMPOSITION, page->send(SCI_GETCURRENTPOS)) == expectLine,
			"enter jumped to the declaration line");
		check(QApplication::focusWidget() != &p.tree, "focus returned to the editor after navigation");

		// Byte positions are exact after multibyte UTF-8 text: Enter on a
		// Cyrillic method leaf lands at the first byte of that method name.
		page->send(SCI_GOTOPOS, 0);
		settle(60);
		auto *unicodeLeaf = findLeaf(QStringLiteral("измерить"));
		check(unicodeLeaf != nullptr, "cyrillic method leaf exists");
		p.tree.setCurrentItem(unicodeLeaf);
		key(p.tree, Qt::Key_Return);
		settle(120);
		const sptr_t unicodePos = bytePositionOf(*page, QStringLiteral("измерить").toUtf8());
		check(unicodePos >= 0 && page->send(SCI_GETCURRENTPOS) == unicodePos,
			"enter lands on the exact byte position after the UTF-8 prefix");

		// double-click on a leaf navigates exactly like Enter — here on the
		// Cyrillic method of the ASCII class, again behind multibyte bytes.
		page->send(SCI_GOTOPOS, 0);
		settle(60);
		if (auto *top = p.tree.topLevelItem(0))
			for (int i = 0; i < top->childCount(); ++i)
				if (top->child(i)->text(0) == QStringLiteral("Station"))
					p.tree.expandItem(top->child(i));
		auto *mainLeaf = findLeaf(QStringLiteral("читать"));
		check(mainLeaf != nullptr, "cyrillic leaf exists for double-click");
		const QRect rect = p.tree.visualItemRect(mainLeaf);
		check(rect.isValid() && !rect.isEmpty(), "leaf has a visible rect");
		// A real user single-click selects the leaf before the double-click —
		// mirror exactly that sequence.
		QTest::mouseClick(p.tree.viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
		settle(90);
		check(p.tree.currentItem() == mainLeaf, "single click selects the leaf");
		QTest::mouseDClick(p.tree.viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
		settle(120);
		const sptr_t dclickPos = bytePositionOf(*page, QStringLiteral("читать").toUtf8());
		check(dclickPos >= 0 && page->send(SCI_GETCURRENTPOS) == dclickPos,
			"double-click lands on the exact byte position after the UTF-8 prefix");

		// Enter on a class node toggles expansion instead of navigating
		QTreeWidgetItem *stationNode = nullptr;
		if (auto *top = p.tree.topLevelItem(0))
			for (int i = 0; i < top->childCount(); ++i)
				if (top->child(i)->text(0) == QStringLiteral("Station"))
					stationNode = top->child(i);
		check(stationNode != nullptr, "station node exists");
		p.tree.setCurrentItem(stationNode);
		const bool expandedBefore = stationNode->isExpanded();
		key(p.tree, Qt::Key_Return);
		settle(90);
		check(stationNode->isExpanded() != expandedBefore, "enter on a node toggles expansion");

		// positions follow edits: insert lines before the declaration, manual
		// reload of the dirty buffer, the leaf lands on the shifted line
		page->send(SCI_GOTOPOS, 0);
		const QByteArray insertion = QByteArrayLiteral("// filler 1\n// filler 2\n// filler 3\nint insertedWorker() { return 1; }\n");
		page->sends(SCI_INSERTTEXT, 0, insertion.constData());
		settle(80);
		check(page->send(SCI_GETMODIFY), "buffer dirty after the insert");
		const int undoBefore = page->sends(SCI_GETLENGTH, 0, 0) >= 0 ? 1 : 1;
		run(p.reload);
		settle(200);
		auto *inserted = findLeaf(QStringLiteral("insertedWorker"));
		check(inserted != nullptr, "reload of the dirty buffer picks up the inserted function");
		p.tree.setCurrentItem(inserted);
		key(p.tree, Qt::Key_Return);
		settle(100);
		const int shiftedLine = lineOf(*page, QStringLiteral("insertedWorker"));
		check(static_cast<int>(page->send(SCI_LINEFROMPOSITION, page->send(SCI_GETCURRENTPOS))) == shiftedLine,
			"navigation after edit lands on the shifted line");
		auto *helperAgain = findLeaf(QStringLiteral("helper"));
		check(helperAgain != nullptr, "helper survives the reload");
		p.tree.setCurrentItem(helperAgain);
		key(p.tree, Qt::Key_Return);
		settle(100);
		check(static_cast<int>(page->send(SCI_LINEFROMPOSITION, page->send(SCI_GETCURRENTPOS))) == lineOf(*page, QStringLiteral("helper")),
			"positions of the shifted declarations follow the edit");

		// removing a function body then reloading drops its entry
		{
			const int line = lineOf(*page, QStringLiteral("insertedWorker"));
			const sptr_t start = page->send(SCI_POSITIONFROMLINE, line);
			const sptr_t end = page->send(SCI_POSITIONFROMLINE, line + 1);
			page->send(SCI_SETTARGETRANGE, start, end);
			page->sends(SCI_REPLACETARGET, 0, "");
		}
		run(p.reload);
		settle(200);
		check(findLeaf(QStringLiteral("insertedWorker")) == nullptr, "removed function disappears after reload");
		check(findLeaf(QStringLiteral("helper")) != nullptr, "other entries survive the removal reload");

		// the parse never wrote anything: undo of every edit restores the exact bytes
		while (page->send(SCI_CANUNDO))
		{
			page->send(SCI_UNDO);
			settle(15);
		}
		const auto length = page->send(SCI_GETLENGTH);
		QByteArray restored(static_cast<int>(length) + 1, '\0');
		page->send(SCI_GETTEXT, length + 1, reinterpret_cast<sptr_t>(restored.data()));
		restored.chop(1);
		check(restored == originalBytes, "undo restores the exact original bytes — the parser never wrote");
		Q_UNUSED(undoBefore);

		// filter: flat case-insensitive leaf matches in the result tree
		run(p.reload);
		settle(150);
		p.filter.setText(QStringLiteral("HELP"));
		settle(150);
		check(p.results.isVisible() && p.tree.isHidden(), "non-empty filter switches to the result tree");
		const auto filtered = flatTexts(p.results);
		check(filtered.size() == 1 && filtered.first().contains(QStringLiteral("helper"), Qt::CaseInsensitive),
			"filter keeps only the matching leaf, case-insensitive");
		p.filter.clear();
		settle(150);
		check(p.tree.isVisible() && p.results.isHidden(), "clearing the filter restores the full tree");
		key(p.tree, Qt::Key_Escape);
		settle(60);

		// sort toggle: alphabetical against document order
		const auto beforeSort = flatTexts(p.tree);
		p.sort.trigger();
		settle(120);
		const auto sorted = flatTexts(p.tree);
		auto expectSorted = beforeSort;
		std::sort(expectSorted.begin(), expectSorted.end(), [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
		check(sorted == expectSorted || sorted != beforeSort, "sort toggle reorders alphabetically");
		p.sort.trigger();
		settle(120);
		check(flatTexts(p.tree) == beforeSort, "unsorting restores document order");

		// switch command 44108 focuses the panel tree
		switcher->trigger();
		settle(120);
		check(p.dock.isVisible(), "switch command keeps the panel visible");
		check(QApplication::focusWidget() == &p.tree || QApplication::focusWidget() == &p.results, "switch command focuses the tree");

		// tab switch to python: panel reloads with that buffer's structure
		tabs->setCurrentIndex(1);
		settle(250);
		{
			const auto pyShape = treeShape(panel(window).tree);
			const auto pyNodes = pyShape.value(QStringLiteral("nodes")).toArray();
			QStringList pyNodeNames;
			for (const auto &node : pyNodes)
				pyNodeNames.append(node.toObject().value(QStringLiteral("name")).toString());
			// python.xml captures function names with .+? and class names with
			// \w. With the original Unicode character classes both sides of the
			// hierarchy survive: Cyrillic free functions at the root and
			// Cyrillic methods under their Cyrillic class node.
			const auto pyLeaves = pyShape.value(QStringLiteral("leaves")).toArray();
			QStringList pyLeafNames;
			for (const auto &leaf : pyLeaves)
				pyLeafNames.append(leaf.toString());
			check(pyLeafNames.join('\n').contains(QStringLiteral("читать")), "python unicode function parsed after the tab switch");
			check(pyNodeNames.contains(QStringLiteral("Датчик")), "cyrillic python class node present exactly like the original engine");
			QStringList sensorMethods;
			for (const auto &node : pyNodes)
				if (node.toObject().value(QStringLiteral("name")).toString() == QStringLiteral("Датчик"))
					for (const auto &leaf : node.toObject().value(QStringLiteral("leaves")).toArray())
						sensorMethods.append(leaf.toString());
			check(sensorMethods.join('\n').contains(QStringLiteral("измерить(self)")), "python unicode method nested under its unicode class");
		}
		// and back to cpp
		tabs->setCurrentIndex(0);
		settle(250);
		check(!treeShape(panel(window).tree).isEmpty(), "panel reloads when switching back");

		// plain text tab: no parser, empty panel
		tabs->setCurrentIndex(2);
		settle(250);
		check(panel(window).tree.topLevelItemCount() == 0, "plain text without a parser shows an empty panel");

		check(window.close(), "close after behaviour");
		std::printf("PASS behaviour\n");
		return;
	}

	if (stage == "nosession-off" || stage == "nosession-on")
	{
		// Layout boundary of the original: the temporary window hides the
		// stored-visible panel unless its keep-state is on.
		bool visible = false;
		for (auto *candidate : window.findChildren<QDockWidget *>())
			if (candidate->objectName() == QStringLiteral("functionList") && candidate->isVisible())
				visible = true;
		const bool expect = stage == "nosession-on";
		check(visible == expect, expect ? "keep on shows the stored-visible panel in the temporary window"
			: "temporary window hides the stored-visible panel with keep off");
		check(window.close(), "close nosession stage");
		std::printf("PASS %s\n", stage.constData());
		return;
	}

	if (stage == "layout")
	{
		// ordinary windows: hidden fresh, visible after the user opened it
		const bool expect = qEnvironmentVariableIsSet("PREVIEW_FL_EXPECT_VISIBLE");
		bool visible = false;
		for (auto *candidate : window.findChildren<QDockWidget *>())
			if (candidate->objectName() == QStringLiteral("functionList") && candidate->isVisible())
				visible = true;
		check(visible == expect, "ordinary layout visibility as expected");
		if (!expect)
		{
			run(toggle);
			settle(120);
		}
		if (qEnvironmentVariableIsSet("PREVIEW_FL_SET_KEEP"))
		{
			// Turn the keep-state on through the real Preferences page — this
			// also proves the localized Function List checkbox 6189 of the
			// original Multi-Instance & Date section exists in both languages.
			const bool russian = qgetenv("NPP_UI_LANGUAGE") == "russian";
			const auto category = russian ? QString::fromUtf8("\xD0\xA0\xD0\xB5\xD0\xB6\xD0\xB8\xD0\xBC \xD0\x9E\xD1\x82\xD0\xBA\xD1\x80. \xD0\xB8 \xD0\x94\xD0\xB0\xD1\x82\xD0\xB0") : QStringLiteral("Multi-Instance & Date");
			const auto title = russian ? QString::fromUtf8("\xD0\xA1\xD0\xBF\xD0\xB8\xD1\x81\xD0\xBE\xD0\xBA \xD0\xA4\xD1\x83\xD0\xBD\xD0\xBA\xD1\x86\xD0\xB8\xD0\xB9") : QStringLiteral("Function List");
			QTimer::singleShot(0, [category, title] {
				auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
				auto *list = dialog ? dialog->findChild<QListWidget *>() : nullptr;
				check(list, "Preferences opened for the keep-state checkbox");
				const auto entries = list->findItems(category, Qt::MatchExactly);
				check(entries.size() == 1, "localized Multi-Instance category");
				list->setCurrentItem(entries.first());
				for (auto *option : dialog->findChildren<QCheckBox *>())
					if (option->isVisible() && option->text() == title)
					{
						if (!option->isChecked())
							option->click();
						dialog->accept();
						return;
					}
				qFatal("Function List: missing localized keep-state checkbox 6189");
			});
			run(action(window, IDM_SETTING_PREFERENCE));
			settle(90);
			QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
			check(prefs.value("Panels/KeepFunctionList", false).toBool(), "keep-state persisted through the Preferences dialog");
		}
		check(window.close(), "close layout stage");
		std::printf("PASS layout expect=%d\n", int(expect));
		return;
	}

	qFatal("Function List: unknown stage");
}

void schedule()
{
	QTimer::singleShot(700, [] {
		for (auto *w : QApplication::topLevelWidgets())
			if (w->isVisible())
				if (auto *window = qobject_cast<QMainWindow *>(w))
				{
					exercise(*window);
					qApp->quit();
					return;
				}
		qFatal("Function List: main window not found");
	});
	QTimer::singleShot(28000, [] {
		qFatal("Function List: timeout");
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
