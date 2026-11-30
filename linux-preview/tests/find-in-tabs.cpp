#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>
#include <cassert>
#include <cstdio>

namespace {
void verify()
{
	QMainWindow *main = nullptr;
	for (auto *w : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(w))
			main = window;
	assert(main);
	const auto command = [main](int id) {
		for (auto *a : main->findChildren<QAction *>())
			if (a->data().toInt() == id && a->isEnabled())
			{
				a->trigger();
				return;
			}
		assert(false && "command unavailable");
	};

	auto *tabs = main->findChild<QTabWidget *>("mainDocumentTabs");
	assert(tabs && tabs->count() == 2);
	auto *first = static_cast<ScintillaEditBase *>(tabs->widget(0));
	auto *second = static_cast<ScintillaEditBase *>(tabs->widget(1));
	const QByteArray word("Я");
	first->sends(SCI_APPENDTEXT, word.size(), word.constData());
	command(IDM_SEARCH_FIND);

	QDialog *find = nullptr;
	for (auto *w : QApplication::topLevelWidgets())
		if (w->isVisible() && w->windowTitle() == "Найти")
			find = qobject_cast<QDialog *>(w);
	assert(find);
	const auto setField = [find](const QString &label, const QString &value) {
		for (auto *field : find->findChildren<QComboBox *>())
			if (field->accessibleName() == label)
			{
				field->setEditText(value);
				return;
			}
		assert(false && "field missing");
	};
	auto button = [find](const QString &label) {
		for (auto *b : find->findChildren<QPushButton *>())
			if (b->isVisible() && b->isEnabled() && b->text().remove('&').replace('\n', ' ') == label)
			{
				b->click();
				return;
			}
		assert(false && "button missing");
	};
	setField("Найти", word);
	button("Найти все во Всех Открытых Документах");
	auto *dock = main->findChild<QDockWidget *>("searchResults");
	assert(dock && dock->isVisible());
	auto *tree = dock->findChild<QTreeView *>();
	auto *model = tree->model();
	assert(model->rowCount() == 1);
	assert(model->rowCount(model->index(0,0)) == 2);
	command(IDM_SEARCH_GOTONEXTFOUND);
	assert(tabs->currentWidget() == first && first->send(SCI_GETSELECTIONEND) - first->send(SCI_GETSELECTIONSTART) == word.size());
	command(IDM_SEARCH_GOTONEXTFOUND);
	assert(tabs->currentWidget() == second);
	command(IDM_SEARCH_REPLACE);
	setField("Найти", word);
	setField("Заменить на", "Мир");
	auto replace = [&](QMessageBox::StandardButton answer) {
		QTimer::singleShot(0, [answer] {
			auto *confirm = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			assert(confirm);
			confirm->button(answer)->click();
		});
		button("Заменить все во Всех Открытых Документах");
	};
	auto contents = [](ScintillaEditBase *page) -> QByteArray {
		return {reinterpret_cast<const char *>(page->send(SCI_GETCHARACTERPOINTER)), page->send(SCI_GETLENGTH)};
	};
	const auto original = contents(second);
	replace(QMessageBox::Cancel);
	assert(contents(first) == word && contents(second) == original);
	replace(QMessageBox::Ok);
	assert(contents(first) == QByteArray("Мир") && contents(second) == QByteArray(original).replace(word, "Мир"));
	assert(tabs->currentWidget() == second && QFileInfo("second.txt").size() == 0);
	second->send(SCI_UNDO);
	assert(contents(second) == original && contents(first) == QByteArray("Мир"));
	first->send(SCI_UNDO);
	assert(contents(first) == word);
	command(IDM_EDIT_TOGGLEREADONLY);
	assert(second->send(SCI_GETREADONLY));
	replace(QMessageBox::Ok);
	assert(contents(second) == original && contents(first) == QByteArray("Мир"));
	command(IDM_EDIT_CLEARREADONLYFORALLDOCS);
	assert(!second->send(SCI_GETREADONLY));
	puts("PASS search both documents, dock model and F4, confirmed batch replacement and independent undo");
	qApp->exit();
}
void schedule() { QTimer::singleShot(0, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
