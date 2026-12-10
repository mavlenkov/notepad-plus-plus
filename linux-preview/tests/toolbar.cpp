#include <cstdio>
#include <cstdlib>

#include <QAccessible>
#include <QApplication>
#include <QMainWindow>
#include <QTest>

#include "../editor-toolbar.h"

static void require(bool pass, const char *message)
{
	if (!pass)
	{
		std::fprintf(stderr, "FAIL %s\n", message);
		std::exit(1);
	}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QPalette palette = app.palette();
	palette.setColor(QPalette::Window, Qt::white);
	app.setPalette(palette);
	QMainWindow window;
	UpstreamMenu menus(window.menuBar());
	auto *bar = new EditorToolBar(menus, &window);
	window.addToolBar(bar);
	window.resize(1400, 180);
	window.show();
	QApplication::processEvents();

	const QList<int> expected{
		IDM_FILE_NEW, IDM_FILE_OPEN, IDM_FILE_SAVE, IDM_FILE_SAVEALL, IDM_FILE_CLOSE, IDM_FILE_CLOSEALL, IDM_FILE_PRINT, 0,
		IDM_EDIT_CUT, IDM_EDIT_COPY, IDM_EDIT_PASTE, 0, IDM_EDIT_UNDO, IDM_EDIT_REDO, 0,
		IDM_SEARCH_FIND, IDM_SEARCH_REPLACE, 0, IDM_VIEW_ZOOMIN, IDM_VIEW_ZOOMOUT, 0,
		IDM_VIEW_SYNSCROLLV, IDM_VIEW_SYNSCROLLH, 0, IDM_VIEW_WRAP, IDM_VIEW_ALL_CHARACTERS, IDM_VIEW_INDENT_GUIDE, 0,
		IDM_LANG_USER_DLG, IDM_VIEW_DOC_MAP, IDM_VIEW_DOCLIST, IDM_VIEW_FUNC_LIST, IDM_VIEW_FILEBROWSER, 0,
		IDM_VIEW_MONITORING, 0, IDM_MACRO_STARTRECORDINGMACRO, IDM_MACRO_STOPRECORDINGMACRO,
		IDM_MACRO_PLAYBACKRECORDEDMACRO, IDM_MACRO_RUNMULTIMACRODLG, IDM_MACRO_SAVECURRENTMACRO
	};
	QList<int> order;
	for (auto *action : bar->actions())
	{
		const int id = action->data().toInt();
		order.append(id);
		if (action->isSeparator())
		{
			require(!id, "group separator");
			continue;
		}
		require(action == menus.command(id), "toolbar shares the menu command");
		auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(action));
		require(button && button->defaultAction() == action, "native toolbar button bound to command");
		require(!action->icon().pixmap(16).isNull(), "icon available");
		const auto label = NppUiLanguage::plainCaption(action->text().section('\t', 0, 0));
		auto *accessible = QAccessible::queryAccessibleInterface(button);
		require(accessible && accessible->text(QAccessible::Name) == label, "accessible localized button name");
		require(button->toolTip() == label, "tooltip uses the original translated label");
		if (id == IDM_FILE_OPEN && NppUiLanguage::catalog().id == "japanese")
			require(button->toolTip() == QStringLiteral("開く..."), "Japanese accelerator omitted from the tooltip and accessible name");
	}
	require(order == expected, "32 built-in commands and 9 separators in upstream order");
	auto *save = menus.activate(IDM_FILE_SAVE);
	auto *saveButton = qobject_cast<QToolButton *>(bar->widgetForAction(save));
	int calls = 0;
	QObject::connect(save, &QAction::triggered, [&calls] { ++calls; });
	save->setEnabled(false);
	saveButton->click();
	require(!saveButton->isEnabled() && calls == 0, "disabled toolbar action has no effect");
	save->setEnabled(true);
	QTest::mouseClick(saveButton, Qt::LeftButton);
	require(calls == 1, "enabled button triggers menu command exactly once");
	QTest::keyClick(&window, Qt::Key_S, Qt::ControlModifier);
	require(calls == 2, "shared shortcut still triggers once");
	auto *wrap = menus.activate(IDM_VIEW_WRAP);
	wrap->setCheckable(true);
	auto *wrapButton = qobject_cast<QToolButton *>(bar->widgetForAction(wrap));
	wrap->setChecked(true);
	require(wrapButton->isChecked(), "menu check state is visible on toolbar");
	QTest::mouseClick(wrapButton, Qt::LeftButton);
	require(!wrap->isChecked(), "toolbar toggles the same checked menu action");

	auto *allChars = menus.command(IDM_VIEW_ALL_CHARACTERS);
	auto *allCharsBtn = qobject_cast<QToolButton *>(bar->widgetForAction(allChars));
	require(allCharsBtn && allCharsBtn->popupMode() == QToolButton::MenuButtonPopup && allCharsBtn->menu(),
		"Show All Characters button has upstream dropdown menu");
	const QList<int> expectedDropdown{IDM_VIEW_TAB_SPACE, IDM_VIEW_EOL, IDM_VIEW_NPC, IDM_VIEW_NPC_CCUNIEOL, 0, IDM_VIEW_ALL_CHARACTERS};
	QList<int> actualDropdown;
	for (auto *item : allCharsBtn->menu()->actions())
		actualDropdown.append(item->isSeparator() ? 0 : item->data().toInt());
	require(actualDropdown == expectedDropdown, "Show All Characters dropdown lists the 5 upstream symbol toggles");

	auto *create = menus.command(IDM_FILE_NEW);
	auto light = create->icon().pixmap(16).toImage();
	require(light.pixelColor(0, 0).alpha() == 0, "classic BMP background blends into the toolbar");
	require(light.pixelColor(7, 6) == QImage(":/toolbar/standard/toolbar/newFile.bmp").pixelColor(7, 6),
		"classic BMP artwork retained");
	palette.setColor(QPalette::Window, Qt::black);
	app.setPalette(palette);
	QApplication::processEvents();
	const auto dark = QIcon(":/toolbar/dark/toolbar/regular/new_off.ico").pixmap(16).toImage();
	require(!dark.isNull() && create->icon().pixmap(16).toImage() == dark && dark != light,
		"palette change selects original dark regular icons");
	const auto disabled = QIcon(":/toolbar/dark/toolbar/regular/save_dis.ico").pixmap(16).toImage();
	require(!disabled.isNull() && save->icon().pixmap(16, QIcon::Disabled).toImage() == disabled,
		"dark theme uses original disabled artwork");
	std::puts("PASS toolbar order, original light/dark icons, accessible labels, enable/check state, click and shortcut");
}
