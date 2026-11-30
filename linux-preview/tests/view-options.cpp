#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QMainWindow>
#include <QTest>
#include <QToolBar>
#include <QToolButton>

#include "../view-options.h"

static void require(bool ok, const char *message)
{
	if (!ok)
	{
		std::fprintf(stderr, "FAIL %s\n", message);
		std::exit(1);
	}
}

static QByteArray representation(ScintillaEditBase &editor, const char *bytes)
{
	const auto key = reinterpret_cast<uptr_t>(bytes);
	const auto length = editor.send(SCI_GETREPRESENTATION, key);
	QByteArray value(length + 1, 0);
	editor.send(SCI_GETREPRESENTATION, key, reinterpret_cast<sptr_t>(value.data()));
	value.truncate(length);
	return value;
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	const QString config = QString::fromLocal8Bit(argv[1]);
	QSettings settings(config, QSettings::IniFormat);
	QMainWindow window;
	UpstreamMenu menus(window.menuBar());
	auto *tabs = new QTabWidget(&window);
	window.setCentralWidget(tabs);
	ViewOptions options(menus, settings, *tabs);
	const auto add = [&](const char *title, int language) -> ScintillaEditBase & {
		auto *page = new ScintillaEditBase(tabs);
		page->send(SCI_SETCODEPAGE, SC_CP_UTF8);
		ViewOptions::languageChanged(*page, language);
		tabs->addTab(page, title);
		options.attach(*page);
		return *page;
	};
	auto &first = add("input.rs", IDM_LANG_RUST);
	auto &second = add("input.py", IDM_LANG_PYTHON);
	auto *all = menus.command(IDM_VIEW_ALL_CHARACTERS);
	auto *toolbar = window.addToolBar("View");
	toolbar->addAction(all);
	auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(all));
	window.resize(720, 350);
	window.show();
	app.processEvents();

	const auto checked = [&](int id) { return menus.command(id)->isChecked(); };
	const auto click = [&](int id) { menus.command(id)->trigger(); app.processEvents(); };
	require(button && !button->isChecked() && !checked(IDM_VIEW_NPC) && checked(IDM_VIEW_NPC_CCUNIEOL),
		"default menu and toolbar checks");
	require(first.send(SCI_GETINDENTATIONGUIDES) == SC_IV_LOOKBOTH && second.send(SCI_GETINDENTATIONGUIDES) == SC_IV_LOOKFORWARD,
		"Rust and Python indentation defaults");
	require(!first.send(SCI_GETWRAPVISUALFLAGS) && !first.send(SCI_GETVIEWEOL) && !first.send(SCI_GETVIEWWS),
		"spaces, line ends and wrap marks start hidden");
	require(representation(first, "\x00") == "NUL" && representation(first, "\xE2\x80\xA8") == "LS"
		&& representation(first, "\xE2\x80\x8D").isEmpty(), "original controls and initially hidden nonprinting marks");
	const QByteArray bytes("A\xC2\xA0 #\r\n\t  \xE2\x80\x8B");
	first.send(SCI_ADDTEXT, bytes.size(), reinterpret_cast<sptr_t>(bytes.constData()));
	first.send(SCI_SETSEL, 3, 1);
	first.send(SCI_SETSAVEPOINT);
	const auto width = first.send(SCI_POINTXFROMPOSITION, 0, 3) - first.send(SCI_POINTXFROMPOSITION, 0, 1);
	QTest::mouseClick(button, Qt::LeftButton);
	app.processEvents();
	for (auto *editor : {&first, &second})
	{
		require(editor->send(SCI_GETVIEWWS) == SCWS_VISIBLEALWAYS && editor->send(SCI_GETVIEWEOL), "all open tabs update");
		require(representation(*editor, "\xC2\xA0") == "NBSP" && representation(*editor, "\xE2\x81\xA1") == "(FA)"
			&& representation(*editor, "\xC2\x85") == "NEL", "Unicode abbreviations");
	}
	require(first.send(SCI_POINTXFROMPOSITION, 0, 3) - first.send(SCI_POINTXFROMPOSITION, 0, 1) > width,
		"the first line immediately expands to show NBSP");
	require(button->isChecked() && checked(IDM_VIEW_NPC) && checked(IDM_VIEW_EOL), "all individual checks follow master");
	click(IDM_VIEW_ALL_CHARACTERS);
	require(!checked(IDM_VIEW_TAB_SPACE) && !checked(IDM_VIEW_EOL) && !checked(IDM_VIEW_NPC) && !checked(IDM_VIEW_NPC_CCUNIEOL)
		&& checked(IDM_VIEW_INDENT_GUIDE) && !checked(IDM_VIEW_WRAP_SYMBOL), "master clears only the four symbol choices");
	click(IDM_VIEW_ALL_CHARACTERS);
	click(IDM_VIEW_NPC_CCUNIEOL);
	require(!button->isChecked() && checked(IDM_VIEW_NPC), "single toggle recalculates master");
	require(representation(first, "\x00") == "\xE2\x80\x8B" && representation(first, "\xC2\xA0") == "NBSP"
		&& representation(first, "\r") == "CR", "hidden controls leave nonprinting marks and CR unchanged");
	ViewOptions::languageChanged(first, IDM_LANG_ESCSEQ);
	require(!first.send(SCI_STYLEGETVISIBLE, SCE_ESCSEQ_IDENTIFIER), "ANSI code follows hidden control setting");
	ViewOptions::languageChanged(first, IDM_LANG_ERRORLIST);
	require(first.send(SCI_STYLEGETVISIBLE, SCE_ESCSEQ_IDENTIFIER) && !first.send(SCI_STYLEGETVISIBLE, SCE_ERR_ESCSEQ),
		"switching ANSI lexers restores previous token styles");
	ViewOptions::languageChanged(first, IDM_LANG_CPP);
	require(first.send(SCI_STYLEGETVISIBLE, SCE_ERR_ESCSEQ) && first.send(SCI_GETINDENTATIONGUIDES) == SC_IV_LOOKFORWARD,
		"switching to C++ restores tokens and changes guide mode");
	click(IDM_VIEW_NPC_CCUNIEOL);
	require(button->isChecked() && first.send(SCI_GETREPRESENTATIONAPPEARANCE, reinterpret_cast<uptr_t>("\x00")) == SC_REPRESENTATION_BLOB,
		"individual toggle restores default rounded labels and master check");
	click(IDM_VIEW_NPC);
	click(IDM_VIEW_INDENT_GUIDE);
	click(IDM_VIEW_WRAP_SYMBOL);
	first.send(SCI_SETZOOM, 12);
	require(first.send(SCI_GETWHITESPACESIZE) > 2, "whitespace dots scale with zoom");
	auto &third = add("third", IDM_LANG_TEXT);
	require(!third.send(SCI_GETINDENTATIONGUIDES) && third.send(SCI_GETWRAPVISUALFLAGS) == SC_WRAPVISUALFLAG_END
		&& third.send(SCI_GETWRAPMODE) == SC_WRAP_NONE && third.send(SCI_GETVIEWEOL)
		&& representation(third, "\xC2\xA0").isEmpty(), "new tabs inherit global flags without changing wrapping");
	require(!first.send(SCI_GETMODIFY) && first.send(SCI_CANUNDO) && first.send(SCI_GETCURRENTPOS) == 1
		&& first.send(SCI_GETANCHOR) == 3 && tabs->currentWidget() == &first, "selection, undo, dirty and active tab preserved");
	require(QByteArray(reinterpret_cast<const char *>(first.send(SCI_GETRANGEPOINTER, 0, bytes.size())), bytes.size()) == bytes,
		"display actions preserve exact document bytes");
	settings.sync();
	QSettings reloaded(config, QSettings::IniFormat);
	QMainWindow next;
	UpstreamMenu nextMenu(next.menuBar());
	QTabWidget nextTabs;
	ViewOptions nextOptions(nextMenu, reloaded, nextTabs);
	require(!nextMenu.command(IDM_VIEW_ALL_CHARACTERS)->isChecked() && nextMenu.command(IDM_VIEW_WRAP_SYMBOL)->isChecked()
		&& nextMenu.command(IDM_VIEW_TAB_SPACE)->isChecked() && !nextMenu.command(IDM_VIEW_INDENT_GUIDE)->isChecked(),
		"independent preferences survive restart");
	std::puts("PASS view defaults, combined and independent options, Unicode badges, layout, language changes, zoom, new tabs and persistence");
}
