#include <algorithm>
#include <limits>
#include <memory>
#include <utility>
#include <sys/stat.h>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include "bookmarks.h"
#include "document-tabs.h"
#include "edit-commands.h"
#include "editor-status.h"
#include "editor-toolbar.h"
#include "find-dialog.h"
#include "folding.h"
#include "languages.h"
#include "navigation.h"
#include "recent-files.h"
#include "search-results.h"
#include "session-store.h"
#include "session-view.h"
#include "tab-colours.h"
#include "tab-context.h"
#include "tab-preferences.h"
#include "view-options.h"
#include "upstream-menu.h"
#include "ScintillaEditBase.h"
#include "SciLexer.h"
#include "ILexer.h"
#include "ILoader.h"
#include "Lexilla.h"

namespace {
enum class Encoding : unsigned { Utf8, Utf8Bom, Utf16Le, Utf16Be };

struct DocumentInfo
{
	const char *endings;
	Encoding encoding;
};

struct DocumentStats
{
	size_t bytes, lines, characters, words, selectedBytes, selectedCharacters, selectedRanges;
};
using CollectStats = bool (*)(void *, DocumentStats *);
using Load = const char *(*)(void *, const char *, DocumentInfo *);
using Restore = const char *(*)(void *, const char *, size_t, Encoding, unsigned, DocumentInfo *);
using Save = const char *(*)(void *, void *, DocumentInfo *, bool);
using Search = const char *(*)(void *, unsigned, unsigned, unsigned, const char *, const char *, intptr_t *);

int sciColor(QColor color)
{
	return color.red() | (color.green() << 8) | (color.blue() << 16);
}

void styleEditor(ScintillaEditBase &editor)
{
	const auto palette = editor.palette();
	const auto base = palette.color(QPalette::Base);
	const auto text = palette.color(QPalette::Text);
	const bool dark = base.lightness() < 128;
	const auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont).family().toUtf8();
	editor.sends(SCI_STYLESETFONT, STYLE_DEFAULT, font.constData());
	editor.send(SCI_STYLESETSIZE, STYLE_DEFAULT, 13);
	editor.send(SCI_STYLESETFORE, STYLE_DEFAULT, sciColor(text));
	editor.send(SCI_STYLESETBACK, STYLE_DEFAULT, sciColor(base));
	editor.send(SCI_STYLECLEARALL);
	editor.send(SCI_SETCARETFORE, sciColor(text));
	editor.send(SCI_SETSELFORE, 1, sciColor(palette.color(QPalette::HighlightedText)));
	editor.send(SCI_SETSELBACK, 1, sciColor(palette.color(QPalette::Highlight)));
	editor.send(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
	editor.send(SCI_SETMARGINWIDTHN, 0, editor.sends(SCI_TEXTWIDTH, STYLE_LINENUMBER, " 999 "));
	editor.send(SCI_SETMARGINWIDTHN, 1, 0);
	editor.send(SCI_SETMARGINLEFT, 0, 8);
	editor.send(SCI_STYLESETFORE, STYLE_LINENUMBER, sciColor(palette.color(QPalette::PlaceholderText)));
	editor.send(SCI_STYLESETBACK, STYLE_LINENUMBER, sciColor(palette.color(QPalette::AlternateBase)));
	editor.send(SCI_SETTABWIDTH, 4);
	editor.send(SCI_SETUSETABS, 0);

}
}

extern "C" intptr_t send_message(void *view, unsigned int id, uintptr_t value, intptr_t data)
{
	return static_cast<ScintillaEditBase *>(view)->send(id, value, data);
}

extern "C" bool install_document(void *view, const char *bytes, size_t length)
{
	auto *editor = static_cast<ScintillaEditBase *>(view);
	const int options = length > std::numeric_limits<int>::max() ? SC_DOCUMENTOPTION_TEXT_LARGE : SC_DOCUMENTOPTION_DEFAULT;
	auto *loader = reinterpret_cast<Scintilla::ILoader *>(editor->send(SCI_CREATELOADER, length, options));
	if (!loader)
		return false;
	if (length && loader->AddData(bytes, length) != SC_STATUS_OK)
	{
		loader->Release();
		return false;
	}
	// ConvertToDocument transfers the loader's reference. The view takes its own.
	const auto document = reinterpret_cast<intptr_t>(loader->ConvertToDocument());
	editor->send(SCI_SETDOCPOINTER, 0, document);
	editor->send(SCI_RELEASEDOCUMENT, 0, document);
	return true;
}

extern "C" bool commit_bytes(void *destination, const char *bytes, size_t length, const char *prefix, size_t prefixLength)
{
	auto &file = *static_cast<QSaveFile *>(destination);
	file.setDirectWriteFallback(false);
	if (!file.open(QIODevice::WriteOnly))
		return false;
	if (prefixLength && file.write(prefix, prefixLength) != static_cast<qint64>(prefixLength))
		return false;
	const auto size = static_cast<qint64>(length);
	if (size && file.write(bytes, size) != size)
		return false;
	return file.commit();
}

namespace {
using Source = SessionStore::Kind;
enum class CloseChoice { Ask, Save, Discard };
constexpr auto saveAllConfirmation = "SaveAllConfirm";
constexpr auto rememberSession = "Backup/RememberSession";
constexpr auto periodicBackup = "Backup/Snapshot";
constexpr auto backupInterval = "Backup/IntervalSeconds";

QString diskStamp(const QString &path)
{
	struct stat info{};
	if (path.isEmpty() || ::stat(QFile::encodeName(path).constData(), &info) != 0)
		return {};
	return QStringLiteral("%1:%2:%3:%4:%5:%6:%7").arg(info.st_dev).arg(info.st_ino).arg(info.st_size)
		.arg(info.st_mtim.tv_sec).arg(info.st_mtim.tv_nsec).arg(info.st_ctim.tv_sec).arg(info.st_ctim.tv_nsec);
}

class DocumentPage final : public ScintillaEditBase
{
public:
	using ScintillaEditBase::ScintillaEditBase;

	Source _source = Source::Untitled;
	int _number = 0;
	QString _path;
	DocumentInfo _info{};
	Encoding _savedEncoding = Encoding::Utf8;
	int _language = 0;
	bool _manualLanguage = false;
	QString _sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
	QString _diskStamp;
	bool _needsBackup = true;

	QString name() const
	{
		switch (_source)
		{
			case Source::File:
				return QFileInfo(_path).fileName();
			case Source::Example:
				return tr("пример.rs");
			case Source::Untitled:
				return tr("новый %1").arg(_number);
		}
		return {};
	}

	QString suggestedPath() const
	{
		if (_source == Source::File)
			return _path;
		if (_source == Source::Example)
			return tr("пример-копия.rs");
		return name() + ".txt";
	}

	bool isUnchangedEmptyDraft() const
	{
		return _source == Source::Untitled && !isDirty() && send(SCI_GETLENGTH) == 0;
	}

	bool isDirty() const { return send(SCI_GETMODIFY) || _info.encoding != _savedEncoding; }

	QIcon statusIcon(bool dirty) const
	{
		static const QIcon saved(":/tabs/saved.ico"), unsaved(":/tabs/unsaved.ico"), readOnly(":/tabs/readonly.ico");
		static const QIcon darkSaved(":/tabs/dark-saved.ico"), darkUnsaved(":/tabs/dark-unsaved.ico"), darkReadOnly(":/tabs/dark-readonly.ico");
		const bool dark = palette().color(QPalette::Base).lightness() < 128;
		if (send(SCI_GETREADONLY))
			return dark ? darkReadOnly : readOnly;
		if (dirty)
			return dark ? darkUnsaved : unsaved;
		return dark ? darkSaved : saved;
	}

	int detectLanguage(const QString &path) const
	{
		const auto size = send(SCI_GETLENGTH);
		const auto ptr = reinterpret_cast<const char *>(send(SCI_GETRANGEPOINTER, 0, size));
		return Languages::detect(path, QByteArray::fromRawData(ptr, size));
	}

	bool setLanguage(int id, bool force = false)
	{
		if (id == _language && !force)
			return true;
		if (!Languages::apply(*this, id))
			return false;
		ViewOptions::languageChanged(*this, id);
		NppFolding::languageChanged(*this, id);
		_language = id;
		return true;
	}

};

QString fileKey(const QString &path)
{
	const QFileInfo file(path);
	const auto canonical = file.canonicalFilePath();
	return canonical.isEmpty() ? QDir::cleanPath(file.absoluteFilePath()) : canonical;
}

class PreviewWindow final : public QMainWindow
{
public:
	PreviewWindow(Load load, Restore restore, Save save, Search search, FindMatches matches, CollectStats stats);
	bool addDocument(Source source, const QString &path = {}, DocumentPage *replaced = nullptr, const SessionStore::Entry *entry = nullptr);
	void openPaths(const QStringList &paths);
	bool startSession(bool bypass, bool demo);
	void loadSessionFile(const QString &path);

protected:
	void closeEvent(QCloseEvent *event) override;
	void changeEvent(QEvent *event) override;

private:
	Load _load;
	Restore _restore;
	Save _save;
	Search _search;
	FindMatches _matches;
	CollectStats _stats;
	SearchResults *_results;
	ViewOptions *_viewOptions;
	UpstreamMenu _menus;
	RecentFiles *_recentFiles;
	DocumentTabs *_tabs;
	std::unique_ptr<TabPreferences> _tabPreferences;
	int _preferencePage = 2;
	NppNavigation *_navigation = nullptr;
	EditorStatus *_editorStatus;
	QAction *_saveAction;
	QAction *_saveAllAction;
	QSettings _preferences{QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview"};
	std::unique_ptr<SessionStore> _session;
	QTimer _backupTimer;
	bool _restoring = false;
	bool _restoreIncomplete = false;
	bool _snapshotQueued = false;
	bool _sessionChanged = true;
	bool _retirePrevious = false;
	QString _lastSessionError;

	DocumentPage *documentAt(int index) const { return static_cast<DocumentPage *>(_tabs->widget(index)); }
	DocumentPage *currentDocument() const { return documentAt(_tabs->currentIndex()); }
	int freeNumber(const DocumentPage *replaced) const;
	DocumentPage *findFile(const QString &path, const DocumentPage *except = nullptr) const;
	void updatePosition(const DocumentPage *page);
	void updateCaption(DocumentPage *page, bool dirty);
	void updateActiveInfo(DocumentPage *page);
	void showFileError(const QString &title, const QString &reason, const QString &path);
	void openFiles();
	void updateSaveActions();
	void addEditMenu();
	void addSearchMenu();
	QString findAll(const QByteArray &needle, unsigned mode, unsigned flags, bool allDocuments);
	void addTabMenu();
	void setTabColour(DocumentPage *page, int colour);
	void addDocumentList(QMenu *menu, bool numbered);
	void addLanguageActions();
	void addPreferencesMenu();
	template <class Handler> QAction *onCommand(int id, Handler handler)
	{
		auto *item = _menus.activate(id);
		connect(item, &QAction::triggered, this, std::move(handler));
		return item;
	}
	bool confirmSaveAll();
	bool saveDocument(DocumentPage *page);
	void saveAll();
	bool saveAs(DocumentPage *page);
	bool writeFile(DocumentPage *page, const QString &path, bool copy = false);
	bool mayClose(DocumentPage *page, CloseChoice *remaining = nullptr);
	void closeGroup(int command);
	void reloadFile();
	void updateReadOnlyActions(DocumentPage *page);
	void updateEditActions();
	void updateUndoActions(const DocumentPage *page);
	void addViewMenu();
	void showSummary();
	int _zoom = 0;
	void closeTab(int index);
	void removePage(DocumentPage *page);
	QString sessionDirectory() const { return QFileInfo(_preferences.fileName()).dir().filePath(QStringLiteral("session")); }
	void confirmRecoveredSession(const QString &diagnostic);
	void configureBackupTimer();
	void queueSnapshot();
	bool snapshot(bool includeChanges, QString &error);
	void periodicSnapshot();
	void saveSessionFile();
	NppSession::File sessionFileInfo(DocumentPage *page) const;
	void applySessionFile(DocumentPage *page, const NppSession::File &entry);
};

int PreviewWindow::freeNumber(const DocumentPage *replaced) const
{
	QSet<int> used;
	for (int i = 0; i < _tabs->count(); ++i)
	{
		const auto *page = documentAt(i);
		if (page != replaced && page->_source == Source::Untitled)
			used.insert(page->_number);
	}
	int number = 1;
	while (used.contains(number))
		++number;
	return number;
}

DocumentPage *PreviewWindow::findFile(const QString &path, const DocumentPage *except) const
{
	const auto key = fileKey(path);
	for (int i = 0; i < _tabs->count(); ++i)
	{
		auto *page = documentAt(i);
		if (page != except && page->_source == Source::File && fileKey(page->_path) == key)
			return page;
	}
	return nullptr;
}

void PreviewWindow::updatePosition(const DocumentPage *page)
{
	if (_navigation)
		_navigation->refresh();
	_editorStatus->refresh(*page);
}

void PreviewWindow::updateCaption(DocumentPage *page, bool dirty)
{
	auto label = page->name();
	label.replace('&', "&&"); // QTabBar treats a single ampersand as a mnemonic.
	if (dirty)
		label += '*';
	const int index = _tabs->indexOf(page);
	_tabs->setTabText(index, label);
	_tabs->setTabIcon(index, page->statusIcon(dirty));
	if (page == currentDocument())
		setWindowModified(dirty);
}

void PreviewWindow::updateActiveInfo(DocumentPage *page)
{
	_sessionChanged = true;
	setWindowFilePath(page->_path);
	auto title = page->_source == Source::File ? QDir::toNativeSeparators(page->_path) : page->name();
	title.replace("[*]", "[*][*]"); // Escape literal Qt modification markers in file names.
	setWindowTitle("[*]" + title + " — Notepad++ для Linux");
	setWindowModified(page->isDirty());
	for (int id : Languages::commands())
		_menus.command(id)->setChecked(id == page->_language);
	_editorStatus->setDocument(*page, Languages::description(page->_language), static_cast<unsigned>(page->_info.encoding), page->_info.endings);
	_menus.command(IDM_VIEW_WRAP)->setChecked(page->send(SCI_GETWRAPMODE) != SC_WRAP_NONE);
	_navigation->refresh();
	updateSaveActions();
	updateReadOnlyActions(page);
	updateEditActions();
}

void PreviewWindow::showFileError(const QString &title, const QString &reason, const QString &path)
{
	QMessageBox dialog(QMessageBox::Warning, title, reason, QMessageBox::Ok, this);
	dialog.setTextFormat(Qt::PlainText);
	dialog.setInformativeText(path);
	dialog.exec();
}

NppSession::File PreviewWindow::sessionFileInfo(DocumentPage *page) const
{
	NppSession::File file;
	file.filename = page->_source == Source::File ? page->_path : page->name();
	file.lang = _menus.command(page->_language)->text().section('\t', 0, 0);
	file.tabPinned = _tabs->isPinned(page);
	file.tabColourId = TabColours::colourId(*_tabs->tabBar(), _tabs->indexOf(page));
	SessionView::capture(*page, file);
	return file;
}

void PreviewWindow::applySessionFile(DocumentPage *page, const NppSession::File &file)
{
	for (int id : Languages::commands())
	{
		if (file.lang == _menus.command(id)->text().section('\t', 0, 0) || file.lang == Languages::label(id)
			|| (id == IDM_LANG_TEXT && file.lang == QStringLiteral("Normal text")))
		{
			page->setLanguage(id);
			break;
		}
	}
	SessionView::restore(*page, file);
	updateCaption(page, page->isDirty());
	setTabColour(page, file.tabColourId);
	if (page == currentDocument())
		updateActiveInfo(page);
}

void PreviewWindow::configureBackupTimer()
{
	if (_session && _session->writable() && !_restoreIncomplete && _preferences.value(rememberSession, true).toBool()
		&& _preferences.value(periodicBackup, true).toBool())
		_backupTimer.start(1000 * std::clamp(_preferences.value(backupInterval, 7).toInt(), 1, 86400));
	else
		_backupTimer.stop();
}

void PreviewWindow::queueSnapshot()
{
	_sessionChanged = true;
	if (_restoring || !_backupTimer.isActive() || _snapshotQueued)
		return;
	_snapshotQueued = true;
	QTimer::singleShot(0, this, [this] {
		_snapshotQueued = false;
		if (_backupTimer.isActive())
			periodicSnapshot();
	});
}

bool PreviewWindow::snapshot(bool includeChanges, QString &error)
{
	SessionStore::Snapshot state;
	QList<DocumentPage *> captured;
	for (int i = 0; i < _tabs->count(); ++i)
	{
		auto *page = documentAt(i);
		if (page->isUnchangedEmptyDraft() || (!includeChanges && page->_source != Source::File))
			continue;
		if (i <= _tabs->currentIndex())
			state.activeIndex = state.files.size();
		SessionStore::Entry item;
		static_cast<NppSession::File &>(item) = sessionFileInfo(page);
		item.id = page->_sessionId;
		item.kind = page->_source;
		item.number = page->_number;
		item.diskStamp = page->_diskStamp;
		item.language = page->_language;
		item.manualLanguage = page->_manualLanguage;
		item.currentEncoding = static_cast<int>(page->_info.encoding);
		item.savedEncoding = static_cast<int>(page->_savedEncoding);
		item.eolMode = page->send(SCI_GETEOLMODE);
		item.endings = QString::fromUtf8(page->_info.endings);
		item.dirty = includeChanges && page->isDirty();
		item.textDirty = item.dirty && page->send(SCI_GETMODIFY);
		if (item.dirty && page->_needsBackup)
		{
			const auto length = page->send(SCI_GETLENGTH);
			const auto *bytes = reinterpret_cast<const char *>(page->send(SCI_GETCHARACTERPOINTER));
			if (!bytes && length)
			{
				error = tr("Не удалось прочитать текст вкладки «%1».").arg(page->name());
				return false;
			}
			item.contents = QByteArray(bytes, length);
		}
		if (item.dirty)
			captured.append(page);
		state.files.append(std::move(item));
	}
	if (!_session->save(state, error, _retirePrevious))
		return false;
	_retirePrevious = false;
	_sessionChanged = false;
	for (int i = 0; i < _tabs->count(); ++i)
		documentAt(i)->_needsBackup = true;
	for (auto *page : captured)
		page->_needsBackup = false;
	return true;
}

void PreviewWindow::periodicSnapshot()
{
	if ((!_sessionChanged && !_retirePrevious) || _restoring || _restoreIncomplete || !_backupTimer.isActive()
		|| !_session || !_session->writable())
		return;
	QString error;
	if (!snapshot(true, error) && error != _lastSessionError)
		statusBar()->showMessage(tr("Не удалось сохранить снимок сессии. %1").arg(error));
	_lastSessionError = error;
}

void PreviewWindow::confirmRecoveredSession(const QString &diagnostic)
{
	QMessageBox dialog(QMessageBox::Warning, tr("Восстановление сессии"),
		tr("Последний снимок сессии недоступен. Вкладки открыты из резервного снимка."), QMessageBox::NoButton, this);
	dialog.setTextFormat(Qt::PlainText);
	dialog.setInformativeText(tr("Чтобы продолжить автосохранение, используй восстановленную сессию. "
		"Редактор предварительно скопирует файлы прежней сессии в отдельный каталог."));
	dialog.setDetailedText(diagnostic);
	auto *use = dialog.addButton(tr("Использовать восстановленную сессию"), QMessageBox::AcceptRole);
	auto *openOnly = dialog.addButton(tr("Только открыть"), QMessageBox::RejectRole);
	dialog.setDefaultButton(openOnly);
	dialog.setEscapeButton(openOnly);
	dialog.exec();
	if (dialog.clickedButton() != use)
		return;
	QString archivePath, error;
	if (_session->acceptRecovered(archivePath, error))
		QTimer::singleShot(0, this, [this, archivePath] {
			statusBar()->showMessage(tr("Сессия восстановлена. Архив прежних файлов: %1").arg(archivePath));
		});
	else
		showFileError(tr("Не удалось возобновить автосохранение"), error, archivePath);
}

bool PreviewWindow::startSession(bool bypass, bool demo)
{
	if (!bypass)
	{
		_session = std::make_unique<SessionStore>(sessionDirectory());
		SessionStore::Snapshot state;
		QString message;
		const auto status = _session->open(state, message);
		_restoring = true;
		const bool remember = _preferences.value(rememberSession, true).toBool();
		if (remember && (status == SessionStore::Status::Loaded || status == SessionStore::Status::Recovered))
		{
			DocumentPage *active = nullptr;
			for (int i = 0; i < state.files.size(); ++i)
			{
				const auto &entry = state.files.at(i);
				const auto path = entry.kind == Source::File ? entry.filename : QString();
				if (!entry.dirty && entry.kind == Source::File && !QFileInfo(path).isFile())
					continue;
				if (!addDocument(entry.kind, path, nullptr, &entry))
				{
					_restoreIncomplete = true;
					continue;
				}
				auto *page = currentDocument();
				applySessionFile(page, entry);
				_tabs->setPinned(page, entry.tabPinned);
				if (i == state.activeIndex)
					active = page;
			}
			if (active)
				_tabs->setCurrentWidget(active);
		}
		_restoring = false;
		if (_restoreIncomplete)
			showFileError(tr("Восстановление сессии"), tr("Часть вкладок не удалось открыть. Предыдущая сессия сохранена для повторной попытки."), {});
		else if (remember && status == SessionStore::Status::Recovered)
			confirmRecoveredSession(message);
		else if (status == SessionStore::Status::Error)
			showFileError(tr("Восстановление сессии"), message, {});
		else if (status == SessionStore::Status::Busy)
			statusBar()->showMessage(message);
		configureBackupTimer();
	}
	return _tabs->count() || addDocument(demo ? Source::Example : Source::Untitled);
}

void PreviewWindow::saveSessionFile()
{
	const auto path = QFileDialog::getSaveFileName(this, tr("Сохранить сессию"), {}, tr("Все файлы (*)"));
	if (path.isEmpty())
		return;
	NppSession::Document session;
	for (int i = 0; i < _tabs->count(); ++i)
	{
		auto *page = documentAt(i);
		if (page->_source != Source::File || !QFileInfo(page->_path).isFile())
			continue;
		if (i <= _tabs->currentIndex())
			session.mainView.activeIndex = session.mainView.files.size();
		session.mainView.files.append(sessionFileInfo(page));
	}
	const auto error = NppSession::write(path, session);
	if (!error.isEmpty())
		showFileError(tr("Не удалось сохранить сессию"), error, path);
}

void PreviewWindow::loadSessionFile(const QString &path)
{
	NppSession::Document session;
	const auto error = NppSession::read(path, session);
	if (!error.isEmpty())
	{
		showFileError(tr("Не удалось загрузить Сессию"), error, path);
		return;
	}
	DocumentPage *active = nullptr;
	QHash<DocumentPage *, bool> importedPins;
	QStringList missing;
	const auto &activeView = session.activeView == 1 ? session.subView : session.mainView;
	for (const auto *view : {&session.mainView, &session.subView})
	{
		for (int i = 0; i < view->files.size(); ++i)
		{
			const auto &item = view->files.at(i);
			const auto filename = NppSession::localPath(item.filename, path);
			if (filename.isEmpty() || (!findFile(filename) && !QFileInfo(filename).isFile()))
			{
				missing.append(item.filename);
				continue;
			}
			openPaths({filename});
			auto *page = findFile(filename);
			if (!page)
				continue;
			applySessionFile(page, item);
			importedPins.insert(page, item.tabPinned);
			if (!item.lang.isEmpty())
				page->_manualLanguage = true;
			if (view == &activeView && i == view->activeIndex)
				active = page;
		}
	}
	// An imported file can already be open. Keep each group's relative order as its members change.
	for (int i = _tabs->pinnedCount() - 1; i >= 0; --i)
	{
		auto *page = documentAt(i);
		if (!importedPins.value(page, true))
			_tabs->setPinned(page, false);
	}
	for (int i = _tabs->pinnedCount(); i < _tabs->count(); ++i)
	{
		auto *page = documentAt(i);
		if (importedPins.value(page))
			_tabs->setPinned(page, true);
	}
	if (active)
		_tabs->setCurrentWidget(active);
	queueSnapshot();
	if (!missing.isEmpty())
		showFileError(tr("Файл недоступен"), tr("Не удалось открыть файлы из сессии."), missing.join('\n'));
}

bool PreviewWindow::addDocument(Source source, const QString &path, DocumentPage *replaced, const SessionStore::Entry *entry)
{
	auto page = std::make_unique<DocumentPage>(_tabs);
	page->_source = source;
	page->_path = path;
	if (source == Source::Untitled)
		page->_number = entry && entry->number > 0 ? entry->number : freeNumber(replaced);
	styleEditor(*page);
	NppBookmarks::install(*page, qobject_cast<QMenu *>(_menus.command(IDM_SEARCH_TOGGLE_BOOKMARK)->parent()));
	NppFolding::install(*page);

	const auto filename = source == Source::File ? QFile::encodeName(path) : QByteArray("");
	const auto *input = source == Source::Example ? nullptr : filename.constData();
	const bool recovered = entry && entry->dirty && entry->contents.has_value();
	page->_diskStamp = recovered ? entry->diskStamp : diskStamp(path);
	const char *error = recovered
		? _restore(page.get(), entry->contents->constData(), entry->contents->size(), static_cast<Encoding>(entry->currentEncoding),
			entry->eolMode, &page->_info)
		: _load(page.get(), input, &page->_info);
	if (error)
	{
		showFileError(tr("Не удалось открыть файл"), QString::fromUtf8(error), path);
		return false;
	}

	if (!page->setLanguage(source == Source::Example ? IDM_LANG_RUST : page->detectLanguage(path)))
		page->setLanguage(IDM_LANG_TEXT);
	page->_savedEncoding = recovered ? static_cast<Encoding>(entry->savedEncoding) : page->_info.encoding;
	if (entry)
	{
		page->_sessionId = entry->id;
		if (recovered)
		{
			page->send(SCI_SETEOLMODE, entry->eolMode);
			if (entry->textDirty)
				page->send(SCI_SETUNDOSAVEPOINT, static_cast<uintptr_t>(-1));
		}
		if (entry->manualLanguage && page->setLanguage(entry->language))
			page->_manualLanguage = true;
	}
	page->send(SCI_SETZOOM, _zoom);
	_viewOptions->attach(*page);
	auto *editor = page.get();
	const int index = _tabs->addTab(editor, editor->statusIcon(editor->isDirty()), editor->name().replace('&', "&&"));
	page.release(); // The tab widget now owns the editor.
	_tabs->setTabToolTip(index, path.isEmpty() ? editor->name() : path);
	connect(editor, &ScintillaEditBase::modified, this, [this, editor](Scintilla::ModificationFlags flags) {
		if (static_cast<int>(flags) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))
		{
			editor->_needsBackup = true;
			_sessionChanged = true;
		}
		else if (static_cast<int>(flags) & (SC_MOD_CHANGEMARKER | SC_MOD_CHANGEFOLD))
			_sessionChanged = true;
	});
	connect(editor, &ScintillaEditBase::savePointChanged, this, [this, editor] {
		updateCaption(editor, editor->isDirty());
		updateSaveActions();
		if (!editor->isDirty())
		{
			_retirePrevious = true;
			queueSnapshot();
		}
	});
	connect(editor, &ScintillaEditBase::updateUi, this, [this, editor](Scintilla::Update updated) {
		if (static_cast<int>(updated))
			_sessionChanged = true;
		if (editor == currentDocument())
		{
			updatePosition(editor);
			updateUndoActions(editor);
		}
	});
	connect(editor, &ScintillaEditBase::zoom, this, [this, editor](int zoom) {
		if (editor == currentDocument() && _zoom != zoom)
		{
			_zoom = zoom;
			_preferences.setValue("View/Zoom", zoom);
			for (int i = 0; i < _tabs->count(); ++i)
				if (auto *other = documentAt(i); other != editor)
					other->send(SCI_SETZOOM, zoom);
		}
	});
	connect(editor, &ScintillaEditBase::uriDropped, this, [this](const QString &uri) {
		const QUrl url(uri);
		if (url.isLocalFile())
			openPaths({url.toLocalFile()});
	});
	_tabs->setCurrentWidget(editor);
	if (replaced)
		removePage(replaced);
	updateCaption(editor, editor->isDirty());
	editor->setFocus();
	return true;
}

void PreviewWindow::openFiles()
{
	const QString currentPath = currentDocument()->_path;
	const auto paths = QFileDialog::getOpenFileNames(this, tr("Открыть файл"),
		currentPath.isEmpty() ? QString() : QFileInfo(currentPath).absolutePath());
	openPaths(paths);
}

void PreviewWindow::openPaths(const QStringList &paths)
{
	for (const auto &argument : paths)
	{
		const auto path = QFileInfo(argument).absoluteFilePath();
		_recentFiles->opened(path);
		if (auto *existing = findFile(path))
		{
			_tabs->setCurrentWidget(existing);
			existing->setFocus();
		}
		else
		{
			auto *current = currentDocument();
			auto *replaced = _tabs->count() == 1 && current->isUnchangedEmptyDraft() ? current : nullptr;
			addDocument(Source::File, path, replaced);
		}
	}
}

void PreviewWindow::reloadFile()
{
	auto *page = currentDocument();
	if (page->_source != Source::File)
		return;
	if (page->isDirty() && QMessageBox::question(this, tr("Обновить с диска"),
		tr("Изменения в документе будут потеряны. Загрузить файл заново?"),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
		return;
	const bool readOnly = page->send(SCI_GETREADONLY);
	const auto anchor = page->send(SCI_GETANCHOR);
	const auto caret = page->send(SCI_GETCURRENTPOS);
	const auto line = page->send(SCI_GETFIRSTVISIBLELINE);
	const auto path = QFile::encodeName(page->_path);
	const auto stamp = diskStamp(page->_path);
	if (const char *error = _load(page, path.constData(), &page->_info))
	{
		showFileError(tr("Не удалось открыть файл"), QString::fromUtf8(error), page->_path);
		return;
	}
	page->_savedEncoding = page->_info.encoding;
	page->_diskStamp = stamp;
	page->setLanguage(page->_manualLanguage ? page->_language : page->detectLanguage(page->_path), true);
	_viewOptions->attach(*page);
	page->send(SCI_SETREADONLY, readOnly);
	const auto length = page->send(SCI_GETLENGTH);
	page->send(SCI_SETSEL, qMin(anchor, length), qMin(caret, length));
	page->send(SCI_SETFIRSTVISIBLELINE, line);
	updateCaption(page, false);
	updateActiveInfo(page);
	_retirePrevious = true;
	periodicSnapshot();
	statusBar()->showMessage(tr("Файл загружен заново"));
}

void PreviewWindow::updateSaveActions()
{
	const auto *current = currentDocument();
	_menus.command(IDM_FILE_RELOAD)->setEnabled(current && current->_source == Source::File);
	bool dirty = current && current->isDirty();
	_saveAction->setEnabled(dirty);
	for (int i = 0; !dirty && i < _tabs->count(); ++i)
		dirty = documentAt(i)->isDirty();
	_saveAllAction->setEnabled(dirty);
}

void PreviewWindow::addPreferencesMenu()
{
	onCommand(IDM_SETTING_PREFERENCE, [this] {
		QDialog dialog(this);
		dialog.setWindowTitle(tr("Настройки"));
		auto *layout = new QGridLayout(&dialog);
		auto *categories = new QListWidget(&dialog);
		categories->addItems({tr("Панель Вкладок"), tr("Резервное Копирование"), tr("Разное")});
		categories->setMaximumWidth(190);
		layout->addWidget(categories, 0, 0);
		auto *pages = new QStackedWidget(&dialog);
		layout->addWidget(pages, 0, 1);
		pages->addWidget(_tabPreferences->page(pages));
		auto *backup = new QGroupBox(tr("Снимок Сессии и Периодическое Резервное Копирование"), pages);
		auto *options = new QVBoxLayout(backup);
		auto *remember = new QCheckBox(tr("Запоминать текущую сессию для следующего запуска"), backup);
		auto *periodic = new QCheckBox(tr("Включить периодическое резервное копирование"), backup);
		auto *seconds = new QSpinBox(backup);
		seconds->setRange(1, 86400);
		seconds->setAlignment(Qt::AlignCenter);
		seconds->setValue(std::clamp(_preferences.value(backupInterval, 7).toInt(), 1, 86400));
		remember->setChecked(_preferences.value(rememberSession, true).toBool());
		periodic->setChecked(_preferences.value(periodicBackup, true).toBool());
		periodic->setEnabled(remember->isChecked());
		seconds->setEnabled(remember->isChecked() && periodic->isChecked());
		options->addWidget(remember);
		options->addWidget(periodic);
		auto *intervalRow = new QHBoxLayout;
		intervalRow->addWidget(new QLabel(tr("Запускать резервное копирование при изменении каждые"), backup));
		intervalRow->addWidget(seconds);
		intervalRow->addWidget(new QLabel(tr("секунд"), backup));
		intervalRow->addStretch();
		options->addLayout(intervalRow);
		auto *pathRow = new QHBoxLayout;
		pathRow->addWidget(new QLabel(tr("Путь копии:"), backup));
		auto *path = new QLineEdit(sessionDirectory(), backup);
		path->setReadOnly(true);
		path->setEnabled(seconds->isEnabled());
		path->setToolTip(path->text());
		pathRow->addWidget(path);
		options->addLayout(pathRow);
		options->addStretch();
		connect(remember, &QCheckBox::toggled, &dialog, [this, periodic](bool checked) {
			_preferences.setValue(rememberSession, checked);
			periodic->setEnabled(checked);
			if (!checked)
				periodic->setChecked(false);
			configureBackupTimer();
		});
		connect(periodic, &QCheckBox::toggled, &dialog, [this, seconds, path](bool checked) {
			_preferences.setValue(periodicBackup, checked);
			seconds->setEnabled(checked);
			path->setEnabled(checked);
			configureBackupTimer();
		});
		connect(seconds, &QSpinBox::valueChanged, &dialog, [this](int value) {
			_preferences.setValue(backupInterval, value);
			configureBackupTimer();
		});
		pages->addWidget(backup);
		auto *misc = new QWidget(pages);
		auto *miscLayout = new QVBoxLayout(misc);
		auto *confirm = new QCheckBox(tr("Запрашивать подтверждение для команды 'Сохранить Все'"), misc);
		confirm->setChecked(_preferences.value(saveAllConfirmation, true).toBool());
		connect(confirm, &QCheckBox::toggled, &dialog, [this](bool checked) {
			_preferences.setValue(saveAllConfirmation, checked);
		});
		miscLayout->addWidget(confirm);
		miscLayout->addStretch();
		pages->addWidget(misc);
		connect(categories, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
		categories->setCurrentRow(_preferencePage);
		auto *close = new QPushButton(tr("За&крыть"), &dialog);
		connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
		layout->addWidget(close, 1, 1, Qt::AlignRight);
		dialog.exec();
		_preferencePage = categories->currentRow();
	});
}

bool PreviewWindow::confirmSaveAll()
{
	if (!_preferences.value(saveAllConfirmation, true).toBool())
		return true;

	QMessageBox dialog(QMessageBox::Question, tr("Подтверждение - Сохранить Все"),
		tr("Вы уверены, что хотите сохранить все изменённые файлы?"), QMessageBox::NoButton, this);
	dialog.setInformativeText(tr("Выберите \"Всегда Да\" если вы больше не хотите видеть это окно.\n"
		"Вы можете повторно активировать это окно позже в Настройках."));
	auto *yes = dialog.addButton(tr("&Да"), QMessageBox::YesRole);
	auto *always = dialog.addButton(tr("&Всегда Да"), QMessageBox::YesRole);
	auto *no = dialog.addButton(tr("&Нет"), QMessageBox::NoRole);
	dialog.setDefaultButton(yes);
	dialog.setEscapeButton(no);
	dialog.exec();
	if (dialog.clickedButton() == always)
		_preferences.setValue(saveAllConfirmation, false);
	return dialog.clickedButton() == yes || dialog.clickedButton() == always;
}

bool PreviewWindow::saveDocument(DocumentPage *page)
{
	if (!page->isDirty())
		return false;
	return page->_source == Source::File ? writeFile(page, page->_path) : saveAs(page);
}

void PreviewWindow::saveAll()
{
	QList<DocumentPage *> dirty;
	for (int i = 0; i < _tabs->count(); ++i)
	{
		auto *page = documentAt(i);
		if (page->isDirty())
			dirty.append(page);
	}
	if (dirty.isEmpty())
		return;
	if (dirty.size() == 1 && dirty.first() == currentDocument())
	{
		saveDocument(dirty.first());
		return;
	}
	if (!confirmSaveAll())
		return;
	int saved = 0;
	for (auto *page : dirty)
	{
		if (saveDocument(page))
			++saved;
	}
	statusBar()->showMessage(tr("Сохранено %1 из %2").arg(saved).arg(dirty.size()));
}

bool PreviewWindow::saveAs(DocumentPage *page)
{
	const QString path = QFileDialog::getSaveFileName(this, tr("Сохранить как"), page->suggestedPath());
	return !path.isEmpty() && writeFile(page, path);
}

bool PreviewWindow::writeFile(DocumentPage *page, const QString &path, bool copy)
{
	if (!copy && page->_source == Source::File && path == page->_path && diskStamp(path) != page->_diskStamp)
	{
		QMessageBox dialog(QMessageBox::Warning, tr("Файл изменился на диске"),
			tr("Файл был изменён или удалён другой программой. Записать содержимое этой вкладки по прежнему пути?"),
			QMessageBox::Yes | QMessageBox::No, this);
		dialog.setTextFormat(Qt::PlainText);
		dialog.setInformativeText(path);
		dialog.setDefaultButton(QMessageBox::No);
		if (dialog.exec() != QMessageBox::Yes)
			return false;
	}
	if (auto *existing = findFile(path, copy ? nullptr : page))
	{
		showFileError(tr("Не удалось сохранить файл"), tr("Этот файл уже открыт в редакторе."), path);
		_tabs->setCurrentWidget(existing);
		existing->setFocus();
		return false;
	}

	QSaveFile destination(path);
	if (const char *error = _save(page, &destination, &page->_info, !copy))
	{
		const auto reason = destination.error() == QFileDevice::NoError
			? QString::fromUtf8(error) : destination.errorString();
		showFileError(tr("Не удалось сохранить файл"), reason, path);
		return false;
	}

	if (copy)
	{
		statusBar()->showMessage(tr("Копия сохранена"));
		return true;
	}
	page->_savedEncoding = page->_info.encoding;
	const bool detectLanguage = !page->_manualLanguage && (page->_source != Source::File || page->_path != path);
	if (page->_source != Source::File || page->_path != path)
	{
		_recentFiles->closed(page->_path);
		_recentFiles->opened(path);
	}
	page->_source = Source::File;
	page->_path = path;
	page->_diskStamp = diskStamp(path);
	_retirePrevious = true;
	const bool styled = !detectLanguage || page->setLanguage(page->detectLanguage(path));
	_tabs->setTabToolTip(_tabs->indexOf(page), path);
	updateCaption(page, false);
	if (page == currentDocument())
		updateActiveInfo(page);
	periodicSnapshot();
	statusBar()->showMessage(styled ? tr("Файл сохранён") : tr("Файл сохранён. Не удалось переключить подсветку."));
	return true;
}

bool PreviewWindow::mayClose(DocumentPage *page, CloseChoice *remaining)
{
	if (!page->isDirty() || (remaining && *remaining == CloseChoice::Discard))
		return true;
	if (remaining && *remaining == CloseChoice::Save)
		return saveDocument(page);

	_tabs->setCurrentWidget(page);
	QMessageBox dialog(QMessageBox::Question, tr("Сохранить изменения?"),
		tr("Сохранить изменения в документе «%1»?").arg(page->name()), QMessageBox::NoButton, this);
	dialog.setTextFormat(Qt::PlainText);
	dialog.setInformativeText(page->_path);
	auto *save = dialog.addButton(tr("Сохранить"), QMessageBox::AcceptRole);
	auto *discard = dialog.addButton(tr("Отбросить правки"), QMessageBox::DestructiveRole);
	auto *saveAll = remaining ? dialog.addButton(tr("Сохранить все"), QMessageBox::YesRole) : nullptr;
	auto *discardAll = remaining ? dialog.addButton(tr("Отбросить все"), QMessageBox::NoRole) : nullptr;
	auto *keep = dialog.addButton(tr("Продолжить редактирование"), QMessageBox::RejectRole);
	dialog.setDefaultButton(keep);
	dialog.setEscapeButton(keep);
	dialog.exec();
	if (saveAll && dialog.clickedButton() == saveAll)
	{
		*remaining = CloseChoice::Save;
		return saveDocument(page);
	}
	if (discardAll && dialog.clickedButton() == discardAll)
	{
		*remaining = CloseChoice::Discard;
		return true;
	}
	if (dialog.clickedButton() == save)
		return saveDocument(page);
	return dialog.clickedButton() == discard;
}

void PreviewWindow::removePage(DocumentPage *page)
{
	if (!page->isUnchangedEmptyDraft())
		_retirePrevious = true;
	_recentFiles->closed(page->_path);
	_tabs->removeDocument(page);
	updateSaveActions();
	page->deleteLater();
	queueSnapshot();
}

void PreviewWindow::closeTab(int index)
{
	auto *page = documentAt(index);
	if (!page || (_tabs->count() == 1 && page->isUnchangedEmptyDraft()) || !mayClose(page))
		return;
	if (_tabs->count() == 1)
		addDocument(Source::Untitled, {}, page);
	else
		removePage(page);
	periodicSnapshot();
}

void PreviewWindow::closeGroup(int command)
{
	const int active = _tabs->currentIndex();
	QList<DocumentPage *> targets;
	int dirty = 0;
	for (int i = 0; i < _tabs->count(); ++i)
	{
		auto *page = documentAt(i);
		if ((command == IDM_FILE_CLOSEALL_BUT_CURRENT && i == active)
			|| (command == IDM_FILE_CLOSEALL_BUT_PINNED && _tabs->isPinned(page))
			|| (command == IDM_FILE_CLOSEALL_TOLEFT && i >= active)
			|| (command == IDM_FILE_CLOSEALL_TORIGHT && i <= active)
			|| (command == IDM_FILE_CLOSEALL_UNCHANGED && page->isDirty()))
			continue;
		targets.append(page);
		dirty += page->isDirty();
	}
	if (command == IDM_FILE_CLOSEALL_TOLEFT || command == IDM_FILE_CLOSEALL_TORIGHT || command == IDM_FILE_CLOSEALL_UNCHANGED
		|| command == IDM_FILE_CLOSEALL_BUT_PINNED)
		std::reverse(targets.begin(), targets.end());
	CloseChoice remaining = CloseChoice::Ask;
	QList<DocumentPage *> ready;
	for (auto *page : targets)
	{
		if (!mayClose(page, dirty > 1 || remaining != CloseChoice::Ask ? &remaining : nullptr))
		{
			if (command == IDM_FILE_CLOSEALL)
				return;
			break;
		}
		ready.append(page);
	}
	if (command == IDM_FILE_CLOSEALL)
		std::reverse(ready.begin(), ready.end());
	// Create the replacement before removing the final page so the editor always has a tab.
	if (ready.size() == _tabs->count() && !ready.isEmpty())
	{
		if (ready.size() == 1 && ready.first()->isUnchangedEmptyDraft())
			return;
		for (int i = 0; i < ready.size() - 1; ++i)
			removePage(ready[i]);
		addDocument(Source::Untitled, {}, ready.last());
	}
	else
	{
		for (auto *page : ready)
			removePage(page);
	}
	periodicSnapshot();
}

void PreviewWindow::changeEvent(QEvent *event)
{
	QMainWindow::changeEvent(event);
	if (event->type() == QEvent::PaletteChange)
		QTimer::singleShot(0, this, [this] {
			for (int i = 0; i < _tabs->count(); ++i)
				_tabs->setTabIcon(i, documentAt(i)->statusIcon(documentAt(i)->isDirty()));
		});
}

void PreviewWindow::closeEvent(QCloseEvent *event)
{
	const bool ownsSession = _session && _session->writable() && !_restoreIncomplete;
	const bool remember = ownsSession && _preferences.value(rememberSession, true).toBool();
	QString error;
	if (remember && _preferences.value(periodicBackup, true).toBool())
	{
		if (snapshot(true, error))
		{
			_backupTimer.stop();
			event->accept();
			return;
		}
		showFileError(tr("Не удалось сохранить снимок сессии"), error,
			tr("Для изменённых вкладок можно выбрать сохранение файла или вернуться в редактор."));
	}
	// Keep every page alive until all decisions are made.
	CloseChoice remaining = CloseChoice::Ask;
	int dirty = 0;
	for (int i = 0; i < _tabs->count(); ++i)
		dirty += documentAt(i)->isDirty();
	const bool allowAll = dirty > 1;
	for (int i = 0; i < _tabs->count(); ++i)
	{
		if (!mayClose(documentAt(i), allowAll ? &remaining : nullptr))
		{
			event->ignore();
			return;
		}
	}
	if (remember)
	{
		_retirePrevious = true;
		if (!snapshot(false, error))
			showFileError(tr("Не удалось сохранить список вкладок"), error, {});
	}
	else
	{
		if (ownsSession && !_session->clear(error))
			showFileError(tr("Не удалось очистить сохранённую сессию"), error, {});
		for (int i = _tabs->count() - 1; i >= 0; --i)
			_recentFiles->closed(documentAt(i)->_path);
	}
	_backupTimer.stop();
	event->accept();
}

void PreviewWindow::addEditMenu()
{
	auto action = [this](int id, unsigned command) {
		return onCommand(id, [this, command] {
			auto *editor = currentDocument();
			if ((command == SCI_CUT || command == SCI_COPY) && editor->send(SCI_GETSELECTIONEMPTY))
			{
				editor->send(SCI_COPYALLOWLINE);
				if (command == SCI_CUT)
					editor->send(SCI_LINEDELETE);
			}
			else
				editor->send(command);
		});
	};
	action(IDM_EDIT_UNDO, SCI_UNDO);
	action(IDM_EDIT_REDO, SCI_REDO);
	action(IDM_EDIT_CUT, SCI_CUT);
	action(IDM_EDIT_COPY, SCI_COPY);
	action(IDM_EDIT_PASTE, SCI_PASTE);
	action(IDM_EDIT_DELETE, SCI_CLEAR);
	action(IDM_EDIT_SELECTALL, SCI_SELECTALL);
	onCommand(IDM_EDIT_TOGGLEREADONLY, [this](bool enabled) {
		auto *page = currentDocument();
		page->send(SCI_SETREADONLY, enabled);
		updateCaption(page, page->isDirty());
		updateActiveInfo(page);
	})->setCheckable(true);
	for (int id : {IDM_EDIT_SETREADONLYFORALLDOCS, IDM_EDIT_CLEARREADONLYFORALLDOCS})
		onCommand(id, [this, id] {
			for (int i = 0; i < _tabs->count(); ++i)
			{
				auto *page = documentAt(i);
				page->send(SCI_SETREADONLY, id == IDM_EDIT_SETREADONLYFORALLDOCS);
				updateCaption(page, page->isDirty());
			}
			updateActiveInfo(currentDocument());
		});
	for (int id : NppEdit::commandIds)
		onCommand(id, [this, id] { NppEdit::execute(*currentDocument(), id); });
	for (int id : {IDM_EDIT_FULLPATHTOCLIP, IDM_EDIT_FILENAMETOCLIP, IDM_EDIT_CURRENTDIRTOCLIP})
		onCommand(id, [this, id] {
			const auto *page = currentDocument();
			QString name = page->name();
			if (id == IDM_EDIT_FULLPATHTOCLIP && !page->_path.isEmpty())
				name = page->_path;
			else if (id == IDM_EDIT_CURRENTDIRTOCLIP)
				name = QFileInfo(page->_path).absolutePath();
			QApplication::clipboard()->setText(name);
		});
	connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &PreviewWindow::updateEditActions);
	connect(qobject_cast<QMenu *>(_menus.command(IDM_EDIT_UNDO)->parent()), &QMenu::aboutToShow, this, &PreviewWindow::updateEditActions);
}

void PreviewWindow::updateReadOnlyActions(DocumentPage *page)
{
	const bool writable = !page->send(SCI_GETREADONLY);
	_menus.command(IDM_EDIT_TOGGLEREADONLY)->setChecked(!writable);
	for (int id : NppEdit::commandIds)
		_menus.command(id)->setEnabled(writable);
	for (int id : {IDM_EDIT_CUT, IDM_EDIT_DELETE, IDM_FORMAT_TODOS, IDM_FORMAT_TOUNIX, IDM_FORMAT_TOMAC,
		IDM_FORMAT_CONV2_AS_UTF_8, IDM_FORMAT_CONV2_UTF_8, IDM_FORMAT_CONV2_UTF_16LE, IDM_FORMAT_CONV2_UTF_16BE})
		_menus.command(id)->setEnabled(writable);
}

void PreviewWindow::updateEditActions()
{
	auto *page = currentDocument();
	if (!page)
		return;
	updateUndoActions(page);
	_menus.command(IDM_EDIT_PASTE)->setEnabled(page->send(SCI_CANPASTE));
	_menus.command(IDM_EDIT_CURRENTDIRTOCLIP)->setEnabled(!page->_path.isEmpty());
}

void PreviewWindow::updateUndoActions(const DocumentPage *page)
{
	const bool writable = !page->send(SCI_GETREADONLY);
	_menus.command(IDM_EDIT_UNDO)->setEnabled(writable && page->send(SCI_CANUNDO));
	_menus.command(IDM_EDIT_REDO)->setEnabled(writable && page->send(SCI_CANREDO));
}

void PreviewWindow::addViewMenu()
{
	for (int id : NppFolding::commandIds)
		onCommand(id, [this, id] { NppFolding::execute(*currentDocument(), id); });
	onCommand(IDM_VIEW_SUMMARY, &PreviewWindow::showSummary);
	_zoom = _preferences.value("View/Zoom", 0).toInt();
	onCommand(IDM_VIEW_ZOOMIN, [this] { currentDocument()->send(SCI_ZOOMIN); });
	onCommand(IDM_VIEW_ZOOMOUT, [this] { currentDocument()->send(SCI_ZOOMOUT); });
	onCommand(IDM_VIEW_ZOOMRESTORE, [this] { currentDocument()->send(SCI_SETZOOM, 0); });
	onCommand(IDM_VIEW_WRAP, [this](bool checked) {
		auto *page = currentDocument();
		const auto firstLine = page->send(SCI_DOCLINEFROMVISIBLE, page->send(SCI_GETFIRSTVISIBLELINE));
		page->send(SCI_SETWRAPMODE, checked ? SC_WRAP_WORD : SC_WRAP_NONE);
		page->send(SCI_SETFIRSTVISIBLELINE, page->send(SCI_VISIBLEFROMDOCLINE, firstLine));
	})->setCheckable(true);
}

void PreviewWindow::showSummary()
{
	auto *page = currentDocument();
	DocumentStats stats{};
	if (!_stats(page, &stats))
	{
		showFileError(tr("Информация о Файле"), tr("Не удалось прочитать текст из редактора."), page->_path);
		return;
	}
	QStringList rows;
	const QLocale locale;
	if (page->_source == Source::File)
	{
		const QFileInfo file(page->_path);
		rows << tr("Полный путь к файлу :  ") + page->_path;
		if (file.birthTime().isValid())
			rows << tr("Создан :  ") + locale.toString(file.birthTime(), QLocale::ShortFormat);
		if (file.lastModified().isValid())
			rows << tr("Изменён :  ") + locale.toString(file.lastModified(), QLocale::ShortFormat);
	}
	rows << tr("Символов (без окончания строки) :  ") + locale.toString(stats.characters)
	     << tr("Слов :  ") + locale.toString(stats.words)
	     << tr("Строк :  ") + locale.toString(stats.lines)
	     << tr("Длина :  ") + locale.toString(stats.bytes)
	     << tr("%1 выделенных символов (%2 байт) в %3 диапазоне(ах)")
	            .arg(locale.toString(stats.selectedCharacters), locale.toString(stats.selectedBytes), locale.toString(stats.selectedRanges));
	QMessageBox dialog(QMessageBox::NoIcon, tr("Информация о Файле"), rows.join('\n'), QMessageBox::Ok, this);
	dialog.setTextFormat(Qt::PlainText);
	dialog.exec();
}

QString textForFind(ScintillaEditBase &editor)
{
	auto start = editor.send(SCI_GETSELECTIONSTART);
	auto end = editor.send(SCI_GETSELECTIONEND);
	if (start == end)
	{
		start = editor.send(SCI_WORDSTARTPOSITION, start, true);
		end = editor.send(SCI_WORDENDPOSITION, end, true);
		if (start != end)
			editor.send(SCI_SETSEL, start, end);
	}
	// Notepad++ defaults to a maximum of 1024 selected characters in "Find what".
	constexpr intptr_t maxCharacters = 1024;
	if (end == start || end - start > 4 * maxCharacters || editor.send(SCI_COUNTCHARACTERS, start, end) > maxCharacters)
		return {};
	const auto *text = reinterpret_cast<const char *>(editor.send(SCI_GETRANGEPOINTER, start, end - start));
	return text ? QString::fromUtf8(text, end - start) : QString();
}

QString PreviewWindow::findAll(const QByteArray &needle, unsigned mode, unsigned flags, bool allDocuments)
{
	_results->beginSearch(QString::fromUtf8(needle));
	flags |= FindDialog::Wrap;
	if (allDocuments)
		flags &= ~FindDialog::InSelection;
	const int files = allDocuments ? _tabs->count() : 1;
	for (int i = 0; i < files; ++i)
	{
		auto *page = allDocuments ? documentAt(i) : currentDocument();
		_results->beginFile(page, page->_path.isEmpty() ? page->name() : page->_path, page->_path);
		if (auto *error = _matches(page, mode, flags, needle.constData(), _results, &SearchResults::receive))
		{
			_results->discardSearch();
			return QString::fromUtf8(error);
		}
	}
	const auto count = _results->finishSearch(files);
	for (int id : {IDM_FOCUS_ON_FOUND_RESULTS, IDM_SEARCH_GOTONEXTFOUND, IDM_SEARCH_GOTOPREVFOUND})
		_menus.command(id)->setEnabled(true);
	return tr("Найдено совпадений: %1").arg(count);
}

void PreviewWindow::addSearchMenu()
{
	_results = new SearchResults(this, [this](QWidget *document, const QString &path, qintptr start, qintptr end) {
		auto *page = documentAt(_tabs->indexOf(document));
		if (!page && !path.isEmpty())
		{
			openPaths({path});
			page = findFile(path);
		}
		if (!page)
		{
			statusBar()->showMessage(tr("Документ закрыт"));
			return;
		}
		_tabs->setCurrentWidget(page);
		const auto length = page->send(SCI_GETLENGTH);
		page->send(SCI_SETSEL, qMin(start, length), qMin(end, length));
		page->send(SCI_SCROLLCARET);
		page->setFocus();
	});
	addDockWidget(Qt::BottomDockWidgetArea, _results);
	_results->hide();
	onCommand(IDM_FOCUS_ON_FOUND_RESULTS, [this] { _results->focusResults(); })->setEnabled(false);
	onCommand(IDM_SEARCH_GOTONEXTFOUND, [this] { _results->nextHit(false); })->setEnabled(false);
	onCommand(IDM_SEARCH_GOTOPREVFOUND, [this] { _results->nextHit(true); })->setEnabled(false);
	auto run = [this](FindDialog::Action action, FindDialog::Mode mode, unsigned flags,
		const QString &pattern, const QString &replacement) {
		const auto needle = pattern.toUtf8();
		const auto insert = replacement.toUtf8();
		intptr_t count = 0;
		QString message;
		if (action == FindDialog::Action::FindAllCurrent || action == FindDialog::Action::FindAllOpen)
		{
			message = findAll(needle, static_cast<unsigned>(mode), flags, action == FindDialog::Action::FindAllOpen);
		}
		else if (action == FindDialog::Action::ReplaceAllOpen)
		{
			const auto whole = (flags | FindDialog::Wrap) & ~FindDialog::InSelection;
			for (int i = 0; i < _tabs->count(); ++i)
			{
				auto *page = documentAt(i);
				if (page->send(SCI_GETREADONLY))
					continue;
				intptr_t replaced = 0;
				const auto result = _search(page, static_cast<unsigned>(FindDialog::Action::ReplaceAll),
					static_cast<unsigned>(mode), whole, needle.constData(), insert.constData(), &replaced);
				if (replaced < 0)
				{
					message = QString::fromUtf8(result);
					break;
				}
				count += replaced;
			}
			if (message.isEmpty())
				message = count == 1 ? tr("Замена в открытых файлах: заменено 1 совпадение")
					: tr("Замена в открытых файлах: заменено %1 совпадений").arg(count);
		}
		else
		{
			message = QString::fromUtf8(_search(currentDocument(), static_cast<unsigned>(action),
				static_cast<unsigned>(mode), flags, needle.constData(), insert.constData(), &count));
		}
		message.replace("$INT_REPLACE$", QString::number(count)).replace("$STR_REPLACE$", pattern);
		statusBar()->showMessage(message);
		return message;
	};
	auto *dialog = new FindDialog(this, run, [this] {
		activateWindow();
		if (auto *editor = currentDocument())
			editor->setFocus();
	}, [this] {
		const auto *editor = currentDocument();
		return editor && !editor->send(SCI_GETSELECTIONEMPTY);
	}, &_preferences);
	auto show = [this, dialog](bool replace) { dialog->showTab(replace, textForFind(*currentDocument())); };
	onCommand(IDM_SEARCH_FIND, [show] { show(false); });
	onCommand(IDM_SEARCH_FINDNEXT, [dialog] { dialog->repeat(false); });
	onCommand(IDM_SEARCH_FINDPREV, [dialog] { dialog->repeat(true); });
	onCommand(IDM_SEARCH_REPLACE, [show] { show(true); });
}

void PreviewWindow::setTabColour(DocumentPage *page, int colour)
{
	auto *bar = _tabs->tabBar();
	const int index = _tabs->indexOf(page);
	if (index >= 0 && TabColours::colourId(*bar, index) != colour)
	{
		bar->setTabData(index, colour);
		bar->update(bar->tabRect(index));
		queueSnapshot();
	}
}

void PreviewWindow::addTabMenu()
{
	for (int id = IDM_VIEW_TAB_COLOUR_NONE; id <= IDM_VIEW_TAB_COLOUR_5; ++id)
		onCommand(id, [this, id] { setTabColour(currentDocument(), id - IDM_VIEW_TAB_COLOUR_1); });
	for (int index = 0; index < 9; ++index)
	{
		onCommand(IDM_VIEW_TAB1 + index, [this, index] { _tabs->setCurrentIndex(qMin(index, _tabs->count() - 1)); });
	}
	onCommand(IDM_VIEW_TAB_START, [this] { _tabs->setCurrentIndex(0); });
	onCommand(IDM_VIEW_TAB_END, [this] { _tabs->setCurrentIndex(_tabs->count() - 1); });
	auto step = [this](int delta) {
		const int count = _tabs->count();
		if (count)
			_tabs->setCurrentIndex((_tabs->currentIndex() + count + delta) % count);
	};
	onCommand(IDM_VIEW_TAB_NEXT, [step] { step(1); });
	onCommand(IDM_VIEW_TAB_PREV, [step] { step(-1); });
	auto move = [this](int to) { _tabs->moveCurrentWithinGroup(to); };
	onCommand(IDM_VIEW_GOTO_START, [move] { move(0); });
	onCommand(IDM_VIEW_GOTO_END, [this, move] { move(_tabs->count() - 1); });
	onCommand(IDM_VIEW_TAB_MOVEFORWARD, [this, move] { move(_tabs->currentIndex() + 1); });
	onCommand(IDM_VIEW_TAB_MOVEBACKWARD, [this, move] { move(_tabs->currentIndex() - 1); });
	addDocumentList(_menus.windowMenu(), true);
	addDocumentList(_menus.documentListMenu(), false);
}

void PreviewWindow::addDocumentList(QMenu *menu, bool numbered)
{
	connect(menu, &QMenu::aboutToShow, this, [this, menu, numbered, entries = QList<QAction *>{}]() mutable {
		qDeleteAll(entries);
		entries.clear();
		const int count = numbered ? qMin(_tabs->count(), IDM_WINDOW_MRU_LIMIT - IDM_WINDOW_MRU_FIRST + 1) : _tabs->count();
		for (int i = 0; i < count; ++i)
		{
			QPointer<DocumentPage> page = documentAt(i);
			QString prefix = "&";
			if (numbered)
			{
				prefix = QString::number(i + 1);
				prefix.insert(prefix.size() - 1, '&');
				prefix += ": ";
			}
			auto name = page->name();
			if (name.size() > 60)
				name = name.left(29) + "..." + name.right(28);
			auto *action = menu->addAction(prefix + name.replace('&', "&&") + (page->isDirty() ? "*" : ""));
			action->setCheckable(true);
			action->setChecked(i == _tabs->currentIndex());
			connect(action, &QAction::triggered, this, [this, page] {
				if (page && _tabs->indexOf(page) >= 0)
					_tabs->setCurrentWidget(page);
			});
			entries.append(action);
		}
	});
}

void PreviewWindow::addLanguageActions()
{
	for (int id : Languages::commands())
	{
		auto *action = onCommand(id, [this, id] {
			auto *page = currentDocument();
			if (page->setLanguage(id))
				page->_manualLanguage = true;
			updateActiveInfo(page);
		});
		action->setCheckable(true);
	}
}

PreviewWindow::PreviewWindow(Load load, Restore restore, Save save, Search search, FindMatches matches, CollectStats stats) :
	_load(load), _restore(restore), _save(save), _search(search), _matches(matches), _stats(stats), _menus(menuBar())
{
	onCommand(IDM_FILE_NEW, [this] { addDocument(Source::Untitled); });
	onCommand(IDM_FILE_OPEN, &PreviewWindow::openFiles);
	onCommand(IDM_FILE_SAVESESSION, &PreviewWindow::saveSessionFile);
	onCommand(IDM_FILE_LOADSESSION, [this] {
		const auto path = QFileDialog::getOpenFileName(this, tr("Загрузить сессию"), {}, tr("Все файлы (*)"));
		if (!path.isEmpty())
			loadSessionFile(path);
	});
	_saveAction = onCommand(IDM_FILE_SAVE, [this] { saveDocument(currentDocument()); });
	onCommand(IDM_FILE_SAVEAS, [this] { saveAs(currentDocument()); });
	onCommand(IDM_FILE_SAVECOPYAS, [this] {
		auto *page = currentDocument();
		const auto path = QFileDialog::getSaveFileName(this, tr("Сохранить копию как"), page->suggestedPath());
		if (!path.isEmpty())
			writeFile(page, path, true);
	});
	for (auto [id, encoding] : {std::pair{IDM_FORMAT_CONV2_AS_UTF_8, Encoding::Utf8},
		std::pair{IDM_FORMAT_CONV2_UTF_8, Encoding::Utf8Bom}, std::pair{IDM_FORMAT_CONV2_UTF_16LE, Encoding::Utf16Le},
		std::pair{IDM_FORMAT_CONV2_UTF_16BE, Encoding::Utf16Be}})
	{
		onCommand(id, [this, encoding] {
			auto *page = currentDocument();
			page->_info.encoding = encoding;
			updateCaption(page, page->isDirty());
			updateActiveInfo(page);
		});
	}
	for (auto [id, mode] : {std::pair{IDM_FORMAT_TODOS, SC_EOL_CRLF}, std::pair{IDM_FORMAT_TOUNIX, SC_EOL_LF},
		std::pair{IDM_FORMAT_TOMAC, SC_EOL_CR}})
	{
		onCommand(id, [this, mode] {
			auto *page = currentDocument();
			page->send(SCI_SETEOLMODE, mode);
			page->send(SCI_CONVERTEOLS, mode);
			page->_info.endings = mode == SC_EOL_CRLF ? "CRLF" : mode == SC_EOL_CR ? "CR" : "LF";
			updateActiveInfo(page);
		});
	}
	_saveAllAction = onCommand(IDM_FILE_SAVEALL, &PreviewWindow::saveAll);
	onCommand(IDM_FILE_CLOSE, [this] { closeTab(_tabs->currentIndex()); });
	onCommand(IDM_FILE_RELOAD, &PreviewWindow::reloadFile);
	for (int id : {IDM_FILE_CLOSEALL, IDM_FILE_CLOSEALL_BUT_CURRENT, IDM_FILE_CLOSEALL_TOLEFT,
		IDM_FILE_CLOSEALL_TORIGHT, IDM_FILE_CLOSEALL_UNCHANGED, IDM_FILE_CLOSEALL_BUT_PINNED})
		onCommand(id, [this, id] { closeGroup(id); });
	onCommand(IDM_FILE_EXIT, &QWidget::close);
	_tabs = new DocumentTabs(this);
	_tabs->setDocumentMode(true);
	_tabs->pinnedChanged = [this](QWidget *, bool) { queueSnapshot(); };
	_tabPreferences = std::make_unique<TabPreferences>(_preferences, *_tabs);
	new TabColours(*_tabs->tabBar(), _menus);
	setCentralWidget(_tabs);
	addEditMenu();
	addViewMenu();
	_viewOptions = new ViewOptions(_menus, _preferences, *_tabs);
	addSearchMenu();
	for (int id : NppBookmarks::commandIds)
		onCommand(id, [this, id] { NppBookmarks::execute(*currentDocument(), id); });
	addTabMenu();
	new TabContext(*_tabs, _menus);
	_recentFiles = new RecentFiles(_menus, _preferences, [this](const QStringList &paths) { openPaths(paths); });
	addLanguageActions();
	_navigation = new NppNavigation(this, _menus, [this] { return currentDocument(); });
	addPreferencesMenu();
	addToolBar(Qt::TopToolBarArea, new EditorToolBar(_menus, this));

	_editorStatus = new EditorStatus(this, [this](EditorStatus::Part part, QPoint at) {
		using Part = EditorStatus::Part;
		int id = 0;
		switch (part)
		{
			case Part::Language: id = IDM_LANG_TEXT; break;
			case Part::Endings: id = IDM_FORMAT_TODOS; break;
			case Part::Charset: id = IDM_FORMAT_CONV2_AS_UTF_8; break;
			case Part::Size: _menus.command(IDM_VIEW_SUMMARY)->trigger(); return;
			case Part::Position: _menus.command(IDM_SEARCH_GOTOLINE)->trigger(); return;
			case Part::Typing: return;
		}
		if (auto *menu = qobject_cast<QMenu *>(_menus.command(id)->parent()))
			menu->popup(at);
	});
	setStatusBar(_editorStatus);
	connect(&_backupTimer, &QTimer::timeout, this, &PreviewWindow::periodicSnapshot);
	connect(_tabs->tabBar(), &QTabBar::tabMoved, this, [this] { queueSnapshot(); });
	connect(_tabs, &QTabWidget::currentChanged, this, [this](int index) {
		if (auto *editor = documentAt(index))
		{
			statusBar()->clearMessage();
			updateActiveInfo(editor);
			editor->setFocus();
			queueSnapshot();
		}
	});
	connect(_tabs, &QTabWidget::tabCloseRequested, this, &PreviewWindow::closeTab);
	connect(_tabs, &QTabWidget::tabBarDoubleClicked, this, [this](int index) {
		if (index < 0)
			addDocument(Source::Untitled);
	});

	resize(qMin(screen()->availableGeometry().width(), qMax(810, menuBar()->sizeHint().width() + 12)), 550);
}
}

extern "C" int open_window(int argc, char **argv, Load load, Restore restore, Save save, Search search, FindMatches matches, CollectStats stats)
{
	QApplication app(argc, argv);
	app.setWindowIcon(QIcon(":/app/npp.ico"));
	PreviewWindow window(load, restore, save, search, matches, stats);
	QStringList paths;
	bool parseOptions = true, demo = false, noSession = false, openSession = false;
	for (const auto &arg : app.arguments().mid(1))
	{
		if (parseOptions && arg == "--")
			parseOptions = false;
		else if (parseOptions && arg == "--demo")
			demo = true;
		else if (parseOptions && arg == "-nosession")
			noSession = true;
		else if (parseOptions && arg == "-openSession")
			openSession = true;
		else
			paths.append(arg);
	}
	window.show();
	if (!window.startSession(noSession || demo, demo))
		return 1;
	if (openSession)
	{
		for (const auto &path : paths)
			window.loadSessionFile(path);
	}
	else
		window.openPaths(paths);
	const auto snapshot = qEnvironmentVariable("NPP_PREVIEW_SNAPSHOT");
	if (!snapshot.isEmpty())
		QTimer::singleShot(350, &window, [&window, snapshot] { window.grab().save(snapshot); });
	return app.exec();
}
