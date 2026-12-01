#pragma once

#include <functional>
#include <initializer_list>
#include <optional>
#include <utility>

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSettings>
#include <QSlider>
#include <QTabBar>
#include <QTextLayout>
#include <QToolButton>

#include "../PowerEditor/src/ScintillaComponent/FindReplaceDlg_rc.h"
#include "find-history.h"
#include "ui-language.h"

class FindDialog : public QDialog
{
public:
	enum class Action : unsigned { Next, Previous, Replace, ReplaceAll, Count, ReplaceAllOpen, FindAllCurrent, FindAllOpen, MarkAll, ClearMarks, CopyMarked };
	enum class Query { Field, Last };
	enum class Mode : unsigned { Normal, Extended, Regex };
	enum Flag : unsigned { WholeWord = 1, MatchCase = 2, Wrap = 4, DotNewline = 8, InSelection = 16, Backwards = 32, BookmarkLine = 64, PurgeMarks = 128 };
	using Handler = std::function<QString(Action, Mode, unsigned, const QString &, const QString &, QString &hint, bool &markSucceeded)>;

	FindDialog(QWidget *owner, Handler handler, std::function<void()> focusEditor, std::function<qsizetype()> selectedCharacters, QSettings *prefs = nullptr);
	void showTab(bool replace, const QString &selectedText = {}, std::optional<qsizetype> initialSelection = {})
	{
		showPage(replace ? ReplaceTab : FindTab, selectedText, initialSelection);
	}
	void showMark(const QString &selectedText = {}, std::optional<qsizetype> initialSelection = {})
	{
		showPage(MarkTab, selectedText, initialSelection);
	}
	void repeat(bool backwards, Query query = Query::Field);
	void findSelection(const QString &pattern, bool backwards, bool setFindText);

protected:
	void reject() override;
	void changeEvent(QEvent *event) override;
	bool eventFilter(QObject *receiver, QEvent *event) override;

private:
	enum Tab { FindTab, ReplaceTab, MarkTab = 4 };
	Handler _handler;
	QString _lastSearch;
	std::function<void()> _focusEditor;
	std::function<qsizetype()> _selectedCharacters;
	std::optional<qsizetype> _openingSelection;
	bool _pendingOpeningActivation = false;
	int _selectionThreshold = 1024;
	bool _scopeLost = false;
	QTabBar *_tabs;
	QGridLayout *_body;
	FindHistoryField *_find;
	FindHistoryField *_replacement;
	QLabel *_replacementLabel;
	QToolButton *_swap;
	QPushButton *_next;
	QPushButton *_previous;
	QCheckBox *_twoDirections;
	QPushButton *_count;
	QPushButton *_replace;
	QPushButton *_replaceAll;
	QPushButton *_findAllCurrent;
	QPushButton *_findAllOpen;
	QPushButton *_replaceAllOpen;
	QCheckBox *_confirmAll;
	QWidget *_markPanel;
	QGridLayout *_markButtons;
	QPushButton *_markAll;
	QPushButton *_copyMarked;
	QPushButton *_close;
	QCheckBox *_bookmarkLine;
	QCheckBox *_purgeMarks;
	QCheckBox *_inSelection = nullptr;
	QCheckBox *_backwards;
	QCheckBox *_wholeWord;
	QCheckBox *_matchCase;
	QCheckBox *_wrap;
	QRadioButton *_extended;
	QRadioButton *_regex;
	QCheckBox *_dotNewline;
	QGroupBox *_transparency = nullptr;
	QRadioButton *_always;
	QSlider *_opacity = nullptr;
	QLabel *_status;

	FindHistoryField *makeField(const QString &caption, QSettings *prefs, bool replacement);
	void bindPreferences(QSettings &prefs, QRadioButton *normal);
	static QString label(int id, const QString &english) { return NppUiLanguage::dialog("Find", id, english); }
	static QString accessibleCaption(QString text);
	QPushButton *makeButton(const QString &text, bool wrap = false);
	void setTab(int index);
	void showPage(int index, const QString &selectedText, std::optional<qsizetype> initialSelection);
	void selectPage(int index);
	void cyclePage(int direction);
	void updateMode();
	void updateSelection(bool activated = false);
	void setStatus(const QString &message = {}, const QString &hint = {}, std::optional<bool> markSucceeded = {});
	void updateOpacity();
	void findByDirection();
	unsigned literalFlags() const;
	void run(Action action, Query query = Query::Field);
};

inline FindDialog::FindDialog(QWidget *owner, Handler handler, std::function<void()> focusEditor,
	std::function<qsizetype()> selectedCharacters, QSettings *prefs) : QDialog(owner), _handler(std::move(handler)),
	_focusEditor(std::move(focusEditor)), _selectedCharacters(std::move(selectedCharacters))
{
	setObjectName("findDialog");
	setWindowFlag(Qt::WindowContextHelpButtonHint, false);
	setSizeGripEnabled(true);
	auto *outer = new QVBoxLayout(this);
	outer->setSpacing(0);
	_tabs = new QTabBar(this);
	_tabs->setExpanding(false);
	const auto title = [](const char *key, const QString &english) { return NppUiLanguage::attribute("Find", key, english); };
	_tabs->addTab(title("titleFind", "Find"));
	_tabs->addTab(title("titleReplace", "Replace"));
	for (const auto &name : {title("titleFindInFiles", "Find in Files"), title("titleFindInProjects", "Find in Projects")})
		_tabs->setTabEnabled(_tabs->addTab(name), false);
	_tabs->addTab(title("titleMark", "Mark"));
	outer->addWidget(_tabs);
	auto *panel = new QFrame(this);
	panel->setFrameShape(QFrame::StyledPanel);
	outer->addWidget(panel);
	_body = new QGridLayout(panel);
	_body->setVerticalSpacing(3);
	_body->setColumnStretch(1, 1);

	auto *findLabel = new QLabel(label(IDFINDWHAT_STATIC, "&Find what:"), this);
	_replacementLabel = new QLabel(label(ID_STATICTEXT_REPLACE, "Rep&lace with:"), this);
	_find = makeField(findLabel->text(), prefs, false);
	_replacement = makeField(_replacementLabel->text(), prefs, true);
	findLabel->setBuddy(_find);
	_replacementLabel->setBuddy(_replacement);
	_body->setColumnMinimumWidth(0, _replacementLabel->sizeHint().width());
	_body->addWidget(findLabel, 0, 0, Qt::AlignRight);
	_body->addWidget(_find, 0, 1, 1, 2);
	_body->addWidget(_replacementLabel, 1, 0, Qt::AlignRight);
	_body->addWidget(_replacement, 1, 1, 1, 2);
	_swap = new QToolButton(this);
	_swap->setText(QStringLiteral("⇅"));
	const auto swapText = label(IDC_SWAP_FIND_REPLACE, "⇅ Swap Find with Replace");
	_swap->setAccessibleName(accessibleCaption(swapText.startsWith(u'⇅') ? swapText.mid(1) : swapText));
	_swap->setToolTip(_swap->accessibleName());
	auto *swapMenu = new QMenu(_swap);
	auto swapFields = [this] {
		const auto previous = _find->currentText();
		_find->setEditText(_replacement->currentText());
		_replacement->setEditText(previous);
	};
	swapMenu->addAction(swapText, this, swapFields);
	swapMenu->addAction(label(IDC_COPY_FIND2REPLACE, "⤵ Copy from Find to Replace"), this,
		[this] { _replacement->setEditText(_find->currentText()); });
	swapMenu->addAction(label(IDC_COPY_REPLACE2FIND, "⤴ Copy from Replace to Find"), this,
		[this] { _find->setEditText(_replacement->currentText()); });
	_swap->setMenu(swapMenu);
	_swap->setPopupMode(QToolButton::MenuButtonPopup);
	connect(_swap, &QToolButton::clicked, this, swapFields);
	_body->addWidget(_swap, 0, 3, 2, 1, Qt::AlignCenter);

	_next = makeButton(label(1, "Find Next"));
	_next->setObjectName("findNext");
	_next->setAccessibleName(accessibleCaption(_next->text()));
	_next->setDefault(true);
	_previous = makeButton(label(IDC_FINDPREV, "▲"));
	_previous->setObjectName("findPrevious");
	_previous->setAccessibleName(accessibleCaption(NppUiLanguage::menu("Commands", QStringLiteral("43010"), "Find &Previous")));
	_previous->setToolTip(_previous->accessibleName() + " (" + QKeySequence(Qt::SHIFT | Qt::Key_F3).toString(QKeySequence::NativeText) + ')');
	auto *directions = new QHBoxLayout;
	directions->setSpacing(3);
	directions->addWidget(_previous);
	directions->addWidget(_next, 1);
	_body->addLayout(directions, 0, 4);
	_twoDirections = new QCheckBox(this);
	_twoDirections->setObjectName("twoFindButtons");
	_twoDirections->setAccessibleName(NppUiLanguage::misc("two-find-buttons-tip", "2 find buttons mode"));
	_twoDirections->setToolTip(_twoDirections->accessibleName());
	_body->addWidget(_twoDirections, 0, 5);
	_count = makeButton(label(IDCCOUNTALL, "Coun&t"));
	_replace = makeButton(label(IDREPLACE, "&Replace"));
	_replaceAll = makeButton(label(IDREPLACEALL, "Replace &All"));
	_findAllCurrent = makeButton(label(IDC_FINDALL_CURRENTFILE, "Find All in Current Document"), true);
	_findAllOpen = makeButton(label(IDC_FINDALL_OPENEDFILES, "Find All in All &Opened Documents"), true);
	_replaceAllOpen = makeButton(label(IDC_REPLACE_OPENEDFILES, "Replace All in All &Opened Documents"), true);
	_confirmAll = new QCheckBox(this);
	_confirmAll->setObjectName("confirmReplaceAllOpen");
	_confirmAll->setToolTip(NppUiLanguage::misc("confirm-replace-in-all-open-docs-tip", "Confirm \"Replace All in All Opened Documents\" action"));
	_confirmAll->setAccessibleName(_confirmAll->toolTip());
	_confirmAll->setChecked(true);
	_body->addWidget(_confirmAll, 3, 5);
	_body->addWidget(_count, 1, 4);
	_body->addWidget(_replace, 1, 4);
	_body->addWidget(_findAllCurrent, 2, 4);
	_body->addWidget(_replaceAll, 2, 4);
	_body->addWidget(_findAllOpen, 3, 4);
	_body->addWidget(_replaceAllOpen, 3, 4);
	_markPanel = new QWidget(panel);
	_markButtons = new QGridLayout(_markPanel);
	_markButtons->setContentsMargins(0, 0, 0, 0);
	_markButtons->setVerticalSpacing(2);
	auto *scopeFrame = new QGroupBox(_markPanel);
	scopeFrame->setAttribute(Qt::WA_TransparentForMouseEvents);
	_markButtons->addWidget(scopeFrame, 0, 0, 4, 4);
	_markButtons->setColumnMinimumWidth(0, 3);
	_markButtons->setColumnMinimumWidth(3, 3);
	_markButtons->setRowMinimumHeight(0, 2);
	_markButtons->setRowMinimumHeight(3, 2);
	_markAll = makeButton(label(IDCMARKALL, "Mark All"));
	auto *clearMarks = makeButton(label(IDC_CLEAR_ALL, "Clear all marks"));
	_copyMarked = makeButton(label(IDC_COPY_MARKED_TEXT, "Copy Marked Text"));
	_markAll->setObjectName("markAll");
	clearMarks->setObjectName("clearMarks");
	_copyMarked->setObjectName("copyMarked");
	_markButtons->addWidget(_markAll, 1, 2);
	_markButtons->addWidget(clearMarks, 2, 2);
	_markButtons->addWidget(_copyMarked, 4, 2);
	for (auto *button : {_markAll, clearMarks, _copyMarked})
		button->setFixedHeight(fontMetrics().height() + 8);
	scopeFrame->lower();
	_body->addWidget(_markPanel, 1, 0, 4, 5, Qt::AlignRight | Qt::AlignTop);
	_close = makeButton(label(2, "Close"));

	_inSelection = new QCheckBox(label(IDC_IN_SELECTION_CHECK, "In select&ion"), this);
	_inSelection->setObjectName("inSelection");
	_markButtons->setColumnMinimumWidth(1, _inSelection->sizeHint().width() + fontMetrics().horizontalAdvance(QLatin1Char('0')) * 7);
	_body->addWidget(_inSelection, 1, 2, 1, 2, Qt::AlignRight);
	auto *options = new QVBoxLayout;
	options->setSpacing(2);
	_bookmarkLine = new QCheckBox(label(IDC_MARKLINE_CHECK, "Book&mark line"), this);
	_bookmarkLine->setObjectName("bookmarkLine");
	_purgeMarks = new QCheckBox(label(IDC_PURGE_CHECK, "Purge for each search"), this);
	_purgeMarks->setObjectName("purgeMarks");
	_backwards = new QCheckBox(label(IDC_BACKWARDDIRECTION, "Backward direction"), this);
	_wholeWord = new QCheckBox(label(IDWHOLEWORD, "Match &whole word only"), this);
	_matchCase = new QCheckBox(label(IDMATCHCASE, "Match &case"), this);
	_wrap = new QCheckBox(label(IDWRAP, "Wra&p around"), this);
	_wrap->setChecked(true);
	options->addStretch();
	for (auto *check : { _bookmarkLine, _purgeMarks, _backwards, _wholeWord, _matchCase, _wrap })
		options->addWidget(check, 0, Qt::AlignLeft);
	_body->addLayout(options, 2, 0, 3, 2);

	auto *modes = new QGroupBox(label(IDC_MODE_STATIC, "Search mode"), this);
	auto *modeGrid = new QGridLayout(modes);
	modeGrid->setVerticalSpacing(2);
	auto *normal = new QRadioButton(label(IDNORMAL, "&Normal"), modes);
	_extended = new QRadioButton(label(IDEXTENDED, "E&xtended (\\n, \\r, \\t, \\0, \\x...)"), modes);
	_regex = new QRadioButton(label(IDREGEXP, "Re&gular expression"), modes);
	_dotNewline = new QCheckBox(label(IDREDOTMATCHNL, "&. matches newline"), modes);
	normal->setChecked(true);
	modeGrid->addWidget(normal, 0, 0, 1, 2);
	modeGrid->addWidget(_extended, 1, 0, 1, 2);
	modeGrid->addWidget(_regex, 2, 0);
	modeGrid->addWidget(_dotNewline, 2, 1);
	modeGrid->setColumnStretch(2, 1);
	_body->addWidget(modes, 5, 0, 1, 4, Qt::AlignLeft);
	_transparency = new QGroupBox(label(IDC_TRANSPARENT_CHECK, "Transparenc&y"), this);
	_transparency->setCheckable(true);
	_transparency->setChecked(true);
	auto *opacityLayout = new QVBoxLayout(_transparency);
	opacityLayout->setSpacing(2);
	auto *inactive = new QRadioButton(label(IDC_TRANSPARENT_LOSSFOCUS_RADIO, "On losing focus"), _transparency);
	_always = new QRadioButton(label(IDC_TRANSPARENT_ALWAYS_RADIO, "Always"), _transparency);
	inactive->setChecked(true);
	_opacity = new QSlider(Qt::Horizontal, _transparency);
	_opacity->setRange(20, 200);
	_opacity->setValue(150);
	_opacity->setAccessibleName(accessibleCaption(_transparency->title()));
	opacityLayout->addWidget(inactive);
	opacityLayout->addWidget(_always);
	opacityLayout->addWidget(_opacity);
	_body->addWidget(_transparency, 5, 4);
	_body->setRowStretch(4, 1);

	_status = new QLabel(this);
	_status->setObjectName("findStatus");
	_status->setTextFormat(Qt::PlainText);
	_status->setWordWrap(true);
	_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
	_status->setMinimumHeight(fontMetrics().height() + 6);
	outer->addWidget(_status);

	connect(_tabs, &QTabBar::currentChanged, this, &FindDialog::setTab);
	connect(_twoDirections, &QCheckBox::toggled, this, [this](bool split) {
		_previous->setVisible(split && _tabs->currentIndex() != MarkTab);
		_next->setText(split ? label(IDC_FINDNEXT, "▼ Find Next") : label(1, "Find Next"));
	});
	connect(_next, &QPushButton::clicked, this, &FindDialog::findByDirection);
	connect(_previous, &QPushButton::clicked, this, [this] { repeat(true); });
	connect(_count, &QPushButton::clicked, this, [this] { run(Action::Count); });
	connect(_replace, &QPushButton::clicked, this, [this] { run(Action::Replace); });
	connect(_replaceAll, &QPushButton::clicked, this, [this] { run(Action::ReplaceAll); });
	connect(_findAllCurrent, &QPushButton::clicked, this, [this] { run(Action::FindAllCurrent); });
	connect(_findAllOpen, &QPushButton::clicked, this, [this] { run(Action::FindAllOpen); });
	connect(_replaceAllOpen, &QPushButton::clicked, this, [this] { run(Action::ReplaceAllOpen); });
	connect(_markAll, &QPushButton::clicked, this, [this] { run(Action::MarkAll); });
	connect(clearMarks, &QPushButton::clicked, this, [this] { run(Action::ClearMarks); });
	connect(_copyMarked, &QPushButton::clicked, this, [this] { run(Action::CopyMarked); });
	connect(_inSelection, &QCheckBox::clicked, this, [this] { _scopeLost = false; });
	connect(_close, &QPushButton::clicked, this, &FindDialog::reject);
	connect(_regex, &QRadioButton::toggled, this, &FindDialog::updateMode);
	connect(_transparency, &QGroupBox::toggled, this, &FindDialog::updateOpacity);
	connect(_always, &QRadioButton::toggled, this, &FindDialog::updateOpacity);
	connect(_opacity, &QSlider::valueChanged, this, &FindDialog::updateOpacity);
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this, [this] { selectPage(FindTab); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_H), this, [this] { selectPage(ReplaceTab); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_M), this, [this] { selectPage(MarkTab); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), this, [this] { cyclePage(1); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), this, [this] { cyclePage(-1); });
	new QShortcut(QKeySequence(Qt::Key_F3), this, [this] { if (_tabs->currentIndex() != MarkTab) repeat(false); });
	new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), this, [this] { if (_tabs->currentIndex() != MarkTab) repeat(true); });
	_previous->hide();
	if (prefs)
		bindPreferences(*prefs, normal);
	setTab(0);
	updateMode();
	updateOpacity();
	resize(675, sizeHint().height());
}

inline QString FindDialog::accessibleCaption(QString text)
{
	// Win32 and Qt use "&X" and the CJK "(&X)" for mnemonics and "&&" for a literal ampersand.
	static const QRegularExpression mnemonic(QStringLiteral(R"(\(&.\)|&(&?))"));
	return text.replace(mnemonic, QStringLiteral("\\1")).trimmed();
}

inline FindHistoryField *FindDialog::makeField(const QString &caption, QSettings *prefs, bool replacement)
{
	auto name = accessibleCaption(caption);
	if (name.endsWith(u':') || name.endsWith(u'：'))
		name.chop(1);
	name = name.trimmed();
	auto *field = new FindHistoryField(this, prefs, replacement);
	field->setObjectName(replacement ? "replaceWith" : "findWhat");
	field->setAccessibleName(name);
	field->lineEdit()->setAccessibleName(name);
	field->lineEdit()->installEventFilter(this);
	field->installEventFilter(this);
	return field;
}

inline void FindDialog::bindPreferences(QSettings &prefs, QRadioButton *normal)
{
	_selectionThreshold = qBound(0, prefs.value("Search/inSelectionAutocheckThreshold", 1024).toInt(), 1024);
	auto bindCheck = [this, &prefs](QAbstractButton *button, const char *key) {
		button->setChecked(prefs.value(key, button->isChecked()).toBool());
		connect(button, &QAbstractButton::toggled, this, [&prefs, key](bool checked) { prefs.setValue(key, checked); });
	};
	bindCheck(_matchCase, "Search/MatchCase");
	bindCheck(_wholeWord, "Search/MatchWord");
	bindCheck(_backwards, "Search/Backwards");
	bindCheck(_wrap, "Search/Wrap");
	bindCheck(_dotNewline, "Search/DotMatchesNewline");
	bindCheck(_twoDirections, "Search/TwoButtons");
	bindCheck(_confirmAll, "Search/ConfirmReplaceAllOpen");
	bindCheck(_bookmarkLine, "Search/BookmarkLine");
	bindCheck(_purgeMarks, "Search/Purge");
	const auto mode = prefs.value("Search/Mode", 0).toInt();
	(mode == 2 ? _regex : mode == 1 ? _extended : normal)->setChecked(true);
	for (auto *radio : {normal, _extended, _regex})
		connect(radio, &QRadioButton::toggled, this, [this, &prefs, radio](bool checked) {
			if (checked)
				prefs.setValue("Search/Mode", radio == _regex ? 2 : radio == _extended ? 1 : 0);
		});

	const auto transparency = prefs.value("Search/TransparencyMode", 1).toInt();
	_transparency->setChecked(transparency != 0);
	_always->setChecked(transparency == 2);
	_opacity->setValue(prefs.value("Search/Opacity", 150).toInt());
	auto saveTransparency = [this, &prefs] {
		prefs.setValue("Search/TransparencyMode", _transparency->isChecked() ? (_always->isChecked() ? 2 : 1) : 0);
	};
	connect(_transparency, &QGroupBox::toggled, this, saveTransparency);
	connect(_always, &QRadioButton::toggled, this, saveTransparency);
	connect(_opacity, &QSlider::valueChanged, this, [&prefs](int value) { prefs.setValue("Search/Opacity", value); });
}

inline QPushButton *FindDialog::makeButton(const QString &text, bool wrap)
{
	QString caption = text;
	if (wrap && !text.contains(u'\n'))
	{
		// Native multiline buttons wrap long translations at the button edge.
		QTextLayout layout(text, font());
		layout.beginLayout();
		QStringList lines;
		for (auto line = layout.createLine(); line.isValid(); line = layout.createLine())
		{
			line.setLineWidth(fontMetrics().horizontalAdvance(u'0') * 21);
			lines.append(text.mid(line.textStart(), line.textLength()).trimmed());
		}
		layout.endLayout();
		caption = lines.join(u'\n');
	}
	auto *button = new QPushButton(caption, this);
	button->setAutoDefault(false);
	return button;
}

inline void FindDialog::setTab(int index)
{
	const bool replacing = index == ReplaceTab;
	const bool marking = index == MarkTab;
	setWindowTitle(_tabs->tabText(index));
	for (auto *widget : std::initializer_list<QWidget *>{ _replacementLabel, _replacement, _swap,
		_replace, _replaceAll, _replaceAllOpen, _confirmAll })
		widget->setVisible(replacing);
	for (auto *widget : { _count, _findAllCurrent, _findAllOpen })
		widget->setVisible(index == FindTab);
	_markPanel->setVisible(marking);
	// The left options and right buttons share these rows; leave room for both
	// without adding the full button panel to the search field's column widths.
	_body->parentWidget()->setMinimumWidth(marking ? _markPanel->sizeHint().width()
		+ qMax(_backwards->sizeHint().width(), _purgeMarks->sizeHint().width()) + 24 : 0);
	_bookmarkLine->setVisible(marking);
	_purgeMarks->setVisible(marking);
	_next->setVisible(!marking);
	_previous->setVisible(!marking && _twoDirections->isChecked());
	_twoDirections->setVisible(!marking);
	(marking ? _markAll : _next)->setDefault(true);
	_body->removeWidget(_inSelection);
	_markButtons->removeWidget(_inSelection);
	_body->removeWidget(_close);
	_markButtons->removeWidget(_close);
	if (marking)
	{
		_markButtons->addWidget(_inSelection, 1, 1, 2, 1, Qt::AlignLeft | Qt::AlignVCenter);
		_close->setFixedHeight(_markAll->height());
		_markButtons->addWidget(_close, 5, 2);
	}
	else
	{
		_body->addWidget(_inSelection, replacing ? 2 : 1, 2, 1, 2, Qt::AlignRight);
		_close->setMinimumHeight(0);
		_close->setMaximumHeight(QWIDGETSIZE_MAX);
		_body->addWidget(_close, 4, 4, Qt::AlignTop);
	}
	_inSelection->show();
	_close->show();
	_body->activate();
	setStatus();
}

inline void FindDialog::showPage(int index, const QString &selectedText, std::optional<qsizetype> initialSelection)
{
	_openingSelection = initialSelection ? *initialSelection : _selectedCharacters();
	_pendingOpeningActivation = !isActiveWindow();
	_tabs->setCurrentIndex(index);
	if (!selectedText.isEmpty() && selectedText.size() <= 2048 && selectedText.toUcs4().size() <= 1024)
		_find->setEditText(selectedText);
	updateSelection(true);
	if (!isVisible())
		_scopeLost = false;
	setStatus();
	show();
	raise();
	activateWindow();
	_find->setFocus();
	_find->lineEdit()->selectAll();
}

inline void FindDialog::selectPage(int index)
{
	if (_tabs->currentIndex() != index)
		_tabs->setCurrentIndex(index);
	else
	{
		// Repeating the current page's shortcut recentres the native dialog.
		auto frame = frameGeometry();
		frame.moveCenter(parentWidget()->mapToGlobal(parentWidget()->rect().center()));
		move(frame.topLeft());
	}
}

inline void FindDialog::cyclePage(int direction)
{
	int index = _tabs->currentIndex();
	do
		index = (index + direction + _tabs->count()) % _tabs->count();
	while (!_tabs->isTabEnabled(index));
	_tabs->setCurrentIndex(index);
}

inline void FindDialog::updateMode()
{
	const bool regex = _regex->isChecked();
	if (regex)
	{
		const QSignalBlocker direction(_backwards), word(_wholeWord);
		_backwards->setChecked(false);
		_wholeWord->setChecked(false);
	}
	_backwards->setEnabled(!regex);
	_wholeWord->setEnabled(!regex);
	_previous->setEnabled(!regex);
	_dotNewline->setEnabled(regex);
}

inline void FindDialog::updateSelection(bool activated)
{
	// Opening a dialog can select the word under the caret to fill "Find what".
	// Only a selection that existed before that can be the initial search scope.
	const auto current = _selectedCharacters();
	const auto length = _openingSelection ? qMin(*_openingSelection, current) : current;
	const bool wasChecked = _inSelection->isChecked();
	if (_selectionThreshold && (activated || !length))
		_inSelection->setChecked(length >= _selectionThreshold);
	_inSelection->setEnabled(length > 0);
	if (wasChecked && (!length || !_inSelection->isChecked()))
		_scopeLost = true;
}

inline void FindDialog::setStatus(const QString &message, const QString &hint, std::optional<bool> markSucceeded)
{
	auto colors = palette();
	if (markSucceeded.has_value() && !message.isEmpty())
	{
		const bool dark = colors.color(QPalette::Window).lightness() < 128;
		colors.setColor(QPalette::WindowText, *markSucceeded ? (dark ? QColor(116, 174, 255) : QColor(Qt::blue))
			: (dark ? QColor(255, 137, 137) : QColor(180, 0, 0)));
	}
	_status->setPalette(colors);
	_status->setText(message);
	_status->setToolTip(hint);
}

inline void FindDialog::updateOpacity()
{
	const bool transparent = _transparency->isChecked() && (_always->isChecked() || !isActiveWindow());
	setWindowOpacity(transparent ? _opacity->value() / 255.0 : 1.0);
}

inline void FindDialog::changeEvent(QEvent *event)
{
	QDialog::changeEvent(event);
	if (event->type() == QEvent::ActivationChange && _opacity)
	{
		updateOpacity();
		if (isActiveWindow())
		{
			// showPage has already applied the opening scope. A queued activation
			// must not undo a checkbox the user has just clicked.
			if (!_openingSelection)
				updateSelection(true);
			_pendingOpeningActivation = false;
		}
		else if (!_pendingOpeningActivation)
			_openingSelection.reset();
	}
}

inline void FindDialog::reject()
{
	_openingSelection.reset();
	_pendingOpeningActivation = false;
	_scopeLost = false;
	setStatus();
	QDialog::reject();
	parentWidget()->activateWindow();
	_focusEditor();
}

inline bool FindDialog::eventFilter(QObject *receiver, QEvent *event)
{
	if (event->type() == QEvent::KeyPress)
	{
		const auto *key = static_cast<QKeyEvent *>(event);
		if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
			&& !_find->view()->isVisible() && !_replacement->view()->isVisible())
		{
			if (_tabs->currentIndex() == MarkTab)
				run(Action::MarkAll);
			else
				findByDirection();
			return true;
		}
	}
	return QDialog::eventFilter(receiver, event);
}

inline void FindDialog::findByDirection()
{
	const bool reverse = _backwards->isChecked() != QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);
	repeat(!_twoDirections->isChecked() && reverse);
}

inline void FindDialog::repeat(bool backwards, Query query)
{
	if (query == Query::Last && _lastSearch.isEmpty())
		return;
	if (backwards && _regex->isChecked())
	{
		const auto answer = QMessageBox::information(isVisible() ? static_cast<QWidget *>(this) : parentWidget(),
			NppUiLanguage::message("FindRegexBackwardDisabled", "title", "Regex backward search disabled"),
			NppUiLanguage::message("FindRegexBackwardDisabled", "message",
				"To search backwards, open the Find dialog and select Normal or Extended search. Press OK to open the Find dialog."),
			QMessageBox::Ok | QMessageBox::Cancel);
		if (answer == QMessageBox::Ok)
			showTab(false);
		return;
	}
	run(backwards ? Action::Previous : Action::Next, query);
}

inline unsigned FindDialog::literalFlags() const
{
	unsigned flags = 0;
	if (_wholeWord->isChecked())
		flags |= WholeWord;
	if (_matchCase->isChecked())
		flags |= MatchCase;
	if (_wrap->isChecked())
		flags |= Wrap;
	return flags;
}

inline void FindDialog::findSelection(const QString &pattern, bool backwards, bool setFindText)
{
	if (pattern.isEmpty())
		return;
	if (setFindText)
	{
		_lastSearch = pattern;
		_find->setEditText(pattern);
		_find->lineEdit()->selectAll();
	}
	QString hint;
	bool markSucceeded = false;
	const auto result = _handler(backwards ? Action::Previous : Action::Next, Mode::Normal,
		setFindText ? literalFlags() : Wrap, pattern, {}, hint, markSucceeded);
	setStatus(result, hint);
	updateSelection();
}

inline void FindDialog::run(Action action, Query query)
{
	const auto pattern = query == Query::Last ? _lastSearch : _find->currentText();
	if (action == Action::ReplaceAllOpen && _confirmAll->isChecked()
		&& QMessageBox::question(this, NppUiLanguage::misc("replace-in-open-docs-confirm-title", "Are you sure?"),
			NppUiLanguage::misc("replace-in-open-docs-confirm-message", "Are you sure you want to replace all occurrences in all open documents?"),
			QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok)
		return;
	const auto replacement = _replacement->currentText();
	const bool usesPattern = action != Action::ClearMarks && action != Action::CopyMarked;
	if (query == Query::Field && usesPattern)
	{
		_find->remember();
		_lastSearch = pattern;
		if (action == Action::Replace || action == Action::ReplaceAll || action == Action::ReplaceAllOpen)
			_replacement->remember();
	}
	if (pattern.isEmpty() && usesPattern && action != Action::MarkAll)
	{
		setStatus(action == Action::Count ? NppUiLanguage::misc("find-status-count-nb-matches", "Count: $INT_REPLACE$ matches")
			.replace("$INT_REPLACE$", "0") : QString());
		return;
	}
	Mode mode = Mode::Normal;
	if (_regex->isChecked())
		mode = Mode::Regex;
	else if (_extended->isChecked())
		mode = Mode::Extended;
	unsigned flags = literalFlags();
	if (mode == Mode::Regex && _dotNewline->isChecked())
		flags |= DotNewline;
	if (_backwards->isChecked())
		flags |= Backwards;
	if (action == Action::MarkAll || action == Action::ClearMarks)
	{
		if (_bookmarkLine->isChecked())
			flags |= BookmarkLine;
		if (action == Action::MarkAll && _purgeMarks->isChecked())
			flags |= PurgeMarks;
	}
	if (action == Action::Count || action == Action::ReplaceAll || action == Action::FindAllCurrent
		|| action == Action::MarkAll || action == Action::ClearMarks)
	{
		// An activation can change the checkbox while the user clicks an action.
		// Let them review the changed scope before operating on the whole document.
		if (_scopeLost || (_inSelection->isChecked() && !_selectedCharacters()))
		{
			updateSelection();
			if (!_inSelection->isEnabled())
				_inSelection->setChecked(false);
			_scopeLost = false;
			setStatus(NppUiLanguage::message("FindAutoChangeOfInSelectionWarning", "message",
				"The \"In selection\" checkbox state has changed. Check the search options before repeating this action."));
			return;
		}
		if (_inSelection->isChecked() && _inSelection->isEnabled())
			flags |= InSelection;
	}
	QString hint;
	bool markSucceeded = false;
	const auto message = _handler(action, mode, flags, pattern, replacement, hint, markSucceeded);
	if (action != Action::CopyMarked)
		setStatus(message, hint, action == Action::MarkAll ? std::optional{markSucceeded} : std::nullopt);
	updateSelection();
}
