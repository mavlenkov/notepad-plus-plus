#pragma once

#include <algorithm>
#include <iterator>

#include <QEvent>
#include <QSettings>
#include <QTabWidget>

#include "ScintillaEditBase.h"
#include "SciLexer.h"
#include "upstream-menu.h"

class ViewOptions final : public QObject
{
public:
	ViewOptions(UpstreamMenu &menus, QSettings &settings, QTabWidget &tabs, QTabWidget *other = nullptr) :
		QObject(&tabs), _menus(menus), _settings(settings), _views{&tabs}
	{
		if (other)
			_views.append(other);
		for (const auto &option : options)
		{
			auto *action = menus.activate(option.id);
			action->setCheckable(true);
			action->setChecked(settings.value(option.key, option.initial).toBool());
			connect(action, &QAction::triggered, this, [this, option](bool show) {
				setOption(option, show);
				updateAllChecked();
			});
		}
		auto *all = menus.activate(IDM_VIEW_ALL_CHARACTERS);
		all->setCheckable(true);
		updateAllChecked();
		connect(all, &QAction::triggered, this, [this](bool show) {
			for (const auto &option : options)
				if (option.symbol)
					setOption(option, show);
		});
		for (auto *view : _views)
			for (int i = 0; i < view->count(); ++i)
				attach(*static_cast<ScintillaEditBase *>(view->widget(i)));
	}

	void attach(ScintillaEditBase &editor)
	{
		for (const auto &option : options)
			apply(editor, option.id, _menus.command(option.id)->isChecked());
		applyColours(editor);
		editor.installEventFilter(this);
		connect(&editor, &ScintillaEditBase::zoom, this, &ViewOptions::zoomChanged, Qt::UniqueConnection);
	}

	static void languageChanged(ScintillaEditBase &editor, int language)
	{
		const int previous = editor.property(languageProperty).toInt();
		if (previous != language)
		{
			// Style numbers used for hidden ANSI sequences can be tokens in the next language.
			setAnsiVisible(editor, previous, true);
			editor.setProperty(languageProperty, language);
		}
		if (editor.send(SCI_GETINDENTATIONGUIDES) != SC_IV_NONE)
			editor.send(SCI_SETINDENTATIONGUIDES, guideMode(language));
		const auto esc = reinterpret_cast<uptr_t>("\x1B");
		setAnsiVisible(editor, language, editor.send(SCI_GETREPRESENTATIONAPPEARANCE, esc) & SC_REPRESENTATION_BLOB);
	}

private:
	struct Option { int id; const char *key; bool initial, symbol; };
	static constexpr Option options[]{
		{IDM_VIEW_TAB_SPACE, "View/whiteSpaceShow", false, true},
		{IDM_VIEW_EOL, "View/eolShow", false, true},
		{IDM_VIEW_NPC, "View/npcShow", false, true},
		{IDM_VIEW_NPC_CCUNIEOL, "View/ccShow", true, true},
		{IDM_VIEW_INDENT_GUIDE, "View/indentGuideLine", true, false},
		{IDM_VIEW_WRAP_SYMBOL, "View/wrapSymbolShow", false, false}
	};
	struct Representation { const char *bytes, *abbreviation; };
	struct Colours { int whitespace, guideForeground, guideBackground; };
#include "view-data.inc"
	static constexpr auto languageProperty = "nppViewLanguage";
	UpstreamMenu &_menus;
	QSettings &_settings;
	QList<QTabWidget *> _views;

	void setOption(const Option &option, bool show)
	{
		_menus.command(option.id)->setChecked(show);
		_settings.setValue(option.key, show);
		for (auto *view : _views)
			for (int i = 0; i < view->count(); ++i)
				apply(*static_cast<ScintillaEditBase *>(view->widget(i)), option.id, show);
	}

	void updateAllChecked()
	{
		const bool all = std::all_of(std::begin(options), std::end(options), [this](const Option &option) {
			return !option.symbol || _menus.command(option.id)->isChecked();
		});
		_menus.command(IDM_VIEW_ALL_CHARACTERS)->setChecked(all);
	}

	static void applyColours(ScintillaEditBase &editor)
	{
		const auto &theme = colours[editor.palette().color(QPalette::Base).lightness() < 128];
		editor.send(SCI_SETWHITESPACEFORE, true, theme.whitespace);
		editor.send(SCI_STYLESETFORE, STYLE_INDENTGUIDE, theme.guideForeground);
		editor.send(SCI_STYLESETBACK, STYLE_INDENTGUIDE, theme.guideBackground);
	}

	bool eventFilter(QObject *object, QEvent *event) override
	{
		if (event->type() == QEvent::PaletteChange)
			applyColours(*static_cast<ScintillaEditBase *>(object));
		return QObject::eventFilter(object, event);
	}

	static int guideMode(int language)
	{
		// ScintillaEditView::isPythonStyleIndentation selects these document types.
		static constexpr int forward[]{IDM_LANG_PYTHON, IDM_LANG_COFFEESCRIPT, IDM_LANG_HASKELL, IDM_LANG_C,
			IDM_LANG_CPP, IDM_LANG_OBJC, IDM_LANG_CS, IDM_LANG_JAVA, IDM_LANG_PHP, IDM_LANG_JS,
			IDM_LANG_MAKEFILE, IDM_LANG_ASN1, IDM_LANG_GDSCRIPT};
		return std::find(std::begin(forward), std::end(forward), language) == std::end(forward)
			? SC_IV_LOOKBOTH : SC_IV_LOOKFORWARD;
	}

	static void setAnsiVisible(ScintillaEditBase &editor, int language, bool show)
	{
		if (language == IDM_LANG_ERRORLIST)
		{
			editor.send(SCI_STYLESETVISIBLE, SCE_ERR_ESCSEQ, show);
			editor.send(SCI_STYLESETVISIBLE, SCE_ERR_ESCSEQ_UNKNOWN, show);
		}
		else if (language == IDM_LANG_ESCSEQ)
		{
			editor.send(SCI_STYLESETVISIBLE, SCE_ESCSEQ_IDENTIFIER, show);
			editor.send(SCI_STYLESETVISIBLE, SCE_ESCSEQ_UNKNOWN, show);
		}
	}

	static void whitespaceSize(ScintillaEditBase &editor)
	{
		if (editor.send(SCI_GETVIEWWS) != SCWS_INVISIBLE)
		{
			const int scale = qRound(2 * editor.logicalDpiX() / 96.0);
			const int zoom = static_cast<int>(editor.send(SCI_GETZOOM)) / 2;
			const int size = std::max(3, scale + zoom);
			editor.send(SCI_SETWHITESPACESIZE, std::max(2, (size + 1) / 2));
		}
	}

	void zoomChanged() { whitespaceSize(*static_cast<ScintillaEditBase *>(sender())); }

	static void apply(ScintillaEditBase &editor, int id, bool show)
	{
		const int language = editor.property(languageProperty).toInt();
		switch (id)
		{
			case IDM_VIEW_TAB_SPACE:
				editor.send(SCI_SETVIEWWS, show ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE);
				whitespaceSize(editor);
				return;
			case IDM_VIEW_EOL:
				editor.send(SCI_SETVIEWEOL, show);
				return;
			case IDM_VIEW_INDENT_GUIDE:
				editor.send(SCI_SETINDENTATIONGUIDES, show ? guideMode(language) : SC_IV_NONE);
				return;
			case IDM_VIEW_WRAP_SYMBOL:
				editor.send(SCI_SETWRAPVISUALFLAGSLOCATION, SC_WRAPVISUALFLAGLOC_DEFAULT);
				editor.send(SCI_SETWRAPVISUALFLAGS, show ? SC_WRAPVISUALFLAG_END : SC_WRAPVISUALFLAG_NONE);
				return;
			case IDM_VIEW_NPC:
				for (const auto &entry : nonPrinting)
				{
					const auto key = reinterpret_cast<uptr_t>(entry.bytes);
					if (show)
						editor.sends(SCI_SETREPRESENTATION, key, entry.abbreviation);
					else
						editor.send(SCI_CLEARREPRESENTATION, key);
				}
				break;
			case IDM_VIEW_NPC_CCUNIEOL:
				for (const auto &entry : controlCharacters)
				{
					const auto key = reinterpret_cast<uptr_t>(entry.bytes);
					editor.sends(SCI_SETREPRESENTATION, key, show ? entry.abbreviation : "\xE2\x80\x8B");
					if (!show)
						editor.send(SCI_SETREPRESENTATIONAPPEARANCE, key, SC_REPRESENTATION_PLAIN);
				}
				setAnsiVisible(editor, language, show);
				break;
		}
		// Changing character representations doesn't invalidate Scintilla's cached line widths.
		const bool eol = editor.send(SCI_GETVIEWEOL);
		editor.send(SCI_SETVIEWEOL, !eol);
		editor.send(SCI_SETVIEWEOL, eol);
	}
};
