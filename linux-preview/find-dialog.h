#pragma once

#include <array>
#include <functional>
#include <initializer_list>
#include <optional>
#include <utility>

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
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
	struct FileRequest
	{
		QString pattern, replacement, filters, directory;
		Mode mode;
		unsigned flags;
		bool recursive, hidden, replace;
		bool project = false;
		unsigned panels = 0;
	};

	// One serialized step of a type-3 (mtSavedSnR) macro sequence in the exact
	// IDC numbering of FindReplaceDlg_rc.h — the portable form saveInMacro of
	// the original posts through WM_FRSAVE_INT/WM_FRSAVE_STR.
	struct MacroStepRecord
	{
		int message;
		int numeric = 0;
		QString text;
		bool isText = false;
	};

	FindDialog(QWidget *owner, Handler handler, std::function<void()> focusEditor, std::function<qsizetype()> selectedCharacters, QSettings *prefs = nullptr);
	void showTab(bool replace, const QString &selectedText = {}, std::optional<qsizetype> initialSelection = {})
	{
		showPage(replace ? ReplaceTab : FindTab, selectedText, initialSelection);
	}
	void showMark(const QString &selectedText = {}, std::optional<qsizetype> initialSelection = {})
	{
		showPage(MarkTab, selectedText, initialSelection);
	}
	void setFileSearch(std::function<QString(const FileRequest &)> start, std::function<QString()> currentDirectory,
		std::function<QString()> currentFilters = {});
	void fileDirectoryChecked(bool valid);
	void showFiles(const QString &directory = {}, const QString &selectedText = {});
	void showProjects(unsigned panels, const QString &selectedText = {});
	void setProjectPanels(std::function<bool(int)> visible);
	// The hook receives the steps a saveInMacro of the original would write
	// for the operation about to run — after the user confirmed it, before
	// execution, exactly like the isMacroRecording calls of the dialog.
	void setMacroRecording(std::function<void(const QVector<MacroStepRecord> &)> hook) { _macroRecord = std::move(hook); }
	void projectPanelsChanged() { refreshProjectChecks(); }
	void repeat(bool backwards, Query query = Query::Field);
	void findSelection(const QString &pattern, bool backwards, bool setFindText);

protected:
	void reject() override;
	void changeEvent(QEvent *event) override;
	bool eventFilter(QObject *receiver, QEvent *event) override;

private:
	enum Tab { FindTab, ReplaceTab, FilesTab, ProjectsTab = 3, MarkTab = 4 };
	Handler _handler;
	QSettings *_prefs;
	std::function<QString(const FileRequest &)> _fileSearch;
	std::function<void(const QVector<MacroStepRecord> &)> _macroRecord;
	std::function<QString()> _currentDirectory, _currentFilters;
	bool _invalidFileDirectory = false;
	std::function<bool(int)> _projectPanelVisible;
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
	FindHistoryField *_filters, *_directory;
	QPushButton *_findFiles;
	QPushButton *_replaceFiles;
	QPushButton *_replaceProjects;
	QCheckBox *_subfolders, *_hiddenFolders;
	QLabel *_filterLabel, *_directoryLabel, *_filtersTip;
	QWidget *_directoryTools, *_fileOptions, *_projectOptions;
	std::array<QCheckBox *, 3> _projectChecks{};
	QList<QWidget *> _fileControls;
	QWidget *_optionsPanel;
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

	FindHistoryField *makeField(const QString &caption, const char *name, FindHistoryField::History history);
	void addFileControls();
	// saveInMacro of the original: assembles the type-3 step sequence of the
	// operation in the exact IDC/IDF numbering of FindReplaceDlg_rc.h and
	// hands it to the recording hook. The opType bits mirror FR_OP_FIND/
	// FR_OP_REPLACE/FR_OP_FIF/FR_OP_GLOBAL/FR_OP_FIP of FindReplaceDlg.h.
	void saveInMacroLike(int cmd, int opType, const QString &folder = {}, const QString &type = {});
	void runFileSearch(bool replace = false);
	void runProjectSearch(bool replace);
	void refreshProjectChecks();
	static bool needsDefaultFilter(const QString &filters);
	Mode searchMode() const;
	void bindPreferences(QSettings &prefs, QRadioButton *normal);
	static QString label(int id, const QString &english) { return NppUiLanguage::dialog("Find", id, english); }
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
	std::function<qsizetype()> selectedCharacters, QSettings *prefs) : QDialog(owner), _handler(std::move(handler)), _prefs(prefs),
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
	_tabs->addTab(title("titleFindInFiles", "Find in Files"));
	_tabs->setTabEnabled(_tabs->addTab(title("titleFindInProjects", "Find in Projects")), true);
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
	_find = makeField(findLabel->text(), "findWhat", FindHistoryField::find);
	_replacement = makeField(_replacementLabel->text(), "replaceWith", FindHistoryField::replace);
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
	_swap->setAccessibleName(NppUiLanguage::plainCaption(swapText.startsWith(u'⇅') ? swapText.mid(1) : swapText));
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
	_next->setAccessibleName(NppUiLanguage::plainCaption(_next->text()));
	_next->setDefault(true);
	_previous = makeButton(label(IDC_FINDPREV, "▲"));
	_previous->setObjectName("findPrevious");
	_previous->setAccessibleName(NppUiLanguage::plainCaption(NppUiLanguage::menu("Commands", QStringLiteral("43010"), "Find &Previous")));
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
	_count->setObjectName("countAll");
	_replace = makeButton(label(IDREPLACE, "&Replace"));
	_replace->setObjectName("replaceOne");
	_replaceAll = makeButton(label(IDREPLACEALL, "Replace &All"));
	_replaceAll->setObjectName("replaceAll");
	_findAllCurrent = makeButton(label(IDC_FINDALL_CURRENTFILE, "Find All in Current Document"), true);
	_findAllCurrent->setObjectName("findAllCurrent");
	_findAllOpen = makeButton(label(IDC_FINDALL_OPENEDFILES, "Find All in All &Opened Documents"), true);
	_findAllOpen->setObjectName("findAllOpened");
	_replaceAllOpen = makeButton(label(IDC_REPLACE_OPENEDFILES, "Replace All in All &Opened Documents"), true);
	_replaceAllOpen->setObjectName("replaceAllOpened");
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
	_optionsPanel = new QWidget(panel);
	auto *options = new QVBoxLayout(_optionsPanel);
	options->setContentsMargins(0, 0, 0, 0);
	options->setSpacing(2);
	_bookmarkLine = new QCheckBox(label(IDC_MARKLINE_CHECK, "Book&mark line"), this);
	_bookmarkLine->setObjectName("bookmarkLine");
	_purgeMarks = new QCheckBox(label(IDC_PURGE_CHECK, "Purge for each search"), this);
	_purgeMarks->setObjectName("purgeMarks");
	_backwards = new QCheckBox(label(IDC_BACKWARDDIRECTION, "Backward direction"), this);
	_backwards->setObjectName("backwardDirection");
	_wholeWord = new QCheckBox(label(IDWHOLEWORD, "Match &whole word only"), this);
	_wholeWord->setObjectName("matchWholeWord");
	_matchCase = new QCheckBox(label(IDMATCHCASE, "Match &case"), this);
	_matchCase->setObjectName("matchCase");
	_wrap = new QCheckBox(label(IDWRAP, "Wra&p around"), this);
	_wrap->setObjectName("wrapAround");
	_wrap->setChecked(true);
	options->addStretch();
	for (auto *check : { _bookmarkLine, _purgeMarks, _backwards, _wholeWord, _matchCase, _wrap })
		options->addWidget(check, 0, Qt::AlignLeft);
	_body->addWidget(_optionsPanel, 2, 0, 3, 2);
	addFileControls();

	auto *modes = new QGroupBox(label(IDC_MODE_STATIC, "Search mode"), this);
	auto *modeGrid = new QGridLayout(modes);
	modeGrid->setVerticalSpacing(2);
	auto *normal = new QRadioButton(label(IDNORMAL, "&Normal"), modes);
	normal->setObjectName("searchModeNormal");
	_extended = new QRadioButton(label(IDEXTENDED, "E&xtended (\\n, \\r, \\t, \\0, \\x...)"), modes);
	_extended->setObjectName("searchModeExtended");
	_regex = new QRadioButton(label(IDREGEXP, "Re&gular expression"), modes);
	_regex->setObjectName("searchModeRegex");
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
	_opacity->setAccessibleName(NppUiLanguage::plainCaption(_transparency->title()));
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
		_previous->setVisible(split && _tabs->currentIndex() <= ReplaceTab);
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
	new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F), this, [this] { selectPage(FilesTab); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_M), this, [this] { selectPage(MarkTab); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), this, [this] { cyclePage(1); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), this, [this] { cyclePage(-1); });
	new QShortcut(QKeySequence(Qt::Key_F3), this, [this] { if (_tabs->currentIndex() <= ReplaceTab) repeat(false); });
	new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), this, [this] { if (_tabs->currentIndex() <= ReplaceTab) repeat(true); });
	_previous->hide();
	if (prefs)
		bindPreferences(*prefs, normal);
	setTab(0);
	updateMode();
	updateOpacity();
	resize(675, sizeHint().height());
}

inline FindHistoryField *FindDialog::makeField(const QString &caption, const char *objectName, FindHistoryField::History history)
{
	auto name = NppUiLanguage::plainCaption(caption);
	if (name.endsWith(u':') || name.endsWith(u'：'))
		name.chop(1);
	name = name.trimmed();
	auto *field = new FindHistoryField(this, _prefs, history);
	field->setObjectName(objectName);
	field->setAccessibleName(name);
	field->lineEdit()->setAccessibleName(name);
	field->lineEdit()->installEventFilter(this);
	field->installEventFilter(this);
	return field;
}

inline void FindDialog::addFileControls()
{
	_filterLabel = new QLabel(label(IDD_FINDINFILES_FILTERS_STATIC, "Filter&s:"), this);
	_directoryLabel = new QLabel(label(IDD_FINDINFILES_DIR_STATIC, "Dir&ectory:"), this);
	_filters = makeField(_filterLabel->text(), "findFilters", FindHistoryField::filters);
	_directory = makeField(_directoryLabel->text(), "findDirectory", FindHistoryField::paths);
	_filterLabel->setBuddy(_filters);
	_directoryLabel->setBuddy(_directory);
	_body->addWidget(_filterLabel, 2, 0, Qt::AlignRight);
	_body->addWidget(_filters, 2, 1, 1, 2);
	_body->addWidget(_directoryLabel, 3, 0, Qt::AlignRight);
	_body->addWidget(_directory, 3, 1, 1, 2);

	_filtersTip = new QLabel(QStringLiteral("(?)"), this);
	_filtersTip->setForegroundRole(QPalette::Link);
	const auto syntax = NppUiLanguage::misc("find-in-files-filter-tip",
		"Find in cpp, cxx, h, hxx && hpp:\n*.cpp *.cxx *.h *.hxx *.hpp\n\n"
		"Find in all files except exe, obj && log:\n*.* !*.exe !*.obj !*.log\n\n"
		"Find in all files but exclude folders tests, bin && bin64:\n*.* !\\tests !\\bin*\n\n"
		"Find in all files but exclude all folders log or logs recursively:\n*.* !+\\log*").replace("&&", "&");
	_filtersTip->setToolTip(syntax);
	_filterLabel->setToolTip(syntax);
	_body->addWidget(_filtersTip, 2, 3, Qt::AlignLeft | Qt::AlignVCenter);

	_directoryTools = new QWidget(this);
	auto *tools = new QHBoxLayout(_directoryTools);
	tools->setContentsMargins(0, 0, 0, 0);
	tools->setSpacing(3);
	auto *browse = makeButton(QStringLiteral("..."));
	browse->setObjectName("browseFindDirectory");
	browse->setAccessibleName(NppUiLanguage::misc("find-in-files-select-folder", "Select a folder to search from"));
	auto *fromDocument = makeButton(QStringLiteral("<<"));
	fromDocument->setObjectName("useDocumentDirectory");
	fromDocument->setToolTip(NppUiLanguage::misc("find-in-files-dir-from-active-doc-tip", "Fill Directory field based on active document"));
	fromDocument->setAccessibleName(fromDocument->toolTip());
	for (auto *button : {browse, fromDocument})
	{
		button->setFixedWidth(qMax(fontMetrics().horizontalAdvance(QStringLiteral("<<")) + 12, button->sizeHint().height()));
		tools->addWidget(button);
	}
	_body->addWidget(_directoryTools, 3, 3);
	connect(browse, &QPushButton::clicked, this, [this, browse] {
		const auto folder = QFileDialog::getExistingDirectory(this, browse->accessibleName(), _directory->currentText(),
			QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
		if (!folder.isEmpty())
			_directory->setEditText(folder);
	});
	connect(fromDocument, &QPushButton::clicked, this, [this] {
		const auto folder = _currentDirectory ? _currentDirectory() : QString();
		if (!folder.isEmpty())
			_directory->setEditText(folder);
	});

	_findFiles = makeButton(label(IDD_FINDINFILES_FIND_BUTTON, "Find All"));
	_findFiles->setObjectName("findFilesAll");
	_findFiles->setEnabled(false);
	connect(_findFiles, &QPushButton::clicked, this, [this] {
		if (_tabs->currentIndex() == ProjectsTab)
			runProjectSearch(false);
		else
			runFileSearch(false);
	});
	_replaceFiles = makeButton(label(IDD_FINDINFILES_REPLACEINFILES, "Replace in Files"));
	_replaceFiles->setObjectName("replaceInFiles");
	_replaceFiles->setEnabled(false);
	connect(_replaceFiles, &QPushButton::clicked, this, [this] { runFileSearch(true); });
	_body->addWidget(_findFiles, 0, 4);
	_body->addWidget(_replaceFiles, 1, 4);
	_fileOptions = new QWidget(this);
	auto *layout = new QVBoxLayout(_fileOptions);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(2);
	_subfolders = new QCheckBox(label(IDD_FINDINFILES_RECURSIVE_CHECK, "In all su&b-folders"), _fileOptions);
	_hiddenFolders = new QCheckBox(label(IDD_FINDINFILES_INHIDDENDIR_CHECK, "In &hidden folders"), _fileOptions);
	_subfolders->setObjectName("findSubfolders");
	_hiddenFolders->setObjectName("findHiddenFolders");
	_subfolders->setChecked(true);
	layout->addWidget(_subfolders);
	layout->addWidget(_hiddenFolders);
	_body->addWidget(_fileOptions, 4, 4, Qt::AlignLeft | Qt::AlignBottom);
	_projectOptions = new QWidget(this);
	auto *projectLayout = new QVBoxLayout(_projectOptions);
	projectLayout->setContentsMargins(0, 0, 0, 0);
	projectLayout->setSpacing(2);
	for (int i = 0; i < 3; ++i)
	{
		_projectChecks[i] = new QCheckBox(label(IDD_FINDINFILES_PROJECT1_CHECK + i, "Project Panel " + QString::number(i + 1)), _projectOptions);
		_projectChecks[i]->setObjectName("findProject" + QString::number(i + 1));
		connect(_projectChecks[i], &QCheckBox::toggled, this, [this] { refreshProjectChecks(); });
		projectLayout->addWidget(_projectChecks[i]);
	}
	_body->addWidget(_projectOptions, 4, 4, Qt::AlignLeft | Qt::AlignBottom);
	_replaceProjects = makeButton(label(IDD_FINDINFILES_REPLACEINPROJECTS, "Replace in Projects"));
	_replaceProjects->setObjectName("replaceInProjects");
	connect(_replaceProjects, &QPushButton::clicked, this, [this] { runProjectSearch(true); });
	_body->addWidget(_replaceProjects, 1, 4);
	_fileControls = {_directoryLabel, _directory, _directoryTools, _replaceFiles, _fileOptions};
}

inline void FindDialog::setFileSearch(std::function<QString(const FileRequest &)> start,
	std::function<QString()> currentDirectory, std::function<QString()> currentFilters)
{
	_fileSearch = std::move(start);
	_currentDirectory = std::move(currentDirectory);
	_currentFilters = std::move(currentFilters);
	_findFiles->setEnabled(bool(_fileSearch));
	_replaceFiles->setEnabled(bool(_fileSearch));
}

inline void FindDialog::showFiles(const QString &directory, const QString &selectedText)
{
	auto folder = directory;
	if (folder.isEmpty() && _currentDirectory && _prefs && _prefs->value("Search/fillDirFieldFromActiveDoc", false).toBool())
		folder = _currentDirectory();
	if (!folder.isEmpty())
		_directory->setEditText(folder);
	if (_currentFilters && _prefs && _prefs->value("Search/fifFilterFollowsDoc", false).toBool())
	{
		const auto filters = _currentFilters();
		_filters->setEditText(filters.isEmpty() ? QStringLiteral("*.*") : filters);
	}
	showPage(FilesTab, selectedText, {});
}

inline void FindDialog::setProjectPanels(std::function<bool(int)> visible)
{
	_projectPanelVisible = std::move(visible);
}

inline void FindDialog::refreshProjectChecks()
{
	bool any = false;
	for (int i = 0; i < 3; ++i)
	{
		auto *check = _projectChecks[i];
		if (!check)
			continue;
		const bool available = !_projectPanelVisible || _projectPanelVisible(i);
		check->setEnabled(available);
		if (!available && check->isChecked())
			check->setChecked(false);
		any |= available && check->isChecked();
	}
	const bool projects = _tabs->currentIndex() == ProjectsTab;
	_findFiles->setEnabled(bool(_fileSearch) && (!projects || any));
	_replaceProjects->setEnabled(bool(_fileSearch) && any);
}

inline void FindDialog::showProjects(unsigned panels, const QString &selectedText)
{
	static const QByteArray projectKeys[3] = {"Search/FifProjectPanel1", "Search/FifProjectPanel2", "Search/FifProjectPanel3"};
	for (int i = 0; i < 3; ++i)
	{
		const bool checked = panels & (1u << i);
		QSignalBlocker blocker(_projectChecks[i]);
		_projectChecks[i]->setChecked(checked);
		if (_prefs)
			_prefs->setValue(projectKeys[i].constData(), checked);
	}
	showPage(ProjectsTab, selectedText, {});
	refreshProjectChecks();
}

// The confirmation dialogs of the original (replaceInFilesConfirmCheck,
// replaceInProjectsConfirmCheck, replaceInOpenDocsConfirmCheck) factored out
// so the interactive dialog and the macro playback show the very same box.
inline bool findConfirmReplaceInFiles(QWidget *parent, const QString &folder, const QString &type)
{
	const auto message = NppUiLanguage::misc("replace-in-files-confirm-directory", "Are you sure you want to replace all occurrences in:")
		+ "\n\n" + folder + "\n\n" + NppUiLanguage::misc("replace-in-files-confirm-filetype", "For file type:") + "\n\n" + type;
	QMessageBox confirm(QMessageBox::Question, NppUiLanguage::misc("replace-in-files-confirm-title", "Are you sure?"),
		message, QMessageBox::Ok | QMessageBox::Cancel, parent);
	confirm.setObjectName("replaceInFilesConfirm");
	confirm.setTextFormat(Qt::PlainText);
	confirm.setDefaultButton(QMessageBox::Cancel);
	confirm.setEscapeButton(QMessageBox::Cancel);
	return confirm.exec() == QMessageBox::Ok;
}

inline bool findConfirmReplaceInProjects(QWidget *parent)
{
	QMessageBox confirm(QMessageBox::Question, NppUiLanguage::misc("replace-in-projects-confirm-title", "Are you sure?"),
		NppUiLanguage::misc("replace-in-projects-confirm-message", "Do you want to replace all occurrences in all documents in the selected Project Panel(s)?"),
		QMessageBox::Ok | QMessageBox::Cancel, parent);
	confirm.setObjectName("replaceInProjectsConfirm");
	confirm.setTextFormat(Qt::PlainText);
	confirm.setDefaultButton(QMessageBox::Cancel);
	confirm.setEscapeButton(QMessageBox::Cancel);
	return confirm.exec() == QMessageBox::Ok;
}

inline bool findConfirmReplaceInOpenDocs(QWidget *parent)
{
	// The explicit box of the other confirmations: the static convenience form
	// does not expose objectName and behaves differently as a window-modal sheet.
	QMessageBox confirm(QMessageBox::Question, NppUiLanguage::misc("replace-in-open-docs-confirm-title", "Are you sure?"),
		NppUiLanguage::misc("replace-in-open-docs-confirm-message", "Are you sure you want to replace all occurrences in all open documents?"),
		QMessageBox::Ok | QMessageBox::Cancel, parent);
	confirm.setObjectName("replaceInOpenDocsConfirm");
	confirm.setTextFormat(Qt::PlainText);
	confirm.setDefaultButton(QMessageBox::Cancel);
	confirm.setEscapeButton(QMessageBox::Cancel);
	return confirm.exec() == QMessageBox::Ok;
}

inline bool FindDialog::needsDefaultFilter(const QString &filters)
{
	// The filter parser splits on whitespace in the C locale.
	static const QRegularExpression nonspace(QStringLiteral("[^\\x09-\\x0d ]"));
	return !filters.contains(nonspace);
}

inline void FindDialog::fileDirectoryChecked(bool valid)
{
	_invalidFileDirectory = !valid;
	if (valid && needsDefaultFilter(_filters->currentText()))
		_filters->setEditText(QStringLiteral("*.*"));
}

inline void FindDialog::saveInMacroLike(int cmd, int opType, const QString &folder, const QString &type)
{
	if (!_macroRecord)
		return;
	// FR_OP_* of FindReplaceDlg.h.
	constexpr int OpFind = 1, OpReplace = 2, OpFif = 4, OpGlobal = 8, OpFip = 16;
	QVector<MacroStepRecord> steps;
	const auto pushInt = [&steps](int message, int value) { steps.append({message, value, {}, false}); };
	const auto pushStr = [&steps](int message, const QString &value) { steps.append({message, 0, value, true}); };
	pushInt(IDC_FRCOMMAND_INIT, 0);
	pushStr(IDFINDWHAT, _find->currentText());
	int booleans = 0;
	if (_wholeWord->isChecked())
		booleans |= IDF_WHOLEWORD;
	if (_matchCase->isChecked())
		booleans |= IDF_MATCHCASE;
	if (_dotNewline->isChecked())
		booleans |= IDF_REDOTMATCHNL;
	pushInt(IDNORMAL, searchMode() == Mode::Extended ? 1 : searchMode() == Mode::Regex ? 2 : 0);
	if (opType & OpReplace)
		pushStr(IDREPLACEWITH, _replacement->currentText());
	if (opType & OpFif)
	{
		pushStr(IDD_FINDINFILES_DIR_COMBO, folder);
		pushStr(IDD_FINDINFILES_FILTERS_COMBO, type);
		if (_subfolders->isChecked())
			booleans |= IDF_FINDINFILES_RECURSIVE_CHECK;
		if (_hiddenFolders->isChecked())
			booleans |= IDF_FINDINFILES_INHIDDENDIR_CHECK;
	}
	if (opType & OpFip)
	{
		pushStr(IDD_FINDINFILES_FILTERS_COMBO, type);
		if (_projectChecks[0]->isChecked())
			booleans |= IDF_FINDINFILES_PROJECT1_CHECK;
		if (_projectChecks[1]->isChecked())
			booleans |= IDF_FINDINFILES_PROJECT2_CHECK;
		if (_projectChecks[2]->isChecked())
			booleans |= IDF_FINDINFILES_PROJECT3_CHECK;
	}
	else if (!(opType & OpGlobal))
	{
		if (_inSelection->isChecked())
			booleans |= IDF_IN_SELECTION_CHECK;
		if (_wrap->isChecked())
			booleans |= IDF_WRAP;
		if (!_backwards->isChecked())
			booleans |= IDF_WHICH_DIRECTION; // set means DIR_DOWN upstream
	}
	else if (opType == OpFind + OpGlobal)
	{
		if (_inSelection->isChecked())
			booleans |= IDF_IN_SELECTION_CHECK;
	}
	pushInt(IDC_FRCOMMAND_BOOLEANS, booleans);
	pushInt(IDC_FRCOMMAND_EXEC, cmd);
	_macroRecord(steps);
}

inline void FindDialog::runFileSearch(bool replace)
{
	if (!_fileSearch)
		return;
	setStatus();
	const auto pattern = _find->currentText();
	const auto replacement = _replacement->currentText();
	auto filters = _filters->currentText();
	// The native filter buffer holds 511 UTF-16 units and a terminator.
	if (filters.size() > 511)
	{
		filters.truncate(511);
		if (filters.back().isHighSurrogate())
			filters.chop(1);
		_filters->setEditText(filters);
	}
	_filters->remember();
	// Notepad++ trims ASCII spaces only. Tabs and nonbreaking spaces can be part of a path.
	static const QRegularExpression edgeSpaces(QStringLiteral("\\A +| +\\z"));
	const auto folder = _directory->currentText().remove(edgeSpaces);
	if (!folder.isEmpty())
	{
		if (replace)
		{
			const auto type = needsDefaultFilter(filters) ? QStringLiteral("*.*") : filters;
			if (!findConfirmReplaceInFiles(this, folder, type))
				return;
			_replacement->remember();
		}
		_lastSearch = pattern;
		_find->remember();
		_directory->setEditText(folder);
		_directory->remember();
		const auto mode = searchMode();
		unsigned flags = literalFlags() | Wrap;
		if (mode == Mode::Regex && _dotNewline->isChecked())
			flags |= DotNewline;
		_invalidFileDirectory = false;
		const auto type = needsDefaultFilter(filters) ? QStringLiteral("*.*") : filters;
		saveInMacroLike(replace ? IDD_FINDINFILES_REPLACEINFILES : IDD_FINDINFILES_FIND_BUTTON,
			(replace ? 2 : 1) | 4, folder, filters); // FR_OP_REPLACE/FR_OP_FIND + FR_OP_FIF
		setStatus(_fileSearch({pattern, replacement, type, QDir().absoluteFilePath(folder), mode, flags,
			_subfolders->isChecked(), _hiddenFolders->isChecked(), replace}));
		if (!_invalidFileDirectory)
			return;
	}
	_directory->setFocus();
	_directory->lineEdit()->selectAll();
}

inline void FindDialog::runProjectSearch(bool replace)
{
	if (!_fileSearch)
		return;
	setStatus();
	unsigned panels = 0;
	for (int i = 0; i < 3; ++i)
		if (_projectChecks[i]->isEnabled() && _projectChecks[i]->isChecked())
			panels |= 1u << i;
	if (!panels)
		return;
	const auto pattern = _find->currentText();
	const auto replacement = _replacement->currentText();
	auto filters = _filters->currentText();
	if (filters.size() > 511)
	{
		filters.truncate(511);
		if (filters.back().isHighSurrogate())
			filters.chop(1);
		_filters->setEditText(filters);
	}
	_filters->remember();
	if (replace)
	{
		if (!findConfirmReplaceInProjects(this))
			return;
		_replacement->remember();
	}
	_lastSearch = pattern;
	_find->remember();
	const auto mode = searchMode();
	unsigned flags = literalFlags() | Wrap;
	if (mode == Mode::Regex && _dotNewline->isChecked())
		flags |= DotNewline;
	const auto type = needsDefaultFilter(filters) ? QStringLiteral("*.*") : filters;
	saveInMacroLike(replace ? IDD_FINDINFILES_REPLACEINPROJECTS : IDD_FINDINFILES_FINDINPROJECTS,
		(replace ? 2 : 1) | 16, {}, filters); // FR_OP_REPLACE/FR_OP_FIND + FR_OP_FIP
	setStatus(_fileSearch({pattern, replacement, type, {}, mode, flags, true, true, replace, true, panels}));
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
	bindCheck(_subfolders, "Search/FifRecursive");
	bindCheck(_hiddenFolders, "Search/FifInHiddenFolder");
	static const QByteArray projectKeys[3] = {"Search/FifProjectPanel1", "Search/FifProjectPanel2", "Search/FifProjectPanel3"};
	for (int i = 0; i < 3; ++i)
		bindCheck(_projectChecks[i], projectKeys[i].constData());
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
	const bool files = index == FilesTab;
	const bool projects = index == ProjectsTab;
	const bool fileArea = files || projects;
	const bool marking = index == MarkTab;
	setWindowTitle(_tabs->tabText(index));
	for (auto *widget : std::initializer_list<QWidget *>{_replacementLabel, _replacement, _swap})
		widget->setVisible(replacing || fileArea);
	for (auto *widget : std::initializer_list<QWidget *>{_replace, _replaceAll, _replaceAllOpen, _confirmAll})
		widget->setVisible(replacing);
	for (auto *widget : _fileControls)
		widget->setVisible(files);
	for (auto *widget : std::initializer_list<QWidget *>{_filterLabel, _filters, _filtersTip})
		widget->setVisible(fileArea);
	_findFiles->setVisible(fileArea);
	_replaceProjects->setVisible(projects);
	_projectOptions->setVisible(projects);
	for (auto *widget : { _count, _findAllCurrent, _findAllOpen })
		widget->setVisible(index == FindTab);
	_markPanel->setVisible(marking);
	// The left options and right buttons share these rows; leave room for both
	// without adding the full button panel to the search field's column widths.
	_body->parentWidget()->setMinimumWidth(marking ? _markPanel->sizeHint().width()
		+ qMax(_backwards->sizeHint().width(), _purgeMarks->sizeHint().width()) + 24 : 0);
	_bookmarkLine->setVisible(marking);
	_purgeMarks->setVisible(marking);
	_backwards->setVisible(!fileArea);
	_wrap->setVisible(!fileArea);
	_next->setVisible(index <= ReplaceTab);
	_previous->setVisible(index <= ReplaceTab && _twoDirections->isChecked());
	_twoDirections->setVisible(index <= ReplaceTab);
	(fileArea ? _findFiles : marking ? _markAll : _next)->setDefault(true);
	_body->addWidget(_optionsPanel, fileArea ? 4 : 2, 0, fileArea ? 1 : 3, 2);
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
		_body->addWidget(_close, fileArea ? 2 : 4, 4, Qt::AlignTop);
	}
	_inSelection->setVisible(!fileArea);
	refreshProjectChecks();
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
			&& !_find->view()->isVisible() && !_replacement->view()->isVisible()
			&& !_filters->view()->isVisible() && !_directory->view()->isVisible())
		{
			if (_tabs->currentIndex() == FilesTab)
				runFileSearch();
			else if (_tabs->currentIndex() == ProjectsTab)
				runProjectSearch(false);
			else if (_tabs->currentIndex() == MarkTab)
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

inline FindDialog::Mode FindDialog::searchMode() const
{
	if (_regex->isChecked())
		return Mode::Regex;
	return _extended->isChecked() ? Mode::Extended : Mode::Normal;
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
	if (action == Action::ReplaceAllOpen && _confirmAll->isChecked() && !findConfirmReplaceInOpenDocs(this))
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
	const auto mode = searchMode();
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
	if (action == Action::FindAllCurrent)
		saveInMacroLike(IDC_FINDALL_CURRENTFILE, 1 | 8); // FR_OP_FIND + FR_OP_GLOBAL
	else if (action == Action::FindAllOpen)
		saveInMacroLike(IDC_FINDALL_OPENEDFILES, 1 | 8);
	else if (action == Action::ReplaceAllOpen)
		saveInMacroLike(IDC_REPLACE_OPENEDFILES, 2 | 8); // FR_OP_REPLACE + FR_OP_GLOBAL
	QString hint;
	bool markSucceeded = false;
	const auto message = _handler(action, mode, flags, pattern, replacement, hint, markSucceeded);
	if (action != Action::CopyMarked)
		setStatus(message, hint, action == Action::MarkAll ? std::optional{markSucceeded} : std::nullopt);
	updateSelection();
}
