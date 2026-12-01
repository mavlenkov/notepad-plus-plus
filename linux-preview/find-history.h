#pragma once

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLockFile>
#include <QSettings>

// Notepad++ keeps all entries available while the dialog is open and limits
// what survives a restart. Only an executed action promotes the current text.
class FindHistoryField final : public QComboBox
{
public:
	struct History
	{
		const char *entries;
		const char *maximum;
		bool saveBlank;
		Qt::CaseSensitivity comparison;
	};
	static constexpr History find{"Search/Finds", "Search/nbMaxFindHistoryFind", false, Qt::CaseInsensitive};
	static constexpr History replace{"Search/Replacements", "Search/nbMaxFindHistoryReplace", true, Qt::CaseInsensitive};
	static constexpr History filters{"Search/Filters", "Search/nbMaxFindHistoryFilter", true, Qt::CaseInsensitive};
	static constexpr History paths{"Search/Paths", "Search/nbMaxFindHistoryPath", false, Qt::CaseSensitive};

	FindHistoryField(QWidget *parent, QSettings *settings, History history) :
		QComboBox(parent), _settings(settings), _history(history)
	{
		setEditable(true);
		setInsertPolicy(QComboBox::NoInsert);
		setCompleter(nullptr);
		setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		setMinimumContentsLength(16);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		view()->installEventFilter(this);
		if (!_settings)
			return;
		const auto saved = _settings->value(_history.entries).toStringList();
		const int maximum = limit();
		const bool leadingBlank = _history.saveBlank && !saved.isEmpty() && saved.first().isEmpty();
		_trimOnExit = saved.size() > maximum + (leadingBlank && maximum > 0 ? 1 : 0);
		for (const auto &item : saved.mid(0, 30))
			if (!item.isEmpty() && count() < maximum && item.size() <= maxSavedLength
				&& indexOf(item) == -1)
				addItem(item);
		_initiallyEmpty = count() == 0 || leadingBlank;
		if (_initiallyEmpty)
			setEditText({});
		connect(qApp, &QCoreApplication::aboutToQuit, this, &FindHistoryField::save);
	}

	void remember()
	{
		const auto text = currentText();
		if (text.isEmpty())
		{
			_usedBlank = _history.saveBlank;
			return;
		}
		const int previous = indexOf(text);
		if (previous != 0 || itemText(0) != text)
		{
			if (previous >= 0)
				removeItem(previous);
			insertItem(0, text);
			setCurrentIndex(0);
		}
		removeMatching(_recent, text);
		_recent.prepend(text);
	}

protected:
	bool eventFilter(QObject *receiver, QEvent *event) override
	{
		if (event->type() == QEvent::KeyPress && receiver == view() && view()->isVisible()
			&& static_cast<QKeyEvent *>(event)->key() == Qt::Key_Delete)
		{
			const int index = view()->currentIndex().row();
			if (index >= 0)
			{
				const auto item = itemText(index);
				removeMatching(_recent, item);
				_removed.append(item);
				removeItem(index);
				hidePopup();
				if (count() > 0)
				{
					setCurrentIndex(qMin(index, count() - 1));
					showPopup();
				}
			}
			return true;
		}
		return QComboBox::eventFilter(receiver, event);
	}

private:
	static constexpr int maxSavedLength = 2047; // UTF-16 units, excluding the terminator
	QSettings *_settings;
	History _history;
	bool _initiallyEmpty = true, _usedBlank = false, _trimOnExit = false;
	QStringList _recent, _removed;

	int limit() const
	{
		return qBound(0, _settings->value(_history.maximum, 10).toInt(), 30);
	}

	int indexOf(const QString &text) const
	{
		Qt::MatchFlags flags = Qt::MatchFixedString;
		if (_history.comparison == Qt::CaseSensitive)
			flags |= Qt::MatchCaseSensitive;
		return findText(text, flags);
	}

	void removeMatching(QStringList &list, const QString &text) const
	{
		list.removeIf([&](const QString &entry) { return entry.compare(text, _history.comparison) == 0; });
	}

	void save()
	{
		const bool blank = _history.saveBlank && currentText().isEmpty();
		if (!_trimOnExit && _recent.isEmpty() && _removed.isEmpty() && !_usedBlank && (!_history.saveBlank || blank == _initiallyEmpty))
			return;
		// Two running editors can contribute different queries to the same list.
		const QFileInfo file(_settings->fileName());
		QLockFile lock(file.absoluteFilePath() + ".find-history.lock");
		if (!QDir().mkpath(file.absolutePath()) || !lock.tryLock(1000))
			return;
		_settings->sync();
		auto saved = _settings->value(_history.entries).toStringList();
		saved.removeAll(QString());
		for (const auto &item : _removed)
			removeMatching(saved, item);
		for (const auto &item : _recent)
			removeMatching(saved, item);
		const int maximum = limit();
		saved = (_recent + saved).mid(0, maximum);
		saved.removeIf([](const QString &item) { return item.size() > maxSavedLength; });
		if (blank && maximum > 0)
			saved.prepend(QString());
		_settings->setValue(_history.entries, saved);
		_settings->sync();
	}
};
