#pragma once

#include <functional>
#include <initializer_list>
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
#include <QShortcut>
#include <QSignalBlocker>
#include <QSettings>
#include <QSlider>
#include <QTabBar>
#include <QToolButton>

#include "find-history.h"

class FindDialog : public QDialog
{
public:
	enum class Action : unsigned { Next, Previous, Replace, ReplaceAll, Count, ReplaceAllOpen, FindAllCurrent, FindAllOpen };
	enum class Query { Field, Last };
	enum class Mode : unsigned { Normal, Extended, Regex };
	enum Flag : unsigned { WholeWord = 1, MatchCase = 2, Wrap = 4, DotNewline = 8, InSelection = 16, Backwards = 32 };
	using Handler = std::function<QString(Action, Mode, unsigned, const QString &, const QString &)>;

	FindDialog(QWidget *owner, Handler handler, std::function<void()> focusEditor, std::function<bool()> hasSelection, QSettings *prefs = nullptr);
	void showTab(bool replace, const QString &selectedText = {});
	void repeat(bool backwards, Query query = Query::Field);

protected:
	void reject() override;
	void changeEvent(QEvent *event) override;
	bool eventFilter(QObject *receiver, QEvent *event) override;

private:
	Handler _handler;
	QString _lastSearch;
	std::function<void()> _focusEditor;
	std::function<bool()> _hasSelection;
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

	FindHistoryField *makeField(const QString &name, QSettings *prefs, bool replacement);
	void bindPreferences(QSettings &prefs, QRadioButton *normal);
	QPushButton *makeButton(const QString &text);
	void setTab(int index);
	void updateMode();
	void updateSelection();
	void updateOpacity();
	void findByDirection();
	void run(Action action, Query query = Query::Field);
};

inline FindDialog::FindDialog(QWidget *owner, Handler handler, std::function<void()> focusEditor,
	std::function<bool()> hasSelection, QSettings *prefs) : QDialog(owner), _handler(std::move(handler)),
	_focusEditor(std::move(focusEditor)), _hasSelection(std::move(hasSelection))
{
	setWindowFlag(Qt::WindowContextHelpButtonHint, false);
	setSizeGripEnabled(true);
	auto *outer = new QVBoxLayout(this);
	outer->setSpacing(0);
	_tabs = new QTabBar(this);
	_tabs->setExpanding(false);
	_tabs->addTab(tr("Найти"));
	_tabs->addTab(tr("Замена"));
	for (const auto &name : { tr("Найти в файлах"), tr("Найти в Проектах"), tr("Пометки") })
		_tabs->setTabEnabled(_tabs->addTab(name), false);
	outer->addWidget(_tabs);
	auto *panel = new QFrame(this);
	panel->setFrameShape(QFrame::StyledPanel);
	outer->addWidget(panel);
	_body = new QGridLayout(panel);
	_body->setVerticalSpacing(3);
	_body->setColumnStretch(1, 1);

	_find = makeField(tr("Найти"), prefs, false);
	_replacement = makeField(tr("Заменить на"), prefs, true);
	auto *findLabel = new QLabel(tr("Найти:"), this);
	findLabel->setBuddy(_find);
	_replacementLabel = new QLabel(tr("Заменить на:"), this);
	_replacementLabel->setBuddy(_replacement);
	_body->setColumnMinimumWidth(0, _replacementLabel->sizeHint().width());
	_body->addWidget(findLabel, 0, 0, Qt::AlignRight);
	_body->addWidget(_find, 0, 1, 1, 2);
	_body->addWidget(_replacementLabel, 1, 0, Qt::AlignRight);
	_body->addWidget(_replacement, 1, 1, 1, 2);
	_swap = new QToolButton(this);
	_swap->setText(QStringLiteral("⇅"));
	_swap->setAccessibleName(tr("Поменять местами Найти и Заменить"));
	_swap->setToolTip(_swap->accessibleName());
	auto *swapMenu = new QMenu(_swap);
	auto swapFields = [this] {
		const auto previous = _find->currentText();
		_find->setEditText(_replacement->currentText());
		_replacement->setEditText(previous);
	};
	swapMenu->addAction(tr("⇅ Поменять местами Найти и Заменить"), this, swapFields);
	swapMenu->addAction(tr("⤵ Скопировать из Найти в Заменить"), this,
		[this] { _replacement->setEditText(_find->currentText()); });
	swapMenu->addAction(tr("⤴ Скопировать из Заменить в Найти"), this,
		[this] { _find->setEditText(_replacement->currentText()); });
	_swap->setMenu(swapMenu);
	_swap->setPopupMode(QToolButton::MenuButtonPopup);
	connect(_swap, &QToolButton::clicked, this, swapFields);
	_body->addWidget(_swap, 0, 3, 2, 1, Qt::AlignCenter);

	_next = makeButton(tr("&Найти Далее"));
	_next->setDefault(true);
	_previous = makeButton(QStringLiteral("▲"));
	_previous->setAccessibleName(tr("Найти предыдущий"));
	_previous->setToolTip(tr("Найти предыдущий (Shift+F3)"));
	auto *directions = new QHBoxLayout;
	directions->setSpacing(3);
	directions->addWidget(_previous);
	directions->addWidget(_next, 1);
	_body->addLayout(directions, 0, 4);
	_twoDirections = new QCheckBox(this);
	_twoDirections->setAccessibleName(tr("2 направления поиска"));
	_twoDirections->setToolTip(_twoDirections->accessibleName());
	_body->addWidget(_twoDirections, 0, 5);
	_count = makeButton(tr("&Подсчитать"));
	_replace = makeButton(tr("Заменить"));
	_replaceAll = makeButton(tr("&Заменить все"));
	_findAllCurrent = makeButton(tr("Найти все в\n&Текущем Документе"));
	_findAllOpen = makeButton(tr("Найти все во Всех\n&Открытых Документах"));
	_replaceAllOpen = makeButton(tr("Заменить все во Всех\nОткрытых &Документах"));
	_confirmAll = new QCheckBox(this);
	_confirmAll->setToolTip(tr("Подтвердите действие «Заменить всё во всех открытых документах»"));
	_confirmAll->setAccessibleName(_confirmAll->toolTip());
	_confirmAll->setChecked(true);
	_body->addWidget(_confirmAll, 3, 5);
	_body->addWidget(_count, 1, 4);
	_body->addWidget(_replace, 1, 4);
	_body->addWidget(_findAllCurrent, 2, 4);
	_body->addWidget(_replaceAll, 2, 4);
	_body->addWidget(_findAllOpen, 3, 4);
	_body->addWidget(_replaceAllOpen, 3, 4);
	auto *close = makeButton(tr("За&крыть"));
	_body->addWidget(close, 4, 4, Qt::AlignTop);

	_inSelection = new QCheckBox(tr("В выделенном"), this);
	_body->addWidget(_inSelection, 1, 2, 1, 2, Qt::AlignRight);
	auto *options = new QVBoxLayout;
	options->setSpacing(2);
	_backwards = new QCheckBox(tr("О&братное направление поиска"), this);
	_wholeWord = new QCheckBox(tr("То&лько целые слова"), this);
	_matchCase = new QCheckBox(tr("Учитывать &регистр"), this);
	_wrap = new QCheckBox(tr("За&циклить поиск"), this);
	_wrap->setChecked(true);
	options->addStretch();
	for (auto *check : { _backwards, _wholeWord, _matchCase, _wrap })
		options->addWidget(check, 0, Qt::AlignLeft);
	_body->addLayout(options, 2, 0, 3, 2);

	auto *modes = new QGroupBox(tr("Режим поиска"), this);
	auto *modeGrid = new QGridLayout(modes);
	modeGrid->setVerticalSpacing(2);
	auto *normal = new QRadioButton(tr("Обычный"), modes);
	_extended = new QRadioButton(tr("Расширенный (\\n, \\r, \\t, \\0, \\x...)"), modes);
	_regex = new QRadioButton(tr("Регуляр. выражен."), modes);
	_dotNewline = new QCheckBox(tr("&. - новая строка"), modes);
	normal->setChecked(true);
	modeGrid->addWidget(normal, 0, 0, 1, 2);
	modeGrid->addWidget(_extended, 1, 0, 1, 2);
	modeGrid->addWidget(_regex, 2, 0);
	modeGrid->addWidget(_dotNewline, 2, 1);
	modeGrid->setColumnStretch(2, 1);
	_body->addWidget(modes, 5, 0, 1, 4, Qt::AlignLeft);
	_transparency = new QGroupBox(tr("Прозрачность"), this);
	_transparency->setCheckable(true);
	_transparency->setChecked(true);
	auto *opacityLayout = new QVBoxLayout(_transparency);
	opacityLayout->setSpacing(2);
	auto *inactive = new QRadioButton(tr("Когда неактивно"), _transparency);
	_always = new QRadioButton(tr("Всегда"), _transparency);
	inactive->setChecked(true);
	_opacity = new QSlider(Qt::Horizontal, _transparency);
	_opacity->setRange(20, 200);
	_opacity->setValue(150);
	_opacity->setAccessibleName(tr("Прозрачность"));
	opacityLayout->addWidget(inactive);
	opacityLayout->addWidget(_always);
	opacityLayout->addWidget(_opacity);
	_body->addWidget(_transparency, 5, 4);
	_body->setRowStretch(4, 1);

	_status = new QLabel(this);
	_status->setTextFormat(Qt::PlainText);
	_status->setWordWrap(true);
	_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
	_status->setMinimumHeight(fontMetrics().height() + 6);
	outer->addWidget(_status);

	connect(_tabs, &QTabBar::currentChanged, this, &FindDialog::setTab);
	connect(_twoDirections, &QCheckBox::toggled, this, [this](bool split) {
		_previous->setVisible(split);
		_next->setText(split ? tr("▼ &Найти Далее") : tr("&Найти Далее"));
	});
	connect(_next, &QPushButton::clicked, this, &FindDialog::findByDirection);
	connect(_previous, &QPushButton::clicked, this, [this] { repeat(true); });
	connect(_count, &QPushButton::clicked, this, [this] { run(Action::Count); });
	connect(_replace, &QPushButton::clicked, this, [this] { run(Action::Replace); });
	connect(_replaceAll, &QPushButton::clicked, this, [this] { run(Action::ReplaceAll); });
	connect(_findAllCurrent, &QPushButton::clicked, this, [this] { run(Action::FindAllCurrent); });
	connect(_findAllOpen, &QPushButton::clicked, this, [this] { run(Action::FindAllOpen); });
	connect(_replaceAllOpen, &QPushButton::clicked, this, [this] { run(Action::ReplaceAllOpen); });
	connect(close, &QPushButton::clicked, this, &FindDialog::reject);
	connect(_regex, &QRadioButton::toggled, this, &FindDialog::updateMode);
	connect(_transparency, &QGroupBox::toggled, this, &FindDialog::updateOpacity);
	connect(_always, &QRadioButton::toggled, this, &FindDialog::updateOpacity);
	connect(_opacity, &QSlider::valueChanged, this, &FindDialog::updateOpacity);
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this, [this] { showTab(false); });
	new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_H), this, [this] { showTab(true); });
	new QShortcut(QKeySequence(Qt::Key_F3), this, [this] { repeat(false); });
	new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), this, [this] { repeat(true); });
	_previous->hide();
	if (prefs)
		bindPreferences(*prefs, normal);
	setTab(0);
	updateMode();
	updateOpacity();
	resize(675, sizeHint().height());
}

inline FindHistoryField *FindDialog::makeField(const QString &name, QSettings *prefs, bool replacement)
{
	auto *field = new FindHistoryField(this, prefs, replacement);
	field->setAccessibleName(name);
	field->lineEdit()->setAccessibleName(name);
	field->lineEdit()->installEventFilter(this);
	field->installEventFilter(this);
	return field;
}

inline void FindDialog::bindPreferences(QSettings &prefs, QRadioButton *normal)
{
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

inline QPushButton *FindDialog::makeButton(const QString &text)
{
	auto *button = new QPushButton(text, this);
	button->setAutoDefault(false);
	return button;
}

inline void FindDialog::setTab(int index)
{
	const bool replacing = index == 1;
	setWindowTitle(_tabs->tabText(index));
	for (auto *widget : std::initializer_list<QWidget *>{ _replacementLabel, _replacement, _swap,
		_replace, _replaceAll, _replaceAllOpen, _confirmAll })
		widget->setVisible(replacing);
	for (auto *widget : { _count, _findAllCurrent, _findAllOpen })
		widget->setVisible(!replacing);
	_body->removeWidget(_inSelection);
	_body->addWidget(_inSelection, replacing ? 2 : 1, 2, 1, 2, Qt::AlignRight);
	_body->activate();
	_status->clear();
}

inline void FindDialog::showTab(bool replace, const QString &selectedText)
{
	_tabs->setCurrentIndex(replace ? 1 : 0);
	if (!selectedText.isEmpty() && selectedText.size() <= 2048 && selectedText.toUcs4().size() <= 1024)
		_find->setEditText(selectedText);
	updateSelection();
	_status->clear();
	show();
	raise();
	activateWindow();
	_find->setFocus();
	_find->lineEdit()->selectAll();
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

inline void FindDialog::updateSelection()
{
	// Keep an explicitly selected scope until its next use, even when the user
	// switches documents while this modeless window is open.
	_inSelection->setEnabled(_hasSelection() || _inSelection->isChecked());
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
			updateSelection();
	}
}

inline void FindDialog::reject()
{
	_status->clear();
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
			tr("Обратный поиск регулярных выражений отключен"),
			tr("Обратный поиск доступен в обычном и расширенном режимах. Открыть окно «Найти»?"),
			QMessageBox::Ok | QMessageBox::Cancel);
		if (answer == QMessageBox::Ok)
			showTab(false);
		return;
	}
	run(backwards ? Action::Previous : Action::Next, query);
}

inline void FindDialog::run(Action action, Query query)
{
	const auto pattern = query == Query::Last ? _lastSearch : _find->currentText();
	if (action == Action::ReplaceAllOpen && _confirmAll->isChecked()
		&& QMessageBox::question(this, tr("Вы уверены?"),
			tr("Вы точно хотите заменить все совпадения во всех открытых документах?"),
			QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok)
		return;
	const auto replacement = _replacement->currentText();
	if (query == Query::Field)
	{
		_find->remember();
		_lastSearch = pattern;
		if (action == Action::Replace || action == Action::ReplaceAll || action == Action::ReplaceAllOpen)
			_replacement->remember();
	}
	if (pattern.isEmpty())
	{
		_status->setText(action == Action::Count ? tr("Подсчёт: 0 совпадений") : QString());
		return;
	}
	Mode mode = Mode::Normal;
	if (_regex->isChecked())
		mode = Mode::Regex;
	else if (_extended->isChecked())
		mode = Mode::Extended;
	unsigned flags = 0;
	if (_wholeWord->isChecked())
		flags |= WholeWord;
	if (_matchCase->isChecked())
		flags |= MatchCase;
	if (_wrap->isChecked())
		flags |= Wrap;
	if (mode == Mode::Regex && _dotNewline->isChecked())
		flags |= DotNewline;
	if (_backwards->isChecked())
		flags |= Backwards;
	if ((action == Action::Count || action == Action::ReplaceAll || action == Action::FindAllCurrent) && _inSelection->isChecked())
	{
		// A modeless dialog can outlive the selection or document it previously showed.
		if (!_hasSelection())
		{
			_inSelection->setChecked(false);
			updateSelection();
			_status->setText(tr("Нет выделенного текста. Проверь область поиска."));
			return;
		}
		flags |= InSelection;
	}
	_status->setText(_handler(action, mode, flags, pattern, replacement));
	updateSelection();
}
