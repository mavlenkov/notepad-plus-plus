#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QDialog>
#include <QKeySequence>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

namespace {

void check(bool condition, const char *reason)
{
	if (!condition)
		qFatal("JsonTools test: %s", reason);
}

QByteArray docBytes(ScintillaEditBase *editor)
{
	const auto len = editor->send(SCI_GETLENGTH);
	QByteArray out(static_cast<qsizetype>(len + 1), '\0');
	editor->send(SCI_GETTEXT, static_cast<uptr_t>(len + 1), reinterpret_cast<sptr_t>(out.data()));
	out.truncate(static_cast<qsizetype>(len));
	return out;
}

void setDocBytes(ScintillaEditBase *editor, const QByteArray &data)
{
	editor->send(SCI_SETREADONLY, 0);
	editor->send(SCI_SETTARGETSTART, 0);
	editor->send(SCI_SETTARGETEND, editor->send(SCI_GETLENGTH));
	editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(data.size()), reinterpret_cast<sptr_t>(data.constData()));
	editor->send(SCI_SETSEL, 0, 0);
}

QMenu *findJsonMenu(QMainWindow &window)
{
	for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
		if (menu->title() == QLatin1String("JsonTools"))
			return menu;
	}
	return nullptr;
}

QAction *findAction(QMenu *menu, const char *title)
{
	for (QAction *action : menu->actions()) {
		if (action->text() == QLatin1String(title))
			return action;
	}
	return nullptr;
}

QString triggerExpectingDialog(QMainWindow &window, QAction *action)
{
	for (auto *old : window.findChildren<QMessageBox *>(QStringLiteral("pluginMessage")))
		old->close();
	QApplication::processEvents();
	action->trigger();
	QApplication::processEvents();
	QString dialogText;
	if (auto *box = window.findChild<QMessageBox *>(QStringLiteral("pluginMessage"))) {
		dialogText = box->text();
		box->close();
		QApplication::processEvents();
	}
	return dialogText;
}

void verify(QMainWindow &window)
{
	QMenu *jm = findJsonMenu(window);
	check(jm != nullptr, "JsonTools submenu registered under Plugins");

	const QList<const char *> expectedOrder = {
		"Pretty-print JSON",
		"Compress JSON",
		"Sort keys alphabetically",
		"Validate JSON",
		"Open JSON tree viewer",
	};
	check(jm->actions().size() == expectedOrder.size(), "exact 5 JsonTools commands");
	for (int i = 0; i < expectedOrder.size(); ++i)
		check(jm->actions().at(i)->text() == QLatin1String(expectedOrder.at(i)), "command title and order");
	check(findAction(jm, "Pretty-print JSON")->shortcut() == QKeySequence("Ctrl+Alt+Shift+J"), "Pretty-print shortcut");
	check(findAction(jm, "Compress JSON")->shortcut() == QKeySequence("Ctrl+Alt+Shift+M"), "Compress shortcut");

	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 1, "main document tab exists");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(editor != nullptr, "active Scintilla editor");
	editor->send(SCI_SETEOLMODE, SC_EOL_LF);
	editor->send(SCI_SETUSETABS, 0);
	editor->send(SCI_SETTABWIDTH, 2);

	// 1. Pretty-print preserves key order and 64-bit integer precision + Undo in 1 step.
	const QByteArray raw = R"({"z":1,"id":9007199254740993,"name":"Привет","a":[true,null]})";
	setDocBytes(editor, raw);
	findAction(jm, "Pretty-print JSON")->trigger();
	const QByteArray pretty = docBytes(editor);
	const QByteArray expectedPretty =
		"{\n"
		"  \"z\": 1,\n"
		"  \"id\": 9007199254740993,\n"
		"  \"name\": \"Привет\",\n"
		"  \"a\": [\n"
		"    true,\n"
		"    null\n"
		"  ]\n"
		"}";
	check(pretty == expectedPretty, "Pretty-print preserves key order, 64-bit integer, and Cyrillic UTF-8");
	editor->send(SCI_UNDO);
	check(docBytes(editor) == raw, "single Undo reverts Pretty-print");

	// 2. Compress JSON back to single line.
	setDocBytes(editor, expectedPretty);
	findAction(jm, "Compress JSON")->trigger();
	check(docBytes(editor) == raw, "Compress JSON produces exact compact JSON");

	// 3. Selection-scoped formatting.
	const QByteArray wrapped = "before {\"b\":2,\"a\":1} after";
	setDocBytes(editor, wrapped);
	editor->send(SCI_SETSEL, 7, 20);
	findAction(jm, "Sort keys alphabetically")->trigger();
	check(docBytes(editor) == "before {\n  \"a\": 1,\n  \"b\": 2\n} after",
		"Sort keys alphabetically scopes to selection and sorts keys");

	// 4. Validate JSON (valid vs invalid + cursor jumps to error line/col).
	setDocBytes(editor, expectedPretty);
	const QString okMsg = triggerExpectingDialog(window, findAction(jm, "Validate JSON"));
	check(okMsg.contains("Valid JSON"), "Validate JSON accepts valid document");

	const QByteArray broken = "{\n  \"ok\": 1,\n  \"bad\": [1, 2, ]\n}";
	setDocBytes(editor, broken);
	const QString errMsg = triggerExpectingDialog(window, findAction(jm, "Validate JSON"));
	check(errMsg.contains("line 3"), "Validate JSON reports exact error line");
	const auto caretLine = editor->send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(editor->send(SCI_GETCURRENTPOS)));
	check(caretLine == 2, "Validate JSON moves caret to error line (0-based 2 = line 3)");

	// 5. Read-only protection.
	setDocBytes(editor, raw);
	editor->send(SCI_SETREADONLY, 1);
	const QString roMsg = triggerExpectingDialog(window, findAction(jm, "Pretty-print JSON"));
	check(!roMsg.isEmpty() && docBytes(editor) == raw, "read-only document is untouched");
	editor->send(SCI_SETREADONLY, 0);

	// 6. Open JSON tree viewer: tree nodes, JSONPath, filter, jump-to-editor, singleton reuse.
	const QByteArray treeJson = R"({"items":[{"id":10,"title":"alpha"},{"id":20,"title":"beta"}]})";
	setDocBytes(editor, treeJson);
	findAction(jm, "Open JSON tree viewer")->trigger();
	QApplication::processEvents();
	QDialog *dialog = nullptr;
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (auto *d = qobject_cast<QDialog *>(w); d && d->objectName() == QLatin1String("jsonToolsTreeDialog"))
			dialog = d;
	}
	check(dialog != nullptr && dialog->isVisible(), "JSON tree viewer opens");

	auto *tree = dialog->findChild<QTreeWidget *>("jsonTreeWidget");
	auto *pathEdit = dialog->findChild<QLineEdit *>("jsonTreePath");
	auto *filter = dialog->findChild<QLineEdit *>("jsonTreeFilter");
	check(tree && pathEdit && filter, "tree viewer widgets exist");
	check(tree->topLevelItemCount() == 1, "single root node '$'");
	QTreeWidgetItem *root = tree->topLevelItem(0);
	check(root->childCount() == 1 && root->child(0)->text(0) == "items", "items child exists");
	QTreeWidgetItem *secondItem = root->child(0)->child(1);
	check(secondItem != nullptr && secondItem->childCount() == 2, "second array element has 2 fields");
	QTreeWidgetItem *betaTitle = secondItem->child(1);
	tree->setCurrentItem(betaTitle);
	QApplication::processEvents();
	check(pathEdit->text() == "$.items[1].title", "JSONPath computed accurately");

	// Activate node -> editor selects `"beta"`.
	QMetaObject::invokeMethod(tree, "itemActivated", Qt::DirectConnection,
		Q_ARG(QTreeWidgetItem *, betaTitle), Q_ARG(int, 0));
	const auto selStart = editor->send(SCI_GETSELECTIONSTART);
	const auto selEnd = editor->send(SCI_GETSELECTIONEND);
	check(treeJson.mid(static_cast<int>(selStart), static_cast<int>(selEnd - selStart)) == "\"beta\"",
		"activating tree node selects exact JSON value in editor");

	// Filter hides non-matching sibling `[0]` while keeping `[1]`.
	filter->setText(QStringLiteral("beta"));
	QApplication::processEvents();
	check(root->child(0)->child(0)->isHidden() && !root->child(0)->child(1)->isHidden(),
		"tree filter isolates matching subtree");

	// Re-triggering reuses the single dialog instance.
	findAction(jm, "Open JSON tree viewer")->trigger();
	QApplication::processEvents();
	int dialogCount = 0;
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (auto *d = qobject_cast<QDialog *>(w); d && d->objectName() == QLatin1String("jsonToolsTreeDialog"))
			++dialogCount;
	}
	check(dialogCount == 1, "JSON tree viewer is a singleton non-modal dialog");
	dialog->close();
	QApplication::processEvents();

	setDocBytes(editor, {});
	editor->send(SCI_SETSAVEPOINT);
	check(window.close(), "clean close after JsonTools checks");
}

void schedule()
{
	QTimer::singleShot(0, [] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready] {
			for (auto *widget : QApplication::topLevelWidgets()) {
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible()) {
					ready->stop();
					verify(*window);
					return;
				}
			}
		});
		ready->start(30);
	});
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(schedule)
