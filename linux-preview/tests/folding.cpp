#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QMainWindow>
#include <QTabWidget>
#include <QTest>

#include "../bookmarks.h"
#include "../folding.h"
#include "../languages.h"
#include "../upstream-menu.h"

static void require(bool ok, const char *message)
{
	if (!ok)
	{
		std::fprintf(stderr, "FAIL %s\n", message);
		std::exit(1);
	}
}

static bool expanded(ScintillaEditBase &editor, int line) { return editor.send(SCI_GETFOLDEXPANDED, line); }

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QMainWindow window;
	auto *tabs = new QTabWidget(&window);
	window.setCentralWidget(tabs);
	UpstreamMenu menus(window.menuBar());
	for (int id : NppFolding::commandIds)
	{
		auto *action = menus.activate(id);
		require(action && !action->shortcut().isEmpty(), "original fold menu binding");
		QObject::connect(action, &QAction::triggered, &window, [=] {
			NppFolding::execute(*static_cast<ScintillaEditBase *>(tabs->currentWidget()), id);
		});
	}
	window.resize(720, 430);
	window.show();
	struct Sample { int language; const char *name, *text; };
	const Sample samples[]{
		{IDM_LANG_RUST, "fold.rs", "fn root() {\n    if true {\n        loop {\n            break;\n        }\n    }\n}\nfn other() {\n    root();\n}\n"},
		{IDM_LANG_CPP, "fold.cpp", "void root() {\n  if (true) {\n    while (false) {\n      break;\n    }\n  }\n}\nvoid other() {\n  root();\n}\n"},
		{IDM_LANG_PYTHON, "fold.py", "def root():\n        if True:\n             while False:\n                      pass\n             return 2\n        return 1\nprint(0)\ndef other():\n        root()\n"}
	};
	auto key = [&](ScintillaEditBase &editor, const char *binding) {
		editor.setFocus();
		const auto chord = QKeySequence(QString::fromLatin1(binding))[0];
		QTest::keyClick(&editor, chord.key(), chord.keyboardModifiers());
		app.processEvents();
	};
	for (const auto &sample : samples)
	{
		auto *page = new ScintillaEditBase(tabs);
		tabs->setCurrentIndex(tabs->addTab(page, sample.name));
		page->send(SCI_SETCODEPAGE, SC_CP_UTF8);
		page->send(SCI_SETMARGINWIDTHN, 0, 30);
		NppBookmarks::install(*page, nullptr);
		NppFolding::install(*page);
		page->sends(SCI_SETTEXT, 0, sample.text);
		page->send(SCI_EMPTYUNDOBUFFER);
		page->send(SCI_SETSAVEPOINT);
		require(Languages::apply(*page, sample.language), sample.name);
		NppFolding::languageChanged(*page, sample.language);
		app.processEvents();
		for (int i : {0, 1, 2, 7})
			require(page->send(SCI_GETFOLDLEVEL, i) & SC_FOLDLEVELHEADERFLAG, "real lexer provided expected header");
		require(page->send(SCI_GETMARGINWIDTHN, 3) == NppFolding::marginWidth(*page)
			&& static_cast<unsigned>(page->send(SCI_GETMARGINMASKN, 3)) == SC_MASK_FOLDERS
			&& page->send(SCI_MARKERSYMBOLDEFINED, SC_MARKNUM_FOLDEROPEN) == SC_MARK_BOXMINUS
			&& page->send(SCI_GETMARGINMASKN, 1) == NppBookmarks::mask, "independent fold and bookmark fields");
		NppBookmarks::set(*page, 3);
		key(*page, "Alt+2");
		require(expanded(*page, 0) && !expanded(*page, 1) && expanded(*page, 2)
			&& !page->send(SCI_GETLINEVISIBLE, 2) && expanded(*page, 7), "level 2 skips inner and outer headers");
		key(*page, "Alt+2");
		require(!expanded(*page, 1), "repeated collapse is idempotent");
		key(*page, "Alt+Shift+2");
		require(page->send(SCI_GETALLLINESVISIBLE), "expand level 2");
		key(*page, "Alt+3"); key(*page, "Alt+2"); key(*page, "Alt+Shift+2");
		require(!expanded(*page, 2) && !page->send(SCI_GETLINEVISIBLE, 3), "opening parent preserves contracted child");
		key(*page, "Alt+Shift+0");
		page->send(SCI_GOTOLINE, 3);
		key(*page, "Ctrl+Alt+F");
		require(!expanded(*page, 2) && expanded(*page, 1), "collapse current from inside the nearest block");
		key(*page, "Ctrl+Alt+Shift+F");
		require(expanded(*page, 2) && page->send(SCI_GETALLLINESVISIBLE), "expand current");
		page->send(SCI_GOTOLINE, 0);
		key(*page, "Alt+0");
		require(!expanded(*page, 0) && !expanded(*page, 1) && !expanded(*page, 2) && !expanded(*page, 7),
			"collapse all contracts every nested level");
		key(*page, "Alt+Shift+0");
		const int foldX = page->send(SCI_GETMARGINWIDTHN, 0) + page->send(SCI_GETMARGINWIDTHN, 1)
			+ page->send(SCI_GETMARGINWIDTHN, 2) + NppFolding::marginWidth(*page) / 2;
		const auto scale = NppBookmarks::coordinateScale(*page);
		const QPoint header(qRound(foldX / scale), qRound(page->send(SCI_TEXTHEIGHT, 0) / (2 * scale)));
		QTest::mouseClick(page->viewport(), Qt::LeftButton, Qt::NoModifier, header);
		require(!expanded(*page, 0) && expanded(*page, 1), "ordinary click preserves embedded folds");
		QTest::mouseClick(page->viewport(), Qt::LeftButton, Qt::ShiftModifier, header);
		require(expanded(*page, 0) && expanded(*page, 1), "Shift-click expands descendants");
		QTest::mouseClick(page->viewport(), Qt::LeftButton, Qt::ControlModifier, header);
		require(!expanded(*page, 0) && !expanded(*page, 1) && !expanded(*page, 2), "Ctrl-click contracts entire subtree");
		QTest::mouseClick(page->viewport(), Qt::LeftButton, Qt::ShiftModifier | Qt::ControlModifier, header);
		require(expanded(*page, 0) && expanded(*page, 1) && expanded(*page, 2), "Shift has priority over Ctrl");
		require(!NppBookmarks::has(*page, 0) && NppBookmarks::has(*page, 3), "fold gestures preserve bookmarks");
		page->send(SCI_SETREADONLY, true);
		key(*page, "Alt+1");
		require(!expanded(*page, 0) && !page->send(SCI_GETMODIFY) && !page->send(SCI_CANUNDO),
			"view commands work in read-only mode without modifying text or undo");
		require(QByteArray(reinterpret_cast<const char *>(page->send(SCI_GETCHARACTERPOINTER)), page->send(SCI_GETLENGTH)) == sample.text,
			"fold commands preserve bytes");
	}
	auto &python = *static_cast<ScintillaEditBase *>(tabs->currentWidget());
	auto &rust = *static_cast<ScintillaEditBase *>(tabs->widget(0));
	tabs->setCurrentWidget(&rust);
	key(rust, "Alt+Shift+0");
	require(!expanded(python, 0), "another tab keeps its own folds");
	require(Languages::apply(python, IDM_LANG_TEXT), "normal text lexer");
	NppFolding::languageChanged(python, IDM_LANG_TEXT);
	require(!python.send(SCI_GETMARGINWIDTHN, 3) && python.send(SCI_GETALLLINESVISIBLE)
		&& NppBookmarks::has(python, 3), "changing language reveals folded text and preserves bookmarks");
	tabs->setCurrentWidget(&python);
	key(python, "Alt+0");
	require(python.send(SCI_GETALLLINESVISIBLE), "normal text has no foldable headers");
	QByteArray deep;
	for (int width : {0, 3, 8, 9, 17, 19, 23, 31})
		deep += QByteArray(width, ' ') + "if True:\n";
	deep += QByteArray(34, ' ') + "pass\n";
	deep += QByteArray("print(0)\n").repeated(100);
	python.send(SCI_SETREADONLY, false);
	python.sends(SCI_SETTEXT, 0, deep.constData());
	require(Languages::apply(python, IDM_LANG_PYTHON), "deep indentation fixture");
	NppFolding::languageChanged(python, IDM_LANG_PYTHON);
	for (int depth = 1; depth <= 8; ++depth)
	{
		menus.command(IDM_VIEW_FOLD + depth)->trigger();
		for (int header = 0; header < 8; ++header)
			require(expanded(python, header) == (header != depth - 1), "single selected depth in an eight-level document");
		menus.command(IDM_VIEW_UNFOLD + depth)->trigger();
		require(python.send(SCI_GETALLLINESVISIBLE) && python.updatesEnabled(), "bulk operation restores painting and all visible lines");
	}
	std::puts("PASS native fold markers, mouse gestures, shortcut levels, current/all blocks, Python/C++/Rust, tabs, plain text and bookmarks");
}
