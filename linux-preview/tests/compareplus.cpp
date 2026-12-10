#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QKeySequence>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>

namespace {

void check(bool condition, const char *reason)
{
	if (!condition)
		qFatal("ComparePlus test: %s", reason);
}

void setDocBytes(ScintillaEditBase *editor, const QByteArray &data)
{
	editor->send(SCI_SETREADONLY, 0);
	editor->send(SCI_SETTARGETSTART, 0);
	editor->send(SCI_SETTARGETEND, editor->send(SCI_GETLENGTH));
	editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(data.size()), reinterpret_cast<sptr_t>(data.constData()));
	editor->send(SCI_SETSEL, 0, 0);
}

QMenu *findCompareMenu(QMainWindow &window)
{
	for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
		if (menu->title() == QLatin1String("ComparePlus"))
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

QDialog *findCompareDialog()
{
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (auto *d = qobject_cast<QDialog *>(w); d && d->objectName() == QLatin1String("comparePlusDialog"))
			return d;
	}
	return nullptr;
}

void verify(QMainWindow &window)
{
	QMenu *cmp = findCompareMenu(window);
	check(cmp != nullptr, "ComparePlus submenu registered under Plugins");

	const QList<const char *> expectedOrder = {
		"Compare",
		"Set as First to Compare",
		"Compare with Clipboard",
		"Compare with Saved",
		"Clear Active Compare",
	};
	check(cmp->actions().size() == expectedOrder.size(), "exact 5 ComparePlus commands");
	for (int i = 0; i < expectedOrder.size(); ++i)
		check(cmp->actions().at(i)->text() == QLatin1String(expectedOrder.at(i)), "command title and order");
	check(findAction(cmp, "Compare")->shortcut() == QKeySequence("Ctrl+Alt+C"), "Compare shortcut");
	check(findAction(cmp, "Set as First to Compare")->shortcut() == QKeySequence("Ctrl+Alt+1"), "Set First shortcut");
	check(findAction(cmp, "Clear Active Compare")->shortcut() == QKeySequence("Ctrl+Alt+X"), "Clear Compare shortcut");

	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 2, "two tabs open for comparison");

	auto *ed0 = qobject_cast<ScintillaEditBase *>(tabs->widget(0));
	auto *ed1 = qobject_cast<ScintillaEditBase *>(tabs->widget(1));
	check(ed0 && ed1, "both Scintilla editors exist");

	setDocBytes(ed0, "line1\nHello World\nkeep\nremoved\n");
	setDocBytes(ed1, "line1\n  hello world\nkeep\nadded\n");

	// 1. Set as First to Compare + Compare.
	tabs->setCurrentIndex(0);
	QApplication::processEvents();
	findAction(cmp, "Set as First to Compare")->trigger();
	tabs->setCurrentIndex(1);
	QApplication::processEvents();
	findAction(cmp, "Compare")->trigger();
	QApplication::processEvents();

	QDialog *dialog = findCompareDialog();
	check(dialog && dialog->isVisible(), "ComparePlus dialog opens");
	auto *summary = dialog->findChild<QLabel *>("compareSummary");
	auto *ignoreWs = dialog->findChild<QCheckBox *>("compareIgnoreWs");
	auto *ignoreCase = dialog->findChild<QCheckBox *>("compareIgnoreCase");
	auto *nextBtn = dialog->findChild<QPushButton *>("compareNextDiff");
	check(summary && ignoreWs && ignoreCase && nextBtn, "diff dialog controls exist");
	check(summary->text().contains("Diff 1 / 2"), "detects 2 distinct diff hunks");

	nextBtn->click();
	QApplication::processEvents();
	check(summary->text().contains("Diff 2 / 2"), "Next Diff advances to hunk 2");

	// Ignore whitespace + case collapses hunk 1 ("Hello World" vs "  hello world").
	ignoreWs->setChecked(true);
	ignoreCase->setChecked(true);
	QApplication::processEvents();
	check(summary->text().contains("Diff 1 / 1"), "ignore whitespace + case collapses matching line");

	// 2. Compare with Clipboard (identical case).
	QApplication::clipboard()->setText(QStringLiteral("line1\n  hello world\nkeep\nadded\n"));
	findAction(cmp, "Compare with Clipboard")->trigger();
	QApplication::processEvents();
	check(summary->text() == "Files are identical", "Compare with Clipboard detects identical content");

	// 3. Compare with Saved (tab 0 was opened from disk file second.txt which is empty on disk).
	tabs->setCurrentIndex(0);
	QApplication::processEvents();
	findAction(cmp, "Compare with Saved")->trigger();
	QApplication::processEvents();
	check(summary->text().contains("Diff 1 / 1"), "Compare with Saved shows unsaved edits against disk file");

	// 4. Clear Active Compare closes dialog.
	findAction(cmp, "Clear Active Compare")->trigger();
	QApplication::processEvents();
	check(!findCompareDialog() || !findCompareDialog()->isVisible(), "Clear Active Compare closes diff dialog");

	setDocBytes(ed0, {});
	ed0->send(SCI_SETSAVEPOINT);
	setDocBytes(ed1, {});
	ed1->send(SCI_SETSAVEPOINT);
	check(window.close(), "clean close after ComparePlus checks");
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
