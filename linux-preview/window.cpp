#define _GNU_SOURCE 1 // struct ucred of SO_PEERCRED
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <ctime>
#include <dlfcn.h>

#include <QAction>
#include <QActionGroup>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QApplication>
#include <cstdio>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCompleter>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QLibraryInfo>
#include <QTranslator>

#include "ui-language.h"
#include "kwin-keepabove.h"
#include "plugin-api.h"
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDropEvent>
#include <QEventLoop>
#include <QFile>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <QToolBar>
#include <QToolButton>
#include <QDockWidget>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSaveFile>
#include <QScreen>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSet>
#include <QSettings>
#include <QtXml/QDomDocument>
#include <QKeySequenceEdit>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QTabWidget>
#include <QTableWidget>
#include <QLineEdit>
#include <QToolButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <sys/file.h>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include "bookmarks.h"
#include "view-modes.h"
#include "clipboard-history.h"
#include "column-dialog.h"
#include "default-viewer.h"
#include <gio/gdesktopappinfo.h>
#include "desktop-folders.h"
#include "document-tabs.h"
#include "document-list.h"
#include "document-map.h"
#include "function-list.h"
#include "editor-splitter.h"
#include "edit-commands.h"
#include "edit-extras.h"
#include "editor-status.h"
#include "encodings.h"
#include "new-document-preferences.h"
#include "project-panel.h"
#include "editor-toolbar.h"
#include "find-dialog.h"
#include "find-chars-in-range.h"
#include "incremental-find.h"
#include "change-history.h"
#include "character-panel.h"
#include "macro.h"
#include "find-file-paths.h"
#include "file-rename.h"
#include "file-status.h"
#include "file-status-preferences.h"
#include "absent-files.h"
#include "folding.h"
#include "languages.h"
#include "line-sort.h"
#include "blank-operations.h"
#include "autocompletion.h"
#include "autocompletion-preferences.h"
#include "comments.h"
#include "hash-tools.h"
#include "about-tools.h"
#include "print-support.h"
#include "print-preferences.h"
#include "locale-sort.h"
#include "log-monitor.h"
#include "mark-styles.h"
#include "navigation.h"
#include "recent-files.h"
#include "regex-unicode.h"
#include "search-messages.h"
#include "search-results.h"
#include "session-store.h"
#include "session-view.h"
#include "tab-colours.h"
#include "tab-context.h"
#include "tab-preferences.h"
#include "view-options.h"
#include "windows-dialog.h"
#include "workspace-panel.h"
#include "upstream-menu.h"
#include "shortcut-mapper.h"
#include "ScintillaEditBase.h"
#include "BoostRegexSearch.h"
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
	unsigned char digest[32];
	unsigned nonRoundtripEncoding;
	bool detectedAnsi;
	// Metadata of the read inode, captured on its descriptor after the read.
	// Zeros when the document does not come from a file snapshot.
	uint64_t device, inode, size;
	int64_t mtimeSec, mtimeNsec, ctimeSec, ctimeNsec;
};

struct DocumentStats
{
	size_t bytes, lines, characters, words, selectedBytes, selectedCharacters, selectedRanges;
};
using CollectStats = bool (*)(void *, DocumentStats *);
struct FileReadOptions
{
	int32_t requested;
	uint32_t defaultEol;
	int32_t ansiCodepage;
	bool openAnsiAsUtf8;
	bool needDigest;
};
FileReadOptions readOptions(int requested, const NppNewDocument::Values &defaults)
{
	return {requested, static_cast<uint32_t>(defaults.eolMode), NppEncodings::systemAnsi(), defaults.openAnsiAsUtf8, false};
}
using Load = const char *(*)(void *, const char *, FileReadOptions, DocumentInfo *);
struct FileIdentity { uint64_t device, inode; };
struct FileLoader
{
	const char *(*prepare)(const char *path, const FileIdentity *identity, const void *searchToken, FileReadOptions options, void **data);
	const char *(*install)(void *view, const void *data, DocumentInfo *info, bool appendLog);
	void (*release)(void *data);
};
using Restore = const char *(*)(void *, const char *, size_t, Encoding, unsigned, const char *, const unsigned char *, size_t, DocumentInfo *);
using TrackEdit = void (*)(ptrdiff_t document, ptrdiff_t view, ptrdiff_t position, ptrdiff_t length, bool inserted, unsigned flags);
using EditorGone = void (*)(ptrdiff_t view);
using ForgetDocument = void (*)(ptrdiff_t document);
using ExportSpellings = const unsigned char *(*)(ptrdiff_t document, size_t *length);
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
	return NppRegexUnicode::send(static_cast<ScintillaEditBase *>(view), id, value, data);
}

extern "C" bool search_read_cancelled(const void *token)
{
	return static_cast<const std::atomic_bool *>(token)->load(std::memory_order_relaxed);
}

extern "C" int open_read_nonblocking(const char *path)
{
	return ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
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

namespace {
struct SaveDestination
{
	QSaveFile file;
	QString approved;
	NppFileStatus::Observation written;
	int systemError = 0;
	bool targetChanged = false;
	// Batch replacement verifies revisions on a worker thread. At commit time it must
	// not hash the whole target on the interface thread, so any new uncertainty
	// preserves the external file instead of confirming it.
	bool strictRevision = false;

	SaveDestination(const QString &path, QString revision) : file(path), approved(std::move(revision)) {}
};
}

extern "C" bool commit_bytes(void *destination, const char *bytes, size_t length, const char *prefix, size_t prefixLength)
{
	auto &save = *static_cast<SaveDestination *>(destination);
	auto &file = save.file;
	file.setDirectWriteFallback(false);
	if (!file.open(QIODevice::WriteOnly))
	{
		save.systemError = errno;
		return false;
	}
	// QFileDevice reports a failed write only as an unspecified WriteError;
	// preserve the real errno so the user sees ENOSPC or EIO, not "Unknown error".
	if (prefixLength && file.write(prefix, prefixLength) != static_cast<qint64>(prefixLength))
	{
		save.systemError = errno;
		return false;
	}
	const auto size = static_cast<qint64>(length);
	if (size && file.write(bytes, size) != size)
	{
		save.systemError = errno;
		return false;
	}
	if (!file.flush())
	{
		save.systemError = errno;
		return false;
	}
	// Finish potentially slow writeback before checking the target one last time.
	const int fd = file.handle();
	int synced;
	do { synced = ::fdatasync(fd); } while (synced < 0 && errno == EINTR);
	struct stat written{};
	if (synced < 0 || ::fstat(fd, &written) != 0)
	{
		save.systemError = errno;
		return false;
	}
	auto target = NppFileStatus::inspect(file.fileName());
	const bool unchanged = save.strictRevision
		? target.state == NppFileStatus::State::Present && target.stamp == save.approved.section(':', 0, 6)
		: NppFileStatus::matchesRevision(file.fileName(), target, save.approved);
	if (target.readOnly || !unchanged)
	{
		save.targetChanged = true;
		file.cancelWriting();
		return false;
	}
	if (!file.commit())
		return false;
	// A writer can change the file as soon as it appears at the target path.
	// Only the pre-commit snapshot describes the bytes that we wrote.
	save.written.state = NppFileStatus::State::Present;
	save.written.stamp = NppFileStatus::stampFromStat(written);
	return true;
}

extern "C" void hash_file_bytes(const char *prefix, size_t prefixLength, const char *bytes, size_t length, unsigned char *digest)
{
	QCryptographicHash hash(QCryptographicHash::Sha256);
	hash.addData(QByteArrayView(prefix, static_cast<qsizetype>(prefixLength)));
	hash.addData(QByteArrayView(bytes, static_cast<qsizetype>(length)));
	std::memcpy(digest, hash.result().constData(), 32);
}

namespace {
using Source = SessionStore::Kind;
enum class CloseChoice { Ask, Save, Discard };
enum class ReloadMode { KeepPosition, GoToEnd, Monitor };
constexpr auto saveAllConfirmation = "SaveAllConfirm";
constexpr auto multiSelectionKey = "Editing/multiSelection";
constexpr auto columnToMultiEditKey = "Editing/columnSel2MultiEdit";
constexpr auto rememberSession = "Backup/RememberSession";
constexpr auto periodicBackup = "Backup/Snapshot";
constexpr auto backupInterval = "Backup/IntervalSeconds";
constexpr auto dockLayout = "Panels/Layout";
constexpr auto keepDocumentList = "Panels/KeepDocumentList";
constexpr auto keepClipboardHistory = "Panels/KeepClipboardHistory";
constexpr auto keepCharacterPanel = "Panels/KeepCharacterPanel";
constexpr auto keepFolderWorkspace = "Panels/KeepFolderWorkspace";
constexpr auto keepProjectPanels = "Panels/KeepProjectPanels";
constexpr auto keepDocumentMap = "Panels/KeepDocumentMap";
constexpr auto keepFunctionList = "Panels/KeepFunctionList";
constexpr auto workspaceState = "Panels/FolderWorkspace";
constexpr auto keepFindDialog = "Search/findDlgAlwaysVisible";
constexpr auto preferSearchDisk = "Search/FiF_ignoreunsavedChangesInOpenedFiles";
constexpr auto workspaceSymlinks = "File/isFawSymlinkAllowed";
constexpr auto workspaceFileExtension = "GUI/workspaceExt";
constexpr auto dropOpenFiles = "File/isFolderDroppedOpenFiles";

std::optional<timespec> modifiedFromStamp(const QString &stamp)
{
	// diskStamp records the original mtime at open/save, including for recovered buffers.
	bool secondsOk = false, nanosOk = false;
	const auto seconds = stamp.section(':', 3, 3).toLongLong(&secondsOk);
	const auto nanos = stamp.section(':', 4, 4).toLong(&nanosOk);
	if (!secondsOk || !nanosOk || nanos < 0 || nanos >= 1000000000)
		return std::nullopt;
	return timespec{static_cast<time_t>(seconds), nanos};
}

struct DocumentState
{
	Source source = Source::Untitled;
	int number = 0;
	QString contentTitle;
	bool tabRenamed = false;
	QString path;
	DocumentInfo info{};
	Encoding savedEncoding = Encoding::Utf8;
	// The disk decoder can differ from the pending save format after conversion.
	int diskEncoding = -1;
	bool ansiMode = false;
	void rememberDecoder(int requested)
	{
		const int encoding = static_cast<int>(info.encoding);
		diskEncoding = encoding > 3 || requested == encoding ? encoding : -1;
	}
	int language = 0;
	bool manualLanguage = false;
	bool userReadOnly = false;
	bool diskReadOnly = false;
	bool unavailable = false;
	bool availableForReload = false;
	QString declinedReturn;
	LogMonitor *monitoring = nullptr;
	bool refreshingMonitor = false;
	QString sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
	QString diskStamp;
	// The disk revision the user chose to leave out of the buffer. Save still checks diskStamp.
	QString acknowledgedChange;
	// Clear Change History empties the undo buffer, and in this Scintilla that
	// resets the save point: SCI_GETMODIFY alone can no longer report text that
	// still differs from disk. The flag preserves the unsaved state until the
	// buffer really matches a disk revision again (save, reload, open).
	bool dirtyBeyondUndo = false;
	void recordDiskRevision(const NppFileStatus::Observation &disk)
	{
		diskStamp = NppFileStatus::stampWithDigest(disk.stamp, QByteArray(reinterpret_cast<const char *>(info.digest), sizeof(info.digest)));
		acknowledgedChange.clear();
		dirtyBeyondUndo = false;
	}
	bool needsBackup = true;
};

QStringList acceptDroppedFiles(QDropEvent *event)
{
	QStringList paths;
	for (const auto &url : event->mimeData()->urls())
		if (url.isLocalFile())
			paths.append(url.toLocalFile());
	if (!paths.isEmpty())
	{
		event->setDropAction(Qt::CopyAction);
		event->accept();
	}
	return paths;
}

class DocumentPage final : public ScintillaEditBase
{
public:
	explicit DocumentPage(QWidget *parent, std::shared_ptr<DocumentState> state = std::make_shared<DocumentState>()) :
		ScintillaEditBase(parent), doc(std::move(state))
	{
		send(SCI_USEPOPUP, SC_POPUP_NEVER);
		// The automatic completion/calltip trigger of the original SCN_CHARADDED handler.
		connect(this, &ScintillaEditBase::charAdded, this, [this](int ch) {
			const auto &dict = NppAutoCompletion::dictionary(doc->language);
			NppAutoCompletion::charAdded(*this, dict, callTip, ch, NppAutoCompletion::Settings::load());
		});
	}
	const std::shared_ptr<DocumentState> doc;
	NppAutoCompletion::CallTipState callTip;
	QPointer<QAction> volatileFindNext;
	std::function<void(const QStringList &)> filesDropped;
	// An empty document cannot represent positions, folds or bookmarks from the session.
	std::optional<NppSession::File> deferredView;

	QString name() const
	{
		if (doc->source != Source::File && !doc->contentTitle.isEmpty())
			return doc->contentTitle;
		switch (doc->source)
		{
			case Source::File:
				return QFileInfo(doc->path).fileName();
			case Source::Example:
				return NppUiLanguage::port("document.example");
			case Source::Untitled:
				return NppUiLanguage::misc("tab-untitled-string") + QString::number(doc->number);
		}
		return {};
	}

	QString suggestedPath() const
	{
		if (doc->source == Source::File)
			return doc->path;
		if (doc->source == Source::Example && !doc->tabRenamed)
			return NppUiLanguage::port("document.example-copy");
		const QString title = name();
		if (!doc->contentTitle.isEmpty() && title.contains('.'))
			return title;
		const auto extension = Languages::defaultExtension(doc->language);
		return extension.isEmpty() ? title : title + '.' + extension;
	}

	bool isUnchangedEmptyDraft() const
	{
		return doc->source == Source::Untitled && !isDirty() && send(SCI_GETLENGTH) == 0;
	}

	bool isReplaceableDraft() const { return !doc->tabRenamed && isUnchangedEmptyDraft(); }

	bool isDirty() const
	{
		return !doc->unavailable && (send(SCI_GETMODIFY) || doc->dirtyBeyondUndo || doc->info.encoding != doc->savedEncoding || !doc->acknowledgedChange.isEmpty());
	}

	void setMultiEditing(bool enabled, bool convertColumns)
	{
		send(SCI_SETMULTIPLESELECTION, enabled);
		_convertColumns = enabled && convertColumns;
	}

	QIcon statusIcon(bool dirty) const
	{
		static const QIcon saved(":/tabs/saved.ico"), unsaved(":/tabs/unsaved.ico"), readOnly(":/tabs/readonly.ico");
		static const QIcon darkSaved(":/tabs/dark-saved.ico"), darkUnsaved(":/tabs/dark-unsaved.ico"), darkReadOnly(":/tabs/dark-readonly.ico");
		static const QIcon diskReadOnly(":/tabs/system-readonly.ico"), darkDiskReadOnly(":/tabs/dark-system-readonly.ico");
		static const QIcon monitored(":/tabs/monitoring.ico"), darkMonitored(":/tabs/dark-monitoring.ico");
		const bool dark = palette().color(QPalette::Base).lightness() < 128;
		if (doc->monitoring)
			return dark ? darkMonitored : monitored;
		if (doc->diskReadOnly || doc->unavailable)
			return dark ? darkDiskReadOnly : diskReadOnly;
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

	bool setLanguage(int id, bool force = false, bool sharedLexer = false)
	{
		if (id == doc->language && !force)
			return true;
		if (!Languages::apply(*this, id, sharedLexer))
			return false;
		ViewOptions::languageChanged(*this, id);
		NppFolding::languageChanged(*this, id);
		doc->language = id;
		return true;
	}

protected:
	void dropEvent(QDropEvent *event) override
	{
		if (!event->mimeData()->hasUrls())
			return ScintillaEditBase::dropEvent(event);
		const auto paths = acceptDroppedFiles(event);
		if (!paths.isEmpty())
			filesDropped(paths);
	}

	void contextMenuEvent(QContextMenuEvent *event) override
	{
		const bool mouse = event->reason() == QContextMenuEvent::Mouse;
		setFocus(mouse ? Qt::MouseFocusReason : Qt::OtherFocusReason);
		const qreal scale = NppBookmarks::coordinateScale(*this);
		QPoint position = event->globalPos();
		if (mouse)
		{
			// Let Scintilla keep selections under the pointer, including rectangular selections.
			auto point = event->pos() * scale;
			// The mirrored RTL surface receives mirrored input like every other mouse path.
			if (rtlSurface())
				point.setX(NppTextDirection::mirrorX(point.x(), viewport()->width()));
			QContextMenuEvent hit(event->reason(), point, position, event->modifiers());
			ScintillaEditBase::contextMenuEvent(&hit);
		}
		else
		{
			const auto caret = send(SCI_GETCURRENTPOS);
			const int x = send(SCI_POINTXFROMPOSITION, 0, caret);
			const int y = send(SCI_POINTYFROMPOSITION, 0, caret) + send(SCI_TEXTHEIGHT, send(SCI_LINEFROMPOSITION, caret));
			const auto point = QPoint(x, y) / scale;
			const auto bounds = viewport()->rect();
			position = viewport()->mapToGlobal(QPoint(qBound(0, point.x(), bounds.right()), qBound(0, point.y(), bounds.bottom())));
		}
		event->accept();

		auto *menu = new QMenu(this);
		menu->setObjectName(QStringLiteral("editorContextMenu"));
		connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
		auto add = [&](int id, unsigned message, bool enabled) {
			auto *action = menu->addAction(NppUiLanguage::menu("Commands", QString::number(id)));
			action->setEnabled(enabled);
			action->setData(id);
			connect(action, &QAction::triggered, this, [this, message] { send(message); });
		};
		const bool write = !send(SCI_GETREADONLY);
		const bool selected = !send(SCI_GETSELECTIONEMPTY);
		add(IDM_EDIT_UNDO, SCI_UNDO, write && send(SCI_CANUNDO));
		add(IDM_EDIT_REDO, SCI_REDO, write && send(SCI_CANREDO));
		menu->addSeparator();
		add(IDM_EDIT_CUT, SCI_CUT, write && selected);
		add(IDM_EDIT_COPY, SCI_COPY, selected);
		add(IDM_EDIT_PASTE, SCI_PASTE, write && send(SCI_CANPASTE));
		add(IDM_EDIT_DELETE, SCI_CLEAR, write && selected);
		menu->addSeparator();
		add(IDM_EDIT_SELECTALL, SCI_SELECTALL, true);
		menu->popup(position);
	}

	bool event(QEvent *event) override
	{
		const auto type = event->type();
		if (type == QEvent::ShortcutOverride || type == QEvent::KeyPress)
		{
			const auto *key = static_cast<QKeyEvent *>(event);
			// XKB can deliver Ctrl+Alt+F3 as XF86Switch_VT_3. Qt then matches Ctrl+F3.
			constexpr quint32 switchVt3 = 0x1008fe03;
			if (key->nativeVirtualKey() == switchVt3 && key->modifiers() == (Qt::ControlModifier | Qt::AltModifier)
				&& volatileFindNext && volatileFindNext->isEnabled())
			{
				event->accept();
				if (type == QEvent::KeyPress)
					volatileFindNext->trigger();
				return true;
			}
			// The physical Delete key has special handling at multiple line endings.
			if (type == QEvent::ShortcutOverride && key->key() == Qt::Key_Delete && key->modifiers() == Qt::NoModifier && send(SCI_GETSELECTIONS) > 1)
			{
				event->accept();
				return true;
			}
		}
		return ScintillaEditBase::event(event);
	}

	// Mirrored mouse input for the RTL surface: the painting mirror flips
	// every coordinate across the viewport width exactly like the OS does for
	// the original WS_EX_LAYOUTRTL window, so the input must arrive mirrored
	// as well — clicking the visible glyph then hits exactly that character.
	// Scintilla itself never learns about the transformation.
	bool rtlSurface() const
	{
		return viewport() && viewport()->property("nppRTL").toBool();
	}

	QMouseEvent mirroredMouseEvent(QMouseEvent *event) const
	{
		const QPointF mirrored(NppTextDirection::mirrorX(event->position().x(), viewport()->width()), event->position().y());
		return QMouseEvent(event->type(), mirrored, event->scenePosition(), event->globalPosition(),
			event->button(), event->buttons(), event->modifiers(), event->source());
	}

	void mousePressEvent(QMouseEvent *event) override
	{
		if (!rtlSurface())
			return ScintillaEditBase::mousePressEvent(event);
		auto mirrored = mirroredMouseEvent(event);
		ScintillaEditBase::mousePressEvent(&mirrored);
	}

	void mouseReleaseEvent(QMouseEvent *event) override
	{
		if (!rtlSurface())
			return ScintillaEditBase::mouseReleaseEvent(event);
		auto mirrored = mirroredMouseEvent(event);
		ScintillaEditBase::mouseReleaseEvent(&mirrored);
	}

	void mouseDoubleClickEvent(QMouseEvent *event) override
	{
		if (!rtlSurface())
			return ScintillaEditBase::mouseDoubleClickEvent(event);
		auto mirrored = mirroredMouseEvent(event);
		ScintillaEditBase::mouseDoubleClickEvent(&mirrored);
	}

	void mouseMoveEvent(QMouseEvent *event) override
	{
		if (!rtlSurface())
			return ScintillaEditBase::mouseMoveEvent(event);
		auto mirrored = mirroredMouseEvent(event);
		ScintillaEditBase::mouseMoveEvent(&mirrored);
	}

	void keyPressEvent(QKeyEvent *key) override
	{
		if ((key->key() == Qt::Key_Menu && key->modifiers() == Qt::NoModifier) ||
			(key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier))
		{
			QContextMenuEvent menu(QContextMenuEvent::Keyboard, {}, {});
			contextMenuEvent(&menu);
			key->accept();
			return;
		}
		// Preferences > Auto-Completion use-ENTER/use-TAB: with the key disabled the
		// popup is cancelled first and the key keeps its normal meaning, like upstream.
		if (send(SCI_AUTOCACTIVE) && key->modifiers() == Qt::NoModifier &&
			(key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Tab))
		{
			const auto settings = NppAutoCompletion::Settings::load();
			const bool enterKey = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
			if ((enterKey && !settings.useEnter) || (!enterKey && !settings.useTab))
				send(SCI_AUTOCCANCEL);
		}
		const auto mode = send(SCI_GETSELECTIONMODE);
		const bool rectangle = mode == SC_SEL_RECTANGLE || mode == SC_SEL_THIN;
		if (key->key() == Qt::Key_Delete && key->modifiers() == Qt::NoModifier && NppEdit::deleteAtLineEnds(*this, rectangle))
		{
			key->accept();
			return;
		}
		if (_convertColumns && rectangle && !(key->modifiers() & (Qt::AltModifier | Qt::MetaModifier)))
		{
			switch (key->key())
			{
				case Qt::Key_Escape:
				{
					const auto caret = send(SCI_GETSELECTIONNCARET, send(SCI_GETMAINSELECTION));
					send(SCI_SETSELECTION, caret, caret);
					[[fallthrough]];
				}
				case Qt::Key_Left: case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
				case Qt::Key_Home: case Qt::Key_End: case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Backspace:
					send(SCI_CHANGESELECTIONMODE, SC_SEL_STREAM);
					send(SCI_SETMOVEEXTENDSSELECTION, false);
					break;
			}
		}
		ScintillaEditBase::keyPressEvent(key);
	}

private:
	bool _convertColumns = true;
};

QString fileKey(const QString &path)
{
	const QFileInfo file(path);
	const auto canonical = file.canonicalFilePath();
	if (!canonical.isEmpty())
		return canonical;
	// A missing tab can still be reached through a symlink to its parent directory.
	const auto parent = file.dir().canonicalPath();
	return parent.isEmpty() ? QDir::cleanPath(file.absoluteFilePath()) : QDir(parent).filePath(file.fileName());
}

bool isTrashableFile(const QString &path, const struct stat &info)
{
	return S_ISREG(info.st_mode) || (S_ISLNK(info.st_mode) && !QFileInfo(path).isDir());
}

bool confirmFileChange(QMessageBox &dialog, QMessageBox::StandardButton defaultButton = QMessageBox::No,
	QMessageBox::StandardButton escapeButton = QMessageBox::No)
{
	// KDE's native message helper can give Yes keyboard focus even when No is the default.
	dialog.setTextFormat(Qt::PlainText);
	dialog.setDefaultButton(defaultButton);
	dialog.setEscapeButton(escapeButton);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
	dialog.setOption(QMessageBox::Option::DontUseNativeDialog);
	dialog.exec();
#else
	// Older Qt selects the widget implementation at show time. Restore the application setting
	// before entering the event loop so other dialogs keep their native behavior.
	QEventLoop loop;
	QObject::connect(&dialog, &QDialog::finished, &loop, &QEventLoop::quit);
	const bool original = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	dialog.setModal(true);
	dialog.show();
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, original);
	if (dialog.isVisible())
		loop.exec(QEventLoop::DialogExec);
#endif
	return dialog.result() == QMessageBox::Yes || dialog.result() == QMessageBox::Ok;
}

QString textForFind(ScintillaEditBase &editor, bool limitToFindField = true);

// One saved user command of shortcuts.xml <UserDefinedCommands>: the exact
// attribute format of the original (name, Ctrl/Alt/Shift yes|no, Key as the
// numeric Windows VK code — letters/digits share ASCII, F-keys 0x70+).
struct RunUserCommand
{
	QString name;
	QString cmdline;
	bool ctrl = false, alt = false, shift = false;
	int key = 0; // Windows VK code as stored in shortcuts.xml; 0 = no shortcut

	QKeySequence sequence() const
	{
		return NppShortcutMapper::KeyStroke{ctrl, alt, shift, key}.sequence();
	}
};

static int vkFromQtKey(int qt)
{
	return NppShortcutMapper::vkForQtKey(qt);
}

class PreviewWindow final : public QMainWindow
{
public:
	PreviewWindow(TrackEdit track, EditorGone editorGone, ForgetDocument forget, ExportSpellings exportSpellings, Load load, Restore restore, Save save, Search search, FindMatches matches, CollectStats stats, NppLineSort::Sort sort, FileLoader fileLoader);
	bool addDocument(Source source, const QString &path = {}, DocumentPage *replaced = nullptr, const SessionStore::Entry *entry = nullptr, int requested = -1, bool unavailable = false);
	void openPaths(const QStringList &paths, bool monitorExisting = false);
	void openWorkspace(const QStringList &directories, bool replace);
	void finishStartup();
	bool startSession(bool bypass, bool demo, bool monitorOnOpen);
	void loadSessionFile(const QString &path);
	// Command line handoff of the instance transfer commands: the document
	// they traveled with and its explicitly chosen language.
	DocumentPage *currentDocumentPublic() const { return currentDocument(); }
	void setDocumentLanguagePublic(DocumentPage *page, int id) { if (setDocumentLanguage(page, id, true)) updateActiveInfo(page); }
	void loadPlugins();
	QString userPluginsDirectory() const;
	void openPluginsFolder();
	QMenu *pluginsMenuFor(const QString &path);
	intptr_t pluginScintilla(unsigned int message, uintptr_t wParam, intptr_t lParam);
	intptr_t pluginDocumentText(char *buffer, intptr_t capacity);
	void pluginReplaceDocument(const char *text, intptr_t length);
	void addPluginCommand(QMenu *menu, const QString &title, const QString &shortcut, void (*callback)(void *), void *callbackData);

protected:
	void closeEvent(QCloseEvent *event) override;
	void changeEvent(QEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override { acceptDroppedFiles(event); }
	void dropEvent(QDropEvent *event) override;

private:
	Load _load;
	FileLoader _fileLoader;
	TrackEdit _track;
	EditorGone _editorGone;
	ForgetDocument _forget;
	ExportSpellings _exportSpellings;
	Restore _restore;
	Save _save;
	Search _search;
	FindMatches _matches;
	CollectStats _stats;
	NppLineSort::Sort _sort;
	SearchResults *_results;
	FindDialog *_findDialog = nullptr;
	DocumentList *_documentList = nullptr;
	DocumentMapPanel *_documentMap = nullptr;
	NppFunctionList::FunctionListPanel *_functionList = nullptr;
	std::unique_ptr<NppFunctionList::ParsersManager> _functionParsers;
	QTimer _mapSync;
	WorkspacePanel *_workspace = nullptr;
	std::array<ProjectPanel *, 3> _projects{};
	bool _workspaceLoaded = false;
	// A -nosession or session-busy instance is a temporary window: its panels
	// are hidden by default at startup, so the visibility it shows is not the
	// user's layout and must never overwrite it. The original keeps the whole
	// DockingManager node verbatim for such instances (Parameters.cpp
	// createXmlTreeFromGUIParams); only a first-ever run with no stored layout
	// at all records what the temporary window itself had.
	bool _temporaryWindow = false;
	QTimer _documentListRefresh;
	ViewOptions *_viewOptions;
	UpstreamMenu _menus;
	QList<std::pair<QAction *, Encoding>> _encodingChoices;
	void addEncodingMenu();
	void changeEncoding(Encoding target, bool convert, bool ansi);
	RecentFiles *_recentFiles;
	DocumentTabs *_tabs;
	std::array<DocumentTabs *, 2> _views{};
	std::array<NppEdit::BeginEndSelection, 2> _beginEnd;
	EditorSplitter *_splitter;
	std::unique_ptr<TabPreferences> _tabPreferences;
	int _preferencePage = -1;
	NppNavigation *_navigation = nullptr;
	ColumnDialog *_columnDialog = nullptr;
	QHash<int, NppHash::HashFromTextDialog *> _hashTextDialogs;
	QHash<int, NppHash::HashFromFilesDialog *> _hashFilesDialogs;
	NppAbout::AboutDialog *_aboutDialog = nullptr;
	NppAbout::DebugInfoDialog *_debugInfoDialog = nullptr;
	NppAbout::CmdLineArgsDialog *_cmdLineArgsDialog = nullptr;
	ClipboardHistory *_clipboardHistory;
	CharacterPanel *_characterPanel = nullptr;
	EditorStatus *_editorStatus;
	// View display modes — port of the original _beforeSpecialView bookkeeping.
	struct SpecialView {
		bool fullScreen = false;
		bool postIt = false;
		bool distractionFree = false;
		bool menuWasVisible = true;
		bool statusWasVisible = true;
		std::array<bool, 2> tabWasVisible{true, true};
		bool framelessWas = false;
		struct MarginStore { QPointer<ScintillaEditBase> page; int left = 0; int right = 0; };
		QList<MarginStore> marginsWas;
		bool alwaysOnTopWas = false;
		bool secondViewWasOn = false;
		QList<QPointer<QDockWidget>> visibleDocks;
		QList<QPointer<QToolBar>> visibleToolbars;
		struct GeoSnapshot {
			// The frame rect and the maximized state live separately: a blob
			// captured from a maximized window stores the MAXIMIZED rect, and
			// re-applying it would overwrite the compositor's own memory of
			// the normal rect — the very corruption an unmaximize afterwards
			// shows. For a normal window the frame position and the client
			// size are kept apart: move() positions the frame, resize() the
			// client, and mixing the two shifts the window by the decoration.
			bool valid = false;
			bool maximized = false;
			QRect normalRect;
			void clear() { *this = GeoSnapshot(); }
		};
		GeoSnapshot normalSnapshot;
		GeoSnapshot postItSnapshot;
	};
	SpecialView _special;
	// Last compositor-verified always-on-top state, the intent target every
	// request converges to and the serialization of the asynchronous Wayland
	// driver; the generation counter keeps late answers from overwriting
	// newer truth in the menu reflection.
	bool _alwaysOnTopConfirmed = false;
	bool _alwaysOnTopDesired = false;
	bool _alwaysOnTopPinBusy = false;
	int _alwaysOnTopGeneration = 0;
	// Every explicit pin request — menu command or mode transition — advances
	// this generation. Deferred or async continuations capture it and are
	// discarded when a newer command superseded them: a late restore must
	// never overwrite a newer target the user asked for afterwards.
	int _pinCommandGeneration = 0;
	// Geometry restoration after a mode exit converges through deferred
	// passes and must yield to the user: the generation invalidates the
	// series on every new transition or restoration, the shared state lets
	// the passes stop once the target is confirmed, and a move/resize the
	// series itself did not apply — the user re-placing the window right
	// after the exit — cancels the remainder instead of being overwritten.
	struct RestoreSeries {
		int generation = 0;
		QRect target;
		bool appliedOnce = false;
		bool done = false;
		QPoint lastAppliedFramePos;
		QSize lastAppliedClientSize;
	};
	QSharedPointer<RestoreSeries> _activeRestore;
	int _restoreGeneration = 0;
	bool _applyingGeometry = false;
	// Wayland post-it entry is asynchronous by design: the reliable snapshot
	// of the ORIGINAL compositor pin state must arrive before any flag or
	// surface is touched, because the answer read afterwards would describe
	// the already re-created window. The entry performs only inside the
	// callback; a toggle requested while the snapshot is in flight cancels
	// the not-yet-started entry instead of being lost.
	bool _postItSnapshotPending = false;
	bool _postItSnapshotArmed = false;
	bool _postItCancelEntry = false;
	QToolButton *_restoreButton = nullptr;
	void fullScreenToggle();
	void postItToggle();
	void distractionFreeToggle();
	void applyDistractionMargins();
	void resizeEvent(QResizeEvent *event) override;
	void moveEvent(QMoveEvent *event) override;
	void noteExternalGeometryChange();
	void setAlwaysOnTop(bool enabled);
	void applyPinTarget(bool enabled);
	void captureWindowSnapshot(decltype(_special.normalSnapshot) &snap);
	void restoreWindowSnapshot(decltype(_special.normalSnapshot) &snap);
	void applyWaylandPinTarget();
	void updateRestoreButton();
	void exitSpecialModes();
	void setTextDirection(bool rtl);
	IncrementalFindBar *_incrementalFind = nullptr;
	FindCharsInRangeDialog *_findCharsDialog = nullptr;
	QAction *_saveAction;
	QAction *_saveAllAction;
	QSettings _preferences{QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview"};
	std::unique_ptr<SessionStore> _session;
	QTimer _backupTimer;
	bool _monitorOnOpen = false;
	bool _fileCheckQueued = false;
	bool _applicationActivated = false;
	bool _checkingFiles = false;
	bool _restoring = false;
	bool _restoreIncomplete = false;
	bool _snapshotQueued = false;
	bool _sessionChanged = true;
	bool _retirePrevious = false;
	QString _lastSessionError;

	DocumentPage *documentAt(int index) const { return static_cast<DocumentPage *>(_tabs->widget(index)); }
	DocumentPage *currentDocument() const { return documentAt(_tabs->currentIndex()); }

	// What the upstream buffer calls the full path of the document: the real file
	// path when the tab is backed by a file, the untitled tab name otherwise.
	static QString printFilePath(DocumentPage *page)
	{
		if (page && page->doc->source == Source::File && !page->doc->path.isEmpty())
			return page->doc->path;
		return page ? page->name() : QString();
	}
	static DocumentPage *singleEmptyDraft(DocumentTabs *view)
	{
		auto *page = static_cast<DocumentPage *>(view->currentWidget());
		return view->count() == 1 && page && page->isReplaceableDraft() ? page : nullptr;
	}
	DocumentTabs *otherView(DocumentTabs *view) const { return _views[view == _views[0] ? 1 : 0]; }
	DocumentTabs *tabsFor(const DocumentPage *page) const;
	DocumentPage *peerIn(const DocumentPage *page, DocumentTabs *view) const;
	QList<DocumentPage *> allPages(DocumentTabs *first = nullptr) const;
	QList<DocumentPage *> uniqueDocuments(DocumentTabs *first = nullptr) const;
	void selectView(DocumentTabs *view);
	void activatePage(DocumentPage *page);
	void normalizeViews();
	void transferPage(DocumentPage *page, bool clone);
	DocumentPage *clonePage(DocumentPage *page, DocumentTabs *target);
	void preparePage(DocumentPage &page);
	DocumentPage *attachPage(std::unique_ptr<DocumentPage> page, DocumentTabs *view);
	bool setDocumentLanguage(DocumentPage *page, int id, bool force = false);
	void setDocumentWrap(DocumentPage *page, bool enabled);
	int freeNumber(const DocumentPage *replaced) const;
	DocumentPage *findFile(const QString &path, const DocumentPage *except = nullptr) const;
	void updatePosition(const DocumentPage *page);
	void updateCaption(DocumentPage *page, bool dirty);
	void updateWindowTitle(DocumentPage *page);
	void updateContentTitle(DocumentPage *page);
	bool tabNameInUse(const QString &title) const;
	void setTemporaryTitle(DocumentPage *page, const QString &title, bool manual);
	void renameTab(DocumentPage *page);
	void updateActiveInfo(DocumentPage *page);
	void showFileError(const QString &title, const QString &reason, const QString &path);
	void openFiles();
	void updateSaveActions();
	void addEditMenu();
	void addSearchMenu();
	QString findAll(const QByteArray &needle, unsigned mode, unsigned flags, bool allDocuments);
	std::optional<NppFindFiles::Result> discoverFiles(const FindDialog::FileRequest &request, QProgressDialog &progress,
		const std::shared_ptr<std::atomic_bool> &cancelled);
	QString findFiles(const FindDialog::FileRequest &request);
	QString replaceFiles(const FindDialog::FileRequest &request);
	// replaceAllInOpenedDocs of the original: every writable open document
	// gets its own ReplaceAll pass — the search engine wraps each document in
	// its own undo action, so the replacement can be undone per tab.
	QString replaceAllInOpenedDocs(const QByteArray &needle, const QByteArray &insert, unsigned mode, unsigned flags, intptr_t *countOut);
	QList<ProjectPanel::FileEntry> projectFiles(unsigned panels) const;
	bool isWorkspaceFile(const QString &path) const;
	bool saveReplacedFile(ScintillaEditBase &editor, const QString &path, DocumentInfo &info,
		const QString &approved, QString *failureReason, NppFileStatus::Observation *written = nullptr);
	QString finishFindAll(qsizetype filesSearched);
	void showFindFiles(const QString &directory = {});
	QString markAll(const QByteArray &needle, unsigned mode, unsigned flags, QString &hint, bool &succeeded);
	void addTabMenu();
	QList<NppWindowOrder::Entry> windowEntries(DocumentTabs *view) const;
	bool applyWindowOrder(DocumentTabs *view, const QList<QWidget *> &pages);
	void showWindowsDialog();
	void setTabColour(DocumentPage *page, int colour);
	void addDocumentList(QMenu *menu, bool numbered);
	void addDocumentListPanel();
	void addWorkspacePanel();
	void addProjectPanels();
	void addDocumentMapPanel();
	void addFunctionListPanel();
	void queueFunctionListReload();
	void queueMapSync();
	void queueMapReload();
	bool _mapNeedsReload = false;
	void loadWorkspaceState();
	struct PluginCommandInfo
	{
		QString moduleName;
		int internalID = 0;
		QString title;
		QString defaultShortcut;
		QAction *action = nullptr;
	};
	QVector<QPair<QString, void *>> _pluginModules;
	QVector<PluginCommandInfo> _pluginCommands;
	QString _loadingPluginModule;
	int _loadingPluginCommandIndex = 0;
	void saveDockLayout();
	void saveProjectPanelSettings();
	bool checkProjectPanels();
	void dropPaths(const QStringList &paths);
	void showWithDockLayout(bool noSession);
	void refreshDocumentList();
	void queueDocumentListRefresh();
	void addLanguageActions();
	void refreshUserLanguageMenu();
	void showUserDefineDialog();
	QVector<QAction *> _udlActions;
	QWidget *multiEditingPage(QWidget *parent);
	void addPreferencesMenu();
	template <class Handler> QAction *onCommand(int id, Handler handler)
	{
		auto *item = _menus.activate(id);
		connect(item, &QAction::triggered, this, std::move(handler));
		// The recording switch of Notepad_plus::command: menu commands that the
		// original records are captured here as type-2 steps, except while the
		// macro system itself is being driven (recording/playback controls must
		// never land inside the macro) or the step came from a playback.
		if (NppMacro::isRecordableMenuCommand(id))
			connect(item, &QAction::triggered, this, [this, id] {
				if (!_recordingMacro || _playingBackMacro)
					return;
				NppMacro::Step step;
				step.type = 2;
				step.message = 0; // mtMenuCommand: the id travels in wParam
				step.wParam = static_cast<uptr_t>(id);
				_macro.append(step);
			});
		return item;
	}
	bool confirmSaveAll();
	void clearChangesHistory();
	struct NamedMacro
	{
		QString name;
		bool ctrl = false, alt = false, shift = false;
		int key = 0;
		NppMacro::Macro steps;
		QAction *action = nullptr;
	};
	void toggleMacroRecording();
	void macroPlayback(const NppMacro::Macro &macro, QVector<sptr_t> *sharedUndoDocs = nullptr);
	void endMacroUndoActions(QVector<sptr_t> &opened);
	void execSavedMacroCommand(const NppMacro::Step &step, NppMacro::SavedSnR &snr);
	void macroPlaybackRepeated(bool untilEof, int times, const NppMacro::Macro &macro);
	void updateMacroState();
	void showMultiMacroDialog();
	void saveCurrentMacro();
	void loadMacros(const QDomDocument &doc, QVector<NamedMacro> *target = nullptr);
	void rebuildMacroMenu();
	bool saveMacroToShortcuts(const NamedMacro &macro, QString *error);
	void runNamedMacro(int index);
	bool saveDocument(DocumentPage *page);
	void saveAll();
	bool saveAs(DocumentPage *page);
	bool writeFile(DocumentPage *page, const QString &path, bool copy = false);
	void renameDocument();
	void trashDocument();
	void openContainingFolder(int command);
	bool mayClose(DocumentPage *page, CloseChoice *remaining = nullptr);
	void closeGroup(int command);
	void openInNewInstance(bool move);
	void viewInBrowser(int id);
	void showRunDialog();
	bool runCommandLine(const QString &cmdline, bool reportError = true);
	void loadUserCommands();
	bool saveUserCommands(const RunUserCommand &newCommand, QString *error = nullptr);
	void rebuildRunMenu();
	QVector<RunUserCommand> _userCommands;

	struct ScintillaCommandState
	{
		int scintillaId = 0;
		int menuCmdId = 0;
		QString name;
		QVector<NppShortcutMapper::KeyStroke> defaultKeys;
		QVector<NppShortcutMapper::KeyStroke> keys;
	};
	QVector<ScintillaCommandState> _scintillaCommands;
	QVector<int> _internalXmlOverrideIds;
	QHash<QString, NppShortcutMapper::KeyStroke> _pluginXmlOverrides;
	void resetScintillaCommands();
	void applyScintillaKeys(DocumentPage *page);
	void applyAllScintillaKeys();
	void showShortcutMapper();
	QVector<NppShortcutMapper::Item> shortcutMapperItems() const;
	bool applyShortcutMapperItem(const NppShortcutMapper::Item &original, const NppShortcutMapper::Item &edited, QString *error);
	bool deleteShortcutMapperItem(const NppShortcutMapper::Item &item, QString *error);
	template <typename Edit> bool updateShortcutsXml(Edit &&edit, QString *errorOut);
	bool saveInternalCommandShortcut(int id, const NppShortcutMapper::KeyStroke &key, QString *error);
	bool savePluginCommandShortcut(const QString &moduleName, int internalID, const NppShortcutMapper::KeyStroke &key, QString *error);
	bool saveScintillaCommandKeys(int scintillaId, int menuCmdId, const QVector<NppShortcutMapper::KeyStroke> &keys, QString *error);
	bool saveMapperMacro(int index, const QString &originalName, const QString &name, const NppShortcutMapper::KeyStroke &key, bool remove, QString *error);
	bool saveMapperUserCommand(int index, const QString &originalName, const QString &name, const NppShortcutMapper::KeyStroke &key, bool remove, QString *error);

	// Macro state of the original: one recorder for both views, the last
	// recorded macro surviving until the next recording, and the named macros
	// of shortcuts.xml <Macros>. Type-3 steps (saved find/replace commands of
	// the Win32 dialog) are parsed for format compatibility but not replayed —
	// see PORTING.md for the evidence.
	NppMacro::Macro _macro;
	bool _recordingMacro = false, _recordingSaved = false, _playingBackMacro = false;
	QVector<NamedMacro> _namedMacros;
	QMenu *_macroMenu = nullptr;
	QAction *_macroStaticTail = nullptr; // marker after which named macros are inserted
	QVector<QAction *> _userCommandActions;
	QStringList _runHistory; // session-local combo history of the Run dialog, like the original's persistent combo
	QString _shortcutsBaseline; // sha256 hex of the shortcuts.xml bytes this instance loaded or wrote last
	bool _shortcutsLoadAttempted = false;
	bool _shortcutsLoadExisted = false; // the file was present when this instance first read it
	bool trustedShortcutsBytes(QByteArray *bytesOut);
	void executeUserCommand(const QString &name);
	void openShortcutsForReview();
	void closePages(const QList<DocumentPage *> &targets, bool allOrCancel);
	void reloadFile();
	bool reloadDocument(DocumentPage *page, const NppFileStatus::Observation &disk, ReloadMode mode, const void *prepared = nullptr, std::optional<int> requested = std::nullopt);
	void toggleMonitoring();
	void startMonitoring(DocumentPage *page);
	void setMonitoring(DocumentPage *page, bool enabled);
	bool visibleInView(DocumentPage *page) const;
	void pollMonitor(DocumentPage *page);
	void showMonitorError(DocumentPage *page, const char *error);
	void queueFileCheck(bool applicationActivated = false);
	void checkDocument(DocumentPage *page);
	void refreshDiskActions(bool recheckViewer = false);
	QString _viewerPath;
	QFileSystemWatcher _absentDirectory;
	void updateReadOnlyActions(DocumentPage *page);
	void applyReadOnly(DocumentPage *page);
	void setUserReadOnly(DocumentPage *page, bool enabled);
	void setDiskReadOnly(DocumentPage *page, bool enabled);
	void updateEditActions();
	void updateUndoActions(const DocumentPage *page);
	void addViewMenu();
	void showSummary();
	std::array<int, 2> _zoom{};
	bool _syncZoom = false;
	void setViewZoom(DocumentTabs *view, int zoom);
	bool closeTab(int index);
	void removePage(DocumentPage *page, bool rememberFile = true);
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

DocumentTabs *PreviewWindow::tabsFor(const DocumentPage *page) const
{
	for (auto *view : _views)
		if (page && view->indexOf(page) >= 0)
			return view;
	return nullptr;
}

DocumentPage *PreviewWindow::peerIn(const DocumentPage *page, DocumentTabs *view) const
{
	for (int i = 0; i < view->count(); ++i)
	{
		auto *peer = static_cast<DocumentPage *>(view->widget(i));
		if (peer && peer->doc == page->doc)
			return peer;
	}
	return nullptr;
}

QList<DocumentPage *> PreviewWindow::allPages(DocumentTabs *first) const
{
	QList<DocumentPage *> pages;
	if (!first)
		first = _tabs;
	for (auto *view : {first, otherView(first)})
		for (int i = 0; i < view->count(); ++i)
			if (auto *page = static_cast<DocumentPage *>(view->widget(i)))
				pages.append(page);
	return pages;
}

QList<DocumentPage *> PreviewWindow::uniqueDocuments(DocumentTabs *first) const
{
	QList<DocumentPage *> documents;
	QSet<DocumentState *> seen;
	for (auto *page : allPages(first))
		if (!seen.contains(page->doc.get()))
		{
			documents.append(page);
			seen.insert(page->doc.get());
		}
	return documents;
}

void PreviewWindow::selectView(DocumentTabs *view)
{
	if (_tabs == view)
		return;
	// While Qt moves a tab, its page is briefly outside the stack and focus may
	// jump to the other pane. Keep commands bound to the user's original pane.
	for (auto *group : _views)
		if (group->count() && !group->widget(group->count() - 1))
			return;
	_tabs = view;
	queueFileCheck();
	for (auto *group : _views)
		group->setCommandsActive(group == view);
	if (auto *page = currentDocument())
		updateActiveInfo(page);
	queueSnapshot();
	queueMapReload();
	queueFunctionListReload();
}

void PreviewWindow::activatePage(DocumentPage *page)
{
	if (auto *view = tabsFor(page))
	{
		selectView(view);
		view->setCurrentWidget(page);
		page->setFocus();
	}
}

void PreviewWindow::normalizeViews()
{
	if (!_tabs->count())
	{
		if (otherView(_tabs)->count())
			selectView(otherView(_tabs));
		else
		{
			selectView(_views[0]);
			addDocument(Source::Untitled);
		}
	}
	const bool split = _views[0]->count() && _views[1]->count();
	_splitter->showViews(_views[0]->count() > 0, _views[1]->count() > 0);
	_menus.command(IDM_VIEW_ZOOM_SYNC)->setEnabled(split);
	for (auto [command, axis] : {std::pair{IDM_VIEW_SYNSCROLLV, Qt::Vertical}, std::pair{IDM_VIEW_SYNSCROLLH, Qt::Horizontal}})
	{
		auto *action = _menus.command(command);
		action->setEnabled(split);
		action->setChecked(_splitter->scrollSync(axis));
	}
}

void PreviewWindow::transferPage(DocumentPage *page, bool clone)
{
	auto *source = tabsFor(page);
	if (!source || page->doc->unavailable)
		return;
	auto *target = otherView(source);
	if (!clone && source->count() == 1 && !target->count())
		return;
	const bool resumeMonitor = !clone && page->doc->monitoring;
	auto *destination = clonePage(page, target);
	if (!clone)
		removePage(page);
	if (resumeMonitor)
		setMonitoring(destination, true);
	normalizeViews();
	activatePage(destination);
	queueSnapshot();
}

bool PreviewWindow::setDocumentLanguage(DocumentPage *page, int id, bool force)
{
	if (page->doc->language == id && !force)
		return true;
	if (!page->setLanguage(id, true))
		return false;
	if (auto *peer = peerIn(page, otherView(tabsFor(page))))
		peer->setLanguage(id, true, true);
	if (page == currentDocument())
	{
		queueMapReload();
		queueFunctionListReload();
	}
	return true;
}

void PreviewWindow::setDocumentWrap(DocumentPage *page, bool enabled)
{
	const int mode = enabled ? SC_WRAP_WORD : SC_WRAP_NONE;
	for (auto *view : _views)
		if (auto *peer = peerIn(page, view); peer && peer->send(SCI_GETWRAPMODE) != mode)
		{
			const auto firstLine = peer->send(SCI_DOCLINEFROMVISIBLE, peer->send(SCI_GETFIRSTVISIBLELINE));
			peer->send(SCI_SETWRAPMODE, mode);
			peer->send(SCI_SETFIRSTVISIBLELINE, peer->send(SCI_VISIBLEFROMDOCLINE, firstLine));
		}
}

int PreviewWindow::freeNumber(const DocumentPage *replaced) const
{
	const QString prefix = NppUiLanguage::misc("tab-untitled-string").toCaseFolded();
	QSet<QString> used;
	for (const auto *page : allPages())
		if (page != replaced && page->doc->source != Source::File)
			used.insert(page->name().toCaseFolded());
	int number = 1;
	while (used.contains(prefix + QString::number(number)))
		++number;
	return number;
}

DocumentPage *PreviewWindow::findFile(const QString &path, const DocumentPage *except) const
{
	const auto key = fileKey(path);
	for (auto *page : allPages())
	{
		if ((!except || page->doc != except->doc) && page->doc->source == Source::File && fileKey(page->doc->path) == key)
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
	queueDocumentListRefresh();
	auto label = page->name();
	label.replace('&', "&&"); // QTabBar treats a single ampersand as a mnemonic.
	if (dirty)
		label += '*';
	for (auto *view : _views)
		if (auto *peer = peerIn(page, view))
		{
			const int index = view->indexOf(peer);
			view->setTabText(index, label);
			view->setTabIcon(index, peer->statusIcon(dirty));
			view->setTabToolTip(index, page->doc->path.isEmpty() ? page->name() : page->doc->path);
		}
	if (currentDocument() && page->doc == currentDocument()->doc)
		setWindowModified(dirty);
}

QString firstLineTitle(ScintillaEditBase &page)
{
	const auto end = page.send(SCI_GETLINEENDPOSITION, 0);
	QStringDecoder decode(QStringDecoder::Utf8);
	QString name;
	const auto invalid = QStringLiteral("\\/:*?\"<>|");
	bool leading = true;
	// Stop after the visible name is full, even on a multi-megabyte first line.
	for (sptr_t pos = 0; pos < end && name.size() < SessionStore::maxContentTitleLength;)
	{
		const auto size = std::min<sptr_t>(256, end - pos);
		const auto *data = reinterpret_cast<const char *>(page.send(SCI_GETRANGEPOINTER, pos, size));
		if (!data)
			return {};
		const QByteArrayView bytes(data, size);
		const auto nul = bytes.indexOf('\0');
		const QString part = decode(nul < 0 ? bytes : bytes.first(nul));
		for (const QChar ch : part)
		{
			if (leading && ch == ' ')
				continue;
			leading = false;
			if (ch.unicode() < 0x20 || ch.unicode() >= 0xfffe || invalid.contains(ch))
				continue;
			name += ch;
			if (name.size() == SessionStore::maxContentTitleLength)
				break;
		}
		if (nul >= 0)
			break;
		pos += size;
	}
	if (!name.isEmpty() && name.back().isHighSurrogate())
		name.chop(1);
	// Notepad++ trims ASCII spaces again after removing invalid filename characters.
	while (name.endsWith(' '))
		name.chop(1);
	qsizetype start = 0;
	while (start < name.size() && name[start] == ' ')
		++start;
	return name.mid(start);
}

void PreviewWindow::updateContentTitle(DocumentPage *page)
{
	if (page->doc->tabRenamed)
		return;
	const auto title = firstLineTitle(*page);
	if (title.isEmpty() || page->name() == title || tabNameInUse(title))
		return;
	setTemporaryTitle(page, title, false);
}

bool PreviewWindow::tabNameInUse(const QString &title) const
{
	// DocTabView compares full names. A disk file's basename can match a draft.
	for (const auto *other : allPages())
		if (other->doc->source != Source::File && title.compare(other->name(), Qt::CaseInsensitive) == 0)
			return true;
	return false;
}

void PreviewWindow::setTemporaryTitle(DocumentPage *page, const QString &title, bool manual)
{
	const int oldLanguage = page->doc->language;
	page->doc->contentTitle = title;
	page->doc->tabRenamed = manual;
	if (!page->doc->manualLanguage)
		setDocumentLanguage(page, Languages::detect(title));
	updateCaption(page, page->isDirty());
	if (auto *active = currentDocument(); active && active->doc == page->doc)
	{
		if (!manual && oldLanguage == page->doc->language)
			updateWindowTitle(active);
		else
			updateActiveInfo(active);
	}
}

void PreviewWindow::renameTab(DocumentPage *page)
{
	if (!page || page->doc->unavailable)
		return;
	QPointer<DocumentPage> guard(page);
	const auto oldPath = page->doc->path;
	const auto oldName = page->name();
	QDialog dialog(this);
	dialog.setObjectName("renameTabDialog");
	dialog.setWindowTitle(NppUiLanguage::misc("tabrename-title"));
	auto *layout = new QVBoxLayout(&dialog);
	auto *group = new QGroupBox(NppUiLanguage::misc("tabrename-newname"), &dialog);
	group->setAlignment(Qt::AlignHCenter);
	auto *field = new QLineEdit(group);
	field->setObjectName("renameTabName");
	field->setAccessibleName(group->title());
	field->setMaxLength(SessionStore::maxContentTitleLength);
	field->setValidator(new QRegularExpressionValidator(SessionStore::tabNamePattern(), field));
	field->setText(oldName);
	field->selectAll();
	(new QVBoxLayout(group))->addWidget(field);
	layout->addWidget(group);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	buttons->button(QDialogButtonBox::Ok)->setText(NppUiLanguage::misc("common-ok"));
	buttons->button(QDialogButtonBox::Cancel)->setText(NppUiLanguage::misc("common-cancel"));
	buttons->setCenterButtons(true);
	layout->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	field->setFocus();
	if (dialog.exec() != QDialog::Accepted || !guard || !tabsFor(page) || !field->hasAcceptableInput())
		return;
	auto title = field->text();
	if (title == (page->doc->source == Source::File ? oldPath : oldName))
		return;
	// StringDlg forbids tabs; Notepad++ trims only ordinary ASCII spaces.
	qsizetype start = 0, end = title.size();
	while (start < end && title[start] == ' ')
		++start;
	while (start < end && title[end - 1] == ' ')
		--end;
	title = title.mid(start, end - start);
	const char *error = title.isEmpty() ? "RenameTabTemporaryNameIsEmpty" : tabNameInUse(title) ? "RenameTabTemporaryNameAlreadyInUse" : nullptr;
	if (error)
	{
		QMessageBox::critical(this, NppUiLanguage::message(error, "title"), NppUiLanguage::message(error, "message"));
		return;
	}
	auto &doc = *page->doc;
	if (doc.source == Source::File)
	{
		if (doc.path != oldPath || NppFileStatus::inspect(oldPath).state != NppFileStatus::State::Missing)
			return;
		setMonitoring(page, false);
		doc.number = freeNumber(nullptr);
		doc.source = Source::Untitled;
		doc.path.clear();
		doc.diskStamp.clear();
		doc.acknowledgedChange.clear();
		doc.diskEncoding = -1;
		doc.needsBackup = true;
		if (page->send(SCI_GETLENGTH) && !page->send(SCI_GETMODIFY))
			page->send(SCI_SETUNDOSAVEPOINT, static_cast<uintptr_t>(-1));
		setDiskReadOnly(page, false);
	}
	setTemporaryTitle(page, title, true);
	queueSnapshot();
}

void PreviewWindow::updateWindowTitle(DocumentPage *page)
{
	setWindowFilePath(page->doc->path);
	auto title = page->doc->source == Source::File ? QDir::toNativeSeparators(page->doc->path) : page->name();
	title.replace("[*]", "[*][*]"); // Escape literal Qt modification markers in file names.
	setWindowTitle("[*]" + title + " — " + NppUiLanguage::port("app.title"));
	setWindowModified(page->isDirty());
}

void PreviewWindow::updateActiveInfo(DocumentPage *page)
{
	queueDocumentListRefresh();
	_sessionChanged = true;
	updateWindowTitle(page);
	refreshDiskActions();
	for (int id : Languages::commands())
		_menus.command(id)->setChecked(id == page->doc->language);
	for (auto *action : findChildren<QAction *>())
		if (NppUdl::isCommand(action->data().toInt()))
			action->setChecked(action->data().toInt() == page->doc->language);
	_editorStatus->setDocument(*page, Languages::description(page->doc->language), static_cast<unsigned>(page->doc->info.encoding),
		page->doc->info.endings, page->doc->ansiMode);
	if (_characterPanel)
		_characterPanel->setDocument(static_cast<unsigned>(page->doc->info.encoding), page->doc->ansiMode);
	_menus.command(IDM_VIEW_WRAP)->setChecked(page->send(SCI_GETWRAPMODE) != SC_WRAP_NONE);
	_menus.command(IDM_EDIT_RTL)->setChecked(NppTextDirection::isRTL(*page));
	_menus.command(IDM_EDIT_LTR)->setChecked(!NppTextDirection::isRTL(*page));
	NppHiddenLines::reapply(*page);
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
	if (page->deferredView)
	{
		file = *page->deferredView;
		file.extraAttributes.clear();
	}
	else
		SessionView::capture(*page, file);
	file.wordWrap = page->send(SCI_GETWRAPMODE) != SC_WRAP_NONE;
	file.rtl = NppTextDirection::isRTL(*page);
	file.filename = page->doc->source == Source::File ? page->doc->path : page->name();
	file.lang = Languages::label(page->doc->language);
	const int encoding = static_cast<int>(page->doc->info.encoding);
	file.encoding = encoding > 3 && !page->doc->ansiMode ? encoding : -1;
	file.userReadOnly = page->doc->userReadOnly;
	auto *view = tabsFor(page);
	file.tabPinned = view->isPinned(page);
	file.tabColourId = TabColours::colourId(*view->tabBar(), view->indexOf(page));
	return file;
}

void PreviewWindow::applySessionFile(DocumentPage *page, const NppSession::File &file)
{
	if (const int id = Languages::fromSessionName(file.lang))
		setDocumentLanguage(page, id);
	if (page->doc->unavailable)
	{
		page->deferredView = file;
		page->doc->userReadOnly = file.userReadOnly;
	}
	else
	{
		SessionView::restore(*page, file);
		setUserReadOnly(page, file.userReadOnly);
	}
	setDocumentWrap(page, file.wordWrap);
	// Per-buffer direction like the original File@RTL: absent means LTR, so
	// old sessions open unchanged. Clones share the document direction.
	if (NppTextDirection::isRTL(*page) != file.rtl)
		NppTextDirection::apply(*page, file.rtl);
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
	state.activeView = _tabs == _views[1] ? 1 : 0;
	QSet<DocumentState *> captured;
	for (int group = 0; group < 2; ++group)
	{
		auto *tabs = _views[group];
		auto &view = state.views[group];
		for (int i = 0; i < tabs->count(); ++i)
		{
			auto *page = static_cast<DocumentPage *>(tabs->widget(i));
			const bool omitEmpty = page->doc->source == Source::Untitled && (page->doc->tabRenamed || !page->isDirty()) && !page->send(SCI_GETLENGTH);
			if (omitEmpty || (!includeChanges && page->doc->source != Source::File))
				continue;
			if (i <= tabs->currentIndex())
				view.activeIndex = view.files.size();
			SessionStore::Entry item;
			static_cast<NppSession::File &>(item) = sessionFileInfo(page);
			item.id = page->doc->sessionId;
			item.kind = page->doc->source;
			item.number = page->doc->number;
			item.tabRenamed = page->doc->tabRenamed && item.kind != Source::File;
			item.contentNamed = !item.tabRenamed && !page->doc->contentTitle.isEmpty() && item.kind == Source::Untitled;
			item.diskStamp = page->doc->diskStamp;
			if (includeChanges)
				item.acknowledgedChange = page->doc->acknowledgedChange;
			item.language = page->doc->language;
			item.manualLanguage = page->doc->manualLanguage;
			item.currentEncoding = static_cast<int>(page->doc->info.encoding);
			item.savedEncoding = static_cast<int>(page->doc->savedEncoding);
			item.diskEncoding = page->doc->diskEncoding;
			item.nonRoundtripEncoding = page->doc->info.nonRoundtripEncoding;
			item.ansiMode = page->doc->ansiMode;
			item.eolMode = page->send(SCI_GETEOLMODE);
			item.endings = QString::fromUtf8(page->doc->info.endings);
			item.dirty = includeChanges && page->isDirty();
			// Clear Change History empties the undo buffer and this Scintilla resets
			// the save point with it, but the text can still differ from the disk
			// revision — dirtyBeyondUndo is exactly that state and must be captured
			// as text-dirty, or a crash recovery would restore unsaved bytes while
			// believing the document is already saved.
			item.textDirty = item.dirty && (page->send(SCI_GETMODIFY) || page->doc->dirtyBeyondUndo);
			if (item.dirty && page->doc->needsBackup && !captured.contains(page->doc.get()))
			{
				const auto length = page->send(SCI_GETLENGTH);
				const auto *bytes = reinterpret_cast<const char *>(page->send(SCI_GETCHARACTERPOINTER));
				if (!bytes && length)
				{
					error = NppUiLanguage::port("session.read-tab").arg(page->name());
					return false;
				}
				item.contents = QByteArray(bytes, length);
				size_t spelled = 0;
				if (const auto *blob = _exportSpellings(page->send(SCI_GETDOCPOINTER, 0, 0), &spelled))
					item.spellings = QByteArray(reinterpret_cast<const char *>(blob), spelled);
			}
			if (item.dirty)
				captured.insert(page->doc.get());
			view.files.append(std::move(item));
		}
	}
	if (!_session->save(state, error, _retirePrevious))
		return false;
	_retirePrevious = false;
	_sessionChanged = false;
	for (auto *page : uniqueDocuments())
		page->doc->needsBackup = !captured.contains(page->doc.get());
	return true;
}

void PreviewWindow::periodicSnapshot()
{
	if ((!_sessionChanged && !_retirePrevious) || _restoring || _restoreIncomplete || !_backupTimer.isActive()
		|| !_session || !_session->writable())
		return;
	QString error;
	if (!snapshot(true, error) && error != _lastSessionError)
		statusBar()->showMessage(NppUiLanguage::port("session.snapshot-error").arg(error));
	_lastSessionError = error;
}

void PreviewWindow::confirmRecoveredSession(const QString &diagnostic)
{
	QMessageBox dialog(QMessageBox::Warning, NppUiLanguage::port("session.recovery-title"),
		NppUiLanguage::port("session.recovery-notice"), QMessageBox::NoButton, this);
	dialog.setTextFormat(Qt::PlainText);
	dialog.setInformativeText(NppUiLanguage::port("session.recovery-options"));
	dialog.setDetailedText(diagnostic);
	auto *use = dialog.addButton(NppUiLanguage::port("session.use-recovered"), QMessageBox::AcceptRole);
	auto *openOnly = dialog.addButton(NppUiLanguage::port("session.open-only"), QMessageBox::RejectRole);
	dialog.setDefaultButton(openOnly);
	dialog.setEscapeButton(openOnly);
	dialog.exec();
	if (dialog.clickedButton() != use)
		return;
	QString archivePath, error;
	if (_session->acceptRecovered(archivePath, error))
		QTimer::singleShot(0, this, [this, archivePath] {
			statusBar()->showMessage(NppUiLanguage::port("session.archive-location").arg(archivePath));
		});
	else
		showFileError(NppUiLanguage::port("session.resume-failed"), error, archivePath);
}

enum class SessionFileAction { Open, Placeholder, Skip };

SessionFileAction sessionFileAction(QWidget *owner, const QString &path, std::optional<bool> &keepAbsent, const QString &manualSession = {})
{
	if (!path.startsWith('/') || path.startsWith("//") || path.contains(QChar::Null))
		return SessionFileAction::Skip;
	const auto observe = [&] {
		const auto disk = NppFileStatus::inspect(path);
		if (disk.state == NppFileStatus::State::Present)
			return SessionFileAction::Open;
		if (disk.error == EISDIR || disk.error == ENAMETOOLONG || disk.error == EINVAL)
			return SessionFileAction::Skip;
		return SessionFileAction::Placeholder;
	};
	auto action = observe();
	if (action != SessionFileAction::Placeholder)
		return action;
	if (!keepAbsent.has_value())
	{
		const auto key = manualSession.isEmpty() ? "FileInaccessibleDefaultSessionXml" : "FileInaccessibleUserSession";
		auto message = NppUiLanguage::message(key, "message");
		if (!manualSession.isEmpty())
			message.replace("$STR_REPLACE$", QFileInfo(manualSession).absoluteFilePath());
		QMessageBox dialog(QMessageBox::NoIcon, NppUiLanguage::message(key, "title"), message,
			QMessageBox::Yes | QMessageBox::No, owner);
		dialog.setObjectName("sessionAbsentFilesQuestion");
		keepAbsent = confirmFileChange(dialog, QMessageBox::Yes);
		action = observe(); // The file may have returned while the question was open.
	}
	return action == SessionFileAction::Placeholder && !*keepAbsent ? SessionFileAction::Skip : action;
}

bool PreviewWindow::startSession(bool bypass, bool demo, bool monitorOnOpen)
{
	_monitorOnOpen = monitorOnOpen;
	if (!bypass)
	{
		_session = std::make_unique<SessionStore>(sessionDirectory());
		SessionStore::Snapshot state;
		QString message;
		const auto status = _session->open(state, message);
		showWithDockLayout(status == SessionStore::Status::Busy);
		_restoring = true;
		const bool remember = _preferences.value(rememberSession, true).toBool();
		if (remember && (status == SessionStore::Status::Loaded || status == SessionStore::Status::Recovered))
		{
			QHash<QString, DocumentPage *> opened;
			std::array<DocumentPage *, 2> selected{};
			std::optional<bool> keepAbsent;
			if (!NppAbsentFiles::keep(_preferences))
				keepAbsent = false;
			for (int group = 0; group < 2; ++group)
			{
				auto *tabs = _views[group];
				const auto &view = state.views[group];
				for (int i = 0; i < view.files.size(); ++i)
				{
					const auto &entry = view.files.at(i);
					auto *page = opened.value(entry.id);
					if (page)
						page = clonePage(page, tabs);
					else
					{
						const auto path = entry.kind == Source::File ? entry.filename : QString();
						// A verified snapshot is enough to restore an edited file whose original is gone.
						const auto action = entry.kind == Source::File && !entry.dirty
							? sessionFileAction(this, path, keepAbsent) : SessionFileAction::Open;
						if (action == SessionFileAction::Skip)
							continue;
						selectView(tabs);
						if (addDocument(entry.kind, path, nullptr, &entry, -1, action == SessionFileAction::Placeholder))
						{
							page = currentDocument();
							opened.insert(entry.id, page);
						}
					}
					if (!page)
					{
						_restoreIncomplete = true;
						continue;
					}
					applySessionFile(page, entry);
					tabs->setPinned(page, entry.tabPinned);
					if (i == view.activeIndex)
						selected[group] = page;
				}
			}
			for (int group = 0; group < 2; ++group)
				if (selected[group])
					_views[group]->setCurrentWidget(selected[group]);
			normalizeViews();
			auto *focus = _views[state.activeView]->count() ? _views[state.activeView] : _views[1 - state.activeView];
			if (focus->count())
				activatePage(static_cast<DocumentPage *>(focus->currentWidget()));
		}
		_restoring = false;
		if (_restoreIncomplete)
			showFileError(NppUiLanguage::port("session.recovery-title"), NppUiLanguage::port("session.restore-partial"), {});
		else if (remember && status == SessionStore::Status::Recovered)
			confirmRecoveredSession(message);
		else if (status == SessionStore::Status::Error)
			showFileError(NppUiLanguage::port("session.recovery-title"), message, {});
		else if (status == SessionStore::Status::Busy)
			statusBar()->showMessage(message);
		configureBackupTimer();
	}
	else
		showWithDockLayout(true);
	return _tabs->count() || addDocument(demo ? Source::Example : Source::Untitled);
}

void PreviewWindow::saveSessionFile()
{
	QFileDialog dialog(this, NppUiLanguage::commandCaption(IDM_FILE_SAVESESSION));
	dialog.setOption(QFileDialog::DontUseNativeDialog);
	dialog.setAcceptMode(QFileDialog::AcceptSave);
	dialog.setFileMode(QFileDialog::AnyFile);
	auto *includeWorkspace = new QCheckBox(NppUiLanguage::misc("session-save-folder-as-workspace"), &dialog);
	includeWorkspace->setObjectName(QStringLiteral("sessionIncludeWorkspace"));
	includeWorkspace->setEnabled(!_workspace->isHidden());
	auto *grid = qobject_cast<QGridLayout *>(dialog.layout());
	grid->addWidget(includeWorkspace, grid->rowCount(), 0, 1, grid->columnCount());
	if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
		return;
	const auto path = dialog.selectedFiles().first();
	NppSession::Document session;
	if (includeWorkspace->isChecked())
	{
		loadWorkspaceState();
		session.fileBrowser = _workspace->tree()->state();
	}
	session.activeView = _tabs == _views[1] ? 1 : 0;
	for (int group = 0; group < 2; ++group)
	{
		auto *tabs = _views[group];
		auto &view = group ? session.subView : session.mainView;
		for (int i = 0; i < tabs->count(); ++i)
		{
			auto *page = static_cast<DocumentPage *>(tabs->widget(i));
			if (page->doc->source != Source::File || !QFileInfo(page->doc->path).isFile() ||
				(page->doc->unavailable && NppFileStatus::inspect(page->doc->path).state != NppFileStatus::State::Present))
				continue;
			if (i <= tabs->currentIndex())
				view.activeIndex = view.files.size();
			view.files.append(sessionFileInfo(page));
		}
	}
	const auto error = NppSession::write(path, session);
	if (!error.isEmpty())
		showFileError(NppUiLanguage::port("session.save-failed"), error, path);
}

void PreviewWindow::loadSessionFile(const QString &path)
{
	NppSession::Document session;
	const auto error = NppSession::read(path, session);
	if (!error.isEmpty())
	{
		showFileError(NppUiLanguage::message("SessionFileInvalidError", "title"), error, path);
		return;
	}
	auto *previous = currentDocument();
	const bool wasRestoring = _restoring;
	_restoring = true;
	std::array<DocumentPage *, 2> selected{};
	QHash<DocumentState *, bool> importedPins;
	const bool rememberAbsent = NppAbsentFiles::keep(_preferences);
	std::optional<bool> keepAbsent;
	if (!rememberAbsent)
		keepAbsent = false;
	QStringList unsupported;
	for (int group = 0; group < 2; ++group)
	{
		auto *tabs = _views[group];
		const auto &view = group ? session.subView : session.mainView;
		for (int i = 0; i < view.files.size(); ++i)
		{
			const auto &item = view.files.at(i);
			const auto filename = NppSession::localPath(item.filename, path);
			if (!filename.startsWith('/'))
			{
				if (!rememberAbsent)
					unsupported.append(item.filename);
				continue;
			}
			selectView(tabs);
			auto *page = findFile(filename);
			if (page && tabsFor(page) != tabs)
				page = clonePage(page, tabs);
			else if (!page)
			{
				const auto action = sessionFileAction(this, filename, keepAbsent, path);
				if (action == SessionFileAction::Skip)
					continue;
				const int encoding = item.encoding > 3 && NppEncodings::supported(item.encoding) ? item.encoding : -1;
				if (addDocument(Source::File, filename, singleEmptyDraft(tabs), nullptr, encoding, action == SessionFileAction::Placeholder))
					page = currentDocument();
			}
			if (!page)
				continue;
			applySessionFile(page, item);
			importedPins.insert(page->doc.get(), item.tabPinned);
			if (!item.lang.isEmpty())
				page->doc->manualLanguage = true;
			if (i == view.activeIndex)
				selected[group] = page;
		}
	}
	// Existing tabs keep their relative order as they enter or leave the pinned prefix.
	for (int group = 0; group < 2; ++group)
	{
		auto *tabs = _views[group];
		for (int i = tabs->pinnedCount() - 1; i >= 0; --i)
		{
			auto *page = static_cast<DocumentPage *>(tabs->widget(i));
			if (!importedPins.value(page->doc.get(), true))
				tabs->setPinned(page, false);
		}
		for (int i = tabs->pinnedCount(); i < tabs->count(); ++i)
		{
			auto *page = static_cast<DocumentPage *>(tabs->widget(i));
			if (importedPins.value(page->doc.get()))
				tabs->setPinned(page, true);
		}
		if (selected[group])
			tabs->setCurrentWidget(selected[group]);
	}
	if (!importedPins.isEmpty())
	{
		for (int group = 0; group < 2; ++group)
		{
			auto *tabs = _views[group];
			if (auto *placeholder = singleEmptyDraft(tabs); placeholder && _views[1 - group]->count())
				removePage(placeholder);
		}
	}
	normalizeViews();
	auto *focus = _views[session.activeView]->count() ? _views[session.activeView] : _views[1 - session.activeView];
	if (importedPins.isEmpty() && previous)
		activatePage(previous);
	else if (focus->count())
		activatePage(static_cast<DocumentPage *>(focus->currentWidget()));
	_restoring = wasRestoring;
	if (session.fileBrowser && !session.fileBrowser->roots.isEmpty())
	{
		auto &browser = *session.fileBrowser;
		browser.selected = NppSession::localPath(browser.selected, path);
		for (auto &root : browser.roots)
		{
			root.name = NppSession::localPath(root.name, path);
			for (auto &directory : root.expanded)
				directory = NppSession::localPath(directory, path);
		}
		_workspaceLoaded = true;
		_workspace->tree()->restore(browser);
		_workspace->show();
		_workspace->raise();
	}
	queueSnapshot();
	if (!unsupported.isEmpty())
		showFileError(NppUiLanguage::message("FileInaccessibleUserSession", "title"), NppUiLanguage::port("session.files-missing"), unsupported.join('\n'));
}

QMenu *PreviewWindow::pluginsMenuFor(const QString &path)
{
	_macroMenu = _menus.macroMenu();
	QMenu *root = _menus.pluginsMenu();
	if (!root || path.isEmpty())
		return nullptr;
	for (QAction *action : root->actions())
		if (action->menu() && action->text() == path)
			return action->menu();
	return root->addMenu(path);
}

namespace {

// The preview runs one window per process, so the host callbacks may use this single
// instance pointer. A multi-window design would pass the window through the user pointer.
PreviewWindow *pluginWindow = nullptr;

intptr_t hostScintilla(unsigned int message, uintptr_t wParam, intptr_t lParam)
{
	return pluginWindow ? pluginWindow->pluginScintilla(message, wParam, lParam) : 0;
}

void hostAddCommand(void *user, const char *menuPath, const char *title, const char *shortcut,
	void (*callback)(void *), void *callbackData)
{
	auto *window = static_cast<PreviewWindow *>(user);
	QMenu *menu = window->pluginsMenuFor(QString::fromUtf8(menuPath ? menuPath : ""));
	if (!menu || !callback)
		return;
	window->addPluginCommand(menu, QString::fromUtf8(title ? title : ""), QString::fromUtf8(shortcut ? shortcut : ""), callback, callbackData);
}

void hostMessageBox(void *user, int warning, const char *title, const char *text)
{
	auto *window = static_cast<PreviewWindow *>(user);
	// Non-modal on purpose: plugin commands must return to the event loop.
	auto *box = new QMessageBox(warning ? QMessageBox::Warning : QMessageBox::Information,
		QString::fromUtf8(title ? title : ""), QString::fromUtf8(text ? text : ""), QMessageBox::Ok, window);
	box->setAttribute(Qt::WA_DeleteOnClose);
	box->setObjectName(QStringLiteral("pluginMessage"));
	box->show();
}

void hostStatusMessage(void *user, const char *text)
{
	auto *window = static_cast<PreviewWindow *>(user);
	window->statusBar()->showMessage(QString::fromUtf8(text ? text : ""), 10000);
}

intptr_t hostDocumentText(void *user, char *buffer, intptr_t capacity)
{
	return static_cast<PreviewWindow *>(user)->pluginDocumentText(buffer, capacity);
}

void hostReplaceDocument(void *user, const char *text, intptr_t length)
{
	static_cast<PreviewWindow *>(user)->pluginReplaceDocument(text, length);
}

} // namespace

void PreviewWindow::addPluginCommand(QMenu *menu, const QString &title, const QString &shortcut,
	void (*callback)(void *), void *callbackData)
{
	auto *action = menu->addAction(title);
	PluginCommandInfo info;
	info.moduleName = _loadingPluginModule;
	info.internalID = _loadingPluginCommandIndex++;
	info.title = title;
	info.defaultShortcut = shortcut;
	info.action = action;
	const QString overrideKey = info.moduleName.toLower() + u'\n' + QString::number(info.internalID);
	if (_pluginXmlOverrides.contains(overrideKey))
	{
		const QKeySequence sequence = _pluginXmlOverrides.value(overrideKey).sequence();
		action->setShortcuts(sequence.isEmpty() ? QList<QKeySequence>() : QList<QKeySequence>{sequence});
	}
	else if (!shortcut.isEmpty())
		action->setShortcut(QKeySequence(shortcut));
	QObject::connect(action, &QAction::triggered, action, [callback, callbackData]() { callback(callbackData); });
	_pluginCommands.append(info);
}

intptr_t PreviewWindow::pluginScintilla(unsigned int message, uintptr_t wParam, intptr_t lParam)
{
	if (auto *page = currentDocument())
		return page->send(message, wParam, lParam);
	return 0;
}

intptr_t PreviewWindow::pluginDocumentText(char *buffer, intptr_t capacity)
{
	auto *page = currentDocument();
	if (!page)
		return 0;
	const intptr_t length = page->send(SCI_GETLENGTH, 0, 0);
	if (!buffer || capacity < length + 1)
		return length + 1;
	page->send(SCI_GETTEXT, length + 1, reinterpret_cast<intptr_t>(buffer));
	return length + 1;
}

void PreviewWindow::pluginReplaceDocument(const char *text, intptr_t length)
{
	auto *page = currentDocument();
	if (!page || !text || length < 0)
		return;
	const intptr_t size = page->send(SCI_GETLENGTH, 0, 0);
	// Unlike upstream SCI_SETTEXT this stays one undoable action, so every plugin edit
	// can be reverted with a single Undo - matching the Notepad++ experience.
	page->send(SCI_SETTARGETRANGE, 0, size);
	page->send(SCI_REPLACETARGET, length, reinterpret_cast<intptr_t>(text));
	page->send(SCI_SETCURRENTPOS, 0, 0);
	page->send(SCI_SETANCHOR, 0, 0);
}

QString PreviewWindow::userPluginsDirectory() const
{
	return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/plugins");
}

void PreviewWindow::openPluginsFolder()
{
	const QString directory = userPluginsDirectory();
	const auto failed = [this, directory] {
		showFileError(NppUiLanguage::commandCaption(IDM_SETTING_OPENPLUGINSDIR), NppUiLanguage::port("file.folder-open-failed"), directory);
	};
	if (directory.isEmpty() || !QDir().mkpath(directory))
	{
		failed();
		return;
	}
	NppDesktopFolders::openFolder(directory, this, failed);
}

void PreviewWindow::loadPlugins()
{
	pluginWindow = this;
	QMenu *root = _menus.pluginsMenu();
	if (!root)
		return;
	root->addSeparator();
	// The interface table must outlive this function: plugins keep the pointer.
	static NppPluginHostV1 host{hostScintilla, hostAddCommand, hostMessageBox, hostStatusMessage, hostDocumentText, hostReplaceDocument};
	// Plugins are loaded from two roots, like Notepad++ ships some plugins next to the
	// executable and installs others per user: the user config plugins directory plus
	// the plugins directory beside the binary (the preview build drops modules there).
	QStringList roots{userPluginsDirectory(),
		QCoreApplication::applicationDirPath() + QStringLiteral("/plugins")};
	QSet<QString> loaded;
	for (const QString &base : roots)
	for (const QFileInfo &entry : QDir(base).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
		if (loaded.contains(entry.fileName()))
			continue;
		const QString module = entry.absoluteFilePath() + QLatin1Char('/') + entry.fileName() + QStringLiteral(".so");
		if (!QFile::exists(module))
			continue;
		void *handle = dlopen(module.toUtf8().constData(), RTLD_NOW | RTLD_LOCAL);
		if (!handle) {
			statusBar()->showMessage(QStringLiteral("Plugin %1: %2").arg(entry.fileName(), QString::fromUtf8(dlerror())), 10000);
			continue;
		}
		auto entryPoint = reinterpret_cast<NppPluginEntry>(dlsym(handle, "nppPluginEntry"));
		_loadingPluginModule = entry.fileName();
		_loadingPluginCommandIndex = 0;
		const int entryResult = entryPoint ? entryPoint(&host, this) : -1;
		_loadingPluginModule.clear();
		_loadingPluginCommandIndex = 0;
		if (!entryPoint || entryResult != 0) {
			dlclose(handle);
			continue;
		}
		_pluginModules.append({module, handle});
		loaded.insert(entry.fileName());
	}
}

void PreviewWindow::finishStartup()
{
	loadPlugins();
	// Macros are startup data of the original (Parameters.cpp loads them with
	// the profile): the menu entries and their shortcuts must work without
	// touching the Run menu first.
	if (!_shortcutsLoadAttempted)
		loadUserCommands();
	if (_preferences.value(rememberSession, true).toBool() && NppNewDocument::settings(_preferences).addOnStartup)
		addDocument(Source::Untitled);
}

void PreviewWindow::resetScintillaCommands()
{
	_scintillaCommands.clear();
	for (const auto &def : NppShortcutMapper::defaultScintillaCommands())
	{
		ScintillaCommandState command;
		command.scintillaId = def.scintillaId;
		command.menuCmdId = def.menuCmdId;
		command.name = def.name;
		command.defaultKeys = def.defaultKeys;
		command.keys = def.defaultKeys;
		_scintillaCommands.append(command);
	}
}

void PreviewWindow::applyScintillaKeys(DocumentPage *page)
{
	if (!page)
		return;
	if (_scintillaCommands.isEmpty())
		resetScintillaCommands();
	page->send(SCI_CLEARALLCMDKEYS, 0, 0);
	// Notepad++ assigns in reverse order so the row closest to the top of the
	// mapper wins when several rows share the same physical key.
	for (int i = int(_scintillaCommands.size()) - 1; i >= 0; --i)
	{
		const auto &command = _scintillaCommands[i];
		for (const auto &key : command.keys)
			if (key.key)
				page->send(SCI_ASSIGNCMDKEY, NppShortcutMapper::scintillaKeyDefinition(key), command.scintillaId);
	}
}

void PreviewWindow::applyAllScintillaKeys()
{
	if (_scintillaCommands.isEmpty())
		resetScintillaCommands();
	for (auto *page : allPages())
		applyScintillaKeys(page);
	for (const auto &command : std::as_const(_scintillaCommands))
	{
		if (!command.menuCmdId || !_menus.command(command.menuCmdId)
			|| _internalXmlOverrideIds.contains(command.menuCmdId))
			continue;
		if (NppShortcutMapper::sameShortcutSet(command.keys, command.defaultKeys))
		{
			_menus.clearShortcutOverride(command.menuCmdId);
			continue;
		}
		QList<QKeySequence> sequences;
		for (const auto &key : command.keys)
			if (const QKeySequence sequence = key.sequence(); !sequence.isEmpty())
				sequences.append(sequence);
		_menus.setShortcutOverride(command.menuCmdId, sequences);
	}
}

void PreviewWindow::preparePage(DocumentPage &page)
{
	styleEditor(page);
	applyScintillaKeys(&page);
	page.volatileFindNext = _menus.command(IDM_SEARCH_VOLATILE_FINDNEXT);
	page.setMultiEditing(_preferences.value(multiSelectionKey, true).toBool(), _preferences.value(columnToMultiEditKey, true).toBool());
	page.send(SCI_SETADDITIONALSELECTIONTYPING, true);
	page.send(SCI_SETVIRTUALSPACEOPTIONS, SCVS_RECTANGULARSELECTION);
	page.send(SCI_SETMULTIPASTE, SC_MULTIPASTE_EACH);
	page.send(SCI_SETMOUSESELECTIONRECTANGULARSWITCH, true);
	page.send(SCI_SETUNDOSELECTIONHISTORY, SC_UNDO_SELECTION_HISTORY_ENABLED | SC_UNDO_SELECTION_HISTORY_SCROLL);
	NppBookmarks::install(page, qobject_cast<QMenu *>(_menus.command(IDM_SEARCH_TOGGLE_BOOKMARK)->parent()));
	NppHiddenLines::install(page);
	NppMark::configure(page);
	NppMarkStyles::configure(page);
	NppFolding::install(page);
	NppIncrementalFind::configureIndicator(page);
}

DocumentPage *PreviewWindow::clonePage(DocumentPage *source, DocumentTabs *target)
{
	if (auto *existing = peerIn(source, target))
	{
		activatePage(existing);
		return existing;
	}
	auto location = sessionFileInfo(source);
	auto *placeholder = singleEmptyDraft(target);
	auto clone = std::make_unique<DocumentPage>(target, source->doc);
	preparePage(*clone);
	clone->send(SCI_SETDOCPOINTER, 0, source->send(SCI_GETDOCPOINTER));
	// Text direction belongs to the shared document, like Buffer::isRTL of the
	// original — a clone in the other view inherits it.
	if (NppTextDirection::isRTL(*source))
		NppTextDirection::apply(*clone, true);
	clone->setLanguage(source->doc->language, true, true);
	auto *page = attachPage(std::move(clone), target);
	if (placeholder)
		removePage(placeholder);
	if (page->doc->unavailable)
		page->deferredView = location;
	else
		SessionView::restore(*page, location, false);
	target->setPinned(page, location.tabPinned);
	setTabColour(page, location.tabColourId);
	return page;
}

bool PreviewWindow::addDocument(Source source, const QString &path, DocumentPage *replaced, const SessionStore::Entry *entry, int requested, bool unavailable)
{
	auto page = std::make_unique<DocumentPage>(_tabs);
	page->doc->source = source;
	page->doc->path = path;
	if (source == Source::Untitled)
		page->doc->number = entry && entry->number > 0 ? entry->number : freeNumber(replaced);
	preparePage(*page);

	const auto defaults = NppNewDocument::settings(_preferences);
	const auto filename = source == Source::File ? QFile::encodeName(path) : QByteArray("");
	const auto *input = source == Source::Example ? nullptr : filename.constData();
	const bool recovered = entry && entry->dirty && entry->contents.has_value();
	const auto disk = NppFileStatus::inspect(path);
	page->doc->unavailable = unavailable && !recovered && disk.state != NppFileStatus::State::Present;
	if (recovered)
	{
		page->doc->diskStamp = entry->diskStamp;
		page->doc->acknowledgedChange = entry->acknowledgedChange;
	}
	if (entry)
		requested = entry->diskEncoding;
	else if (source == Source::Untitled)
		requested = defaults.encoding;
	const char *error;
	if (recovered)
		error = _restore(page.get(), entry->contents->constData(), entry->contents->size(), static_cast<Encoding>(entry->currentEncoding),
			entry->eolMode, source == Source::File ? filename.constData() : nullptr,
			reinterpret_cast<const unsigned char *>(entry->spellings.constData()), entry->spellings.size(), &page->doc->info);
	else if (page->doc->unavailable)
	{
		const int encoding = entry ? entry->savedEncoding : std::max(requested, 0);
		error = _restore(page.get(), "", 0, static_cast<Encoding>(encoding), entry ? entry->eolMode : defaults.eolMode,
			source == Source::File ? filename.constData() : nullptr, nullptr, 0, &page->doc->info);
		page->doc->diskEncoding = requested;
		if (entry)
			page->doc->diskStamp = entry->diskStamp;
	}
	else
		error = _load(page.get(), input, readOptions(requested, defaults), &page->doc->info);
	if (error)
	{
		showFileError(NppUiLanguage::message("OpenFileNoFolderError", "title"), NppUiLanguage::port(error), path);
		return false;
	}

	if (!recovered && !page->doc->unavailable && source == Source::File)
	{
		page->doc->rememberDecoder(requested);
		page->doc->recordDiskRevision(disk);
	}
	page->doc->ansiMode = source == Source::Untitled && !entry ? defaults.ansiMode : page->doc->info.detectedAnsi;
	const int language = source == Source::Untitled ? (entry ? entry->language : defaults.language)
		: source == Source::Example ? IDM_LANG_RUST : page->detectLanguage(path);
	if (!page->setLanguage(language))
		page->setLanguage(IDM_LANG_TEXT);
	page->doc->savedEncoding = recovered ? static_cast<Encoding>(entry->savedEncoding) : page->doc->info.encoding;
	if (entry)
	{
		page->doc->sessionId = entry->id;
		page->doc->tabRenamed = entry->tabRenamed;
		if (entry->contentNamed || entry->tabRenamed)
			page->doc->contentTitle = entry->filename;
		if (entry->ansiMode)
			page->doc->ansiMode = static_cast<int>(page->doc->info.encoding) == NppEncodings::systemAnsi();
		if (recovered)
		{
			page->doc->info.nonRoundtripEncoding = entry->nonRoundtripEncoding;
			page->doc->diskEncoding = requested;
			page->send(SCI_SETEOLMODE, entry->eolMode);
			// Snapshots written before the textDirty fix recorded this state as
			// dirty=yes/textDirty=no; the remaining dirty candidates are excluded
			// by equal encodings and an empty acknowledgement, so the combination
			// can only come from a Clear Change History revision and is recovered
			// as text-dirty exactly like an explicit entry->textDirty.
			const bool legacyClearedHistory = entry->dirty && !entry->textDirty
				&& entry->currentEncoding == entry->savedEncoding && entry->acknowledgedChange.isEmpty();
			if (entry->textDirty || legacyClearedHistory)
				page->send(SCI_SETUNDOSAVEPOINT, static_cast<uintptr_t>(-1));
		}
		if (entry->manualLanguage && page->setLanguage(entry->language))
			page->doc->manualLanguage = true;
	}
	auto *attached = attachPage(std::move(page), _tabs);
	setDiskReadOnly(attached, disk.readOnly);
	if (_monitorOnOpen && source == Source::File && !recovered && disk.state == NppFileStatus::State::Present)
		setMonitoring(attached, true);
	if (replaced)
		removePage(replaced);
	return true;
}

DocumentPage *PreviewWindow::attachPage(std::unique_ptr<DocumentPage> page, DocumentTabs *view)
{
	if (_syncZoom && !view->count() && otherView(view)->count())
		setViewZoom(view, _zoom[otherView(view) == _views[1]]);
	selectView(view);
	page->send(SCI_SETZOOM, _zoom[view == _views[1]]);
	// Change history lives in the Scintilla document, which the loader installs
	// after preparePage; enabling here — with content in place and an empty undo
	// buffer — is what actually creates the edition log. The option is sticky
	// per view, so clones only need the margin/indicator configuration.
	NppChangeHistory::configure(*page);
	_viewOptions->attach(*page);
	auto *editor = page.get();
	view->addTab(editor, editor->statusIcon(editor->isDirty()), editor->name().replace('&', "&&"));
	page.release(); // The tab widget now owns the editor.
	connect(editor, &ScintillaEditBase::destroyed, this, [this, editor] {
		_editorGone(reinterpret_cast<ptrdiff_t>(editor));
	});
	connect(editor, &ScintillaEditBase::modified, this, [this, editor](Scintilla::ModificationFlags flags,
		Scintilla::Position position, Scintilla::Position length) {
		if (editor->doc->refreshingMonitor)
			return;
		if (static_cast<int>(flags) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))
		{
			_track(editor->send(SCI_GETDOCPOINTER, 0, 0), reinterpret_cast<ptrdiff_t>(editor), position, length,
				(static_cast<int>(flags) & SC_MOD_INSERTTEXT) != 0, static_cast<unsigned>(flags));
			editor->doc->needsBackup = true;
			_sessionChanged = true;
			if (editor->doc->source == Source::Untitled && editor->send(SCI_LINEFROMPOSITION, position) == 0
				&& NppNewDocument::useContentAsTabName(_preferences))
				updateContentTitle(editor);
			for (size_t i = 0; i < _views.size(); ++i)
				if (_beginEnd[i].command && _views[i]->currentWidget() == editor)
					_beginEnd[i].modified(static_cast<int>(flags) & SC_MOD_INSERTTEXT, position, length);
		}
		else if (static_cast<int>(flags) & (SC_MOD_CHANGEMARKER | SC_MOD_CHANGEFOLD))
		{
			_sessionChanged = true;
			if ((static_cast<int>(flags) & SC_MOD_CHANGEFOLD) && editor == currentDocument())
				queueMapReload();
		}
	});
	connect(editor, &ScintillaEditBase::savePointChanged, this, [this, editor] {
		if (editor->doc->refreshingMonitor)
			return;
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
		_splitter->editorUpdated(*editor);
		if (editor == currentDocument())
		{
			updatePosition(editor);
			updateUndoActions(editor);
			queueMapSync();
			if (_functionList && !_functionList->isHidden())
				_functionList->markEntry();
		}
	});
	// SCN_MACRORECORD of the original: the notification is only emitted while
	// Scintilla records, and the string payload is copied here — the pointer is
	// valid exactly for the duration of the emission.
	connect(editor, &ScintillaEditBase::macroRecord, this, [this, editor](Scintilla::Message message, Scintilla::uptr_t wParam, Scintilla::sptr_t lParam) {
		if (!_recordingMacro || _playingBackMacro)
			return;
		const bool windowsEol = editor->send(SCI_GETEOLMODE) == SC_EOL_CRLF;
		NppMacro::recordStep(_macro, static_cast<int>(message), wParam, lParam, windowsEol);
	});
	connect(editor, &ScintillaEditBase::marginClicked, this, [this, editor](Scintilla::Position, Scintilla::KeyMod, int) {
		if (editor == currentDocument())
			queueMapReload();
	});
	connect(editor, &ScintillaEditBase::zoom, this, [this, editor](int zoom) {
		if (editor == currentDocument())
		{
			setViewZoom(_tabs, zoom);
			if (_syncZoom && otherView(_tabs)->count())
				setViewZoom(otherView(_tabs), zoom);
		}
	});
	editor->filesDropped = [this, editor](const QStringList &paths) {
		activatePage(editor);
		dropPaths(paths);
	};
	normalizeViews();
	activatePage(editor);
	updateCaption(editor, editor->isDirty());
	return editor;
}

void PreviewWindow::openFiles()
{
	const QString currentPath = currentDocument()->doc->path;
	const auto paths = QFileDialog::getOpenFileNames(this, NppUiLanguage::commandCaption(IDM_FILE_OPEN),
		currentPath.isEmpty() ? QString() : QFileInfo(currentPath).absolutePath());
	openPaths(paths);
}

void PreviewWindow::dropEvent(QDropEvent *event)
{
	const auto paths = acceptDroppedFiles(event);
	if (paths.isEmpty())
		return;
	for (auto *view : _views)
		if (view->isVisible() && view->rect().contains(view->mapFrom(this, event->position().toPoint())))
			selectView(view);
	dropPaths(paths);
}

void PreviewWindow::dropPaths(const QStringList &paths)
{
	QStringList directories;
	for (const auto &path : paths)
		if (QFileInfo(path).isDir())
			directories.append(path);
	if (directories.isEmpty() || _preferences.value(dropOpenFiles, false).toBool())
		openPaths(paths);
	else if (directories.size() == paths.size())
		openWorkspace(directories, false);
	else
	{
		QMessageBox warning(QMessageBox::Warning, NppUiLanguage::message("DroppingFolderAsProjectModeWarning", "title"),
			NppUiLanguage::message("DroppingFolderAsProjectModeWarning", "message"), QMessageBox::Ok, this);
		warning.setTextFormat(Qt::PlainText);
		warning.exec();
	}
}

bool PreviewWindow::isWorkspaceFile(const QString &path) const
{
	const auto extension = normalizedWorkspaceExtension(_preferences.value(workspaceFileExtension).toString());
	return !extension.isEmpty() && QFileInfo(path).suffix().compare(extension.mid(1), Qt::CaseInsensitive) == 0;
}

void PreviewWindow::openPaths(const QStringList &paths, bool monitorExisting)
{
	for (const auto &argument : paths)
	{
		const auto path = QFileInfo(argument).absoluteFilePath();
		if (QFileInfo(path).isFile() && isWorkspaceFile(path) && _projects[0])
		{
			_projects[0]->openWorkspace(path);
			_projects[0]->focusTree();
			continue;
		}
		if (QFileInfo(path).isDir())
		{
			QStringList pending{path}, files;
			while (!pending.isEmpty())
			{
				const QDir directory(pending.takeLast());
				const auto entries = directory.entryInfoList(QDir::Dirs | QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
				for (const auto &entry : entries)
				{
					if (entry.isFile())
						files.append(entry.absoluteFilePath());
					else if (entry.isDir() && !entry.isHidden() && !entry.isSymLink())
						pending.append(entry.absoluteFilePath());
				}
			}
			if (files.size() > 200)
			{
				auto message = NppUiLanguage::message("NbFileToOpenImportantWarning", "message");
				QMessageBox question(QMessageBox::Question, NppUiLanguage::message("NbFileToOpenImportantWarning", "title"),
					message.replace("$INT_REPLACE$", QString::number(files.size())), QMessageBox::Yes | QMessageBox::No, this);
				if (!confirmFileChange(question, QMessageBox::Yes))
					continue;
			}
			openPaths(files, monitorExisting);
			continue;
		}
		_recentFiles->opened(path);
		if (auto *existing = findFile(path))
		{
			activatePage(existing);
			if (monitorExisting && !existing->doc->monitoring)
				startMonitoring(existing);
		}
		else
		{
			addDocument(Source::File, path, singleEmptyDraft(_tabs));
		}
	}
}

void PreviewWindow::reloadFile()
{
	auto *page = currentDocument();
	refreshDiskActions();
	if (page->doc->source != Source::File || (page->doc->unavailable && !page->doc->availableForReload))
		return;
	if (page->isDirty())
	{
		QMessageBox dialog(QMessageBox::Question, NppUiLanguage::message("DocReloadWarning", "title"),
			NppUiLanguage::message("DocReloadWarning", "message"), QMessageBox::Yes | QMessageBox::No, this);
		if (!confirmFileChange(dialog))
			return;
	}
	reloadDocument(page, NppFileStatus::inspect(page->doc->path), ReloadMode::KeepPosition);
}

void PreviewWindow::toggleMonitoring()
{
	auto *page = currentDocument();
	if (page->doc->monitoring)
		setMonitoring(page, false);
	else
		startMonitoring(page);
}

void PreviewWindow::startMonitoring(DocumentPage *page)
{
	if (page->doc->unavailable)
		return;
	const auto disk = NppFileStatus::inspect(page->doc->path);
	if (disk.state == NppFileStatus::State::Present && !page->isDirty())
	{
		setDiskReadOnly(page, disk.readOnly);
		setMonitoring(page, true);
		return;
	}
	updateReadOnlyActions(page); // QAction toggles before delivering triggered().
	const char *key = disk.state == NppFileStatus::State::Present ? "DocTooDirtyToMonitor" : "DocNoExistToMonitor";
	QMessageBox::information(this, NppUiLanguage::message(key, "title"), NppUiLanguage::message(key, "message"));
}

void PreviewWindow::setMonitoring(DocumentPage *page, bool enabled)
{
	auto &monitor = page->doc->monitoring;
	if (bool(monitor) == enabled)
		return;
	if (enabled)
	{
		monitor = new LogMonitor(page->doc->path, page);
		connect(monitor, &QTimer::timeout, page, [this, page] { pollMonitor(page); });
		monitor->start();
	}
	else
	{
		showMonitorError(page, nullptr);
		monitor->stop();
		monitor->deleteLater();
		monitor = nullptr;
	}
	page->doc->userReadOnly = false;
	applyReadOnly(page);
	queueSnapshot();
}

bool PreviewWindow::visibleInView(DocumentPage *page) const
{
	return std::any_of(_views.begin(), _views.end(), [page](DocumentTabs *view) {
		const auto *current = static_cast<DocumentPage *>(view->currentWidget());
		return current && current->doc == page->doc;
	});
}

void PreviewWindow::showMonitorError(DocumentPage *page, const char *error)
{
	auto &previous = page->doc->monitoring->lastError;
	const QString message = error ? NppUiLanguage::port(error) : QString();
	if (auto *active = currentDocument(); active && active->doc == page->doc)
	{
		if (!message.isEmpty())
			statusBar()->showMessage(message);
		else if (!previous.isEmpty() && statusBar()->currentMessage() == previous)
			statusBar()->clearMessage();
	}
	previous = message;
}

struct MonitorUpdate
{
	NppFileStatus::Observation disk;
	QString knownStamp;
	std::shared_ptr<void> prepared;
	const char *error = nullptr;
};

MonitorUpdate readMonitoredFile(FileLoader loader, const QString &path, QString knownStamp, const QString &failedStamp, bool visible, FileReadOptions options)
{
	using namespace NppFileStatus;
	MonitorUpdate update{inspect(path), std::move(knownStamp), {}, nullptr};
	auto &disk = update.disk;
	if (!visible || disk.state != State::Present || disk.stamp == failedStamp || matchesRevision(path, disk, update.knownStamp))
		return update;
	void *data = nullptr;
	const FileIdentity identity{disk.stamp.section(':', 0, 0).toULongLong(), disk.stamp.section(':', 1, 1).toULongLong()};
	update.error = loader.prepare(QFile::encodeName(path).constData(), &identity, nullptr, options, &data);
	if (data)
		update.prepared = std::shared_ptr<void>(data, loader.release);
	auto after = inspect(path);
	if (after.stamp != disk.stamp)
	{
		// Publish a snapshot of a growing inode even if more lines arrived during the read.
		// A truncation, removal or replacement must be checked again on its own revision.
		const bool grew = after.state == State::Present && after.stamp.section(':', 0, 1) == disk.stamp.section(':', 0, 1)
			&& after.stamp.section(':', 2, 2).toULongLong() > disk.stamp.section(':', 2, 2).toULongLong();
		if (!grew)
			return {std::move(after), std::move(update.knownStamp), {}, nullptr};
	}
	return update;
}

void PreviewWindow::pollMonitor(DocumentPage *page)
{
	auto *monitor = page->doc->monitoring;
	if (_restoring || !monitor || monitor->pending)
		return;
	monitor->pending = true;
	const auto path = page->doc->path;
	const auto baseline = page->doc->diskStamp;
	auto *job = new QFutureWatcher<MonitorUpdate>(monitor);
	connect(job, &QFutureWatcher<MonitorUpdate>::finished, monitor, [this, job, monitor, page, baseline, generation = monitor->generation] {
		job->deleteLater();
		if (page->doc->monitoring != monitor || monitor->generation != generation)
			return;
		monitor->pending = false;
		if (page->doc->diskStamp != baseline)
			return;
		const auto update = job->result();
		const auto &disk = update.disk;
		if (monitor->nameRemoved(disk) || disk.state == NppFileStatus::State::Missing || page->isDirty())
		{
			setMonitoring(page, false);
			if (disk.state != NppFileStatus::State::Inaccessible)
				setDiskReadOnly(page, disk.readOnly);
			return;
		}
		if (disk.state != NppFileStatus::State::Present)
			return;
		setDiskReadOnly(page, disk.readOnly);
		page->doc->diskStamp = update.knownStamp;
		if (!visibleInView(page))
			return;
		if (update.error)
		{
			// An incomplete character can become decodable on the next write.
			if (qstrcmp(update.error, "io.invalid-utf8") == 0 || qstrcmp(update.error, "io.invalid-utf16") == 0
				|| qstrcmp(update.error, "io.invalid-codepage") == 0)
				monitor->failedStamp = disk.stamp;
			showMonitorError(page, update.error);
		}
		else if (update.prepared && reloadDocument(page, disk, ReloadMode::Monitor, update.prepared.get()))
			monitor->failedStamp.clear();
	});
	const int requested = page->doc->diskEncoding < 0 ? -2 : page->doc->diskEncoding;
	job->setFuture(QtConcurrent::run(readMonitoredFile, _fileLoader, path, baseline, monitor->failedStamp, visibleInView(page),
		readOptions(requested, NppNewDocument::settings(_preferences))));
}

bool PreviewWindow::reloadDocument(DocumentPage *page, const NppFileStatus::Observation &disk, ReloadMode mode, const void *prepared, std::optional<int> requested)
{
	const QScopedValueRollback updating(page->doc->refreshingMonitor, mode == ReloadMode::Monitor);
	const auto oldDocument = page->send(SCI_GETDOCPOINTER);
	QList<std::pair<DocumentPage *, NppSession::File>> positions;
	for (auto *view : _views)
		if (auto *peer = peerIn(page, view))
			positions.append({peer, sessionFileInfo(peer)});
	const auto path = QFile::encodeName(page->doc->path);
	const int decoder = requested.value_or(page->doc->diskEncoding);
	const char *error = prepared ? _fileLoader.install(page, prepared, &page->doc->info, true)
		: _load(page, path.constData(), readOptions(decoder, NppNewDocument::settings(_preferences)), &page->doc->info);
	if (error)
	{
		if (mode != ReloadMode::Monitor)
			showFileError(NppUiLanguage::message("OpenFileNoFolderError", "title"), NppUiLanguage::port(error), page->doc->path);
		else
			showMonitorError(page, error);
		return false;
	}
	const bool returned = page->doc->unavailable;
	page->doc->unavailable = false;
	page->doc->availableForReload = false;
	page->doc->declinedReturn.clear();
	page->doc->savedEncoding = page->doc->info.encoding;
	page->doc->rememberDecoder(decoder);
	page->doc->ansiMode = page->doc->info.detectedAnsi
		|| (page->doc->ansiMode && static_cast<int>(page->doc->info.encoding) == NppEncodings::systemAnsi());
	page->doc->recordDiskRevision(disk);
	const auto newDocument = page->send(SCI_GETDOCPOINTER);
	const bool replaced = newDocument != oldDocument;
	if (replaced)
		for (const auto &[peer, location] : positions)
			if (peer != page)
				peer->send(SCI_SETDOCPOINTER, 0, newDocument);
	setDocumentLanguage(page, page->doc->manualLanguage ? page->doc->language : page->detectLanguage(page->doc->path), replaced);
	// A reload reinstalls the Scintilla document, dropping its edition log;
	// re-enable change history on the fresh document (idempotent when kept).
	NppChangeHistory::configure(*page);
	if (replaced || returned)
		for (const auto &[peer, location] : positions)
		{
			peer->deferredView.reset();
			_viewOptions->attach(*peer);
			SessionView::restore(*peer, location, peer == page);
		}
	setDiskReadOnly(page, disk.readOnly);
	if (!returned && mode != ReloadMode::KeepPosition)
		for (auto *view : _views)
			if (auto *visible = static_cast<DocumentPage *>(view->currentWidget()); visible && visible->doc == page->doc)
			{
				visible->send(SCI_DOCUMENTEND);
				if (mode != ReloadMode::Monitor)
					break;
			}
	updateCaption(page, false);
	if (auto *active = currentDocument(); active && active->doc == page->doc)
		updateActiveInfo(active);
	else
		updateSaveActions();
	if (mode != ReloadMode::Monitor)
	{
		_retirePrevious = true;
		periodicSnapshot();
		statusBar()->showMessage(NppUiLanguage::port("file.reloaded"));
	}
	else
		showMonitorError(page, nullptr);
	return true;
}

void PreviewWindow::refreshDiskActions(bool recheckViewer)
{
	auto *page = currentDocument();
	const auto path = page && page->doc->source == Source::File ? page->doc->path : QString();
	const QFileInfo file(path);
	const bool exists = !path.isEmpty() && file.isFile();
	_menus.command(IDM_FILE_DELETE)->setEnabled(exists || (!path.isEmpty() && file.isSymLink() && !file.isDir()));
	for (int command : {IDM_FILE_OPEN_FOLDER, IDM_FILE_OPEN_CMD, IDM_FILE_OPEN_POWERSHELL, IDM_FILE_CONTAININGFOLDERASWORKSPACE})
		_menus.command(command)->setEnabled(exists);
	const auto viewerPath = exists ? path : QString();
	if (recheckViewer || viewerPath != _viewerPath)
	{
		_viewerPath = viewerPath;
		_menus.command(IDM_FILE_OPEN_DEFAULT_VIEWER)->setEnabled(exists && NppDefaultViewer::available(path));
	}
	const QString previous = _absentDirectory.directories().value(0);
	QString directory;
	if (page && page->doc->unavailable)
	{
		// Watch an accessible ancestor until the original directory can be watched again.
		directory = QFileInfo(page->doc->path).absolutePath();
		while (directory != previous)
		{
			const QFileInfo candidate(directory);
			if (candidate.isDir() && candidate.isReadable() && _absentDirectory.addPath(directory))
				break;
			const QString above = candidate.absolutePath();
			if (above == directory)
			{
				directory.clear();
				break;
			}
			directory = above;
		}
		page->doc->availableForReload = NppFileStatus::inspect(page->doc->path).state == NppFileStatus::State::Present;
		if (!page->doc->availableForReload)
			page->doc->declinedReturn.clear();
		_menus.command(IDM_FILE_RELOAD)->setEnabled(page->doc->availableForReload);
	}
	if (!previous.isEmpty() && directory != previous)
		_absentDirectory.removePath(previous);
}

void PreviewWindow::queueFileCheck(bool applicationActivated)
{
	if (_restoring || _checkingFiles)
		return;
	_applicationActivated |= applicationActivated;
	if (_fileCheckQueued)
		return;
	_fileCheckQueued = true;
	QTimer::singleShot(0, this, [this] {
		_fileCheckQueued = false;
		const bool activated = std::exchange(_applicationActivated, false);
		if (activated)
			refreshDiskActions();
		const auto scope = NppFileDetection::scope(_preferences);
		if (_restoring || _checkingFiles || !isVisible() || scope == NppFileDetection::Scope::Disabled ||
			(!activated && scope == NppFileDetection::Scope::All))
			return;
		if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
		{
			connect(dialog, &QDialog::finished, this, [this, activated] { queueFileCheck(activated); }, Qt::SingleShotConnection);
			return;
		}
		QList<QPointer<DocumentPage>> pending;
		if (scope == NppFileDetection::Scope::All)
			for (auto *page : uniqueDocuments(_tabs))
				pending.append(page);
		else
		{
			auto *page = currentDocument();
			pending.append(page);
			auto *other = static_cast<DocumentPage *>(otherView(_tabs)->currentWidget());
			if (activated && other && (!page || other->doc != page->doc))
				pending.append(other);
		}
		_checkingFiles = true;
		for (const auto &page : pending)
			if (page && tabsFor(page) && page->doc->source == Source::File)
				checkDocument(page);
		_checkingFiles = false;
	});
}

void PreviewWindow::checkDocument(DocumentPage *page)
{
	using namespace NppFileStatus;
	if (page->doc->monitoring)
		return;
	const auto &path = page->doc->path;
	auto disk = inspect(path);
	if (page->doc->unavailable)
	{
		page->doc->availableForReload = disk.state == State::Present;
		if (auto *active = currentDocument(); active && active->doc == page->doc)
			updateSaveActions();
		if (disk.state != State::Present)
		{
			page->doc->declinedReturn.clear();
			return;
		}
	}
	if (disk.state == State::Inaccessible)
		return;
	setDiskReadOnly(page, disk.readOnly);
	const bool missing = disk.state == State::Missing;
	auto &acknowledged = page->doc->acknowledgedChange;
	auto &savedRevision = acknowledged.isEmpty() ? page->doc->diskStamp : acknowledged;
	auto &known = page->doc->unavailable ? page->doc->declinedReturn : savedRevision;
	if (matchesRevision(path, disk, known))
		return;
	bool accept = true;
	QString observed;
	if (missing || page->isDirty() || !NppFileDetection::silent(_preferences))
	{
		observed = revision(path, disk);
		activatePage(page);
		const bool dirty = page->isDirty();
		const char *key = missing ? "DoCloseOrNot" : dirty ? "DoReloadOrNotAndLooseChange" : "DoReloadOrNot";
		const auto message = NppUiLanguage::message(key, "message").replace("$STR_REPLACE$", path);
		QMessageBox dialog(dirty && !missing ? QMessageBox::Warning : QMessageBox::Question,
			NppUiLanguage::message(key, "title"), message, QMessageBox::Yes | QMessageBox::No, this);
		accept = confirmFileChange(dialog, dirty && !missing ? QMessageBox::No : QMessageBox::Yes,
			missing ? QMessageBox::Yes : QMessageBox::No);
		disk = inspect(path);
		if (!matchesRevision(path, disk, observed))
		{
			QTimer::singleShot(0, this, [this] { queueFileCheck(true); });
			return;
		}
		setDiskReadOnly(page, disk.readOnly);
		if (missing && !accept && dialog.clickedButton() == dialog.button(QMessageBox::No))
		{
			if (auto *peer = peerIn(page, otherView(tabsFor(page))))
				removePage(peer);
			removePage(page);
			normalizeViews();
			activatePage(currentDocument());
			QTimer::singleShot(0, this, [this] { queueFileCheck(); });
			return;
		}
	}
	const auto mode = NppFileDetection::goToEnd(_preferences) ? ReloadMode::GoToEnd : ReloadMode::KeepPosition;
	if (!missing && accept && reloadDocument(page, disk, mode))
		return;
	// Retain the editor contents (and undo history), including when decoding the new file failed.
	if (page->doc->unavailable)
	{
		page->doc->declinedReturn = observed.isEmpty() ? revision(path, disk) : observed;
		return;
	}
	page->doc->acknowledgedChange = observed.isEmpty() ? revision(path, disk) : observed;
	page->doc->needsBackup = true;
	updateCaption(page, true);
	updateSaveActions();
	queueSnapshot();
}

void PreviewWindow::updateSaveActions()
{
	const auto *current = currentDocument();
	const bool available = current && !current->doc->unavailable;
	_menus.command(IDM_FILE_RELOAD)->setEnabled(current && current->doc->source == Source::File && (available || current->doc->availableForReload));
	for (int id : {IDM_FILE_SAVEAS, IDM_FILE_SAVECOPYAS, IDM_FILE_RENAME})
		_menus.command(id)->setEnabled(available);
	bool dirty = current && current->isDirty();
	_saveAction->setEnabled(dirty);
	if (!dirty)
		for (auto *page : uniqueDocuments())
			if ((dirty = page->isDirty()))
				break;
	_saveAllAction->setEnabled(dirty);
	// The dirty/untitled boundaries of the instance-transfer and browser
	// commands live in updateReadOnlyActions; a save-point flip is exactly
	// the moment they can change (Notepad_plus.cpp checkDocState).
	if (current)
		updateReadOnlyActions(const_cast<DocumentPage *>(current));
}

QWidget *PreviewWindow::multiEditingPage(QWidget *parent)
{
	auto *page = new QWidget(parent);
	auto *layout = new QVBoxLayout(page);
	const auto caption = [](int id) { return NppUiLanguage::dialog("Preference/Scintillas2", id); };
	auto *group = new QGroupBox(caption(IDC_GB_STATIC_MULTIEDITING), page);
	auto *options = new QGridLayout(group);
	auto *multi = new QCheckBox(caption(IDC_CHECK_MULTISELECTION), group);
	auto *column = new QCheckBox(caption(IDC_CHECK_COLUMN2MULTIEDITING), group);
	multi->setObjectName("multiEdit");
	column->setObjectName("columnToMultiEdit");
	multi->setChecked(_preferences.value(multiSelectionKey, true).toBool());
	column->setEnabled(multi->isChecked());
	column->setChecked(multi->isChecked() && _preferences.value(columnToMultiEditKey, true).toBool());
	options->setColumnMinimumWidth(0, 16);
	options->addWidget(multi, 0, 0, 1, 2);
	options->addWidget(column, 1, 1);
	layout->addWidget(group);
	layout->addStretch();

	auto update = [this, multi, column] {
		const bool enabled = multi->isChecked();
		column->setEnabled(enabled);
		if (!enabled)
		{
			const QSignalBlocker blocker(column);
			column->setChecked(false);
		}
		_preferences.setValue(multiSelectionKey, enabled);
		_preferences.setValue(columnToMultiEditKey, column->isChecked());
		for (auto *editor : allPages())
			editor->setMultiEditing(enabled, column->isChecked());
	};
	connect(multi, &QCheckBox::toggled, page, update);
	connect(column, &QCheckBox::toggled, page, update);
	return page;
}

void PreviewWindow::addPreferencesMenu()
{
	onCommand(IDM_SETTING_PREFERENCE, [this] {
		QDialog dialog(this);
		dialog.setWindowTitle(NppUiLanguage::attribute("Preference", "title", "Preferences"));
		auto *layout = new QGridLayout(&dialog);
		auto *categories = new QListWidget(&dialog);
		for (const char *section : {"Preference/Global", "Preference/Tabbar", "Preference/Scintillas2", "Preference/NewDoc", "Preference/DefaultDir", "Preference/Highlighting",
			"Preference/Searching", "Preference/Backup", "Preference/MultiInstance", "Preference/Print", "Preference/AutoCompletion", "Preference/SearchEngine", "Preference/MISC"})
			categories->addItem(NppUiLanguage::attribute(section, "title"));
		categories->setMaximumWidth(190);
		layout->addWidget(categories, 0, 0);
		auto *pages = new QStackedWidget(&dialog);
		layout->addWidget(pages, 0, 1);
		auto *general = new QWidget(pages);
		auto *generalLayout = new QVBoxLayout(general);
		auto *languageLabel = new QLabel(NppUiLanguage::dialog("Preference/Global", IDC_LOCALIZATION_GB_STATIC), general);
		auto *languages = new QComboBox(general);
		languages->setObjectName("uiLanguage");
		languages->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		languages->setMinimumContentsLength(24);
		languageLabel->setBuddy(languages);
		languages->addItem(NppUiLanguage::port("preferences.system-language"), QString());
		const auto &catalog = NppUiLanguage::catalog();
		for (auto it = catalog.languages.begin(); it != catalog.languages.end(); ++it)
			languages->addItem(it.value().toObject().value("name").toString(), it.key());
		languages->setCurrentIndex(qMax(0, languages->findData(_preferences.value(NppUiLanguage::setting, QString()))));
		generalLayout->addWidget(languageLabel);
		generalLayout->addWidget(languages);
		auto *restart = new QLabel(NppUiLanguage::port("preferences.language-restart"), general);
		restart->setWordWrap(true);
		generalLayout->addWidget(restart);
		generalLayout->addStretch();
		connect(languages, &QComboBox::currentIndexChanged, general, [this, languages] {
			_preferences.setValue(NppUiLanguage::setting, languages->currentData().toString());
		});
		pages->addWidget(general);
		pages->addWidget(_tabPreferences->page(pages));
		pages->addWidget(multiEditingPage(pages));
		pages->addWidget(NppNewDocument::page(pages, _preferences));
		auto *directory = new QWidget(pages);
		auto *directoryLayout = new QVBoxLayout(directory);
		auto *openDropped = new QCheckBox(NppUiLanguage::dialog("Preference/DefaultDir", IDC_OPENSAVEDIR_CHECK_DROPFOLDEROPENFILES), directory);
		openDropped->setChecked(_preferences.value(dropOpenFiles, false).toBool());
		connect(openDropped, &QCheckBox::toggled, &dialog, [this](bool checked) { _preferences.setValue(dropOpenFiles, checked); });
		directoryLayout->addWidget(openDropped);
		directoryLayout->addStretch();
		pages->addWidget(directory);
		pages->addWidget(NppMarkStyles::preferencesPage(pages, _preferences));
		const auto backupLabel = [](int id) { return NppUiLanguage::dialog("Preference/Backup", id); };
		auto *searching = new QWidget(pages);
		auto *searchOptions = new QVBoxLayout(searching);
		for (const auto &[id, key] : {std::pair{IDC_CHECK_FINDDLG_ALWAYS_VISIBLE, keepFindDialog},
			std::pair{IDC_CHECK_FILL_DIR_FIELD_FROM_ACTIVE_DOC, "Search/fillDirFieldFromActiveDoc"},
			std::pair{IDC_CHECK_FIF_IGNOREOPENEDFILES, preferSearchDisk}})
		{
			auto *choice = new QCheckBox(NppUiLanguage::dialog("Preference/Searching", id), searching);
			choice->setChecked(_preferences.value(key, false).toBool());
			searchOptions->addWidget(choice);
			connect(choice, &QCheckBox::toggled, this, [this, key](bool enabled) { _preferences.setValue(key, enabled); });
		}
		searchOptions->addStretch();
		pages->addWidget(searching);
		auto *backup = new QGroupBox(backupLabel(IDC_BACKUPDIR_RESTORESESSION_GRP_STATIC), pages);
		auto *options = new QVBoxLayout(backup);
		auto *remember = new QCheckBox(backupLabel(IDC_CHECK_REMEMBERSESSION), backup);
		auto *periodic = new QCheckBox(backupLabel(IDC_BACKUPDIR_RESTORESESSION_CHECK), backup);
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
		intervalRow->addWidget(new QLabel(backupLabel(IDD_BACKUPDIR_RESTORESESSION_STATIC1), backup));
		intervalRow->addWidget(seconds);
		intervalRow->addWidget(new QLabel(backupLabel(IDD_BACKUPDIR_RESTORESESSION_STATIC2), backup));
		intervalRow->addStretch();
		options->addLayout(intervalRow);
		auto *pathRow = new QHBoxLayout;
		pathRow->addWidget(new QLabel(backupLabel(IDD_BACKUPDIR_RESTORESESSION_PATHLABEL_STATIC), backup));
		auto *path = new QLineEdit(sessionDirectory(), backup);
		path->setReadOnly(true);
		path->setEnabled(seconds->isEnabled());
		path->setToolTip(path->text());
		pathRow->addWidget(path);
		options->addLayout(pathRow);
		options->addWidget(NppAbsentFiles::checkBox(backup, _preferences));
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
		auto *instances = new QWidget(pages);
		auto *instanceLayout = new QVBoxLayout(instances);
		const auto panelLabel = [](int id) { return NppUiLanguage::dialog("Preference/MultiInstance", id); };
		auto *panels = new QGroupBox(panelLabel(IDC_PANEL_IGNORESESSION_GB_STATIC), instances);
		auto *panelLayout = new QVBoxLayout(panels);
		auto *description = new QLabel(panelLabel(IDD_STATIC_PANELSTATE_DESCRIPTION), panels);
		description->setWordWrap(true);
		panelLayout->addWidget(description);
		for (const auto &[id, key] : {std::pair{IDC_CHECK_CLIPBOARDHISTORY, keepClipboardHistory}, std::pair{IDC_CHECK_DOCLIST, keepDocumentList},
			std::pair{IDC_CHECK_FILEBROWSER, keepFolderWorkspace}, std::pair{IDC_CHECK_PROJECTPANEL, keepProjectPanels},
			std::pair{IDC_CHECK_CHARPANEL, keepCharacterPanel},
			std::pair{IDC_CHECK_DOCMAP, keepDocumentMap},
			std::pair{IDC_CHECK_FUNCLIST, keepFunctionList}})
		{
			auto *box = new QCheckBox(panelLabel(id), panels);
			box->setChecked(_preferences.value(key, false).toBool());
			connect(box, &QCheckBox::toggled, &dialog, [this, key](bool checked) { _preferences.setValue(key, checked); });
			panelLayout->addWidget(box);
		}
		instanceLayout->addWidget(panels);
		auto *dateBox = new QGroupBox(panelLabel(IDC_DATETIMEFORMAT_GB_STATIC), instances);
		auto *dateLayout = new QVBoxLayout(dateBox);
		auto *reverseOrder = new QCheckBox(panelLabel(IDD_DATETIMEFORMAT_REVERSEORDER_CHECK), dateBox);
		reverseOrder->setObjectName(QStringLiteral("dateTimeReverse"));
		reverseOrder->setChecked(_preferences.value(NppEditExtras::reverseOrderKey(), false).toBool());
		connect(reverseOrder, &QCheckBox::toggled, &dialog, [this](bool on) { _preferences.setValue(NppEditExtras::reverseOrderKey(), on); });
		dateLayout->addWidget(reverseOrder);
		// Format examples pair fixed patterns with sample outputs exactly as the
		// original dialog resource shows them; upstream ships these unlocalized
		// in every language, so the port keeps the verbatim resource strings.
		auto *examplesRow = new QHBoxLayout;
		auto *exampleFormats = new QLabel(QStringLiteral("yyyy-MM-dd HH:mm:ss\nH:m d/M/yyyy\nMMM d, yyyy  tt h:m"), dateBox);
		exampleFormats->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		auto *exampleOutputs = new QLabel(QStringLiteral("1985-10-26 16:24:42\n16:24 26/10/1985\nOct 26, 1985  PM 4:24"), dateBox);
		examplesRow->addStretch();
		examplesRow->addWidget(exampleFormats);
		examplesRow->addSpacing(12);
		examplesRow->addWidget(exampleOutputs);
		examplesRow->addStretch();
		dateLayout->addLayout(examplesRow);
		auto *formatRow = new QHBoxLayout;
		formatRow->addWidget(new QLabel(panelLabel(IDD_DATETIMEFORMAT_STATIC), dateBox));
		auto *formatEdit = new QLineEdit(_preferences.value(NppEditExtras::customFormatKey(), QStringLiteral("yyyy-MM-dd HH:mm:ss")).toString(), dateBox);
		formatEdit->setObjectName(QStringLiteral("dateTimeFormat"));
		auto *preview = new QLabel(dateBox);
		preview->setObjectName(QStringLiteral("dateTimePreview"));
		const auto refreshPreview = [preview, formatEdit] {
			preview->setText(NppEditExtras::formatDateTime(formatEdit->text(), QDateTime::currentDateTime(), QLocale::system()));
		};
		refreshPreview();
		connect(formatEdit, &QLineEdit::textChanged, &dialog, [this, refreshPreview](const QString &text) {
			_preferences.setValue(NppEditExtras::customFormatKey(), text);
			refreshPreview();
		});
		formatRow->addWidget(formatEdit);
		formatRow->addWidget(preview);
		formatRow->addStretch();
		dateLayout->addLayout(formatRow);
		instanceLayout->addWidget(dateBox);
		instanceLayout->addStretch();
		pages->addWidget(instances);
		pages->addWidget(NppPrintPreferences::page(pages, _preferences));
		pages->addWidget(NppAutoCompletionPreferences::page(pages, _preferences));
		const auto engineLabel = [](int id) { return NppUiLanguage::dialog("Preference/SearchEngine", id); };
		auto *engines = new QWidget(pages);
		auto *engineLayout = new QVBoxLayout(engines);
		auto *engineBox = new QGroupBox(engineLabel(IDC_SEARCHENGINES_GB_STATIC), engines);
		auto *engineOptions = new QVBoxLayout(engineBox);
		const int engineChoice = _preferences.value(NppEditExtras::searchChoiceKey(), 2).toInt();
		const auto engineRadios = {std::pair{IDC_SEARCHENGINE_DUCKDUCKGO_RADIO, 1}, std::pair{IDC_SEARCHENGINE_GOOGLE_RADIO, 2},
			std::pair{IDC_SEARCHENGINE_YAHOO_RADIO, 4}, std::pair{IDC_SEARCHENGINE_STACKOVERFLOW_RADIO, 5}};
		QList<QRadioButton *> engineButtons;
		for (const auto &[cid, value] : engineRadios)
		{
			auto *radio = new QRadioButton(engineLabel(cid), engineBox);
			radio->setObjectName(QStringLiteral("searchEngine%1").arg(value));
			radio->setChecked(engineChoice == value);
			engineOptions->addWidget(radio);
			engineButtons << radio;
			connect(radio, &QRadioButton::toggled, &dialog, [this, value](bool on) {
				if (on)
					_preferences.setValue(NppEditExtras::searchChoiceKey(), value);
			});
		}
		auto *customRow = new QHBoxLayout;
		auto *customRadio = new QRadioButton(engineLabel(IDC_SEARCHENGINE_CUSTOM_RADIO), engineBox);
		customRadio->setObjectName(QStringLiteral("searchEngineCustom"));
		customRadio->setChecked(engineChoice == 0);
		auto *customEdit = new QLineEdit(_preferences.value(NppEditExtras::searchCustomKey()).toString(), engineBox);
		customEdit->setObjectName(QStringLiteral("searchEngineCustomEdit"));
		customEdit->setEnabled(engineChoice == 0);
		customRow->addWidget(customRadio);
		customRow->addWidget(customEdit, 1);
		engineOptions->addLayout(customRow);
		auto *example = new QLabel(engineLabel(6278), engineBox);
		example->setWordWrap(true);
		engineOptions->addWidget(example);
		connect(customRadio, &QRadioButton::toggled, &dialog, [this, customEdit](bool on) {
			customEdit->setEnabled(on);
			if (on)
				_preferences.setValue(NppEditExtras::searchChoiceKey(), 0);
		});
		connect(customEdit, &QLineEdit::textChanged, &dialog, [this](const QString &text) {
			_preferences.setValue(NppEditExtras::searchCustomKey(), text);
		});
		engineLayout->addWidget(engineBox);
		engineLayout->addStretch();
		pages->addWidget(engines);
		auto *misc = new QWidget(pages);
		auto *miscLayout = new QVBoxLayout(misc);
		miscLayout->addWidget(NppFileDetection::group(misc, _preferences), 0, Qt::AlignLeading);
		auto *confirm = new QCheckBox(NppUiLanguage::dialog("Preference/MISC", IDC_CHECK_SAVEALLCONFIRM), misc);
		confirm->setChecked(_preferences.value(saveAllConfirmation, true).toBool());
		connect(confirm, &QCheckBox::toggled, &dialog, [this](bool checked) {
			_preferences.setValue(saveAllConfirmation, checked);
		});
		miscLayout->addWidget(confirm);
		auto *symlinks = new QCheckBox(NppUiLanguage::dialog("Preference/MISC", IDC_CHECK_ALOOWSIMLINKFAW), misc);
		symlinks->setChecked(_preferences.value(workspaceSymlinks, false).toBool());
		connect(symlinks, &QCheckBox::toggled, &dialog, [this](bool checked) {
			_preferences.setValue(workspaceSymlinks, checked);
			_workspace->tree()->setAllowSymlinks(checked);
		});
		miscLayout->addWidget(symlinks);
		auto *workspaceRow = new QHBoxLayout;
		auto *workspaceLabel = new QLabel(NppUiLanguage::dialog("Preference/MISC", IDC_WORKSPACEFILEEXT_STATIC), misc);
		auto *workspaceEdit = new QLineEdit(_preferences.value(workspaceFileExtension).toString(), misc);
		workspaceEdit->setObjectName("workspaceFileExt");
		workspaceLabel->setBuddy(workspaceEdit);
		workspaceRow->addWidget(workspaceLabel);
		workspaceRow->addWidget(workspaceEdit);
		workspaceRow->addStretch();
		miscLayout->addLayout(workspaceRow);
		connect(workspaceEdit, &QLineEdit::textChanged, &dialog, [this](const QString &text) {
			_preferences.setValue(workspaceFileExtension, text);
		});
		miscLayout->addStretch();
		pages->addWidget(misc);
		connect(categories, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
		categories->setCurrentRow(_preferencePage < 0 ? pages->indexOf(misc) : _preferencePage);
		auto *close = new QPushButton(NppUiLanguage::dialog("Preference", IDC_BUTTON_CLOSE), &dialog);
		connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
		layout->addWidget(close, 1, 1, Qt::AlignRight);
		dialog.exec();
		_preferencePage = categories->currentRow();
	});
	onCommand(IDM_SETTING_SHORTCUT_MAPPER, [this] { showShortcutMapper(); });
	onCommand(IDM_SETTING_OPENPLUGINSDIR, [this] { openPluginsFolder(); });
}

bool PreviewWindow::confirmSaveAll()
{
	if (!_preferences.value(saveAllConfirmation, true).toBool())
		return true;

	const auto caption = [](int id) { return NppUiLanguage::dialog("DoSaveAll", id); };
	QMessageBox dialog(QMessageBox::Question, NppUiLanguage::attribute("DoSaveAll", "title"),
		caption(1766), QMessageBox::NoButton, this);
	dialog.setTextFormat(Qt::PlainText);
	auto *yes = dialog.addButton(caption(6), QMessageBox::YesRole);
	auto *always = dialog.addButton(caption(4), QMessageBox::YesRole);
	auto *no = dialog.addButton(caption(7), QMessageBox::NoRole);
	dialog.setDefaultButton(yes);
	dialog.setEscapeButton(no);
	dialog.exec();
	if (dialog.clickedButton() == always)
		_preferences.setValue(saveAllConfirmation, false);
	return dialog.clickedButton() == yes || dialog.clickedButton() == always;
}

// Notepad_plus.cpp clearChangesHistory: the original drops the undo buffer and
// restarts change history with the same flags. In this Scintilla emptying the
// undo buffer also resets the save point, so a document whose text still
// differs from disk would lose its unsaved indicator; the dirtyBeyondUndo
// flag captured before the reset keeps Ctrl+W/Ctrl+S semantics intact until
// the buffer matches a disk revision again.

// Helpers of the shortcuts.xml machinery, defined further below.
namespace {
QByteArray serializeShortcutsXml(QDomDocument &doc, const QByteArray &originalBytes);
QString boolYesNo(bool value);
QDomDocument parseShortcutsXml(const QByteArray &bytes, bool *ok);
}

// Playback of one macro on the active editor. Mirrors the original loop of
// command(IDM_MACRO_PLAYBACKRECORDEDMACRO): every newly touched document
// opens one undo action, so a single Undo reverts the whole playback per
// document; type-2 steps trigger the recorded menu command on the port;
// type-3 steps (saved find/replace commands) replay through the interactive
// implementations, including the file/project/opened-document operations.
void PreviewWindow::macroPlayback(const NppMacro::Macro &macro, QVector<sptr_t> *sharedUndoDocs)
{
	auto *editor = currentDocument();
	if (!editor)
		return;
	_playingBackMacro = true;
	NppMacro::SavedSnR snr;
	// The undo-action list either belongs to this single playback or is shared
	// across the repetitions of a multiple run (the docs4EndUA parameter of the
	// original): a shared list ends its actions once after the LAST iteration,
	// so one Ctrl+Z undoes the whole repeated run.
	QVector<sptr_t> localOpened;
	QVector<sptr_t> &opened = sharedUndoDocs ? *sharedUndoDocs : localOpened;
	sptr_t lastDoc = -1;
	for (const NppMacro::Step &step : macro)
	{
		editor = currentDocument();
		if (!editor)
			break;
		const sptr_t doc = editor->send(SCI_GETDOCPOINTER, 0, 0);
		if (doc != lastDoc)
		{
			lastDoc = doc;
			if (!opened.contains(doc))
			{
				editor->send(SCI_BEGINUNDOACTION, 0, 0);
				opened.append(doc);
			}
		}
		if (!NppMacro::validateStep(step))
			continue; // malformed input never reaches Scintilla or the menu
		if (step.type == 2)
		{
			// mtMenuCommand of the original: message is 0 and the command id
			// travels in wParam — PlayBack posts WM_COMMAND with it.
			if (auto *item = _menus.command(static_cast<int>(step.wParam)))
				item->trigger();
		}
		else if (step.type == 3)
		{
			execSavedMacroCommand(step, snr);
		}
		else if (NppMacro::isMacroable(step.message, step.type == 1 ? 1 : 0))
		{
			// The PlayBack loop of the original runs only macroable Scintilla
			// messages; anything else in the file (unknown numbers, type
			// mismatches) is skipped rather than executed blindly.
			if (step.type == 1)
				NppRegexUnicode::send(editor, step.message, step.wParam, reinterpret_cast<sptr_t>(step.sParam.constData()));
			else
				NppRegexUnicode::send(editor, step.message, step.wParam, step.lParam);
		}
	}
	if (!sharedUndoDocs)
		endMacroUndoActions(opened);
	_playingBackMacro = false;
}

// execSavedCommand of the original, scoped to what this port can faithfully
// perform: the steps accumulate into the SavedSnR environment exactly like
// the Win32 dialog fields, and IDC_FRCOMMAND_EXEC runs the command through
// the same search engine the interactive dialog uses. Supported in-document
// commands of the original: find next/prev (IDOK/IDC_FINDNEXT/IDC_FINDPREV),
// replace once (IDREPLACE), replace all in the current document
// (IDREPLACEALL), mark all (IDCMARKALL) and the file/project/opened-document
// scan operations, each replayed through the interactive implementation so
// the confirmations and refusal paths match the original.
void PreviewWindow::execSavedMacroCommand(const NppMacro::Step &step, NppMacro::SavedSnR &snr)
{
	switch (step.message)
	{
		case 1700: // IDC_FRCOMMAND_INIT
			snr.reset();
			return;
		case 1601: // IDFINDWHAT
			snr.find = step.sParam;
			return;
		case 1602: // IDREPLACEWITH
			snr.replace = step.sParam;
			return;
		case 1625: // IDNORMAL — carries the search type in its numeric payload
			snr.searchType = static_cast<int>(step.lParam);
			return;
		case 1702: // IDC_FRCOMMAND_BOOLEANS
			snr.booleans = static_cast<unsigned>(step.lParam);
			return;
		case 1652: // IDD_FINDINFILES_FILTERS_COMBO — the file-type masks
			snr.filters = step.sParam;
			return;
		case 1653: // IDD_FINDINFILES_DIR_COMBO — the directory of a file scan
			snr.directory = step.sParam;
			return;
		case 1701: // IDC_FRCOMMAND_EXEC — the command is in the numeric payload
			break;
		default:
			return;
	}
	auto *page = currentDocument();
	if (!page)
		return;
	// The upstream bits, from FindReplaceDlg_rc.h. IDF_WHICH_DIRECTION means
	// DIR_DOWN when SET (FindReplaceDlg.h: DIR_DOWN=true, DIR_UP=false) — the
	// recorded bit is the FORWARD direction.
	const unsigned wholeWord = snr.booleans & 1;   // IDF_WHOLEWORD
	const unsigned matchCase = snr.booleans & 2;   // IDF_MATCHCASE
	const unsigned purgeMarks = snr.booleans & 4;  // IDF_PURGE_CHECK
	const unsigned bookmarkLine = snr.booleans & 16; // IDF_MARKLINE_CHECK
	const unsigned inSelection = snr.booleans & 128; // IDF_IN_SELECTION_CHECK
	const unsigned wrap = snr.booleans & 256;      // IDF_WRAP
	const unsigned downwards = snr.booleans & 512; // IDF_WHICH_DIRECTION — set means down
	const unsigned dotNewline = snr.booleans & 1024; // IDF_REDOTMATCHNL
	unsigned flags = 0;
	if (wholeWord)
		flags |= FindDialog::WholeWord;
	if (matchCase)
		flags |= FindDialog::MatchCase;
	if (dotNewline)
		flags |= FindDialog::DotNewline;
	if (wrap)
		flags |= FindDialog::Wrap;
	if (inSelection)
		flags |= FindDialog::InSelection;
	if (bookmarkLine)
		flags |= FindDialog::BookmarkLine;
	if (purgeMarks)
		flags |= FindDialog::PurgeMarks;
	const auto mode = static_cast<unsigned>(snr.searchType == 1 ? FindDialog::Mode::Extended
		: snr.searchType == 2 ? FindDialog::Mode::Regex : FindDialog::Mode::Normal);
	// WM_FRSAVE_INT of the original stores the value in lParam — see
	// NppBigSwitch.cpp: recordedMacroStep(wParam, 0, lParam, ..., mtSavedSnR).
	const int command = static_cast<int>(step.lParam);
	// execSavedCommand of the original: IDOK honours the recorded direction,
	// legacy IDC_FINDNEXT/IDC_FINDPREV force theirs; a regex upward single
	// search or replace is a no-action step upstream (the power-user setting
	// gates it there; the port engine rejects backward regex itself).
	if (command == 1615) // IDCMARKALL — the interactive marking path of the port
	{
		QString hint;
		bool succeeded = false;
		const QString message = markAll(snr.find, mode, flags, hint, succeeded);
		if (!message.isEmpty())
			statusBar()->showMessage(message, 3000);
		return;
	}
	if (command == 1633) // IDC_CLEAR_ALL — the interactive clearing path
	{
		NppMark::clear(*page, inSelection != 0, bookmarkLine != 0);
		return;
	}
	// The multi-document and file-scan commands of execSavedCommand of the
	// original (FindReplaceDlg.cpp:4760-4804). They run through the very same
	// interactive implementations of the port, including their confirmations.
	if (command == 1636 || command == 1641) // IDC_FINDALL_OPENEDFILES / IDC_FINDALL_CURRENTFILE
	{
		unsigned findFlags = flags;
		if (!(inSelection && command == 1641))
			findFlags &= ~FindDialog::InSelection;
		findAll(snr.find, mode, findFlags, command == 1636);
		return;
	}
	if (command == 1635) // IDC_REPLACE_OPENEDFILES — gated by the same setting as the dialog checkbox
	{
		if (_preferences.value("Search/ConfirmReplaceAllOpen", true).toBool() && !findConfirmReplaceInOpenDocs(this))
			return;
		intptr_t replaced = 0;
		auto message = replaceAllInOpenedDocs(snr.find, snr.replace, mode, flags, &replaced);
		message.replace(QStringLiteral("$INT_REPLACE$"), QString::number(replaced));
		if (!message.isEmpty())
			statusBar()->showMessage(message, 3000);
		return;
	}
	if (command == 1656 || command == 1660 || command == 1665 || command == 1666)
	{
		// IDD_FINDINFILES_FIND_BUTTON / REPLACEINFILES / REPLACEINPROJECTS /
		// FINDINPROJECTS: the file-scan operations. The recorded directory,
		// filters, recursion, hidden-folder and panel bits of the saved
		// environment select the scope, exactly like execSavedCommand reading
		// them back into _env.
		const bool project = command == 1665 || command == 1666;
		const bool replace = command == 1660 || command == 1665;
		const QString folder = QString::fromUtf8(snr.directory);
		const QString type = QString::fromUtf8(snr.filters);
		if (replace)
		{
			const bool confirmed = project ? findConfirmReplaceInProjects(this)
				: findConfirmReplaceInFiles(this, folder, type.isEmpty() ? QStringLiteral("*.*") : type);
			if (!confirmed)
				return;
		}
		FindDialog::FileRequest request;
		request.pattern = QString::fromUtf8(snr.find);
		request.replacement = QString::fromUtf8(snr.replace);
		request.filters = type;
		request.directory = folder.isEmpty() ? folder : QDir().absoluteFilePath(folder);
		request.mode = static_cast<FindDialog::Mode>(mode);
		request.flags = flags;
		request.recursive = (snr.booleans & 32) != 0;  // IDF_FINDINFILES_RECURSIVE_CHECK
		request.hidden = (snr.booleans & 64) != 0;     // IDF_FINDINFILES_INHIDDENDIR_CHECK
		request.replace = replace;
		request.project = project;
		if (project)
		{
			// The panel bits share their numeric values with the
			// in-selection/wrap/direction bits of the in-document operations —
			// the command selects the reading, like in the original.
			if (snr.booleans & 128)
				request.panels |= 1; // IDF_FINDINFILES_PROJECT1_CHECK
			if (snr.booleans & 256)
				request.panels |= 2; // IDF_FINDINFILES_PROJECT2_CHECK
			if (snr.booleans & 512)
				request.panels |= 4; // IDF_FINDINFILES_PROJECT3_CHECK
			request.recursive = true;
			request.hidden = true;
		}
		const auto message = replace ? replaceFiles(request) : findFiles(request);
		if (!message.isEmpty())
			statusBar()->showMessage(message, 3000);
		return;
	}
	unsigned action;
	bool backwards = false;
	if (command == 1609) // IDREPLACEALL
		action = static_cast<unsigned>(FindDialog::Action::ReplaceAll);
	else if (command == 1614) // IDCCOUNTALL
		action = static_cast<unsigned>(FindDialog::Action::Count);
	else if (command == 1608) // IDREPLACE
	{
		// processReplace of the original: the replacement stays a replacement
		// in either direction — backwards selects the engine option, never
		// turns the step into a plain find.
		action = static_cast<unsigned>(FindDialog::Action::Replace);
		backwards = !downwards;
	}
	else if (command == 1) // IDOK — direction from the recorded booleans
	{
		backwards = !downwards;
		action = static_cast<unsigned>(backwards ? FindDialog::Action::Previous : FindDialog::Action::Next);
	}
	else if (command == 1723) // IDC_FINDNEXT — legacy: forced down in the original
		action = static_cast<unsigned>(FindDialog::Action::Next);
	else if (command == 1721) // IDC_FINDPREV — legacy: forced up in the original
	{
		action = static_cast<unsigned>(FindDialog::Action::Previous);
		backwards = true;
	}
	else
		return; // unknown or malformed execution step: skipped, as in the original
	if (backwards)
		flags |= FindDialog::Backwards;
	if (backwards && snr.searchType == 2
		&& (command == 1 || command == 1721 || command == 1608 || command == 1723))
		return; // regex backward search disabled upstream: a no-action step
	intptr_t count = 0;
	const auto *result = _search(page, action, mode, flags, snr.find.constData(), snr.replace.constData(), &count);
	// execSavedCommand of the original surfaces the outcome of the bulk
	// operations on the status bar — count and replace-all produce their
	// localized N-instantiated messages there.
	if ((command == 1614 || command == 1609) && count >= 0)
	{
		auto message = NppSearchMessages::text(result);
		message.replace(QStringLiteral("$INT_REPLACE$"), QString::number(count));
		// getScopeInfoForStatusBar of the original: the trailing scope words
		// follow the in-selection/wrap/direction of the saved environment.
		const char *scope = inSelection ? "find-status-scope-selection" : wrap ? "find-status-scope-all" :
			!downwards ? "find-status-scope-backward" : "find-status-scope-forward";
		message += u' ' + NppUiLanguage::misc(scope);
		if (!message.isEmpty())
			statusBar()->showMessage(message, 3000);
	}
}

// Completes the undo actions the playback opened, on whichever live editor of
// either view still shows the document (the invisible-view swap of the
// original). Documents whose tab no longer exists are skipped.
void PreviewWindow::endMacroUndoActions(QVector<sptr_t> &opened)
{
	while (!opened.isEmpty())
	{
		const sptr_t doc = opened.takeLast();
		bool ended = false;
		for (DocumentTabs *view : _views)
		{
			if (!view || ended)
				continue;
			for (int i = 0; i < view->count() && !ended; ++i)
			{
				auto *page = static_cast<DocumentPage *>(view->widget(i));
				if (page && page->send(SCI_GETDOCPOINTER, 0, 0) == doc)
				{
					page->send(SCI_ENDUNDOACTION, 0, 0);
					ended = true;
				}
			}
		}
	}
}

// The loop of WM_MACRODLGRUNMACRO of the original: a fixed count, or until
// the end of file with the no-progress protection — line movement must be
// monotonic, and one pass that neither moves the caret line nor deletes a
// single line ends the run even before EOF.
// The loop of WM_MACRODLGRUNMACRO of the original: a fixed count, or until
// the end of file. All iterations share one undo-action list, closed once
// after the last pass — a single Ctrl+Z undoes the whole run, however many
// iterations it had. The EOF mode tracks monotonic line movement exactly like
// the original: the pass on the last line still executes, movement direction
// must not flip, and a pass that neither moves the caret line nor deletes a
// line ends the run.
void PreviewWindow::macroPlaybackRepeated(bool untilEof, int times, const NppMacro::Macro &macro)
{
	auto *page = currentDocument();
	if (!page)
		return;
	QVector<sptr_t> docs;
	if (!untilEof)
	{
		for (int i = 0; i < times; ++i)
		{
			macroPlayback(macro, &docs);
			if (!currentDocument())
				break;
		}
		endMacroUndoActions(docs);
		return;
	}
	// The until-EOF branch of WM_MACRODLGRUNMACRO, statement by statement.
	sptr_t lastLine = page->send(SCI_GETLINECOUNT, 0, 0) - 1;
	sptr_t currLine = page->send(SCI_LINEFROMPOSITION, page->send(SCI_GETCURRENTPOS, 0, 0), 0);
	sptr_t deltaLastLine = 0;
	sptr_t deltaCurrLine = 0;
	bool cursorMovedUp = false;
	int counter = 0;
	for (;;)
	{
		macroPlayback(macro, &docs);
		++counter;
		page = currentDocument();
		if (!page)
			break;
		if (counter > 2 && cursorMovedUp != (deltaCurrLine < 0) && deltaLastLine >= 0)
			break; // non-monotonic movement: no guaranteed termination
		cursorMovedUp = deltaCurrLine < 0;
		deltaLastLine = page->send(SCI_GETLINECOUNT, 0, 0) - 1 - lastLine;
		deltaCurrLine = page->send(SCI_LINEFROMPOSITION, page->send(SCI_GETCURRENTPOS, 0, 0), 0) - currLine;
		if (!deltaCurrLine && deltaLastLine >= 0)
			break; // no line movement and no lines removed
		if (deltaLastLine < deltaCurrLine)
			lastLine += deltaLastLine;
		currLine += deltaCurrLine;
		if (currLine > lastLine || currLine < 0
			|| (!deltaCurrLine && currLine == 0 && (deltaLastLine >= 0 || cursorMovedUp)))
			break;
	}
	endMacroUndoActions(docs);
}

// Parses the <Macros> section of an already loaded shortcuts.xml document,
// applying the EOL normalization of Parameters.cpp getActions() so that old
// macros recorded against CRLF/LF text replay with the document-aware
// SCI_NEWLINE and never double the line break. Steps of type 3 are kept for
// fidelity of the data but skipped at playback.
void PreviewWindow::loadMacros(const QDomDocument &doc, QVector<NamedMacro> *target)
{
	const bool member = !target || target == &_namedMacros;
	if (member)
	{
		// Dropping the in-memory list must detach the menu rows first: the
		// actions are owned by the menu, and rebuilding on top of them would
		// duplicate every entry on every reload.
		for (NamedMacro &macro : _namedMacros)
		{
			if (macro.action)
			{
				if (_macroMenu)
					_macroMenu->removeAction(macro.action);
				delete macro.action;
				macro.action = nullptr;
			}
		}
	}
	QVector<NamedMacro> &out = target ? *target : _namedMacros;
	out.clear();
	const auto root = doc.documentElement();
	if (root.isNull() || root.tagName() != QStringLiteral("NotepadPlus"))
		return;
	for (auto node = root.firstChildElement(QStringLiteral("Macros")).firstChildElement(QStringLiteral("Macro"));
		!node.isNull(); node = node.nextSiblingElement(QStringLiteral("Macro")))
	{
		NamedMacro macro;
		macro.name = node.attribute(QStringLiteral("name"));
		macro.ctrl = node.attribute(QStringLiteral("Ctrl")) == QStringLiteral("yes");
		macro.alt = node.attribute(QStringLiteral("Alt")) == QStringLiteral("yes");
		macro.shift = node.attribute(QStringLiteral("Shift")) == QStringLiteral("yes");
		macro.key = node.attribute(QStringLiteral("Key")).toInt();
		for (auto action = node.firstChildElement(QStringLiteral("Action")); !action.isNull();
			action = action.nextSiblingElement(QStringLiteral("Action")))
		{
			// The input boundary of the original's PlayBack, closed at load:
			// the type is one of the four literal encodings, every numeric
			// attribute must parse, and nothing malformed reaches the macro —
			// validateStep at playback is the second net, this is the first.
			bool typeOk = false, messageOk = false, wOk = false, lOk = false;
			const int type = action.attribute(QStringLiteral("type")).toInt(&typeOk);
			const int message = action.attribute(QStringLiteral("message")).toInt(&messageOk);
			const auto wParam = action.attribute(QStringLiteral("wParam")).toULongLong(&wOk);
			const auto lParam = action.attribute(QStringLiteral("lParam")).toLongLong(&lOk);
			// Empty numeric attributes are the normal case of hand-written and
			// original files alike — they mean zero; present-but-broken values
			// invalidate the step.
			const auto present = [](const QDomElement &el, const char *name) {
				return el.hasAttribute(QString::fromLatin1(name)) && !el.attribute(QString::fromLatin1(name)).isEmpty();
			};
			if (!typeOk || type < 0 || type > 3)
				continue;
			if (present(action, "message") && !messageOk)
				continue;
			if (present(action, "wParam") && !wOk)
				continue;
			if (present(action, "lParam") && !lOk)
				continue;
			NppMacro::Step step;
			step.type = type;
			step.message = message;
			step.wParam = wParam;
			step.lParam = lParam;
			step.sParam = action.attribute(QStringLiteral("sParam")).toUtf8();
			// Length-encoded string messages (ADDTEXT/APPENDTEXT carry the byte
			// count in wParam) must fit inside their own sParam bytes —
			// otherwise playback would read past the string.
			if (step.type == 1 && NppMacro::isLengthEncoded(step.message)
				&& step.wParam > static_cast<uptr_t>(step.sParam.size()))
				continue;
			if (step.type == 1)
			{
				if (step.message == SCI_REPLACESEL)
					NppMacro::appendLoadedStep(macro.steps, step);
				else
					macro.steps.append(step);
			}
			else
				macro.steps.append(step);
		}
		if (!macro.name.isEmpty() && !macro.steps.isEmpty())
			out.append(macro);
	}
}

// Inserts the named macros into the Macro menu after the static commands,
// exactly like addCurrentMacro of the original: ids start at ID_MACRO, each
// entry is executable through its own shortcut when one is assigned.
void PreviewWindow::rebuildMacroMenu()
{
	if (!_macroMenu)
		return;
	for (NamedMacro &macro : _namedMacros)
	{
		if (macro.action)
		{
			_macroMenu->removeAction(macro.action);
			delete macro.action;
			macro.action = nullptr;
		}
	}
	QAction *tail = _menus.command(IDM_MACRO_RUNMULTIMACRODLG);
	if (_namedMacros.isEmpty())
		return;
	auto *separator = _macroMenu->insertSeparator(nullptr);
	for (int i = 0; i < _namedMacros.size(); ++i)
	{
		NamedMacro &macro = _namedMacros[i];
		auto *item = new QAction(macro.name, _macroMenu);
		RunUserCommand keyCarrier;
		keyCarrier.ctrl = macro.ctrl;
		keyCarrier.alt = macro.alt;
		keyCarrier.shift = macro.shift;
		keyCarrier.key = macro.key;
		const QKeySequence sequence = keyCarrier.sequence();
		if (!sequence.isEmpty())
			item->setShortcut(sequence);
		const int index = i;
		connect(item, &QAction::triggered, this, [this, index] { runNamedMacro(index); });
		_macroMenu->addAction(item);
		macro.action = item;
		if (i == _namedMacros.size() - 1)
			macro.action->setData(QStringLiteral("macro:%1").arg(index));
	}
	(void)separator;
	(void)tail;
}

// Shared read-merge-write machinery of shortcuts.xml. Writers serialize on
// the sidecar flock, merge into the CURRENT confirmed document, preserve all
// unknown XML nodes/attributes/comments through QDomDocument, publish through
// QSaveFile and atomically refresh the trust hash before releasing the lock.
template <typename Edit>
bool PreviewWindow::updateShortcutsXml(Edit &&edit, QString *errorOut)
{
	const QString profileDirectory = QFileInfo(_preferences.fileName()).absolutePath();
	const QString path = profileDirectory + QStringLiteral("/shortcuts.xml");
	const auto refuse = [&](const QString &key) {
		const QString error = NppUiLanguage::port(key.toLatin1().constData());
		if (errorOut)
			*errorOut = error;
		return false;
	};
	QFile lockFile(profileDirectory + QStringLiteral("/shortcuts.xml.lock"));
	if (!lockFile.open(QIODevice::ReadWrite))
		return refuse(QStringLiteral("run.save-write"));
	const int lockFd = lockFile.handle();
	if (lockFd < 0 || ::flock(lockFd, LOCK_EX) != 0)
		return refuse(QStringLiteral("run.save-write"));
	const auto unlock = qScopeGuard([lockFd] { if (lockFd >= 0) ::flock(lockFd, LOCK_UN); });

	QFile file(path);
	const bool exists = file.exists();
	QByteArray current;
	if (exists)
	{
		if (!file.open(QIODevice::ReadOnly))
			return refuse(QStringLiteral("run.save-read"));
		current = file.readAll();
		file.close();
	}
	QDomDocument doc;
	if (!exists)
	{
		if (_shortcutsLoadExisted || !_shortcutsBaseline.isEmpty())
			return refuse(QStringLiteral("run.save-removed"));
		doc.appendChild(doc.createProcessingInstruction(QStringLiteral("xml"), QStringLiteral("version=\"1.0\" encoding=\"UTF-8\"")));
		doc.appendChild(doc.createElement(QStringLiteral("NotepadPlus")));
	}
	else
	{
		bool parsedOk = false;
		doc = parseShortcutsXml(current, &parsedOk);
		if (!parsedOk)
			return refuse(QStringLiteral("run.save-corrupt"));
		if (doc.documentElement().tagName() != QStringLiteral("NotepadPlus"))
			return refuse(QStringLiteral("run.save-wrongroot"));
		const QString hash = QString::fromLatin1(QCryptographicHash::hash(current, QCryptographicHash::Sha256).toHex());
		const QSettings freshSettings(_preferences.fileName(), QSettings::IniFormat);
		const QString trusted = freshSettings.value(QStringLiteral("run/shortcutsTrustedHash")).toString();
		if (trusted.isEmpty() || trusted != hash)
			return refuse(QStringLiteral("run.save-unvalidated"));
	}
	if (!edit(doc))
		return false;
	QSaveFile out(path);
	if (!out.open(QIODevice::WriteOnly))
		return refuse(QStringLiteral("run.save-write"));
	const QByteArray bytes = serializeShortcutsXml(doc, current);
	if (out.write(bytes) != bytes.size())
		return refuse(QStringLiteral("run.save-write"));
	if (!out.commit())
		return refuse(QStringLiteral("run.save-write"));
	_shortcutsBaseline = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
	_shortcutsLoadExisted = true;
	_preferences.setValue(QStringLiteral("run/shortcutsTrustedHash"), _shortcutsBaseline);
	_preferences.sync();
	return true;
}

// Saves one named macro into shortcuts.xml under the same instance lock as
// the user commands: merge into the CURRENT confirmed on-disk document, keep
// every foreign section and every existing key binding untouched, refuse a
// corrupted or unvalidated file. The XML format is exactly insertMacro of
// the original: a <Macro> element with the key attributes and one <Action>
// per step, string payloads in the sParam attribute.
bool PreviewWindow::saveMacroToShortcuts(const NamedMacro &macro, QString *errorOut)
{
	return updateShortcutsXml([&](QDomDocument &doc) {
		auto root = doc.documentElement();
		QDomElement section = root.firstChildElement(QStringLiteral("Macros"));
		if (section.isNull())
		{
			section = doc.createElement(QStringLiteral("Macros"));
			root.appendChild(section);
		}
		auto node = doc.createElement(QStringLiteral("Macro"));
		node.setAttribute(QStringLiteral("name"), macro.name);
		node.setAttribute(QStringLiteral("Ctrl"), boolYesNo(macro.ctrl));
		node.setAttribute(QStringLiteral("Alt"), boolYesNo(macro.alt));
		node.setAttribute(QStringLiteral("Shift"), boolYesNo(macro.shift));
		node.setAttribute(QStringLiteral("Key"), macro.key);
		for (const NppMacro::Step &step : macro.steps)
		{
			auto action = doc.createElement(QStringLiteral("Action"));
			action.setAttribute(QStringLiteral("type"), step.type);
			action.setAttribute(QStringLiteral("message"), step.message);
			action.setAttribute(QStringLiteral("wParam"), QString::number(step.wParam));
			// recordedMacroStep of the original zeroes the numeric lParam of string
			// steps: the in-memory value is a process address and must never be
			// written as portable data. Numeric lengths are meaningless for these
			// messages — playback takes exactly the saved sParam bytes.
			action.setAttribute(QStringLiteral("lParam"), step.type == 1 ? QStringLiteral("0") : QString::number(step.lParam));
			// insertMacro of the original writes sParam unconditionally — string
			// payloads matter for type 1 (Scintilla text) and type 3 alike (the
			// 1601/1602 find/replace strings of a saved search command).
			if (step.type == 1 || step.type == 3)
				action.setAttribute(QStringLiteral("sParam"), QString::fromUtf8(step.sParam));
			node.appendChild(action);
		}
		section.appendChild(node);
		return true;
	}, errorOut);
}

// The "Save current recorded macro" dialog of the original: a name and an
// optional shortcut. The key capture covers the same key family the loader
// maps back (letters, digits, F1-F12 with Ctrl/Alt/Shift) — the VK codes of
// shortcuts.xml are shared with the Run user commands.
void PreviewWindow::saveCurrentMacro()
{
	if (_macro.isEmpty() || _recordingMacro)
		return;
	QDialog dialog(this);
	// IDD_SHORTCUT_DLG of the original, localized through the
	// ShortcutMapperSubDialg nativeLang section (title/5006/1/2).
	dialog.setWindowTitle(NppUiLanguage::attribute("ShortcutMapperSubDialg", "title", tr("Shortcut")));
	auto *layout = new QFormLayout(&dialog);
	auto *nameEdit = new QLineEdit(&dialog);
	auto *keyEdit = new QKeySequenceEdit(&dialog);
	layout->addRow(NppUiLanguage::dialog("ShortcutMapperSubDialg", 5006, tr("Name")) + ':', nameEdit);
	layout->addRow(tr("Shortcut:"), keyEdit);
	auto *buttons = new QDialogButtonBox(&dialog);
	buttons->addButton(NppUiLanguage::dialog("ShortcutMapperSubDialg", 1, tr("OK")), QDialogButtonBox::AcceptRole);
	buttons->addButton(NppUiLanguage::dialog("ShortcutMapperSubDialg", 2, tr("Cancel")), QDialogButtonBox::RejectRole);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addRow(buttons);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const QString name = nameEdit->text().trimmed();
	if (name.isEmpty())
		return;
	NamedMacro macro;
	macro.name = name;
	macro.steps = _macro;
	const QKeySequence sequence = keyEdit->keySequence();
	if (!sequence.isEmpty())
	{
		const int qt = sequence[0].toCombined();
		macro.ctrl = qt & Qt::CTRL;
		macro.alt = qt & Qt::ALT;
		macro.shift = qt & Qt::SHIFT;
		macro.key = vkFromQtKey(qt & ~Qt::KeyboardModifierMask);
	}
	QString error;
	if (!saveMacroToShortcuts(macro, &error))
	{
		QMessageBox::warning(this, tr("Macro"), error);
		return;
	}
	_namedMacros.append(macro);
	_recordingSaved = true;
	rebuildMacroMenu();
	updateMacroState();
}

// The RunMacroDlg of the original: the combo lists the current recorded
// macro plus every named one, and the two radio buttons choose between a
// fixed count and "until the end of file".
void PreviewWindow::showMultiMacroDialog()
{
	QDialog dialog(this);
	dialog.setWindowTitle(NppUiLanguage::attribute("MultiMacro", "title", tr("Run a Macro Multiple Times")));
	auto *layout = new QVBoxLayout(&dialog);
	// RunMacroDlg.rc of the original: the macro selector row, then the two
	// radio rows — "Run [spin] times" and "Run until the end of file" — with
	// the nativeLang ids 8006/8001/8005/8002 and buttons 1/2.
	auto *macroRow = new QHBoxLayout;
	macroRow->addWidget(new QLabel(NppUiLanguage::dialog("MultiMacro", 8006, tr("Macro to run")), &dialog));
	auto *combo = new QComboBox(&dialog);
	QVector<NppMacro::Macro> choices;
	QStringList names;
	if (!_macro.isEmpty() && !_recordingMacro)
		names.append(tr("Current recorded macro"));
	for (const NamedMacro &macro : _namedMacros)
		names.append(macro.name);
	for (int i = 0; i < names.size(); ++i)
		combo->addItem(names[i]);
	if (!_macro.isEmpty() && !_recordingMacro)
		choices.append(_macro);
	for (const NamedMacro &macro : _namedMacros)
		choices.append(macro.steps);
	if (choices.isEmpty())
		return;
	macroRow->addWidget(combo, 1);
	layout->addLayout(macroRow);
	auto *timesRow = new QHBoxLayout;
	auto *timesRadio = new QRadioButton(NppUiLanguage::dialog("MultiMacro", 8001, tr("Run")), &dialog);
	auto *countSpin = new QSpinBox(&dialog);
	countSpin->setRange(1, 100000);
	countSpin->setValue(1);
	auto *timesLabel = new QLabel(NppUiLanguage::dialog("MultiMacro", 8005, tr("times")), &dialog);
	timesRow->addWidget(timesRadio);
	timesRow->addWidget(countSpin);
	timesRow->addWidget(timesLabel);
	timesRow->addStretch(1);
	layout->addLayout(timesRow);
	auto *eofRadio = new QRadioButton(NppUiLanguage::dialog("MultiMacro", 8002, tr("Run until the end of file")), &dialog);
	timesRadio->setChecked(true);
	layout->addWidget(eofRadio);
	auto *buttons = new QDialogButtonBox(&dialog);
	buttons->addButton(NppUiLanguage::dialog("MultiMacro", 1, tr("Run")), QDialogButtonBox::AcceptRole);
	buttons->addButton(NppUiLanguage::dialog("MultiMacro", 2, tr("Cancel")), QDialogButtonBox::RejectRole);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const int index = combo->currentIndex();
	const bool playingCurrentRecording = !_macro.isEmpty() && !_recordingMacro && index == 0;
	if (!playingCurrentRecording)
	{
		// A file-loaded macro executes confirmed content only — the validation
		// of WM_MACRODLGRUNMACRO. What runs comes from the file, not memory.
		QByteArray bytes;
		if (!trustedShortcutsBytes(&bytes))
			return;
		bool parsedOk = false;
		const QDomDocument doc = parseShortcutsXml(bytes, &parsedOk);
		QVector<NamedMacro> fileMacros;
		if (parsedOk)
			loadMacros(doc, &fileMacros);
		const QString wanted = names.value(index);
		NppMacro::Macro steps;
		bool found = false;
		for (const NamedMacro &macro : fileMacros)
			if (macro.name == wanted)
			{
				steps = macro.steps;
				found = true;
				break;
			}
		if (!found)
		{
			loadUserCommands();
			rebuildMacroMenu();
			updateMacroState();
			return;
		}
		macroPlaybackRepeated(eofRadio->isChecked(), countSpin->value(), steps);
		return;
	}
	macroPlaybackRepeated(eofRadio->isChecked(), countSpin->value(), choices.value(index));
}

void PreviewWindow::toggleMacroRecording()
{
	_recordingMacro = !_recordingMacro;
	// SCI_STARTRECORD/SCI_STOPRECORD of the original go to both views; any
	// document edited during the recording contributes steps.
	for (DocumentTabs *view : _views)
		if (view)
			for (int i = 0; i < view->count(); ++i)
				if (auto *page = static_cast<DocumentPage *>(view->widget(i)))
					page->send(_recordingMacro ? SCI_STARTRECORD : SCI_STOPRECORD, 0, 0);
	if (_recordingMacro)
	{
		_macro.clear();
		_recordingSaved = false;
		statusBar()->showMessage(tr("Macro recording started"), 3000);
	}
	else
		statusBar()->showMessage(tr("Macro recording stopped"), 3000);
	updateMacroState();
}

// checkMacroState() of the original.
void PreviewWindow::updateMacroState()
{
	if (auto *item = _menus.command(IDM_MACRO_STARTRECORDINGMACRO))
		item->setEnabled(!_recordingMacro);
	if (auto *item = _menus.command(IDM_MACRO_STOPRECORDINGMACRO))
		item->setEnabled(_recordingMacro);
	if (auto *item = _menus.command(IDM_MACRO_PLAYBACKRECORDEDMACRO))
		item->setEnabled(!_macro.isEmpty() && !_recordingMacro);
	if (auto *item = _menus.command(IDM_MACRO_SAVECURRENTMACRO))
		item->setEnabled(!_macro.isEmpty() && !_recordingMacro && !_recordingSaved);
	if (auto *item = _menus.command(IDM_MACRO_RUNMULTIMACRODLG))
		item->setEnabled((!_macro.isEmpty() && !_recordingMacro) || !_namedMacros.isEmpty());
}

void PreviewWindow::runNamedMacro(int index)
{
	if (index < 0 || index >= _namedMacros.size())
		return;
	// The shortcuts.xml security validation of WM_MACRODLGRUNMACRO: a macro
	// stored in the profile executes file content, so the confirmation gate
	// of the user commands applies equally. The in-memory recording never
	// touched the file and stays exempt. What runs is the CURRENT confirmed
	// content: if a second instance confirmed an edited or deleted macro, the
	// file decides, exactly like executeUserCommand.
	QByteArray bytes;
	if (!trustedShortcutsBytes(&bytes))
		return;
	const QString name = _namedMacros[index].name;
	bool parsedOk = false;
	const QDomDocument doc = parseShortcutsXml(bytes, &parsedOk);
	NppMacro::Macro steps;
	bool found = false;
	if (parsedOk)
	{
		// Parse into a throwaway list: the menu keeps the in-memory rows,
		// only the executed steps come from the confirmed file.
		QVector<NamedMacro> fileMacros;
		loadMacros(doc, &fileMacros);
		for (const NamedMacro &macro : fileMacros)
			if (macro.name == name)
			{
				steps = macro.steps;
				found = true;
				break;
			}
	}
	if (!found)
	{
		// The confirmed version no longer carries this macro: refresh the menu
		// to the file's truth instead of executing stale memory.
		loadUserCommands();
		rebuildMacroMenu();
		updateMacroState();
		return;
	}
	macroPlayback(steps);
}

void PreviewWindow::clearChangesHistory()
{
	auto *page = currentDocument();
	if (!page)
		return;
	const bool wasDirty = page->send(SCI_GETMODIFY);
	const auto pos = page->send(SCI_GETCURRENTPOS);
	const auto flags = page->send(SCI_GETCHANGEHISTORY);
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETCHANGEHISTORY, SC_CHANGE_HISTORY_DISABLED);
	page->send(SCI_SETCHANGEHISTORY, flags);
	page->send(SCI_GOTOPOS, pos);
	if (wasDirty)
		page->doc->dirtyBeyondUndo = true;
	// A cloned document shares the undo buffer and markers with its peer; redraw
	// both sides like the original does for the other view.
	for (auto *view : _views)
		for (int i = 0; i < view->count(); ++i)
		{
			auto *peer = static_cast<DocumentPage *>(view->widget(i));
			if (peer != page && peer->doc == page->doc)
				peer->update();
		}
	updateCaption(page, page->isDirty());
	updateSaveActions();
	updateUndoActions(page);
}

bool PreviewWindow::saveDocument(DocumentPage *page)
{
	if (!page->isDirty())
		return false;
	if (page->doc->userReadOnly)
	{
		const auto name = page->doc->source == Source::File ? page->doc->path : page->name();
		showFileError(NppUiLanguage::message("ReadOnlyFileCannotBeSaved", "title"),
			NppUiLanguage::message("ReadOnlyFileCannotBeSaved", "message").replace("$STR_REPLACE$", name), {});
		return false;
	}
	return page->doc->source == Source::File ? writeFile(page, page->doc->path) : saveAs(page);
}

void PreviewWindow::saveAll()
{
	QList<DocumentPage *> dirty;
	for (auto *page : uniqueDocuments(_views[0]))
	{
		if (page->isDirty())
			dirty.append(page);
	}
	if (dirty.isEmpty())
		return;
	if (dirty.size() == 1 && dirty.first() == currentDocument() && !peerIn(dirty.first(), otherView(_tabs)))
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
	statusBar()->showMessage(NppUiLanguage::port("file.saved-count").arg(saved).arg(dirty.size()));
}

bool PreviewWindow::saveAs(DocumentPage *page)
{
	if (page->doc->unavailable)
		return false;
	const QString path = QFileDialog::getSaveFileName(this, NppUiLanguage::commandCaption(IDM_FILE_SAVEAS), page->suggestedPath());
	return !path.isEmpty() && writeFile(page, path);
}

void PreviewWindow::renameDocument()
{
	QPointer<DocumentPage> page = currentDocument();
	if (!page || page->doc->unavailable)
		return;
	auto &doc = *page->doc;
	const QString source = doc.path;
	if (doc.source != Source::File || NppFileStatus::inspect(source).state == NppFileStatus::State::Missing)
	{
		renameTab(page);
		return;
	}

	const QString caption = NppUiLanguage::commandCaption(IDM_FILE_RENAME);
	const QString target = QFileDialog::getSaveFileName(this, caption, source, Languages::fileDialogFilters().join(";;"),
		nullptr, QFileDialog::DontConfirmOverwrite | QFileDialog::DontResolveSymlinks);
	if (target.isEmpty() || !page || !tabsFor(page) || doc.path != source || QDir::cleanPath(source) == QDir::cleanPath(target))
		return;
	const auto errorTitle = NppUiLanguage::message("RenameTabTemporaryNameAlreadyInUse", "title");
	if (QPointer<DocumentPage> other = findFile(target, page))
	{
		showFileError(errorTitle, NppUiLanguage::message("FileAlreadyOpenedInNpp", "message"), target);
		if (other && tabsFor(other))
			activatePage(other);
		return;
	}

	const auto approved = NppFileStatus::inspectEntry(target);
	if (approved.error)
	{
		showFileError(errorTitle, QString::fromLocal8Bit(std::strerror(approved.error)), target);
		return;
	}
	if (approved.exists())
	{
		QMessageBox confirm(QMessageBox::Question, caption,
			QFileDialog::tr("%1 already exists.\nDo you want to replace it?").arg(target), QMessageBox::Yes | QMessageBox::No, this);
		if (!confirmFileChange(confirm) || !page || !tabsFor(page) || doc.path != source)
			return;
	}

	auto before = NppFileStatus::inspect(source);
	const bool saved = NppFileStatus::matchesRevision(source, before, doc.diskStamp);
	const bool acknowledged = !doc.acknowledgedChange.isEmpty() && NppFileStatus::matchesRevision(source, before, doc.acknowledgedChange);
	if (saved && doc.diskStamp.section(':', 7).isEmpty())
		doc.diskStamp = NppFileStatus::revision(source, before);
	if (acknowledged && doc.acknowledgedChange.section(':', 7).isEmpty())
		doc.acknowledgedChange = NppFileStatus::revision(source, before);
	const auto moved = NppFileRename::move(source, target, approved);
	if (moved.error)
	{
		QString reason = QString::fromLocal8Bit(std::strerror(moved.error));
		if (moved.copyLeft)
			reason = NppUiLanguage::port("file.rename-copy-left").arg(moved.retainedSource.isEmpty() ? source : moved.retainedSource, target, reason);
		showFileError(errorTitle, reason, target);
		return;
	}

	// Moving a file changes its stat stamp, especially across filesystems. Retain
	// the previous save baseline when the on-disk contents had changed independently.
	if (before.state == NppFileStatus::State::Present && before.stamp == moved.sourceStamp && !moved.destinationStamp.isEmpty())
	{
		auto rebase = [&](QString &stamp) {
			const auto digest = stamp.section(':', 7);
			stamp = digest.isEmpty() ? moved.destinationStamp : moved.destinationStamp + ':' + digest;
		};
		if (saved)
			rebase(doc.diskStamp);
		if (acknowledged)
			rebase(doc.acknowledgedChange);
	}
	doc.path = target;
	if (doc.monitoring)
		doc.monitoring->setPath(target);
	_recentFiles->opened(target);
	if (!doc.manualLanguage)
		setDocumentLanguage(page, page->detectLanguage(target));
	setDiskReadOnly(page, NppFileStatus::inspect(target).readOnly);
	updateCaption(page, page->isDirty());
	updateActiveInfo(page);
	_retirePrevious = true;
	periodicSnapshot();
}


void PreviewWindow::showUserDefineDialog()
{
	auto &store = NppUdl::Store::instance();
	QDialog dialog(this);
	dialog.setObjectName(QStringLiteral("userDefineDialog"));
	dialog.setWindowTitle(QStringLiteral("User Defined Language v2.1"));
	auto *layout = new QVBoxLayout(&dialog);
	auto *top = new QFormLayout;
	layout->addLayout(top);
	auto *combo = new QComboBox(&dialog);
	combo->setObjectName(QStringLiteral("udlLanguageCombo"));
	for (const auto &def : store.definitions())
		combo->addItem(def.name);
	top->addRow(QStringLiteral("User language:"), combo);
	auto *ext = new QLineEdit(&dialog);
	ext->setObjectName(QStringLiteral("udlExtensions"));
	top->addRow(QStringLiteral("Ext.:"), ext);
	auto *tabs = new QTabWidget(&dialog);
	tabs->setObjectName(QStringLiteral("udlTabs"));
	layout->addWidget(tabs);
	QHash<int, QLineEdit *> fields;
	auto addRows = [&](const QString &title, std::initializer_list<int> ids) {
		auto *page = new QWidget(tabs);
		auto *form = new QFormLayout(page);
		for (const int id : ids)
		{
			auto *field = new QLineEdit(page);
			field->setObjectName(QStringLiteral("udlKeyword%1").arg(id));
			form->addRow(NppUdl::keywordNames().value(id) + QLatin1Char(':'), field);
			fields.insert(id, field);
		}
		tabs->addTab(page, title);
	};
	addRows(QStringLiteral("Keywords"), {SCE_USER_KWLIST_KEYWORDS1, SCE_USER_KWLIST_KEYWORDS2, SCE_USER_KWLIST_KEYWORDS3, SCE_USER_KWLIST_KEYWORDS4,
		SCE_USER_KWLIST_KEYWORDS5, SCE_USER_KWLIST_KEYWORDS6, SCE_USER_KWLIST_KEYWORDS7, SCE_USER_KWLIST_KEYWORDS8});
	addRows(QStringLiteral("Syntax"), {SCE_USER_KWLIST_COMMENTS, SCE_USER_KWLIST_OPERATORS1, SCE_USER_KWLIST_OPERATORS2,
		SCE_USER_KWLIST_NUMBER_PREFIX1, SCE_USER_KWLIST_NUMBER_PREFIX2, SCE_USER_KWLIST_NUMBER_EXTRAS1, SCE_USER_KWLIST_NUMBER_EXTRAS2,
		SCE_USER_KWLIST_NUMBER_SUFFIX1, SCE_USER_KWLIST_NUMBER_SUFFIX2, SCE_USER_KWLIST_NUMBER_RANGE});
	addRows(QStringLiteral("Folding"), {SCE_USER_KWLIST_FOLDERS_IN_CODE1_OPEN, SCE_USER_KWLIST_FOLDERS_IN_CODE1_MIDDLE, SCE_USER_KWLIST_FOLDERS_IN_CODE1_CLOSE,
		SCE_USER_KWLIST_FOLDERS_IN_CODE2_OPEN, SCE_USER_KWLIST_FOLDERS_IN_CODE2_MIDDLE, SCE_USER_KWLIST_FOLDERS_IN_CODE2_CLOSE,
		SCE_USER_KWLIST_FOLDERS_IN_COMMENT_OPEN, SCE_USER_KWLIST_FOLDERS_IN_COMMENT_MIDDLE, SCE_USER_KWLIST_FOLDERS_IN_COMMENT_CLOSE});
	addRows(QStringLiteral("Delimiters"), {SCE_USER_KWLIST_DELIMITERS});
	// Compatibility object names used by the behavioural probes and by the
	// familiar compact upstream workflow.
	auto *keywords = fields.value(SCE_USER_KWLIST_KEYWORDS1);
	keywords->setObjectName(QStringLiteral("udlKeywords1"));
	auto *comment = fields.value(SCE_USER_KWLIST_COMMENTS);
	comment->setObjectName(QStringLiteral("udlComments"));
	auto *delimiters = fields.value(SCE_USER_KWLIST_DELIMITERS);
	delimiters->setObjectName(QStringLiteral("udlDelimiters"));
	auto *styles = new QTableWidget(24, 5, &dialog);
	styles->setObjectName(QStringLiteral("udlStyleTable"));
	styles->setHorizontalHeaderLabels({QStringLiteral("fgColor"), QStringLiteral("bgColor"), QStringLiteral("fontStyle"), QStringLiteral("fontSize"), QStringLiteral("nesting")});
	for (int i = 0; i < 24; ++i)
		styles->setVerticalHeaderItem(i, new QTableWidgetItem(QString::fromLatin1(NppUdl::styleName(i))));
	tabs->addTab(styles, QStringLiteral("Styles"));
	auto sync = [&] {
		const auto *def = store.at(combo->currentIndex());
		ext->setText(def ? def->extensions : QString());
		for (auto it = fields.begin(); it != fields.end(); ++it)
			it.value()->setText(def ? def->keywords[it.key()] : QString());
		for (int row = 0; row < 24; ++row)
		{
			const NppUdl::Style style = def ? def->styles[row] : NppUdl::Style();
			const QStringList values{NppUdl::hexColour(style.foreground), NppUdl::hexColour(style.background),
				QString::number(style.fontStyle), style.fontSize ? QString::number(style.fontSize) : QString(), QString::number(style.nesting)};
			for (int column = 0; column < values.size(); ++column)
			{
				auto *item = styles->item(row, column);
				if (!item)
				{
					item = new QTableWidgetItem;
					styles->setItem(row, column, item);
				}
				item->setText(values[column]);
			}
		}
	};
	QObject::connect(combo, &QComboBox::currentIndexChanged, &dialog, sync);
	sync();
	auto applyFields = [&](NppUdl::Definition &def) {
		def.extensions = ext->text();
		for (auto it = fields.begin(); it != fields.end(); ++it)
			def.keywords[it.key()] = it.value()->text();
		for (int row = 0; row < 24; ++row)
		{
			auto &style = def.styles[row];
			style.present = true;
			style.foreground = NppUdl::colour(styles->item(row, 0) ? styles->item(row, 0)->text() : QString());
			style.background = NppUdl::colour(styles->item(row, 1) ? styles->item(row, 1)->text() : QString());
			style.fontStyle = styles->item(row, 2) ? styles->item(row, 2)->text().toInt() : 0;
			style.fontSize = styles->item(row, 3) ? styles->item(row, 3)->text().toInt() : 0;
			style.nesting = styles->item(row, 4) ? styles->item(row, 4)->text().toInt() : 0;
		}
	};
	auto errorBox = [&](const QString &error) {
		QMessageBox::warning(&dialog, QStringLiteral("UDL Error"), error.isEmpty() ? QStringLiteral("Cannot save the User Defined Language file") : error);
	};
	auto refresh = [&] {
		const QString selected = combo->currentText();
		combo->clear();
		for (const auto &def : store.definitions())
			combo->addItem(def.name);
		const int index = store.indexOfName(selected);
		combo->setCurrentIndex(index >= 0 ? index : 0);
		sync();
	};
	auto *buttons = new QHBoxLayout;
	layout->addLayout(buttons);
	auto addButton = [&](const QString &object, const QString &text) {
		auto *button = new QPushButton(text, &dialog);
		button->setObjectName(object);
		buttons->addWidget(button);
		return button;
	};
	auto *create = addButton(QStringLiteral("udlCreate"), QStringLiteral("Create New..."));
	auto *rename = addButton(QStringLiteral("udlRename"), QStringLiteral("Rename"));
	auto *remove = addButton(QStringLiteral("udlRemove"), QStringLiteral("Remove"));
	auto *import = addButton(QStringLiteral("udlImport"), QStringLiteral("Import..."));
	auto *save = addButton(QStringLiteral("udlSaveAs"), QStringLiteral("Save As..."));
	auto *close = addButton(QStringLiteral("udlClose"), QStringLiteral("Close"));
	QObject::connect(close, &QPushButton::clicked, &dialog, [&] {
		// Editing the selected definition is live in the original dialog. The
		// close action is therefore a real save operation: a write refusal or
		// malformed target keeps the dialog open instead of silently losing or
		// partially rewriting the user's XML.
		const int index = combo->currentIndex();
		if (const auto *old = store.at(index))
		{
			auto def = *old;
			applyFields(def);
			// Byte-preservation boundary: merely opening/closing the dialog is
			// not a write. Only an actual semantic field change enters the
			// freshness-checked Store merge path.
			if (!NppUdl::sameDefinition(def, *old))
			{
				QString error;
				if (!store.replace(index, def, &error))
				{
					errorBox(error);
					return;
				}
			}
		}
		dialog.accept();
	});
	QObject::connect(create, &QPushButton::clicked, &dialog, [&] {
		bool ok = false;
		const QString name = QInputDialog::getText(&dialog, QStringLiteral("Create New Language..."), QStringLiteral("Name"), QLineEdit::Normal, QString(), &ok).trimmed();
		if (!ok || name.isEmpty())
			return;
		if (store.byName(name))
		{
			errorBox(QStringLiteral("This name is used by another language."));
			return;
		}
		NppUdl::Definition def;
		def.name = name;
		applyFields(def);
		QString error;
		if (!store.add(def, &error))
		{
			errorBox(error);
			return;
		}
		store.reload();
		refresh();
		combo->setCurrentIndex(store.indexOfName(name));
		sync();
	});
	QObject::connect(rename, &QPushButton::clicked, &dialog, [&] {
		const int index = combo->currentIndex();
		const auto *old = store.at(index);
		if (!old)
			return;
		bool ok = false;
		const QString name = QInputDialog::getText(&dialog, QStringLiteral("Rename Current Language Name"), QStringLiteral("Name"), QLineEdit::Normal, old->name, &ok).trimmed();
		if (!ok || name.isEmpty() || name == old->name)
			return;
		if (store.byName(name))
		{
			errorBox(QStringLiteral("This name is used by another language."));
			return;
		}
		auto def = *old;
		def.name = name;
		applyFields(def);
		QString error;
		if (!store.replace(index, def, &error))
		{
			errorBox(error);
			return;
		}
		store.reload();
		refresh();
		combo->setCurrentIndex(store.indexOfName(name));
		sync();
	});
	QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
		const int index = combo->currentIndex();
		const auto *old = store.at(index);
		if (!old)
			return;
		if (QMessageBox::question(&dialog, QStringLiteral("User Defined Language"), QStringLiteral("Remove current language?")) != QMessageBox::Yes)
			return;
		QString error;
		if (!store.remove(index, &error))
		{
			errorBox(error);
			return;
		}
		store.reload();
		refresh();
	});
	QObject::connect(import, &QPushButton::clicked, &dialog, [&] {
		const QString path = QFileDialog::getOpenFileName(&dialog, QStringLiteral("Import"), QString(), QStringLiteral("UDL (*.xml);;All files (*)"));
		if (path.isEmpty())
			return;
		int added = 0;
		QString error;
		if (!store.importFile(path, &added, &error))
		{
			errorBox(error);
			return;
		}
		QMessageBox::information(&dialog, QStringLiteral("User Defined Language"), QStringLiteral("Import successful."));
		store.reload();
		refresh();
	});
	QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
		const int index = combo->currentIndex();
		const auto *old = store.at(index);
		if (!old)
			return;
		auto def = *old;
		applyFields(def);
		// Export must never rewrite the profile, especially when the user
		// cancels the file dialog. It writes only the explicitly accepted target.
		const QString path = QFileDialog::getSaveFileName(&dialog, QStringLiteral("Export"), def.name + QStringLiteral(".xml"), QStringLiteral("UDL (*.xml);;All files (*)"));
		if (!path.isEmpty())
		{
			QString error;
			if (!store.exportDefinition(def, path, &error))
				errorBox(error);
		}
	});
	QHash<int, QString> before;
	for (int i = 0; i < store.count(); ++i)
		before.insert(IDM_LANG_USER + 1 + i, store.at(i)->name);
	dialog.exec();
	refreshUserLanguageMenu();
	// NPPM_INTERNAL_RENAME/REMOVE_USERLANG of the original: buffers follow the
	// language NAME across index shifts; a removed language falls back to text.
	for (auto *page : allPages())
	{
		const int oldCommand = page->doc->language;
		if (!NppUdl::isCommand(oldCommand))
			continue;
		const QString oldName = before.value(oldCommand);
		const int newCommand = oldName.isEmpty() ? 0 : store.commandForName(oldName);
		setDocumentLanguage(page, newCommand ? newCommand : IDM_LANG_TEXT, true);
		page->doc->manualLanguage = newCommand != 0;
	}
	if (auto *page = currentDocument())
		updateActiveInfo(page);
}

namespace {

// The private channel of one instance transfer: an abstract unix socket —
// no filesystem object at all, so there is nothing to inherit, predict or
// clean up beyond closing the descriptor. The random name is the token of
// the handshake; the receiver connects back and reports which revision it
// actually loaded. Linux abstract namespace — exactly the local system
// link this port is allowed to rely on.
int transferSocket(const QByteArray &name, bool server)
{
	const int fd = ::socket(AF_UNIX, (server ? SOCK_STREAM : SOCK_STREAM) | SOCK_CLOEXEC | (server ? SOCK_NONBLOCK : 0), 0);
	if (fd < 0)
		return -1;
	sockaddr_un address{};
	address.sun_family = AF_UNIX;
	address.sun_path[0] = '\0';
	const int length = qMin<int>(name.size(), sizeof(address.sun_path) - 2);
	std::memcpy(address.sun_path + 1, name.constData(), length);
	const auto total = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + length);
	const bool ok = server ? ::bind(fd, reinterpret_cast<sockaddr *>(&address), total) == 0 && ::listen(fd, 1) == 0
		: ::connect(fd, reinterpret_cast<sockaddr *>(&address), total) == 0;
	if (!ok)
	{
		::close(fd);
		return -1;
	}
	return fd;
}

QByteArray transferChannelName()
{
	return QByteArray("npp-transfer-") + QUuid::createUuid().toString(QUuid::WithoutBraces).toUtf8();
}

} // namespace

void PreviewWindow::openInNewInstance(bool move)
{
	auto *page = currentDocument();
	// The walls of Notepad_plus.cpp:2826-2827, re-checked at execution time:
	// a dirty, untitled or inaccessible buffer never reaches this command —
	// the document on disk IS the confirmed saved version, so closing the
	// tab here afterwards cannot lose a single unsaved byte by construction.
	if (!page || page->doc->source != Source::File || page->isDirty() || page->doc->unavailable)
		return;
	const QString path = page->doc->path;
	// docOpenInNewInstance (Notepad_plus.cpp:5119): the quoted file first,
	// then -multiInst -nosession, then the language — user-defined languages use
	// the original's separate -udl=<name> handoff rather than -ludf.
	QStringList args{path, QStringLiteral("-multiInst"), QStringLiteral("-nosession")};
	if (NppUdl::isCommand(page->doc->language))
	{
		const QString udl = NppUdl::Store::instance().nameForCommand(page->doc->language);
		if (!udl.isEmpty())
			args.append(QStringLiteral("-udl=") + udl);
	}
	else if (const QString lang = Languages::internalName(page->doc->language); !lang.isEmpty())
		args.append(QStringLiteral("-l") + lang);
	const auto caret = page->send(SCI_GETCURRENTPOS);
	args.append(QStringLiteral("-n") + QString::number(page->send(SCI_LINEFROMPOSITION, caret) + 1));
	args.append(QStringLiteral("-c") + QString::number(page->send(SCI_GETCOLUMN, caret) + 1));
	// The move is confirmed by the receiving process over a private abstract
	// unix socket created solely for this transfer: the revision of the
	// document in memory right now — stat stamp plus the digest of the exact
	// loaded bytes — is what the child must report after genuinely loading
	// that file. A moved-away, replaced or unreadable disk file produces no
	// (or a different) acknowledgement and this window then keeps its copy —
	// the original document in memory is never traded for a process that
	// merely started. Nothing is written to any outside-chosen path: the
	// channel exists only as a kernel object owned by this operation.
	const QString expected = page->doc->diskStamp;
	const QString originalPath = path;
	DocumentState *const docIdentity = page->doc.get();
	int ackFd = -1;
	if (move)
	{
		const QByteArray channel = transferChannelName();
		ackFd = transferSocket(channel, true);
		if (ackFd >= 0)
			args.append(QStringLiteral("-transferAck=") + QString::fromUtf8(channel));
	}
	// The real installed launcher of this very build — never a test double:
	// the path of the running binary itself, started as an independent
	// process with no shell in between, so any Unicode or spacing of the
	// document path travels as exactly one argument.
	qint64 pid = 0;
	if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), args, QString(), &pid) || pid <= 0)
	{
		if (ackFd >= 0)
			::close(ackFd);
		showFileError(NppUiLanguage::commandCaption(move ? IDM_VIEW_GOTO_NEW_INSTANCE : IDM_VIEW_LOAD_IN_NEW_INSTANCE),
			NppUiLanguage::port("view.instance-launch-failed"), path);
		return;
	}
	if (!move)
		return;
	if (ackFd < 0)
		return; // no handshake could be arranged: the safe side is keeping the document
	// Await the receiver's revision report, then close exactly the document
	// the transfer started from: same page, same DocumentState identity,
	// same path and the same clean version it still represents. Saving or
	// Save-As meanwhile moves the version or the path on and the transfer is
	// off — the user's newer state always wins. The view is found through
	// tabsFor: whichever pane is active now is irrelevant.
	struct PendingReport
	{
		int fd = -1;
		QByteArray bytes;
		~PendingReport()
		{
			if (fd >= 0)
				::close(fd);
		}
	};
	QPointer<DocumentPage> target(page);
	auto state = std::make_shared<int>(0); // 0 waiting, 1 confirmed, 2 refused
	auto pending = std::make_shared<PendingReport>();
	auto timer = new QTimer(this);
	timer->setInterval(200);
	const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 30000;
	connect(timer, &QTimer::timeout, this,
		[this, timer, target, expected, originalPath, docIdentity, ackFd, state, pending, deadline, pid] {
		if (*state == 0)
		{
			// The accepted connection survives across polls through the state
			// object: the bytes of a tiny report may simply not have arrived
			// in the same instant — EAGAIN means keep waiting, EOF before any
			// byte means the peer confirms nothing. Bounded by construction:
			// a revision stamp is a line of digits and hex — anything beyond
			// a few kilobytes is not a handshake at all and never matches.
			if (*state == 0 && pending->fd < 0)
			{
				const int connection = ::accept4(ackFd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
				if (connection >= 0)
				{
					// Only the very instance this transfer launched may confirm
					// it: the peer credentials of the connection are the kernel's
					// own record, not anything the sender claims. A foreign or
					// unrelated client is dropped and the wait continues — the
					// honest receiver still has until the deadline to connect.
					ucred cred{};
					socklen_t credLength = sizeof(cred);
					if (::getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &cred, &credLength) == 0
						&& credLength == sizeof(cred)
						&& cred.pid == static_cast<pid_t>(pid) && cred.uid == ::getuid())
						pending->fd = connection;
					else
						::close(connection);
				}
			}
			if (pending->fd >= 0)
			{
				char chunk[1024];
				const auto received = ::recv(pending->fd, chunk, sizeof(chunk), MSG_DONTWAIT);
				if (received > 0)
				{
					pending->bytes.append(chunk, static_cast<int>(received));
					if (pending->bytes.size() > 4096 || pending->bytes.contains('\n'))
					{
						*state = QString::fromUtf8(pending->bytes.left(4096)).trimmed() == expected ? 1 : 2;
						::close(pending->fd);
						pending->fd = -1;
					}
				}
				else if (received == 0 || (received < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
				{
					if (!pending->bytes.isEmpty())
						*state = QString::fromUtf8(pending->bytes.left(4096)).trimmed() == expected ? 1 : 2;
					else
						*state = 2; // a channel peer that says nothing confirms nothing
					::close(pending->fd);
					pending->fd = -1;
				}
			}
		}
		const bool expired = QDateTime::currentMSecsSinceEpoch() > deadline;
		if (*state == 0 && !expired)
			return;
		timer->stop();
		timer->deleteLater();
		::close(ackFd); // closing the descriptor retires the abstract socket itself
		if (*state != 1 || !target)
			return;
		if (target->doc.get() != docIdentity || target->doc->path != originalPath
			|| target->doc->diskStamp != expected || target->isDirty())
			return;
		if (allPages().size() <= 1)
		{
			close();
			return;
		}
		auto *view = tabsFor(target);
		if (!view)
			return;
		if (!peerIn(target, otherView(view)) && !mayClose(target))
			return;
		removePage(target);
		normalizeViews();
		activatePage(currentDocument());
		periodicSnapshot();
	});
	timer->start();
}

namespace {

// The exact desktop-entry ids of one browser product — native and packaged
// spellings of that product only. Chromium is NOT Chrome and another vendor
// is never an answer, exactly like the original looking for the concrete
// chrome.exe, firefox.exe or msedge.exe of one manufacturer.
QStringList browserIds(int id)
{
	if (id == IDM_VIEW_IN_FIREFOX)
		return {QStringLiteral("org.mozilla.firefox.desktop"), QStringLiteral("firefox.desktop")};
	if (id == IDM_VIEW_IN_CHROME)
		return {QStringLiteral("com.google.Chrome.desktop"), QStringLiteral("google-chrome.desktop")};
	if (id == IDM_VIEW_IN_EDGE)
		return {QStringLiteral("com.microsoft.Edge.desktop"), QStringLiteral("microsoft-edge.desktop")};
	return {};
}

// The registered application of the concrete product through the normal
// Linux desktop API: GIO resolves the exact desktop id — including Flatpak
// and other packaged registrations — and performs the documented Exec field
// expansion itself, at the field code's own position in the command line.
GDesktopAppInfo *browserApplication(int id)
{
	for (const auto &desktopId : browserIds(id))
		if (auto *application = g_desktop_app_info_new(desktopId.toUtf8().constData()))
			return application;
	return nullptr;
}

} // namespace

void PreviewWindow::viewInBrowser(int id)
{
	auto *page = currentDocument();
	// The original silently does nothing for an untitled buffer and opens
	// the file exactly as it exists on disk — unsaved edits are not exported.
	if (!page || page->doc->source != Source::File)
		return;
	// The concrete registered program of each command, never the default
	// browser: on Linux the registration means the executable of that
	// product being present, exactly like the App Paths registry entry the
	// original looks up. IE has no Linux installation at all — there the
	// original's own localized "cannot be found" box is the honest behavior.
	// The desktop registration through the normal Linux desktop API is the
	// primary truth: GIO itself expands the entry's field codes at their own
	// positions, so a forwarding-style Exec passes the file exactly where
	// the registration asks for it. A plain executable of the same product
	// on PATH is the fallback, like the original's plain program name.
	if (auto *application = browserApplication(id))
	{
		g_autoptr(GFile) file = g_file_new_for_path(QFile::encodeName(page->doc->path).constData());
		GList files{file, nullptr, nullptr};
		g_autoptr(GError) error = nullptr;
		const bool launched = g_app_info_launch(G_APP_INFO(application), &files, nullptr, &error);
		g_object_unref(application);
		if (launched)
			return;
	}
	QStringList candidates;
	if (id == IDM_VIEW_IN_FIREFOX)
		candidates = {QStringLiteral("firefox")};
	else if (id == IDM_VIEW_IN_CHROME)
		candidates = {QStringLiteral("google-chrome"), QStringLiteral("google-chrome-stable")};
	else if (id == IDM_VIEW_IN_EDGE)
		candidates = {QStringLiteral("microsoft-edge"), QStringLiteral("microsoft-edge-stable")};
	QString program;
	for (const auto &candidate : candidates)
	{
		program = QStandardPaths::findExecutable(candidate);
		if (!program.isEmpty())
			break;
	}
	if (!program.isEmpty())
	{
		// One single argument, no shell: spaces, quotes, Unicode or a hash in
		// the path cannot split or reinterpret it, and an absolute path never
		// parses as an option no matter what the file is called.
		if (QProcess::startDetached(program, {page->doc->path}))
			return;
	}
	QMessageBox dialog(QMessageBox::Information,
		NppUiLanguage::message("ViewInBrowser", "title", QStringLiteral("View Current File in Browser")),
		NppUiLanguage::message("ViewInBrowser", "message", QStringLiteral("Application cannot be found in your system.")),
		QMessageBox::Ok, this);
	dialog.setOption(QMessageBox::Option::DontUseNativeDialog);
	dialog.exec();
}

namespace NppRun {

// The variable set of the original RunDlg.cpp: exactly the documented names,
// same meanings. EXT_PART keeps the leading dot, like PathFindExtension.
QString variableValue(const QString &name, DocumentPage *page)
{
	const QString path = page && page->doc->source == Source::File ? page->doc->path : QString();
	if (name == QStringLiteral("FULL_CURRENT_PATH"))
		return path;
	if (name == QStringLiteral("CURRENT_DIRECTORY"))
		return path.isEmpty() ? QString() : QFileInfo(path).absolutePath();
	if (name == QStringLiteral("FILE_NAME"))
		return path.isEmpty() ? QString() : QFileInfo(path).fileName();
	if (name == QStringLiteral("NAME_PART"))
		return path.isEmpty() ? QString() : QFileInfo(path).completeBaseName();
	if (name == QStringLiteral("EXT_PART"))
	{
		const QString suffix = path.isEmpty() ? QString() : QFileInfo(path).suffix();
		return suffix.isEmpty() ? QString() : QStringLiteral(".") + suffix;
	}
	if (name == QStringLiteral("CURRENT_WORD"))
	{
		if (!page)
			return QString();
		// This Scintilla returns the plain character count without a terminator.
		const auto length = page->send(SCI_GETSELTEXT, 0, 0);
		if (length > 0)
		{
			QByteArray bytes(static_cast<int>(length) + 1, '\0');
			page->send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(bytes.data()));
			bytes.truncate(static_cast<int>(length));
			return QString::fromUtf8(bytes);
		}
		const auto caret = page->send(SCI_GETCURRENTPOS);
		const auto start = page->send(SCI_WORDSTARTPOSITION, caret, 1);
		const auto end = page->send(SCI_WORDENDPOSITION, caret, 1);
		if (end <= start)
			return QString();
		QByteArray bytes(static_cast<int>(end - start + 1), '\0');
		Sci_TextRangeFull range{};
		range.chrg.cpMin = start;
		range.chrg.cpMax = end;
		range.lpstrText = bytes.data();
		page->send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
		return QString::fromUtf8(bytes.constData());
	}
	if (name == QStringLiteral("NPP_DIRECTORY"))
		return QCoreApplication::applicationDirPath();
	if (name == QStringLiteral("NPP_FULL_FILE_PATH"))
		return QCoreApplication::applicationFilePath();
	// The original passes the Scintilla values through unchanged — both are
	// zero-based (SCI_LINEFROMPOSITION / SCI_GETCOLUMN of the caret), a
	// documented quirk every upstream command line relies on.
	if (name == QStringLiteral("CURRENT_LINE"))
		return page ? QString::number(page->send(SCI_LINEFROMPOSITION, page->send(SCI_GETCURRENTPOS))) : QStringLiteral("0");
	if (name == QStringLiteral("CURRENT_COLUMN"))
		return page ? QString::number(page->send(SCI_GETCOLUMN, page->send(SCI_GETCURRENTPOS))) : QStringLiteral("0");
	if (name == QStringLiteral("CURRENT_LINESTR"))
	{
		if (!page)
			return QString();
		const auto caret = page->send(SCI_GETCURRENTPOS);
		const auto line = page->send(SCI_LINEFROMPOSITION, caret);
		// SCI_LINELENGTH counts the line ending too, and the original copies
		// exactly those bytes — the trailing CR/LF is part of the value when
		// the line has one; the final line without a terminator yields none.
		const auto start = page->send(SCI_POSITIONFROMLINE, line);
		const auto length = page->send(SCI_LINELENGTH, line);
		QByteArray bytes(static_cast<int>(length + 1), '\0');
		Sci_TextRangeFull range{};
		range.chrg.cpMin = start;
		range.chrg.cpMax = start + length;
		range.lpstrText = bytes.data();
		page->send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
		return QString::fromUtf8(bytes.constData());
	}
	return QString(); // VAR_NOT_RECOGNIZED — copied through verbatim by the caller
}

// expandNppEnvironmentStrs of the original: unknown or unclosed $(...) survive
// literally, exactly as upstream.
QString expandVariables(const QString &input, DocumentPage *page)
{
	static const QRegularExpression pattern(QStringLiteral(R"re(\$\(([A-Z_]+)\))re"));
	QString result = input;
	int offset = 0;
	for (;;)
	{
		const auto match = pattern.match(result, offset);
		if (!match.hasMatch())
			break;
		const QString name = match.captured(1);
		static const QSet<QString> known{QStringLiteral("FULL_CURRENT_PATH"), QStringLiteral("CURRENT_DIRECTORY"),
			QStringLiteral("FILE_NAME"), QStringLiteral("NAME_PART"), QStringLiteral("EXT_PART"),
			QStringLiteral("CURRENT_WORD"), QStringLiteral("NPP_DIRECTORY"), QStringLiteral("NPP_FULL_FILE_PATH"),
			QStringLiteral("CURRENT_LINE"), QStringLiteral("CURRENT_COLUMN"), QStringLiteral("CURRENT_LINESTR")};
		if (!known.contains(name))
		{
			offset = static_cast<int>(match.capturedEnd());
			continue;
		}
		const QString value = variableValue(name, page);
		result.replace(static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedLength()), value);
		offset = static_cast<int>(match.capturedStart()) + value.size();
	}
	return result;
}

// Command::extractArgs of the original: the program token ends at the first
// space OUTSIDE double quotes, quotes toggle but stay in the token. The rest
// is the argument string, trimmed of surrounding spaces.
inline std::pair<QString, QString> extractProgramArgs(const QString &cmdline)
{
	bool quoted = false;
	int i = 0;
	for (; i < cmdline.size(); ++i)
	{
		if (cmdline[i] == u' ' && !quoted)
			break;
		if (cmdline[i] == u'"')
			quoted = !quoted;
	}
	QString program = cmdline.left(i);
	QString args;
	if (i < cmdline.size())
	{
		while (i < cmdline.size() && cmdline[i] == u' ')
			++i;
		args = cmdline.mid(i);
		while (args.endsWith(u' '))
			args.chop(1);
	}
	return {program, args};
}

// The documented Linux argument model of this port: there is no shell at all,
// so nothing in the substituted values can ever become another command or a
// shell expansion. Tokens are separated by unquoted whitespace; double quotes
// group (inside them a backslash escapes only the quote and the backslash
// itself), outside quotes a backslash makes the next character literal. A path
// with spaces or cyrillic therefore travels as exactly one argument when the
// user wrote it quoted — the same authoring rule the original documents.
QStringList parseArguments(const QString &input)
{
	QStringList result;
	QString current;
	bool inToken = false, quoted = false;
	for (int i = 0; i < input.size(); ++i)
	{
		const QChar c = input[i];
		if (!quoted && c.isSpace())
		{
			if (inToken)
			{
				result.append(current);
				current.clear();
				inToken = false;
			}
			continue;
		}
		inToken = true;
		if (c == u'"')
		{
			quoted = !quoted;
			continue;
		}
		if (c == u'\\' && i + 1 < input.size() && (!quoted || input[i + 1] == u'"' || input[i + 1] == u'\\'))
		{
			current.append(input[++i]);
			continue;
		}
		current.append(c);
	}
	if (inToken)
		result.append(current);
	return result;
}

inline QString stripQuotes(const QString &token)
{
	return parseArguments(token).value(0, token);
}

} // namespace NppRun
namespace {

// Parsing keeps the spacing-only text nodes of foreign extensions: the
// default QDomDocument mode strips them, which would silently damage
// sections this editor does not even know about.
QDomDocument parseShortcutsXml(const QByteArray &bytes, bool *ok = nullptr)
{
	QDomDocument doc;
	const auto result = doc.setContent(bytes, QDomDocument::ParseOption::PreserveSpacingOnlyNodes);
	const bool parsed = static_cast<bool>(result);
	if (ok)
		*ok = parsed;
	return parsed ? doc : QDomDocument();
}

// Serialization must never lie about the encoding: QDomDocument always
// renders UTF-8, while a file originally saved as UTF-16 carries a matching
// declaration — writing the UTF-8 bytes under the UTF-16 declaration
// produces a document no XML parser can read. The original encoding family
// is preserved: UTF-16 input is re-encoded as UTF-16 with its BOM, anything
// else is normalized to UTF-8 with a truthful declaration. All character
// data survives either way because parsing decoded it into QString first.
QByteArray serializeShortcutsXml(QDomDocument &doc, const QByteArray &originalBytes)
{
	QString text = doc.toString(2);
	const bool utf16le = originalBytes.startsWith("\xFF\xFE");
	const bool utf16be = originalBytes.startsWith("\xFE\xFF") && !utf16le;
	if (utf16le || utf16be)
	{
		QStringEncoder encoder(utf16le ? QStringConverter::Utf16LE : QStringConverter::Utf16BE,
			QStringEncoder::Flag::WriteBom);
		return encoder.encode(text);
	}
	// Normalize to UTF-8 with a declaration that tells the truth.
	static const QRegularExpression encoding(QStringLiteral("encoding\\s*=\\s*([\"'])[^\"']*\\1"),
		QRegularExpression::CaseInsensitiveOption);
	if (text.contains(encoding))
		text.replace(encoding, QStringLiteral("encoding=\"UTF-8\""));
	return text.toUtf8();
}

QString boolYesNo(bool value)
{
	return value ? QStringLiteral("yes") : QStringLiteral("no");
}

} // namespace

// The profile shortcuts.xml next to the other user configuration. Loading is
// tolerant exactly like the original: a missing file simply means no user
// commands, a broken one loads nothing and — crucially — is never overwritten
// by the save path below.
void PreviewWindow::loadUserCommands()
{
	_shortcutsLoadAttempted = true;
	const QString path = QFileInfo(_preferences.fileName()).absolutePath() + QStringLiteral("/shortcuts.xml");
	_userCommands.clear();
	for (const int id : std::as_const(_internalXmlOverrideIds))
		_menus.clearShortcutOverride(id);
	_internalXmlOverrideIds.clear();
	_pluginXmlOverrides.clear();
	for (const auto &plugin : std::as_const(_pluginCommands))
	{
		if (!plugin.action)
			continue;
		if (plugin.defaultShortcut.isEmpty())
			plugin.action->setShortcuts({});
		else
			plugin.action->setShortcut(QKeySequence(plugin.defaultShortcut));
	}
	resetScintillaCommands();
	applyAllScintillaKeys();
	_shortcutsBaseline.clear();
	_shortcutsLoadExisted = false;
	QFile file(path);
	if (!file.exists())
		return;
	_shortcutsLoadExisted = true;
	if (!file.open(QIODevice::ReadOnly))
		return;
	const QByteArray bytes = file.readAll();
	_shortcutsBaseline = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
	bool parsedOk = false;
	const QDomDocument doc = parseShortcutsXml(bytes, &parsedOk);
	if (!parsedOk)
		return; // broken file: no commands, and the save path refuses to clobber it
	// Like the original, the saved commands are always listed in the Run menu —
	// the integrity check gates only their execution, never their visibility.
	const auto root = doc.documentElement();
	if (root.isNull() || root.tagName() != QStringLiteral("NotepadPlus"))
		return;

	const auto strokeOf = [](const QDomElement &node) {
		NppShortcutMapper::KeyStroke key;
		key.ctrl = node.attribute(QStringLiteral("Ctrl")) == QStringLiteral("yes");
		key.alt = node.attribute(QStringLiteral("Alt")) == QStringLiteral("yes");
		key.shift = node.attribute(QStringLiteral("Shift")) == QStringLiteral("yes");
		key.key = node.attribute(QStringLiteral("Key")).toInt();
		if (!key.key)
			key.ctrl = key.alt = key.shift = false;
		return key;
	};

	const auto internal = root.firstChildElement(QStringLiteral("InternalCommands"));
	for (auto node = internal.firstChildElement(QStringLiteral("Shortcut")); !node.isNull();
		node = node.nextSiblingElement(QStringLiteral("Shortcut")))
	{
		const int id = node.attribute(QStringLiteral("id")).toInt();
		if (!id || !_menus.command(id))
			continue;
		const auto key = strokeOf(node);
		QList<QKeySequence> sequences;
		if (const QKeySequence sequence = key.sequence(); !sequence.isEmpty())
			sequences.append(sequence);
		_menus.setShortcutOverride(id, sequences);
		if (!_internalXmlOverrideIds.contains(id))
			_internalXmlOverrideIds.append(id);
	}

	const auto plugins = root.firstChildElement(QStringLiteral("PluginCommands"));
	for (auto node = plugins.firstChildElement(QStringLiteral("PluginCommand")); !node.isNull();
		node = node.nextSiblingElement(QStringLiteral("PluginCommand")))
	{
		const QString moduleName = node.attribute(QStringLiteral("moduleName"));
		const int internalID = node.attribute(QStringLiteral("internalID"), QStringLiteral("-1")).toInt();
		if (moduleName.isEmpty() || internalID < 0)
			continue;
		const auto key = strokeOf(node);
		const QString lookup = moduleName.toLower() + u'\n' + QString::number(internalID);
		_pluginXmlOverrides.insert(lookup, key);
		for (const auto &plugin : _pluginCommands)
		{
			if (!plugin.action || plugin.internalID != internalID || plugin.moduleName.compare(moduleName, Qt::CaseInsensitive) != 0)
				continue;
			const QKeySequence sequence = key.sequence();
			plugin.action->setShortcuts(sequence.isEmpty() ? QList<QKeySequence>() : QList<QKeySequence>{sequence});
		}
	}

	const auto scintillaKeys = root.firstChildElement(QStringLiteral("ScintillaKeys"));
	for (auto child = scintillaKeys.firstChildElement(); !child.isNull(); child = child.nextSiblingElement())
	{
		if (child.tagName() != QStringLiteral("ScintillaKey") && child.tagName() != QStringLiteral("ScintKey"))
			continue;
		const int scintillaId = child.attribute(QStringLiteral("ScintID"), QStringLiteral("-1")).toInt();
		const int menuCmdId = child.attribute(QStringLiteral("menuCmdID"), QStringLiteral("-1")).toInt();
		for (auto &command : _scintillaCommands)
		{
			if (command.scintillaId != scintillaId || command.menuCmdId != menuCmdId)
				continue;
			command.keys.clear();
			const auto first = strokeOf(child);
			if (first.key)
				command.keys.append(first);
			for (auto next = child.firstChildElement(QStringLiteral("NextKey")); !next.isNull();
				next = next.nextSiblingElement(QStringLiteral("NextKey")))
			{
				const auto key = strokeOf(next);
				if (key.key)
					command.keys.append(key);
			}
			break;
		}
	}
	applyAllScintillaKeys();

	for (auto section = root.firstChildElement(QStringLiteral("UserDefinedCommands")); !section.isNull(); section = QDomElement())
	{
		for (auto node = section.firstChildElement(QStringLiteral("Command")); !node.isNull();
			node = node.nextSiblingElement(QStringLiteral("Command")))
		{
			RunUserCommand command;
			command.name = node.attribute(QStringLiteral("name"));
			command.ctrl = node.attribute(QStringLiteral("Ctrl")) == QStringLiteral("yes");
			command.alt = node.attribute(QStringLiteral("Alt")) == QStringLiteral("yes");
			command.shift = node.attribute(QStringLiteral("Shift")) == QStringLiteral("yes");
			command.key = node.attribute(QStringLiteral("Key")).toInt();
			command.cmdline = node.text();
			if (!command.name.isEmpty() && !command.cmdline.isEmpty())
				_userCommands.append(command);
		}
	}
	loadMacros(doc);
	rebuildMacroMenu();
	updateMacroState();
}

// Opens the real shortcuts.xml for review the way the original does. No
// monitoring is ever implied here, and the read-only mode is applied only to
// the page identified by path — never to whatever happens to be current. A
// file the user already opened for editing keeps the user's unsaved edits
// and its mode untouched: the review must not destroy user data.
void PreviewWindow::openShortcutsForReview()
{
	const QString path = QFileInfo(_preferences.fileName()).absolutePath() + QStringLiteral("/shortcuts.xml");
	if (auto *page = findFile(QFileInfo(path).absoluteFilePath()))
	{
		activatePage(page);
		return;
	}
	openPaths(QStringList() << path);
	if (auto *page = findFile(QFileInfo(path).absoluteFilePath()))
	{
		activatePage(page);
		page->send(SCI_SETREADONLY, 1, 0);
	}
}

// The execution-time integrity check of the original (NppCommands.cpp): the
// saved commands are always visible, but running one requires the on-disk
// content to be exactly what the user last confirmed with
// "Validate shortcuts.xml" (or what this editor itself wrote). On a mismatch
// the real file opens read-only for review and the upstream warning explains
// the confirmation step; the command is not executed. Returns the confirmed
// bytes on success.
bool PreviewWindow::trustedShortcutsBytes(QByteArray *bytesOut)
{
	const QString path = QFileInfo(_preferences.fileName()).absolutePath() + QStringLiteral("/shortcuts.xml");
	QFile file(path);
	QString key;
	if (file.exists() && file.open(QIODevice::ReadOnly))
	{
		const QByteArray bytes = file.readAll();
		const QString hash = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
		const QSettings freshSettings(_preferences.fileName(), QSettings::IniFormat);
		const QString trusted = freshSettings.value(QStringLiteral("run/shortcutsTrustedHash")).toString();
		if (!trusted.isEmpty() && trusted == hash)
		{
			if (bytesOut)
				*bytesOut = bytes;
			return true;
		}
		key = trusted.isEmpty() ? QStringLiteral("ShortcutsXmlHMACMissing") : QStringLiteral("ShortcutsXmlTampered");
	}
	else
		key = QStringLiteral("ShortcutsXmlTampered");
	openShortcutsForReview();
	// The upstream nativeLang texts, with the real Linux settings file name.
	QString text = NppUiLanguage::message(key.toLatin1().constData(), "message")
		.replace(QStringLiteral("config.xml"), QStringLiteral("linux-preview.ini"));
	// The review can be showing unsaved buffer edits while the mismatch
	// concerns the disk bytes: say so explicitly instead of letting the two
	// versions be confused, and point at the way out before validating.
	if (auto *review = findFile(QFileInfo(path).absoluteFilePath()); review && review->send(SCI_GETMODIFY))
		text += u'\n' + NppUiLanguage::port("run.review-dirty");
	QMessageBox::warning(this, NppUiLanguage::message(key.toLatin1().constData(), "title"), text);
	return false;
}

// Executes a user command by name. The command line is taken from the
// CURRENT confirmed file content — never from a stale string captured when
// the menu was built: if another instance confirmed a version where the
// command was edited, renamed or deleted, it is that version which decides.
void PreviewWindow::executeUserCommand(const QString &name)
{
	QByteArray bytes;
	if (!trustedShortcutsBytes(&bytes))
		return;
	bool parsedOk = false;
	const QDomDocument doc = parseShortcutsXml(bytes, &parsedOk);
	QString cmdline;
	if (parsedOk && doc.documentElement().tagName() == QStringLiteral("NotepadPlus"))
	{
		const auto section = doc.documentElement().firstChildElement(QStringLiteral("UserDefinedCommands"));
		for (auto node = section.firstChildElement(QStringLiteral("Command")); !node.isNull();
			node = node.nextSiblingElement(QStringLiteral("Command")))
			if (node.attribute(QStringLiteral("name")) == name)
			{
				cmdline = node.text();
				break;
			}
	}
	if (cmdline.isEmpty())
	{
		// The confirmed version no longer carries this command: say so and
		// refresh the menu to the file's truth.
		QMessageBox::information(this, NppUiLanguage::port("run.command-gone-title"),
			NppUiLanguage::port("run.command-gone").arg(name));
		loadUserCommands();
		rebuildRunMenu();
		return;
	}
	runCommandLine(cmdline);
}

// Saving a user command NEVER rewrites the document from scratch: the file
// is re-read fresh under an inter-instance lock, and only the missing Command
// nodes are appended to the existing DOM. Every previous command keeps all
// of its attributes (known or unknown), comments, macro/plugin/foreign
// sections and formatting survive because the parsed document itself is
// written back. The write is atomic (QSaveFile) and serialized between
// instances through an flock on a sidecar lock file, so two instances saving
// concurrently both keep their commands: the second writer re-reads inside
// the lock and merges onto the first writer's already committed content.
//
// Hard refusals — the original bytes are never replaced without a clear user
// decision:
//  - the file is corrupted or unreadable XML;
//  - the file is valid XML but its root is not NotepadPlus;
//  - the content is not the one the user last confirmed (an unreviewed
//    foreign file, a late creation by another program, a manual edit after
//    validation) — the user must review it and use "Validate shortcuts.xml"
//    first, exactly the confirmation the execution path requires;
//  - the file existed when this instance read it and has since been removed.
bool PreviewWindow::saveUserCommands(const RunUserCommand &newCommand, QString *errorOut)
{
	return updateShortcutsXml([&](QDomDocument &doc) {
		auto root = doc.documentElement();
		QDomElement section = root.firstChildElement(QStringLiteral("UserDefinedCommands"));
		if (section.isNull())
		{
			section = doc.createElement(QStringLiteral("UserDefinedCommands"));
			root.appendChild(section);
		}
		// Only the one command the user just asked to save joins the confirmed
		// document. Anything renamed, edited or deleted in this version must not
		// be resurrected from this instance's stale in-memory copy.
		bool present = false;
		for (auto node = section.firstChildElement(QStringLiteral("Command")); !node.isNull();
			node = node.nextSiblingElement(QStringLiteral("Command")))
		{
			if (node.attribute(QStringLiteral("name")) == newCommand.name && node.text() == newCommand.cmdline)
			{
				present = true;
				break;
			}
		}
		if (!present)
		{
			auto node = doc.createElement(QStringLiteral("Command"));
			node.setAttribute(QStringLiteral("name"), newCommand.name);
			node.setAttribute(QStringLiteral("Ctrl"), boolYesNo(newCommand.ctrl));
			node.setAttribute(QStringLiteral("Alt"), boolYesNo(newCommand.alt));
			node.setAttribute(QStringLiteral("Shift"), boolYesNo(newCommand.shift));
			node.setAttribute(QStringLiteral("Key"), newCommand.key);
			node.appendChild(doc.createTextNode(newCommand.cmdline));
			section.appendChild(node);
		}
		return true;
	}, errorOut);
}

bool PreviewWindow::saveInternalCommandShortcut(int id, const NppShortcutMapper::KeyStroke &key, QString *error)
{
	return updateShortcutsXml([&](QDomDocument &doc) {
		auto root = doc.documentElement();
		auto section = root.firstChildElement(QStringLiteral("InternalCommands"));
		if (section.isNull())
		{
			section = doc.createElement(QStringLiteral("InternalCommands"));
			root.appendChild(section);
		}
		QDomElement node;
		for (auto candidate = section.firstChildElement(QStringLiteral("Shortcut")); !candidate.isNull();
			candidate = candidate.nextSiblingElement(QStringLiteral("Shortcut")))
			if (candidate.attribute(QStringLiteral("id")).toInt() == id)
			{
				node = candidate;
				break;
			}
		if (node.isNull())
		{
			node = doc.createElement(QStringLiteral("Shortcut"));
			section.appendChild(node);
		}
		node.setAttribute(QStringLiteral("id"), id);
		node.setAttribute(QStringLiteral("Ctrl"), boolYesNo(key.ctrl));
		node.setAttribute(QStringLiteral("Alt"), boolYesNo(key.alt));
		node.setAttribute(QStringLiteral("Shift"), boolYesNo(key.shift));
		node.setAttribute(QStringLiteral("Key"), key.key);
		return true;
	}, error);
}

bool PreviewWindow::savePluginCommandShortcut(const QString &moduleName, int internalID,
	const NppShortcutMapper::KeyStroke &key, QString *error)
{
	return updateShortcutsXml([&](QDomDocument &doc) {
		auto root = doc.documentElement();
		auto section = root.firstChildElement(QStringLiteral("PluginCommands"));
		if (section.isNull())
		{
			section = doc.createElement(QStringLiteral("PluginCommands"));
			root.appendChild(section);
		}
		QDomElement node;
		for (auto candidate = section.firstChildElement(QStringLiteral("PluginCommand")); !candidate.isNull();
			candidate = candidate.nextSiblingElement(QStringLiteral("PluginCommand")))
			if (candidate.attribute(QStringLiteral("moduleName")).compare(moduleName, Qt::CaseInsensitive) == 0
				&& candidate.attribute(QStringLiteral("internalID")).toInt() == internalID)
			{
				node = candidate;
				break;
			}
		if (node.isNull())
		{
			node = doc.createElement(QStringLiteral("PluginCommand"));
			section.appendChild(node);
		}
		node.setAttribute(QStringLiteral("moduleName"), moduleName);
		node.setAttribute(QStringLiteral("internalID"), internalID);
		node.setAttribute(QStringLiteral("Ctrl"), boolYesNo(key.ctrl));
		node.setAttribute(QStringLiteral("Alt"), boolYesNo(key.alt));
		node.setAttribute(QStringLiteral("Shift"), boolYesNo(key.shift));
		node.setAttribute(QStringLiteral("Key"), key.key);
		return true;
	}, error);
}

bool PreviewWindow::saveScintillaCommandKeys(int scintillaId, int menuCmdId,
	const QVector<NppShortcutMapper::KeyStroke> &keys, QString *error)
{
	return updateShortcutsXml([&](QDomDocument &doc) {
		auto root = doc.documentElement();
		auto section = root.firstChildElement(QStringLiteral("ScintillaKeys"));
		if (section.isNull())
		{
			section = doc.createElement(QStringLiteral("ScintillaKeys"));
			root.appendChild(section);
		}
		QDomElement node;
		for (auto candidate = section.firstChildElement(); !candidate.isNull(); candidate = candidate.nextSiblingElement())
		{
			if ((candidate.tagName() == QStringLiteral("ScintillaKey") || candidate.tagName() == QStringLiteral("ScintKey"))
				&& candidate.attribute(QStringLiteral("ScintID")).toInt() == scintillaId
				&& candidate.attribute(QStringLiteral("menuCmdID")).toInt() == menuCmdId)
			{
				node = candidate;
				break;
			}
		}
		if (!node.isNull() && node.tagName() != QStringLiteral("ScintillaKey"))
		{
			section.removeChild(node);
			node = QDomElement();
		}
		if (node.isNull())
		{
			node = doc.createElement(QStringLiteral("ScintillaKey"));
			section.appendChild(node);
		}
		node.setAttribute(QStringLiteral("ScintID"), scintillaId);
		node.setAttribute(QStringLiteral("menuCmdID"), menuCmdId);
		for (auto child = node.firstChildElement(QStringLiteral("NextKey")); !child.isNull();)
		{
			const auto next = child.nextSiblingElement(QStringLiteral("NextKey"));
			node.removeChild(child);
			child = next;
		}
		const auto write = [](QDomElement target, const NppShortcutMapper::KeyStroke &key) {
			target.setAttribute(QStringLiteral("Ctrl"), boolYesNo(key.ctrl));
			target.setAttribute(QStringLiteral("Alt"), boolYesNo(key.alt));
			target.setAttribute(QStringLiteral("Shift"), boolYesNo(key.shift));
			target.setAttribute(QStringLiteral("Key"), key.key);
		};
		write(node, keys.value(0));
		for (int i = 1; i < keys.size(); ++i)
		{
			auto next = doc.createElement(QStringLiteral("NextKey"));
			write(next, keys[i]);
			node.appendChild(next);
		}
		return true;
	}, error);
}

bool PreviewWindow::saveMapperMacro(int index, const QString &originalName, const QString &name,
	const NppShortcutMapper::KeyStroke &key, bool remove, QString *error)
{
	(void)index;
	return updateShortcutsXml([&](QDomDocument &doc) {
		auto root = doc.documentElement();
		auto section = root.firstChildElement(QStringLiteral("Macros"));
		if (section.isNull())
		{
			if (remove)
				return true;
			section = doc.createElement(QStringLiteral("Macros"));
			root.appendChild(section);
		}
		for (auto node = section.firstChildElement(QStringLiteral("Macro")); !node.isNull();
			node = node.nextSiblingElement(QStringLiteral("Macro")))
		{
			if (node.attribute(QStringLiteral("name")) != originalName)
				continue;
			if (remove)
			{
				section.removeChild(node);
				return true;
			}
			node.setAttribute(QStringLiteral("name"), name);
			node.setAttribute(QStringLiteral("Ctrl"), boolYesNo(key.ctrl));
			node.setAttribute(QStringLiteral("Alt"), boolYesNo(key.alt));
			node.setAttribute(QStringLiteral("Shift"), boolYesNo(key.shift));
			node.setAttribute(QStringLiteral("Key"), key.key);
			return true;
		}
		return true;
	}, error);
}

bool PreviewWindow::saveMapperUserCommand(int index, const QString &originalName, const QString &name,
	const NppShortcutMapper::KeyStroke &key, bool remove, QString *error)
{
	(void)index;
	return updateShortcutsXml([&](QDomDocument &doc) {
		auto root = doc.documentElement();
		auto section = root.firstChildElement(QStringLiteral("UserDefinedCommands"));
		if (section.isNull())
		{
			if (remove)
				return true;
			section = doc.createElement(QStringLiteral("UserDefinedCommands"));
			root.appendChild(section);
		}
		for (auto node = section.firstChildElement(QStringLiteral("Command")); !node.isNull();
			node = node.nextSiblingElement(QStringLiteral("Command")))
		{
			if (node.attribute(QStringLiteral("name")) != originalName)
				continue;
			if (remove)
			{
				section.removeChild(node);
				return true;
			}
			node.setAttribute(QStringLiteral("name"), name);
			node.setAttribute(QStringLiteral("Ctrl"), boolYesNo(key.ctrl));
			node.setAttribute(QStringLiteral("Alt"), boolYesNo(key.alt));
			node.setAttribute(QStringLiteral("Shift"), boolYesNo(key.shift));
			node.setAttribute(QStringLiteral("Key"), key.key);
			return true;
		}
		return true;
	}, error);
}

QVector<NppShortcutMapper::Item> PreviewWindow::shortcutMapperItems() const
{
	using NppShortcutMapper::Item;
	using NppShortcutMapper::Kind;
	QVector<Item> result;
	int index = 0;
	for (const auto &command : _menus.commandInfos())
	{
		Item item;
		item.kind = Kind::MainMenu;
		item.id = command.id;
		item.index = index++;
		item.name = NppUiLanguage::dialog("ShortcutMapper/MainCommandNames", command.id, command.name);
		item.category = command.category;
		for (const auto &sequence : command.bindings)
		{
			const auto key = NppShortcutMapper::strokeFromSequence(sequence);
			if (key.key)
				item.keys.append(key);
		}
		result.append(item);
	}
	index = 0;
	for (const auto &macro : _namedMacros)
	{
		Item item;
		item.kind = Kind::Macro;
		item.id = index;
		item.index = index++;
		item.name = macro.name;
		if (macro.key)
			item.keys.append({macro.ctrl, macro.alt, macro.shift, macro.key});
		result.append(item);
	}
	index = 0;
	for (const auto &command : _userCommands)
	{
		Item item;
		item.kind = Kind::RunCommand;
		item.id = index;
		item.index = index++;
		item.name = command.name;
		if (command.key)
			item.keys.append({command.ctrl, command.alt, command.shift, command.key});
		result.append(item);
	}
	index = 0;
	for (const auto &plugin : _pluginCommands)
	{
		Item item;
		item.kind = Kind::PluginCommand;
		item.id = plugin.internalID;
		item.index = index++;
		item.name = plugin.title;
		item.category = plugin.moduleName;
		item.moduleName = plugin.moduleName;
		if (plugin.action && !plugin.action->shortcut().isEmpty())
		{
			const auto key = NppShortcutMapper::strokeFromSequence(plugin.action->shortcut());
			if (key.key)
				item.keys.append(key);
		}
		result.append(item);
	}
	index = 0;
	for (const auto &command : _scintillaCommands)
	{
		Item item;
		item.kind = Kind::ScintillaCommand;
		item.id = command.scintillaId;
		item.subId = command.menuCmdId;
		item.index = index++;
		item.name = command.name;
		item.keys = command.keys;
		result.append(item);
	}
	return result;
}

bool PreviewWindow::applyShortcutMapperItem(const NppShortcutMapper::Item &original,
	const NppShortcutMapper::Item &edited, QString *error)
{
	using NppShortcutMapper::Kind;
	const auto key = edited.keys.value(0);
	switch (original.kind)
	{
		case Kind::MainMenu:
		{
			if (!saveInternalCommandShortcut(original.id, key, error))
				return false;
			QList<QKeySequence> sequences;
			if (const QKeySequence sequence = key.sequence(); !sequence.isEmpty())
				sequences.append(sequence);
			_menus.setShortcutOverride(original.id, sequences);
			if (!_internalXmlOverrideIds.contains(original.id))
				_internalXmlOverrideIds.append(original.id);
			return true;
		}
		case Kind::Macro:
		{
			const int index = original.id;
			if (index < 0 || index >= _namedMacros.size() || edited.name.trimmed().isEmpty())
				return false;
			if (!saveMapperMacro(index, original.name, edited.name.trimmed(), key, false, error))
				return false;
			_namedMacros[index].name = edited.name.trimmed();
			_namedMacros[index].ctrl = key.ctrl;
			_namedMacros[index].alt = key.alt;
			_namedMacros[index].shift = key.shift;
			_namedMacros[index].key = key.key;
			rebuildMacroMenu();
			updateMacroState();
			return true;
		}
		case Kind::RunCommand:
		{
			const int index = original.id;
			if (index < 0 || index >= _userCommands.size() || edited.name.trimmed().isEmpty())
				return false;
			if (!saveMapperUserCommand(index, original.name, edited.name.trimmed(), key, false, error))
				return false;
			_userCommands[index].name = edited.name.trimmed();
			_userCommands[index].ctrl = key.ctrl;
			_userCommands[index].alt = key.alt;
			_userCommands[index].shift = key.shift;
			_userCommands[index].key = key.key;
			rebuildRunMenu();
			return true;
		}
		case Kind::PluginCommand:
		{
			for (const auto &plugin : _pluginCommands)
			{
				if (plugin.internalID != original.id || plugin.moduleName.compare(original.moduleName, Qt::CaseInsensitive) != 0)
					continue;
				if (!savePluginCommandShortcut(plugin.moduleName, plugin.internalID, key, error))
					return false;
				const QKeySequence sequence = key.sequence();
				if (plugin.action)
					plugin.action->setShortcuts(sequence.isEmpty() ? QList<QKeySequence>() : QList<QKeySequence>{sequence});
				_pluginXmlOverrides.insert(plugin.moduleName.toLower() + u'\n' + QString::number(plugin.internalID), key);
				return true;
			}
			return false;
		}
		case Kind::ScintillaCommand:
		{
			for (auto &command : _scintillaCommands)
			{
				if (command.scintillaId != original.id || command.menuCmdId != original.subId)
					continue;
				if (!saveScintillaCommandKeys(command.scintillaId, command.menuCmdId, edited.keys, error))
					return false;
				command.keys = edited.keys;
				applyAllScintillaKeys();
				return true;
			}
			return false;
		}
	}
	return false;
}

bool PreviewWindow::deleteShortcutMapperItem(const NppShortcutMapper::Item &item, QString *error)
{
	using NppShortcutMapper::Kind;
	const int index = item.id;
	if (item.kind == Kind::Macro)
	{
		if (index < 0 || index >= _namedMacros.size())
			return false;
		if (!saveMapperMacro(index, item.name, item.name, {}, true, error))
			return false;
		if (auto *action = _namedMacros[index].action)
		{
			if (_macroMenu)
				_macroMenu->removeAction(action);
			removeAction(action);
			delete action;
			_namedMacros[index].action = nullptr;
		}
		_namedMacros.removeAt(index);
		rebuildMacroMenu();
		updateMacroState();
		return true;
	}
	if (item.kind == Kind::RunCommand)
	{
		if (index < 0 || index >= _userCommands.size())
			return false;
		if (!saveMapperUserCommand(index, item.name, item.name, {}, true, error))
			return false;
		_userCommands.removeAt(index);
		rebuildRunMenu();
		return true;
	}
	return false;
}

void PreviewWindow::showShortcutMapper()
{
	if (!_shortcutsLoadAttempted)
		loadUserCommands();
	NppShortcutMapper::Hooks hooks;
	hooks.items = [this] { return shortcutMapperItems(); };
	hooks.apply = [this](const NppShortcutMapper::Item &original, const NppShortcutMapper::Item &edited, QString *error) {
		return applyShortcutMapperItem(original, edited, error);
	};
	hooks.remove = [this](const NppShortcutMapper::Item &item, QString *error) {
		return deleteShortcutMapperItem(item, error);
	};
	NppShortcutMapper::ShortcutMapperDialog dialog(hooks, this);
	dialog.exec();
}

// The user commands live in the Run menu after the Validate entry, exactly
// where the original inserts them, each with its own shortcut.
void PreviewWindow::rebuildRunMenu()
{
	auto *anchor = _menus.command(IDM_EXECUTE);
	if (!anchor)
		return;
	auto *menu = qobject_cast<QMenu *>(anchor->parent());
	if (!menu)
		return;
	if (!_shortcutsLoadAttempted)
		loadUserCommands();
	// The Validate entry is the last static entry of the Run menu, so
	// everything behind it is the user command block. Positional cleanup can
	// neither leak nor stack separators, regardless of how often the menu is
	// rebuilt or what happened to the actions in between.
	const auto existing = menu->actions();
	int tail = -1;
	for (int i = 0; i < existing.size(); ++i)
		if (existing[i]->data().toInt() == IDM_EXECUTE_VALIDATE_SHORTCUTSXML)
			tail = i;
	if (tail >= 0)
		for (int i = existing.size() - 1; i > tail; --i)
			delete existing[i];
	_userCommandActions.clear();
	if (_userCommands.isEmpty())
		return;
	menu->addSeparator();
	for (const auto &command : std::as_const(_userCommands))
	{
		auto *action = menu->addAction(command.name);
		const auto sequence = command.sequence();
		if (!sequence.isEmpty())
			action->setShortcut(sequence);
		const QString name = command.name;
		connect(action, &QAction::triggered, this, [this, name] {
			// The original's execution-time integrity check: the entries are
			// always visible, but running one requires confirmed content —
			// and it is the current confirmed content which decides what runs.
			executeUserCommand(name);
		});
	}
}

// Command::run of the original: split the program token from the argument
// string BEFORE expansion, expand the variables in both, then execute. The
// Linux execution is a direct process spawn — no shell anywhere in the path,
// so a substituted file name or selection can never become another command;
// the argument string is tokenized by the documented quote rules.
bool PreviewWindow::runCommandLine(const QString &cmdline, bool reportError)
{
	// The Linux execution model is stronger than the inherited flat command
	// line: tokenization happens BEFORE variable expansion, so a substituted
	// file name or selection can never split into extra arguments or re-toggle
	// the user's quotes — whatever a variable expands to stays inside exactly
	// the argument the user wrote it in. There is no shell anywhere in the
	// path, so nothing can become another command either.
	auto split = NppRun::extractProgramArgs(cmdline);
	QString program = NppRun::expandVariables(NppRun::stripQuotes(split.first), currentDocument());
	const QStringList tokens = NppRun::parseArguments(split.second);
	QStringList arguments;
	for (const auto &token : tokens)
		arguments.append(NppRun::expandVariables(token, currentDocument()));
	if (program.isEmpty())
		return false;
	qint64 pid = 0;
	const bool started = QProcess::startDetached(program, arguments, QStringLiteral("."), &pid);
	if (!started && reportError)
	{
		// The failure text of the original: command, arguments and the reason.
		// startDetached reports no errno, so the usual causes are classified
		// from the file itself — a missing program must not read like a crash.
		const QFileInfo binary(program);
		QString reason;
		if (!binary.exists())
			reason = QStringLiteral("No such file or directory");
		else if (!binary.isExecutable())
			reason = QStringLiteral("Permission denied");
		else
			reason = QStringLiteral("start failed");
		const QString text = NppUiLanguage::port("run.run-failed")
			.arg(program, arguments.join(u' '), reason);
		QMessageBox::information(this, NppUiLanguage::port("run.run-failed-title"), text);
	}
	return started;
}

// --linux-run-picker: the file chooser of the Run dialog as a separate
// process. The KDE native chooser (KFileWidget) crashes inside KIO's own
// nested-event-loop machinery on some systems — a defect no application
// code in the same process can survive. Running the chooser in this child
// process keeps the editor, its dirty documents and the typed command
// alive no matter what happens inside the platform libraries: the parent
// only ever reads the result bytes. The protocol is deliberately exact:
// stdout carries the selected path as raw filesystem bytes, no separators
// (a file name may contain anything but NUL and slash), empty output means
// cancellation; the exit code is 0 in both cases because any abnormal exit
// IS the failure the parent must report. Usage is internal:
//   npp-linux-preview --linux-run-picker <transient-winid-hex> <title>
static int runFilePickerMain(int argc, char **argv)
{
	QApplication app(argc, argv);
	const QString title = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString();
	QFileDialog picker(nullptr, title);
	picker.setFileMode(QFileDialog::ExistingFile);
	picker.setObjectName(QStringLiteral("runFilePicker"));
	// Bind the chooser to the Run dialog's window so the window manager
	// stacks and focuses it with the application it belongs to. Cross-process
	// transient-for exists on X11 (WM_TRANSIENT_FOR); on Wayland the
	// compositor owns focus order and KWin already returns focus to the
	// editor window when a child chooser closes — verified behaviour.
	if (argc > 2 && QGuiApplication::platformName() == QLatin1String("xcb"))
	{
		bool numeric = false;
		const xcb_window_t parent = static_cast<xcb_window_t>(QString::fromLatin1(argv[2]).toULongLong(&numeric, 16));
		if (numeric && parent)
		{
			if (xcb_connection_t *connection = NppKwinAbove::X11::connection())
			{
				const xcb_window_t self = static_cast<xcb_window_t>(picker.winId());
				const xcb_atom_t transientFor = NppKwinAbove::X11::atom(connection, "WM_TRANSIENT_FOR");
				xcb_change_property(connection, XCB_PROP_MODE_REPLACE, self, transientFor,
					XCB_ATOM_WINDOW, 32, 1, &parent);
				xcb_flush(connection);
			}
		}
	}
	const int result = picker.exec();
	if (result == QDialog::Accepted && !picker.selectedFiles().isEmpty())
	{
		const QByteArray path = QFile::encodeName(picker.selectedFiles().constFirst());
		if (!path.isEmpty())
		{
			fwrite(path.constData(), 1, size_t(path.size()), stdout);
			fflush(stdout);
		}
	}
	return 0;
}

// The chooser runs out-of-process whenever the platform theme provides a
// NATIVE dialog (KDE's KFileWidget being the important case): only then is
// third-party code with nested event loops involved. With no native dialog
// in play — offscreen test platforms, the generic theme — the fallback is
// Qt's own widget dialog, which carries no such risk and stays in-process
// exactly as before.
static bool runPickerNeedsProcess()
{
	const QString platform = QGuiApplication::platformName();
	if (platform != QLatin1String("xcb") && platform != QLatin1String("wayland"))
		return false;
	const QByteArray theme = qgetenv("QT_QPA_PLATFORMTHEME");
	if (!theme.isEmpty())
		return theme != "generic" && theme != "qt5ct" && theme != "qt6ct";
	// Plasma and GTK sessions select their native theme automatically even
	// without the variable; an empty desktop hint means a minimal session
	// with no native chooser integration.
	return !qgetenv("XDG_CURRENT_DESKTOP").isEmpty();
}

namespace {
// Enter in the Run combo is the original's DEFPUSHBUTTON IDOK activation: the
// Win32 dialog manager always delivers it to the default button. Qt's own
// propagation is conditional — the editable combobox line edit consumes Return
// whenever its completer can match the text against the model, which is exactly
// the case of a command already present in history. The window system may also
// address the key to the QComboBox itself after modal focus transitions (the
// embedded line edit is only its input proxy), so filtering the line edit alone
// still leaves the physical receiver without the original activation. The
// filter is installed on both widgets and makes activation deterministic and
// exactly-once: with no popup open it clicks Run itself and swallows the key,
// so neither the combo, line edit nor dialog can produce a second activation;
// while the list or the completer popup is open the key keeps its selection
// meaning, as with the original's dropped list.
class RunComboActivation : public QObject
{
public:
	RunComboActivation(QComboBox *combo, QPushButton *run) : QObject(combo), _combo(combo), _run(run) {}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (event->type() == QEvent::KeyPress)
		{
			auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
			{
				bool selecting = _combo->view() && _combo->view()->isVisible();
				if (auto *completer = _combo->completer())
					if (completer->popup() && completer->popup()->isVisible())
						selecting = true;
				if (!selecting)
				{
					_run->click();
					return true;
				}
			}
		}
		return QObject::eventFilter(watched, event);
	}

private:
	QComboBox *_combo;
	QPushButton *_run;
};
}

void PreviewWindow::showRunDialog()
{
	if (!_shortcutsLoadAttempted)
		loadUserCommands();
	QDialog dialog(this);
	dialog.setObjectName(QStringLiteral("runDialog"));
	// The upstream dialog: caption from <Run title="Run...">, the group label
	// is control 1903, the buttons are ids 1/1904/2 of the same nativeLang
	// section — mnemonics travel with the catalog texts.
	dialog.setWindowTitle(NppUiLanguage::attribute("Run", "title", QStringLiteral("Run...")));
	auto *layout = new QVBoxLayout(&dialog);
	auto *group = new QGroupBox(NppUiLanguage::dialog("Run", 1903, QStringLiteral("The Program to Run")), &dialog);
	group->setObjectName(QStringLiteral("runGroup"));
	group->setAlignment(Qt::AlignHCenter); // BS_CENTER of the original resource
	auto *row = new QHBoxLayout(group);
	auto *combo = new QComboBox(group);
	combo->setEditable(true);
	combo->setObjectName(QStringLiteral("runCombo"));
	combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	// CBS_SORT of the original combo: the history shows sorted, the exact
	// string is never duplicated and the failure path can remove it again.
	_runHistory.sort();
	combo->addItems(_runHistory);
	auto *browse = new QPushButton(QStringLiteral("..."), group);
	browse->setObjectName(QStringLiteral("runBrowse"));
	auto *variables = new QPushButton(QStringLiteral("+"), group);
	variables->setObjectName(QStringLiteral("runVariables"));
	row->addWidget(combo);
	row->addWidget(browse);
	row->addWidget(variables);
	layout->addWidget(group);
	auto *buttons = new QHBoxLayout;
	auto *runButton = new QPushButton(NppUiLanguage::dialog("Run", 1, QStringLiteral("&Run")), &dialog);
	auto *saveButton = new QPushButton(NppUiLanguage::dialog("Run", 1904, QStringLiteral("&Save...")), &dialog);
	auto *cancelButton = new QPushButton(NppUiLanguage::dialog("Run", 2, QStringLiteral("&Cancel")), &dialog);
	runButton->setObjectName(QStringLiteral("runRun"));
	saveButton->setObjectName(QStringLiteral("runSave"));
	cancelButton->setObjectName(QStringLiteral("runCancel"));
	runButton->setDefault(true);
	auto *activation = new RunComboActivation(combo, runButton);
	combo->installEventFilter(activation);
	if (auto *edit = combo->lineEdit())
		edit->installEventFilter(activation);
	buttons->addStretch(1);
	buttons->addWidget(runButton);
	buttons->addWidget(saveButton);
	buttons->addWidget(cancelButton);
	buttons->addStretch(1);
	layout->addLayout(buttons);

	// addTextToCombo of the original: exact strings only once, the new text
	// becomes the current command. The history itself persists for the whole
	// instance across dialog openings, like the original's single combo.
	const auto addToCombo = [this, combo](const QString &text) {
		if (!_runHistory.contains(text))
		{
			_runHistory.append(text);
			_runHistory.sort();
			combo->clear();
			combo->addItems(_runHistory);
		}
		combo->setCurrentText(text);
	};
	const auto removeFromCombo = [this, combo](const QString &text) {
		if (!_runHistory.removeAll(text))
			return;
		combo->clear();
		combo->addItems(_runHistory);
	};

	// Cancel is exactly the original's: nothing is executed, nothing is stored.
	connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
	connect(runButton, &QPushButton::clicked, &dialog, [this, &dialog, combo, addToCombo, removeFromCombo] {
		const QString cmdline = combo->currentText();
		if (cmdline.trimmed().isEmpty())
			return;
		if (runCommandLine(cmdline))
		{
			addToCombo(cmdline);
			dialog.accept();
		}
		else
		{
			// The original removes the failed command from the combo and the
			// dialog stays open for correction — the error box already spoke.
			removeFromCombo(cmdline);
		}
	});
	connect(saveButton, &QPushButton::clicked, &dialog, [this, &dialog, combo] {
		const QString cmdline = combo->currentText();
		if (cmdline.trimmed().isEmpty())
			return;
		// The original's UserCommand dialog: a name and an optional shortcut.
		QDialog saveDialog(&dialog);
		saveDialog.setObjectName(QStringLiteral("userCommandDialog"));
		saveDialog.setWindowTitle(NppUiLanguage::port("run.save-title"));
		auto *form = new QFormLayout(&saveDialog);
		auto *name = new QLineEdit(&saveDialog);
		name->setObjectName(QStringLiteral("runName"));
		auto *keys = new QKeySequenceEdit(&saveDialog);
		keys->setObjectName(QStringLiteral("runKeys"));
		form->addRow(NppUiLanguage::port("run.save-name"), name);
		form->addRow(NppUiLanguage::port("run.save-keys"), keys);
		auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &saveDialog);
		form->addRow(box);
		connect(box, &QDialogButtonBox::accepted, &saveDialog, &QDialog::accept);
		connect(box, &QDialogButtonBox::rejected, &saveDialog, &QDialog::reject);
		if (saveDialog.exec() != QDialog::Accepted || name->text().trimmed().isEmpty())
			return;
		RunUserCommand command;
		command.name = name->text().trimmed();
		command.cmdline = cmdline;
		const auto sequence = keys->keySequence();
		if (!sequence.isEmpty())
		{
			const auto combination = sequence[0];
			const auto modifiers = combination.keyboardModifiers();
			command.ctrl = modifiers.testFlag(Qt::ControlModifier);
			command.alt = modifiers.testFlag(Qt::AltModifier);
			command.shift = modifiers.testFlag(Qt::ShiftModifier);
			command.key = vkFromQtKey(static_cast<int>(combination.key()));
		}
		QString error;
		if (!saveUserCommands(command, &error))
		{
			QMessageBox::warning(this, NppUiLanguage::port("run.save-title"), error);
			return;
		}
		loadUserCommands();
		rebuildRunMenu();
		dialog.accept();
	});
	// IDC_BUTTON_FILE_BROWSER: pick the program with the desktop's own file
	// dialog (KDE shows the real KFileWidget). Cancelling the picker leaves
	// the typed command untouched; a picked path replaces the combo content,
	// quoted when it contains a space — exactly the upstream rule.
	connect(browse, &QPushButton::clicked, &dialog, [this, &dialog, combo, addToCombo] {
		const QString caption = NppUiLanguage::attribute("Run", "title", QStringLiteral("Run..."));
		const auto applyPicked = [addToCombo](QString fn) {
			if (fn.contains(u' '))
				fn = u'"' + fn + u'"';
			addToCombo(fn);
		};
		if (!runPickerNeedsProcess())
		{
			QFileDialog picker(&dialog, caption);
			picker.setFileMode(QFileDialog::ExistingFile);
			picker.setObjectName(QStringLiteral("runFilePicker"));
			if (picker.exec() != QDialog::Accepted || picker.selectedFiles().isEmpty())
				return;
			applyPicked(picker.selectedFiles().constFirst());
			return;
		}
		// Native chooser in a child process: the editor never enters the
		// platform libraries' nested event loops, so even a fatal defect in
		// KIO cannot take the document down. The wait is asynchronous — the
		// Run dialog is disabled for the picker's lifetime, which is the
		// modality the user sees, and re-enabled no matter how the child
		// ends. Cancellation keeps the typed command untouched; a crash is
		// reported once, executes nothing and the user may simply retry.
		char selfPath[4096];
		const ssize_t selfLength = ::readlink("/proc/self/exe", selfPath, sizeof(selfPath) - 1);
		if (selfLength <= 0)
			return;
		selfPath[selfLength] = '\0';
		auto *child = new QProcess(&dialog);
		child->setObjectName(QStringLiteral("runFilePickerProcess"));
		child->setProgram(QFile::decodeName(selfPath));
		child->setArguments({QStringLiteral("--linux-run-picker"),
			QString::number(static_cast<qulonglong>(dialog.winId()), 16), caption});
		auto *failed = new bool(false);
		connect(child, &QProcess::errorOccurred, &dialog,
			[this, &dialog, child, failed, caption](QProcess::ProcessError error) {
				*failed = true;
				if (error != QProcess::FailedToStart)
					return; // crashes also emit finished(), reported there
				// FailedToStart never emits finished(): the chooser cannot
				// even begin, so the dialog must be restored right here.
				delete failed;
				child->deleteLater();
				dialog.setEnabled(true);
				QMessageBox::warning(&dialog, caption, NppUiLanguage::port("run.picker-failed"));
			});
		connect(child, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), &dialog,
			[this, &dialog, child, failed, applyPicked, caption](int code, QProcess::ExitStatus status) {
				const QByteArray out = child->readAllStandardOutput();
				const bool broken = *failed || status != QProcess::NormalExit || code != 0;
				delete failed;
				child->deleteLater();
				dialog.setEnabled(true);
				dialog.raise();
				dialog.activateWindow();
				if (broken)
				{
					QMessageBox::warning(&dialog, caption, NppUiLanguage::port("run.picker-failed"));
					return;
				}
				if (out.isEmpty())
					return; // ordinary cancel: the typed command is untouched
				applyPicked(QFile::decodeName(out));
			});
		dialog.setEnabled(false);
		child->start();
	});
	// IDC_BUTTON_VARIABLES: the upstream popup lists the 11 variables in the
	// resource order; choosing one appends $(NAME) at the END of the command
	// already typed — insertVariable of the original, not a cursor insert.
	connect(variables, &QPushButton::clicked, &dialog, [variables, combo] {
		static const char *entries[][2] = {
			{"FULL_CURRENT_PATH", "Full path to active file"},
			{"CURRENT_DIRECTORY", "Active file's directory"},
			{"FILE_NAME", "Active file's name"},
			{"NAME_PART", "File name without extension"},
			{"EXT_PART", "File extension (with .)"},
			{"CURRENT_WORD", "Selected word or word under caret"},
			{"NPP_DIRECTORY", "notepad++.exe directory"},
			{"NPP_FULL_FILE_PATH", "Full path of notepad++.exe"},
			{"CURRENT_LINE", "Line number of caret"},
			{"CURRENT_COLUMN", "Column number of caret"},
			{"CURRENT_LINESTR", "Current line text"},
		};
		QMenu popup(variables);
		popup.setObjectName(QStringLiteral("runVariablesMenu"));
		for (const auto &entry : entries)
		{
			const QString variable = QString::fromLatin1(entry[0]);
			popup.addAction(QString::fromLatin1(entry[0]) + u'\t' + QString::fromLatin1(entry[1]), variables,
				[combo, variable] { combo->setCurrentText(combo->currentText() + QStringLiteral("$(") + variable + u')'); });
		}
		popup.exec(variables->mapToGlobal(QPoint(variables->width(), 0)));
	});
	combo->lineEdit()->selectAll();
	dialog.exec();
}

void PreviewWindow::openContainingFolder(int command)
{
	const auto *page = currentDocument();
	if (!page || page->doc->source != Source::File)
		return;
	const QString path = page->doc->path;
	const QString directory = QFileInfo(path).absolutePath();
	const auto failed = [this, command, directory] {
		const auto reason = command == IDM_FILE_OPEN_FOLDER ? "file.folder-open-failed" : "file.terminal-open-failed";
		showFileError(NppUiLanguage::commandCaption(command), NppUiLanguage::port(reason), directory);
	};
	if (command == IDM_FILE_OPEN_FOLDER)
		NppDesktopFolders::revealFile(path, this, failed);
	else if (command == IDM_FILE_OPEN_POWERSHELL)
	{
		if (!NppDesktopFolders::openPowerShell(directory))
			failed();
	}
	else if (!NppDesktopFolders::openTerminal(directory))
		failed();
}

void PreviewWindow::trashDocument()
{
	QPointer<DocumentPage> page = currentDocument();
	if (!page || page->doc->source != Source::File)
		return;
	const QString path = page->doc->path;
	// Pin the selected entry while the dialog is open. An active log may receive more bytes.
	const int fd = ::open(QFile::encodeName(path).constData(), O_PATH | O_NOFOLLOW | O_CLOEXEC);
	const auto closeEntry = qScopeGuard([fd] { if (fd >= 0) ::close(fd); });
	struct stat approved{};
	if (fd < 0 || ::fstat(fd, &approved) != 0 || !isTrashableFile(path, approved))
	{
		refreshDiskActions();
		return;
	}
	QMessageBox question(QMessageBox::Question, NppUiLanguage::message("DoDeleteOrNot", "title"),
		NppUiLanguage::message("DoDeleteOrNot", "message").replace("$STR_REPLACE$", path), QMessageBox::Ok | QMessageBox::Cancel, this);
	if (!confirmFileChange(question, QMessageBox::Ok, QMessageBox::Cancel) || !page || !tabsFor(page) || page->doc->path != path)
		return;

	const auto failed = [&](const QString &reason) {
		showFileError(NppUiLanguage::message("DeleteFileFailed", "title"), NppUiLanguage::message("DeleteFileFailed", "message"),
			reason.isEmpty() ? path : path + '\n' + reason);
		refreshDiskActions();
	};
	const auto entry = NppFileStatus::inspectEntry(path);
	if (!isTrashableFile(path, entry.info) || entry.info.st_dev != approved.st_dev || entry.info.st_ino != approved.st_ino)
	{
		failed(NppUiLanguage::port("file.changed-on-disk"));
		return;
	}
	const auto gio = QStandardPaths::findExecutable("gio");
	if (gio.isEmpty())
	{
		failed(NppUiLanguage::port("file.trash-needs-gio"));
		return;
	}
	// GIO moves the directory entry and records its original name in the desktop trash.
	QProcess process;
	process.setStandardInputFile(QProcess::nullDevice());
	process.start(gio, {"trash", "--", path}, QIODevice::ReadOnly);
	if (!process.waitForFinished(-1) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
	{
		const auto diagnostic = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
		failed(diagnostic.isEmpty() ? process.errorString() : diagnostic);
		return;
	}
	if (auto *peer = peerIn(page, otherView(tabsFor(page))))
		removePage(peer, false);
	removePage(page, false);
	normalizeViews();
	activatePage(currentDocument());
	periodicSnapshot();
}

bool PreviewWindow::writeFile(DocumentPage *page, const QString &path, bool copy)
{
	if (page->doc->unavailable)
		return false;
	const bool samePath = page->doc->source == Source::File && fileKey(path) == fileKey(page->doc->path);
	auto approved = page->doc->diskStamp;
	for (;;)
	{
		auto disk = NppFileStatus::inspect(path);
		if (disk.state == NppFileStatus::State::Inaccessible)
		{
			showFileError(NppUiLanguage::message("FileLockedWarning", "title"), QString::fromLocal8Bit(std::strerror(disk.error)), path);
			return false;
		}
		if (samePath)
			setDiskReadOnly(page, disk.readOnly);
		if (disk.readOnly || (samePath && page->doc->userReadOnly))
		{
			showFileError(NppUiLanguage::message("ReadOnlyFileCannotBeSaved", "title"),
				NppUiLanguage::message("ReadOnlyFileCannotBeSaved", "message").replace("$STR_REPLACE$", path), {});
			return false;
		}
		if (copy || !samePath)
		{
			approved = disk.state == NppFileStatus::State::Missing ? QStringLiteral("missing") : disk.stamp;
			break;
		}
		if (NppFileStatus::matchesRevision(path, disk, approved))
			break;
		approved = NppFileStatus::revision(path, disk);
		QMessageBox dialog(QMessageBox::Warning, NppUiLanguage::port("file.changed-on-disk"),
			NppUiLanguage::port("file.confirm-overwrite"),
			QMessageBox::Yes | QMessageBox::No, this);
		dialog.setInformativeText(path);
		if (!confirmFileChange(dialog))
			return false;
	}
	if (auto *existing = findFile(path, copy ? nullptr : page))
	{
		showFileError(NppUiLanguage::message("FileLockedWarning", "title"), NppUiLanguage::message("FileAlreadyOpenedInNpp", "message"), path);
		activatePage(existing);
		return false;
	}

	SaveDestination destination(path, approved);
	if (const char *error = _save(page, &destination, &page->doc->info, !copy))
	{
		QString reason = NppUiLanguage::port(error);
		if (destination.targetChanged)
			reason = NppUiLanguage::port("file.changed-during-save");
		else if (destination.systemError)
			reason = QString::fromLocal8Bit(std::strerror(destination.systemError));
		else if (destination.file.error() != QFileDevice::NoError)
			reason = destination.file.errorString();
		showFileError(NppUiLanguage::message("FileLockedWarning", "title"), reason, path);
		return false;
	}

	if (copy)
	{
		statusBar()->showMessage(NppUiLanguage::port("file.copy-saved"));
		return true;
	}
	page->doc->savedEncoding = page->doc->info.encoding;
	const bool detectLanguage = !page->doc->manualLanguage && (page->doc->source != Source::File || page->doc->path != path);
	if (page->doc->source != Source::File || page->doc->path != path)
	{
		_recentFiles->closed(page->doc->path);
		_recentFiles->opened(path);
	}
	page->doc->source = Source::File;
	if (page->doc->monitoring && page->doc->path != path)
		page->doc->monitoring->setPath(path);
	page->doc->path = path;
	page->doc->rememberDecoder(-1);
	page->doc->recordDiskRevision(destination.written);
	setDiskReadOnly(page, NppFileStatus::inspect(path).readOnly);
	_retirePrevious = true;
	const bool styled = !detectLanguage || setDocumentLanguage(page, page->detectLanguage(path));
	updateCaption(page, false);
	if (currentDocument() && page->doc == currentDocument()->doc)
		updateActiveInfo(currentDocument());
	periodicSnapshot();
	statusBar()->showMessage(styled ? NppUiLanguage::port("file.saved") : NppUiLanguage::port("file.saved-language-error"));
	return true;
}

bool PreviewWindow::mayClose(DocumentPage *page, CloseChoice *remaining)
{
	if (!page->isDirty() || (remaining && *remaining == CloseChoice::Discard))
		return true;
	if (remaining && *remaining == CloseChoice::Save)
		return saveDocument(page);

	activatePage(page);
	const auto caption = [](int id) { return NppUiLanguage::dialog("DoSaveOrNot", id); };
	QMessageBox dialog(QMessageBox::Question, NppUiLanguage::attribute("DoSaveOrNot", "title"),
		caption(1761).replace("$STR_REPLACE$", page->name()), QMessageBox::NoButton, this);
	dialog.setTextFormat(Qt::PlainText);
	dialog.setInformativeText(page->doc->path);
	auto *save = dialog.addButton(caption(6), QMessageBox::AcceptRole);
	auto *discard = dialog.addButton(caption(7), QMessageBox::DestructiveRole);
	auto *saveAll = remaining ? dialog.addButton(caption(4), QMessageBox::YesRole) : nullptr;
	auto *discardAll = remaining ? dialog.addButton(caption(5), QMessageBox::NoRole) : nullptr;
	auto *keep = dialog.addButton(caption(2), QMessageBox::RejectRole);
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

void PreviewWindow::removePage(DocumentPage *page, bool rememberFile)
{
	if (page->doc->monitoring)
		setMonitoring(page, false);
	auto *view = tabsFor(page);
	if (auto *peer = peerIn(page, otherView(view)))
		_results->rebindDocument(page, peer);
	else
	{
		// The closing view was the last one holding the document: its remembered
		// byte spellings must not outlive it in the process-global registry.
		_forget(page->send(SCI_GETDOCPOINTER, 0, 0));
		if (!page->isUnchangedEmptyDraft())
			_retirePrevious = true;
		if (rememberFile)
			_recentFiles->closed(page->doc->path);
	}
	view->removeDocument(page);
	queueDocumentListRefresh();
	updateSaveActions();
	page->deleteLater();
	queueSnapshot();
}

bool PreviewWindow::closeTab(int index)
{
	auto *page = documentAt(index);
	if (!page)
		return false;
	// Closing the last empty draft dismisses the Windows dialog but leaves the editor's blank page.
	if (allPages().size() == 1 && page->isReplaceableDraft())
		return true;
	if (!peerIn(page, otherView(_tabs)) && !mayClose(page))
		return false;
	removePage(page);
	normalizeViews();
	activatePage(currentDocument());
	periodicSnapshot();
	return true;
}

void PreviewWindow::closeGroup(int command)
{
	const int active = _tabs->currentIndex();
	const auto pages = allPages();
	QList<DocumentPage *> targets;
	for (auto *page : pages)
	{
		auto *view = tabsFor(page);
		const int index = view->indexOf(page);
		if ((command == IDM_FILE_CLOSEALL_BUT_CURRENT && page == currentDocument())
			|| (command == IDM_FILE_CLOSEALL_BUT_PINNED && view->isPinned(page))
			|| (command == IDM_FILE_CLOSEALL_TOLEFT && (view != _tabs || index >= active))
			|| (command == IDM_FILE_CLOSEALL_TORIGHT && (view != _tabs || index <= active))
			|| (command == IDM_FILE_CLOSEALL_UNCHANGED && (view != _tabs || page->isDirty())))
			continue;
		targets.append(page);
	}
	if (targets.size() == 1 && pages.size() == 1 && targets.first()->isReplaceableDraft())
		return;
	if (command == IDM_FILE_CLOSEALL_TOLEFT || command == IDM_FILE_CLOSEALL_TORIGHT || command == IDM_FILE_CLOSEALL_UNCHANGED
		|| command == IDM_FILE_CLOSEALL_BUT_PINNED)
		std::reverse(targets.begin(), targets.end());
	closePages(targets, command == IDM_FILE_CLOSEALL);
}

void PreviewWindow::closePages(const QList<DocumentPage *> &targets, bool allOrCancel)
{
	QSet<DocumentState *> dirty;
	for (auto *page : targets)
	{
		auto *peer = peerIn(page, otherView(tabsFor(page)));
		if (page->isDirty() && (!peer || targets.contains(peer)))
			dirty.insert(page->doc.get());
	}
	CloseChoice remaining = CloseChoice::Ask;
	QList<DocumentPage *> ready;
	for (auto *page : targets)
	{
		auto *peer = peerIn(page, otherView(tabsFor(page)));
		if ((!peer || ready.contains(peer)) && !mayClose(page, dirty.size() > 1 ? &remaining : nullptr))
		{
			if (allOrCancel)
				return;
			break;
		}
		ready.append(page);
	}
	if (allOrCancel)
		std::reverse(ready.begin(), ready.end());
	for (auto *page : ready)
		removePage(page);
	normalizeViews();
	activatePage(currentDocument());
	periodicSnapshot();
}

void PreviewWindow::changeEvent(QEvent *event)
{
	QMainWindow::changeEvent(event);
	if (event->type() == QEvent::PaletteChange)
		QTimer::singleShot(0, this, [this] {
			for (auto *editor : allPages())
			{
				NppMark::configure(*editor);
				NppMarkStyles::configure(*editor);
			}
			NppMarkStyles::menuColours(_menus, palette());
			for (auto *page : uniqueDocuments())
				updateCaption(page, page->isDirty());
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
			if (!checkProjectPanels())
			{
				event->ignore();
				return;
			}
			_backupTimer.stop();
			saveDockLayout();
			saveProjectPanelSettings();
			event->accept();
			return;
		}
		showFileError(NppUiLanguage::port("session.snapshot-title"), error,
			NppUiLanguage::port("session.save-tabs-or-return"));
	}
	// Keep every page alive until all decisions are made.
	CloseChoice remaining = CloseChoice::Ask;
	int dirty = 0;
	const auto documents = uniqueDocuments(_views[0]);
	for (auto *page : documents)
		dirty += page->isDirty();
	const bool allowAll = dirty > 1;
	for (auto *page : documents)
	{
		if (!mayClose(page, allowAll ? &remaining : nullptr))
		{
			event->ignore();
			return;
		}
	}
	if (!checkProjectPanels())
	{
		event->ignore();
		return;
	}
	if (remember)
	{
		_retirePrevious = true;
		if (!snapshot(false, error))
			showFileError(NppUiLanguage::port("session.tab-list-error"), error, {});
	}
	else
	{
		if (ownsSession && !_session->clear(error))
			showFileError(NppUiLanguage::port("session.clear-error"), error, {});
		for (auto it = documents.crbegin(); it != documents.crend(); ++it)
			_recentFiles->closed((*it)->doc->path);
	}
	_backupTimer.stop();
	// The docking layout is window chrome, not session data: upstream keeps it
	// in config.xml independently of sessions, so even a -nosession or a
	// non-owning instance still remembers which panels were on screen.
	saveDockLayout();
	saveProjectPanelSettings();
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
	_characterPanel = new CharacterPanel(this, [this] { return currentDocument(); });
	addDockWidget(Qt::RightDockWidgetArea, _characterPanel);
	_characterPanel->hide();
	if (auto *page = currentDocument())
		_characterPanel->setDocument(static_cast<unsigned>(page->doc->info.encoding), page->doc->ansiMode);
	auto *characters = onCommand(IDM_EDIT_CHAR_PANEL, [this](bool show) {
		_characterPanel->setVisible(show);
		if (show)
		{
			_characterPanel->raise();
			_characterPanel->setFocus();
		}
		else if (auto *editor = currentDocument())
			editor->setFocus();
	});
	characters->setCheckable(true);
	connect(_characterPanel->toggleViewAction(), &QAction::toggled, characters, &QAction::setChecked);
	_clipboardHistory = new ClipboardHistory(this, [this] { return currentDocument(); });
	addDockWidget(Qt::RightDockWidgetArea, _clipboardHistory);
	_clipboardHistory->hide();
	auto *history = onCommand(IDM_EDIT_CLIPBOARDHISTORY_PANEL, [this](bool show) {
		_clipboardHistory->setVisible(show);
		if (show)
		{
			_clipboardHistory->raise();
			_clipboardHistory->setFocus();
		}
		else if (auto *editor = currentDocument())
			editor->setFocus();
	});
	history->setCheckable(true);
	connect(_clipboardHistory->toggleViewAction(), &QAction::toggled, history, &QAction::setChecked);
	for (int id : {IDM_EDIT_BEGINENDSELECT, IDM_EDIT_BEGINENDSELECT_COLUMNMODE})
		onCommand(id, [this, id] {
			_beginEnd[_tabs == _views[1]].toggle(*currentDocument(), id);
			updateEditActions();
		})->setCheckable(true);
	onCommand(IDM_EDIT_COLUMNMODETIP, [this] {
		QMessageBox::information(this, NppUiLanguage::message("ColumnModeTip", "title"),
			NppUiLanguage::message("ColumnModeTip", "message").trimmed());
	});
	onCommand(IDM_EDIT_COLUMNMODE, [this] {
		if (!_columnDialog)
		{
			_columnDialog = new ColumnDialog(this, _preferences, [this](const NppColumn::Values &values) {
				if (auto *editor = currentDocument())
					NppColumn::apply(*editor, values);
			});
			connect(_columnDialog, &QDialog::finished, this, [this] {
				activateWindow();
				if (auto *editor = currentDocument())
					editor->setFocus();
			});
		}
		_columnDialog->openEditor();
	});
	onCommand(IDM_EDIT_TOGGLEREADONLY, [this](bool enabled) {
		setUserReadOnly(currentDocument(), enabled);
	})->setCheckable(true);
	_menus.command(IDM_EDIT_TOGGLESYSTEMREADONLY)->setCheckable(true);
	for (int id : {IDM_EDIT_SETREADONLYFORALLDOCS, IDM_EDIT_CLEARREADONLYFORALLDOCS})
		onCommand(id, [this, id] {
			for (auto *page : uniqueDocuments())
				setUserReadOnly(page, id == IDM_EDIT_SETREADONLYFORALLDOCS);
		});
	for (int id : NppLineSort::commandIds)
		onCommand(id, [this, id] { NppLineSort::execute(*currentDocument(), id, _sort); });
	for (int id : {IDM_EDIT_SORTLINES_LOCALE_ASCENDING, IDM_EDIT_SORTLINES_LOCALE_DESCENDING})
		onCommand(id, [this, id] { NppLocaleSort::execute(*currentDocument(), id == IDM_EDIT_SORTLINES_LOCALE_DESCENDING); });
	for (int id : NppEdit::commandIds)
		onCommand(id, [this, id] { NppEdit::execute(*currentDocument(), id); });
	for (int id : NppBlankOps::commandIds)
		onCommand(id, [this, id] { NppBlankOps::execute(*currentDocument(), id); });
	for (int id : NppComments::commandIds)
		onCommand(id, [this, id] {
			auto *page = currentDocument();
			const auto *language = Languages::Detail::definition(page->doc->language);
			const auto symbols = language ? NppComments::symbols(language->commentLine, language->commentStart, language->commentEnd, language->name)
				: NppComments::Symbols{};
			NppComments::execute(*page, id, symbols);
		});
	for (int id : {IDM_EDIT_AUTOCOMPLETE, IDM_EDIT_AUTOCOMPLETE_CURRENTFILE, IDM_EDIT_AUTOCOMPLETE_PATH,
			IDM_EDIT_FUNCCALLTIP, IDM_EDIT_FUNCCALLTIP_PREVIOUS, IDM_EDIT_FUNCCALLTIP_NEXT})
		onCommand(id, [this, id] {
			auto *page = currentDocument();
			if (!page)
				return;
			const auto &dict = NppAutoCompletion::dictionary(page->doc->language);
			switch (id)
			{
				case IDM_EDIT_AUTOCOMPLETE:
					NppAutoCompletion::showCompletion(*page, dict, true, false, false);
					break;
				case IDM_EDIT_AUTOCOMPLETE_CURRENTFILE:
					NppAutoCompletion::showCompletion(*page, dict, false, true, true);
					break;
				case IDM_EDIT_AUTOCOMPLETE_PATH:
				{
					QString directory = QDir::currentPath();
					if (page->doc->source == Source::File && !page->doc->path.isEmpty())
						directory = QFileInfo(page->doc->path).absolutePath();
					NppAutoCompletion::showPathCompletion(*page, directory);
					break;
				}
				case IDM_EDIT_FUNCCALLTIP:
					NppAutoCompletion::showCallTip(*page, dict, page->callTip);
					break;
				case IDM_EDIT_FUNCCALLTIP_PREVIOUS:
					NppAutoCompletion::callTipNavigate(*page, dict, page->callTip, false);
					break;
				case IDM_EDIT_FUNCCALLTIP_NEXT:
					NppAutoCompletion::callTipNavigate(*page, dict, page->callTip, true);
					break;
			}
		});
	// Edit > Multi-select: the ten commands of the original multiSelectALL/Next
	// submenus plus Skip/Undo, byte-for-byte the logic of NppCommands.cpp over the
	// same Scintilla messages. The last used search flag is shared across documents
	// exactly like the upstream _multiSelectFlag member.
	// Edit > Copy/Cut/Paste Binary and Paste HTML/RTF Content: the formats and
	// semantics of NppCommands.cpp mapped to system MIME. The private length
	// format of the original CF_NPPTEXTLEN becomes application/x-npp-textlen
	// (ASCII decimal), so exact binary bytes — NUL and 0xff included — survive
	// between instances on X11 and Wayland, while text/plain carries the same
	// raw bytes for external Linux applications.
	// The private length is ASCII decimal digits only — no sign, no whitespace:
	// a foreign or corrupted field must not pass as a number.
	const auto isDecimalLength = [](const QByteArray &field) {
		return !field.isEmpty() && std::all_of(field.begin(), field.end(), [](char c) { return c >= '0' && c <= '9'; });
	};
	// Replace only the main selection range in one undo step, preserving the bytes
	// of every other selection. SCI_REPLACESEL of the upstream erases or rewrites
	// all ranges of a multi-selection; SCI_REPLACETARGET is a single UndoGroup and
	// NUL-safe, and the document itself shifts the other selection positions.
	// Read-only rejects the edit before anything changes.
	const auto replaceMainRange = [](ScintillaEditBase *page, sptr_t start, sptr_t end, const QByteArray &bytes) -> bool {
		if (page->send(SCI_GETREADONLY))
			return false;
		page->send(SCI_SETTARGETSTART, start, 0);
		page->send(SCI_SETTARGETEND, end, 0);
		page->sends(SCI_REPLACETARGET, bytes.size(), bytes.constData());
		const sptr_t caret = start + bytes.size();
		const sptr_t main = page->send(SCI_GETMAINSELECTION);
		page->send(SCI_SETSELECTIONNSTART, main, caret);
		page->send(SCI_SETSELECTIONNEND, main, caret);
		return true;
	};
	const auto pasteMainRange = [&replaceMainRange](ScintillaEditBase *page, const QByteArray &bytes) {
		const sptr_t main = page->send(SCI_GETMAINSELECTION);
		const sptr_t start = page->send(SCI_GETSELECTIONNSTART, main);
		const sptr_t end = page->send(SCI_GETSELECTIONNEND, main);
		replaceMainRange(page, start, end, bytes);
	};
	for (int id : {IDM_EDIT_COPY_BINARY, IDM_EDIT_CUT_BINARY, IDM_EDIT_PASTE_BINARY,
			IDM_EDIT_PASTE_AS_HTML, IDM_EDIT_PASTE_AS_RTF})
		onCommand(id, [this, id, isDecimalLength, replaceMainRange, pasteMainRange] {
			auto *page = currentDocument();
			if (!page)
				return;
			auto *clipboard = QGuiApplication::clipboard();
			switch (id)
			{
				case IDM_EDIT_COPY_BINARY:
				case IDM_EDIT_CUT_BINARY:
				{
					// GETSELTEXT replaces NUL bytes with spaces (SelectionText::
					// FixSelectionForClipboard), so the original reads the main
					// selection range straight from the document — getSelectedTextToMultiChar
					// over getWordFromRange, exact bytes with NUL and 0xff included.
					const sptr_t mainSel = page->send(SCI_GETMAINSELECTION);
					const sptr_t selStart = page->send(SCI_GETSELECTIONNSTART, mainSel);
					const sptr_t selEnd = page->send(SCI_GETSELECTIONNEND, mainSel);
					if (selEnd <= selStart)
						return;
					const QByteArray raw = NppEdit::textRange(*page, selStart, selEnd);
					auto *mime = new QMimeData;
					mime->setData(QStringLiteral("text/plain"), raw);
					mime->setData(QStringLiteral("application/x-npp-textlen"), QByteArray::number(raw.size()));
					// text/plain is for external applications; Qt converts it through
					// UTF-8 cross-process (measured: 0xff becomes U+FFFD), so the exact
					// bytes ride in a second private format that X11/Wayland carry verbatim.
					mime->setData(QStringLiteral("application/x-npp-binarytext"), raw);
					clipboard->setMimeData(mime);
					// Only the copied main range leaves the document, and only after the
					// clipboard write succeeded: the upstream REPLACESEL would erase every
					// selection of a multi-selection, losing bytes it never copied.
					if (id == IDM_EDIT_CUT_BINARY)
						replaceMainRange(page, selStart, selEnd, {});
					break;
				}
				case IDM_EDIT_PASTE_BINARY:
				{
					const QMimeData *mime = clipboard->mimeData();
					if (!mime || !mime->hasFormat(QStringLiteral("text/plain")))
						return;
					QByteArray bytes = mime->data(QStringLiteral("text/plain"));
					const QByteArray lenField = mime->data(QStringLiteral("application/x-npp-textlen"));
					if (!lenField.isEmpty())
					{
						// The private length format: exact bytes, NUL and 0xff included.
						// The exact byte carrier wins over text/plain, which Qt re-encodes
						// cross-process. Everything is validated before the document changes:
						// a malformed or negative length or empty content leaves the
						// selection and the undo history untouched, a valid length keeps
						// the upstream safeLen clamping to the buffer size.
						if (!isDecimalLength(lenField))
							return;
						const QByteArray carrier = mime->data(QStringLiteral("application/x-npp-binarytext"));
						if (!carrier.isEmpty())
							bytes = carrier;
						if (bytes.isEmpty())
							return;
						const qint64 declared = lenField.toLongLong();
						const qint64 safeLen = declared <= bytes.size() ? declared : bytes.size();
						if (!safeLen)
							return;
						pasteMainRange(page, bytes.left(safeLen));
					}
					else
					{
						// Foreign text without the length format: up to the first NUL,
						// the upstream cstring behavior.
						QByteArray cstr = bytes.left(qstrlen(bytes.constData()));
						if (cstr.isEmpty())
							return;
						pasteMainRange(page, cstr);
					}
					break;
				}
				case IDM_EDIT_PASTE_AS_HTML:
				case IDM_EDIT_PASTE_AS_RTF:
				{
					// Paste HTML/RTF Content inserts the markup source as text.
					const QMimeData *mime = clipboard->mimeData();
					if (!mime)
						return;
					QByteArray bytes;
					if (id == IDM_EDIT_PASTE_AS_HTML)
						bytes = mime->data(QStringLiteral("text/html"));
					else
					{
						bytes = mime->data(QStringLiteral("application/rtf"));
						if (bytes.isEmpty())
							bytes = mime->data(QStringLiteral("text/rtf"));
					}
					if (bytes.isEmpty())
						return;
					pasteMainRange(page, bytes);
					break;
				}
			}
		});
	// Insert Date/Time: one undoable edit through the upstream BEGINUNDOACTION/
	// REPLACESEL/ADDTEXT/ENDUNDOACTION sequence. Short and long follow the regional
	// data of the user locale (TIME_NOSECONDS, short/long date), the customized
	// insertion interprets the Windows picture format of the settings. Scintilla
	// itself refuses the edit in a read-only document, like the original.
	for (int id : {IDM_EDIT_INSERT_DATETIME_SHORT, IDM_EDIT_INSERT_DATETIME_LONG, IDM_EDIT_INSERT_DATETIME_CUSTOMIZED})
		onCommand(id, [this, id] {
			auto *page = currentDocument();
			if (!page || page->send(SCI_GETREADONLY))
				return;
			const bool reverse = _preferences.value(NppEditExtras::reverseOrderKey(), false).toBool();
			const QString text = id == IDM_EDIT_INSERT_DATETIME_CUSTOMIZED
				? NppEditExtras::customizedDateTime(_preferences)
				: NppEditExtras::insertableDateTime(id == IDM_EDIT_INSERT_DATETIME_SHORT, reverse);
			NppEditExtras::insertTextOnce(*page, text);
		});
	// Redact Selection: every character of every selection becomes the mask glyph,
	// CR/LF pass through — █/● for Unicode documents, #/. for legacy-encoded ones,
	// the Shift modifier switches to the alternative glyph like the upstream.
	onCommand(IDM_EDIT_REDACT_SELECTION, [this] {
		auto *page = currentDocument();
		if (!page || page->send(SCI_GETREADONLY))
			return;
		const bool bullet = (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) != 0;
		// The mask must be savable in the document encoding. UTF representations
		// always take the block glyph; a legacy encoding takes it only when the
		// glyph round-trips through its codec — Big5 represents █ (the upstream
		// outcome for explicit encodings, which are UTF-8 internally per
		// Buffer.cpp resolveLoadedEncoding), Windows-1251 and CP932 do not, and
		// the savable #/. mask keeps the document writable there.
		const unsigned encoding = static_cast<unsigned>(page->doc->info.encoding);
		bool unicodeDocument = encoding <= 3;
		if (!unicodeDocument)
			for (const auto &entry : NppEncodings::entries)
				if (entry.page == encoding)
				{
					const QByteArray codec = QByteArray(entry.aliases).split(' ').first();
					QStringEncoder encoder(codec.constData());
					QStringDecoder decoder(codec.constData());
					if (encoder.isValid() && decoder.isValid())
					{
						const QString glyph(QChar(0x2588));
						unicodeDocument = decoder(encoder(glyph)) == glyph;
					}
					break;
				}
		NppEditExtras::redactSelection(*page, bullet, unicodeDocument);
	});
	// Copy All File Names/Paths: main view first, sub view second, clones counted
	// once in order of first appearance — the upstream dedupe by Buffer. Untitled
	// documents contribute their tab name. Linux joins the lines with LF, the
	// platform clipboard convention, where the original writes CRLF.
	for (int id : {IDM_EDIT_COPY_ALL_NAMES, IDM_EDIT_COPY_ALL_PATHS})
		onCommand(id, [this, id] {
			QString text;
			QSet<const void *> seen;
			// The original unconditionally walks the main view first and the sub
			// view second (NppCommands.cpp:1538) — the listing must not depend on
			// which view has focus, so the iteration is pinned to _views[0].
			for (const auto *page : allPages(_views[0]))
			{
				if (seen.contains(page->doc.get()))
					continue;
				seen.insert(page->doc.get());
				const bool file = page->doc->source == Source::File;
				text += (id == IDM_EDIT_COPY_ALL_PATHS
					? (file ? page->doc->path : page->name())
					: (file ? QFileInfo(page->doc->path).fileName() : page->name()));
				text += QLatin1Char('\n');
			}
			if (!text.isEmpty())
				QGuiApplication::clipboard()->setText(text);
		});
	// Open Selected File / Containing Folder in Explorer: exactly one selection,
	// environment variables expanded, relative paths resolved against the current
	// document's directory. A missing path shows the upstream warning and changes
	// nothing. Explorer reveals through the shared desktop-folders helper; editing
	// spawns a new instance of the editor with the path as a plain argv element —
	// the selected text is never evaluated by a shell.
	for (int id : {IDM_EDIT_OPENSELECTEDFILETOEDIT, IDM_EDIT_OPENSELECTEDFILEFOLDERINEXPLORER})
		onCommand(id, [this, id] {
			auto *page = currentDocument();
			if (!page || page->send(SCI_GETSELECTIONS) != 1)
				return;
			const sptr_t main = page->send(SCI_GETMAINSELECTION);
			const sptr_t start = page->send(SCI_GETSELECTIONNSTART, main);
			const sptr_t end = page->send(SCI_GETSELECTIONNEND, main);
			if (end <= start)
				return;
			const QString selected = QString::fromUtf8(NppEdit::textRange(*page, start, end));
			const QString docDir = page->doc->source == Source::File ? QFileInfo(page->doc->path).absolutePath() : QString();
			const QString resolved = NppEditExtras::resolveSelectedPath(selected, docDir);
			if (!QFileInfo::exists(resolved))
			{
				QMessageBox::warning(this, NppUiLanguage::message("FilePathNotFoundWarning", "title"),
					NppUiLanguage::message("FilePathNotFoundWarning", "message"));
				return;
			}
			if (id == IDM_EDIT_OPENSELECTEDFILEFOLDERINEXPLORER)
			{
				NppDesktopFolders::revealFile(resolved, this, [this] {
					showFileError(NppUiLanguage::commandCaption(IDM_EDIT_OPENSELECTEDFILEFOLDERINEXPLORER),
						NppUiLanguage::port("file.folder-open-failed"), {});
				});
				return;
			}
			if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), {resolved}))
				showFileError(NppUiLanguage::commandCaption(IDM_EDIT_OPENSELECTEDFILETOEDIT),
					NppUiLanguage::port("file.folder-open-failed"), resolved);
		});
	// Search on Internet: exactly one selection, engine URL from the settings with
	// $(CURRENT_WORD) replaced by the selected text, opened through the platform
	// association — never through a shell.
	onCommand(IDM_EDIT_SEARCHONINTERNET, [this] {
		auto *page = currentDocument();
		if (!page || page->send(SCI_GETSELECTIONS) != 1)
			return;
		const sptr_t main = page->send(SCI_GETMAINSELECTION);
		const sptr_t start = page->send(SCI_GETSELECTIONNSTART, main);
		const sptr_t end = page->send(SCI_GETSELECTIONNEND, main);
		if (end <= start)
			return;
		const QString word = QString::fromUtf8(NppEdit::textRange(*page, start, end)).trimmed();
		if (word.isEmpty())
			return;
		const int choice = _preferences.value(NppEditExtras::searchChoiceKey(), 2).toInt();
		const QString custom = _preferences.value(NppEditExtras::searchCustomKey()).toString();
		NppAbout::openUrl(NppEditExtras::searchUrl(choice, custom, word));
	});
	// Change Search Engine opens the preferences dialog on the Search Engine page.
	onCommand(IDM_EDIT_CHANGESEARCHENGINE, [this] {
		_preferencePage = 11; // "Search Engine" in the category list below
		if (auto *action = _menus.activate(IDM_SETTING_PREFERENCE))
			action->trigger();
	});
	for (int id : {IDM_EDIT_MULTISELECTALL, IDM_EDIT_MULTISELECTALLMATCHCASE, IDM_EDIT_MULTISELECTALLWHOLEWORD,
			IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD, IDM_EDIT_MULTISELECTNEXT, IDM_EDIT_MULTISELECTNEXTMATCHCASE,
			IDM_EDIT_MULTISELECTNEXTWHOLEWORD, IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD,
			IDM_EDIT_MULTISELECTUNDO, IDM_EDIT_MULTISELECTSSKIP})
		onCommand(id, [this, id] {
			auto *page = currentDocument();
			if (!page)
				return;
			static int multiSelectFlag = 0;
			const auto flagOf = [](int command) -> int {
				switch (command)
				{
					case IDM_EDIT_MULTISELECTALLMATCHCASE:
					case IDM_EDIT_MULTISELECTNEXTMATCHCASE: return SCFIND_MATCHCASE;
					case IDM_EDIT_MULTISELECTALLWHOLEWORD:
					case IDM_EDIT_MULTISELECTNEXTWHOLEWORD: return SCFIND_WHOLEWORD;
					case IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD:
					case IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD: return SCFIND_MATCHCASE | SCFIND_WHOLEWORD;
				}
				return 0;
			};
			switch (id)
			{
				case IDM_EDIT_MULTISELECTALL:
				case IDM_EDIT_MULTISELECTALLMATCHCASE:
				case IDM_EDIT_MULTISELECTALLWHOLEWORD:
				case IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD:
				{
					multiSelectFlag = flagOf(id);
					// Not hasSelection(): with multi-selection active and an empty main
					// selection MULTIPLESELECTADDEACH loops forever upstream.
					if (page->send(SCI_GETSELECTIONSTART) == page->send(SCI_GETSELECTIONEND))
					{
						const qint64 caret = page->send(SCI_GETCURRENTPOS);
						const qint64 start = page->send(SCI_WORDSTARTPOSITION, caret, 1);
						const qint64 end = page->send(SCI_WORDENDPOSITION, caret, 1);
						if (start != end)
						{
							page->send(SCI_SETSELECTIONSTART, start);
							page->send(SCI_SETSELECTIONEND, end);
						}
					}
					page->send(SCI_TARGETWHOLEDOCUMENT);
					page->send(SCI_SETSEARCHFLAGS, multiSelectFlag);
					page->send(SCI_MULTIPLESELECTADDEACH);
					break;
				}
				case IDM_EDIT_MULTISELECTNEXT:
				case IDM_EDIT_MULTISELECTNEXTMATCHCASE:
				case IDM_EDIT_MULTISELECTNEXTWHOLEWORD:
				case IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD:
					multiSelectFlag = flagOf(id);
					page->send(SCI_TARGETWHOLEDOCUMENT);
					page->send(SCI_SETSEARCHFLAGS, multiSelectFlag);
					page->send(SCI_MULTIPLESELECTADDNEXT);
					break;
				case IDM_EDIT_MULTISELECTUNDO:
				{
					const qint64 n = page->send(SCI_GETSELECTIONS);
					if (n > 0)
						page->send(SCI_DROPSELECTIONN, n - 1);
					break;
				}
				case IDM_EDIT_MULTISELECTSSKIP:
				{
					page->send(SCI_TARGETWHOLEDOCUMENT);
					page->send(SCI_SETSEARCHFLAGS, multiSelectFlag); // the last used flag, like upstream
					page->send(SCI_MULTIPLESELECTADDNEXT);
					const qint64 n = page->send(SCI_GETSELECTIONS);
					if (n > 1)
						page->send(SCI_DROPSELECTIONN, n - 2);
					break;
				}
			}
		});
	for (int id : {IDM_TOOL_MD5_GENERATE, IDM_TOOL_SHA1_GENERATE, IDM_TOOL_SHA256_GENERATE, IDM_TOOL_SHA512_GENERATE})
		onCommand(id, [this, id] {
			auto algorithm = NppHash::Algorithm::Md5;
			if (id == IDM_TOOL_SHA1_GENERATE) algorithm = NppHash::Algorithm::Sha1;
			else if (id == IDM_TOOL_SHA256_GENERATE) algorithm = NppHash::Algorithm::Sha256;
			else if (id == IDM_TOOL_SHA512_GENERATE) algorithm = NppHash::Algorithm::Sha512;
			auto &dialog = _hashTextDialogs[id];
			if (!dialog)
				dialog = new NppHash::HashFromTextDialog(this, algorithm);
			dialog->show();
			dialog->raise();
			dialog->activateWindow();
		});
	for (int id : {IDM_TOOL_MD5_GENERATEFROMFILE, IDM_TOOL_SHA1_GENERATEFROMFILE,
			IDM_TOOL_SHA256_GENERATEFROMFILE, IDM_TOOL_SHA512_GENERATEFROMFILE})
		onCommand(id, [this, id] {
			auto algorithm = NppHash::Algorithm::Md5;
			if (id == IDM_TOOL_SHA1_GENERATEFROMFILE) algorithm = NppHash::Algorithm::Sha1;
			else if (id == IDM_TOOL_SHA256_GENERATEFROMFILE) algorithm = NppHash::Algorithm::Sha256;
			else if (id == IDM_TOOL_SHA512_GENERATEFROMFILE) algorithm = NppHash::Algorithm::Sha512;
			auto &dialog = _hashFilesDialogs[id];
			if (!dialog)
				dialog = new NppHash::HashFromFilesDialog(this, algorithm);
			dialog->show();
			dialog->raise();
			dialog->activateWindow();
		});
	for (int id : {IDM_TOOL_MD5_GENERATEINTOCLIPBOARD, IDM_TOOL_SHA1_GENERATEINTOCLIPBOARD,
			IDM_TOOL_SHA256_GENERATEINTOCLIPBOARD, IDM_TOOL_SHA512_GENERATEINTOCLIPBOARD})
		onCommand(id, [this, id] {
			auto algorithm = NppHash::Algorithm::Md5;
			if (id == IDM_TOOL_SHA1_GENERATEINTOCLIPBOARD) algorithm = NppHash::Algorithm::Sha1;
			else if (id == IDM_TOOL_SHA256_GENERATEINTOCLIPBOARD) algorithm = NppHash::Algorithm::Sha256;
			else if (id == IDM_TOOL_SHA512_GENERATEINTOCLIPBOARD) algorithm = NppHash::Algorithm::Sha512;
			NppHash::selectionIntoClipboard(*currentDocument(), algorithm);
		});
	onCommand(IDM_FILE_PRINT, [this] {
		if (auto *page = currentDocument())
			NppPrint::printWithDialog(this, *page, _preferences, printFilePath(page));
	});
	onCommand(IDM_FILE_PRINTNOW, [this] {
		if (auto *page = currentDocument())
		{
			// Upstream PRINTNOW silently does nothing when the system has no
			// default printer; guard against Qt falling back to a pdf file.
			const QPrinterInfo info = QPrinterInfo::defaultPrinter();
			if (info.isNull())
				return;
			QPrinter printer(info, QPrinter::HighResolution);
			NppPrint::printNow(*page, printer, NppPrint::Settings::load(_preferences), printFilePath(page));
		}
	});
	for (const auto &[id, url] : {std::pair<int, const char *>{IDM_HOMESWEETHOME, NppAbout::homeUrl},
			{IDM_PROJECTPAGE, NppAbout::projectUrl}, {IDM_ONLINEDOCUMENT, NppAbout::docsUrl},
			{IDM_FORUM, NppAbout::forumUrl}})
		onCommand(id, [url] { NppAbout::openUrl(QLatin1String(url)); });
	onCommand(IDM_CMDLINEARGUMENTS, [this] {
		if (!_cmdLineArgsDialog)
			_cmdLineArgsDialog = new NppAbout::CmdLineArgsDialog(this);
		_cmdLineArgsDialog->show();
		_cmdLineArgsDialog->raise();
		_cmdLineArgsDialog->activateWindow();
	});
	onCommand(IDM_DEBUGINFO, [this] {
		if (!_debugInfoDialog)
			_debugInfoDialog = new NppAbout::DebugInfoDialog(this);
		_debugInfoDialog->show();
		_debugInfoDialog->raise();
		_debugInfoDialog->activateWindow();
	});
	onCommand(IDM_ABOUT, [this] {
		// Upstream compares the exact selection case-insensitively with the quoter
		// names; a match starts the quote typing, otherwise the About dialog opens.
		auto *page = currentDocument();
		if (page && page->send(SCI_GETSELECTIONS) == 1)
		{
			const auto start = page->send(SCI_GETSELECTIONSTART);
			const auto end = page->send(SCI_GETSELECTIONEND);
			if (end > start)
			{
				QByteArray bytes(end - start + 1, '\0');
				page->send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(bytes.data()));
				bytes.truncate(qstrlen(bytes.constData()));
				const int index = NppAbout::quoteIndexFromSelection(QString::fromUtf8(bytes));
				if (index == -2)
					return; // "Get them all!!!": upstream showAllQuotes() is an empty body.
				if (index >= 0)
				{
					// Upstream types the quote into a fresh document character by
					// character; the port reproduces the resulting document content
					// as a single undoable insertion without the animation.
					if (!NppAbout::easterEggsDisabled())
					{
						addDocument(Source::Untitled);
						if (auto *fresh = currentDocument())
						{
							const QByteArray quote(NppAbout::quoteText(index));
							fresh->send(SCI_INSERTTEXT, 0, reinterpret_cast<sptr_t>(quote.constData()));
						}
					}
					return;
				}
			}
		}
		if (!_aboutDialog)
			_aboutDialog = new NppAbout::AboutDialog(this, IDM_ABOUT);
		_aboutDialog->show();
		_aboutDialog->raise();
		_aboutDialog->activateWindow();
	});
	for (int id : {IDM_EDIT_FULLPATHTOCLIP, IDM_EDIT_FILENAMETOCLIP, IDM_EDIT_CURRENTDIRTOCLIP})
		onCommand(id, [this, id] {
			const auto *page = currentDocument();
			QString name = page->name();
			if (id == IDM_EDIT_FULLPATHTOCLIP && !page->doc->path.isEmpty())
				name = page->doc->path;
			else if (id == IDM_EDIT_CURRENTDIRTOCLIP)
				name = QFileInfo(page->doc->path).absolutePath();
			QApplication::clipboard()->setText(name);
		});
	connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &PreviewWindow::updateEditActions);
	connect(qobject_cast<QMenu *>(_menus.command(IDM_EDIT_UNDO)->parent()), &QMenu::aboutToShow, this, &PreviewWindow::updateEditActions);
}

void PreviewWindow::applyReadOnly(DocumentPage *page)
{
	// SCI_SETREADONLY belongs to the Scintilla document shared by both views.
	page->send(SCI_SETREADONLY, page->doc->unavailable || page->doc->monitoring || page->doc->userReadOnly || page->doc->diskReadOnly);
	updateCaption(page, page->isDirty());
	auto *active = currentDocument();
	if (active && active->doc == page->doc)
	{
		updateReadOnlyActions(active);
		updateEditActions();
	}
}

void PreviewWindow::setUserReadOnly(DocumentPage *page, bool enabled)
{
	if (page->doc->unavailable || page->doc->monitoring || page->doc->userReadOnly == enabled)
		return;
	page->doc->userReadOnly = enabled;
	applyReadOnly(page);
	queueSnapshot();
}

void PreviewWindow::setDiskReadOnly(DocumentPage *page, bool enabled)
{
	// Reload installs a new Scintilla document, including when its permissions remain the same.
	if (page->doc->diskReadOnly == enabled && bool(page->send(SCI_GETREADONLY)) == (enabled || page->doc->unavailable || page->doc->userReadOnly || page->doc->monitoring))
		return;
	page->doc->diskReadOnly = enabled;
	applyReadOnly(page);
}

void PreviewWindow::addEncodingMenu()
{
	auto *choices = new QActionGroup(this);
	auto bind = [this, choices](int id, int value, bool convert) {
		if (value < 0)
			return;
		const auto encoding = static_cast<Encoding>(value);
		const bool ansi = id == IDM_FORMAT_ANSI || id == IDM_FORMAT_CONV2_ANSI;
		auto *item = onCommand(id, [this, encoding, convert, ansi] {
			changeEncoding(encoding, convert, ansi);
			if (auto *page = currentDocument())
				updateActiveInfo(page);
		});
		if (!convert)
		{
			item->setCheckable(true);
			choices->addAction(item);
			_encodingChoices.append({item, encoding});
		}
	};
	for (auto [select, convert, value] : {std::tuple{IDM_FORMAT_ANSI, IDM_FORMAT_CONV2_ANSI, NppEncodings::systemAnsi()},
		std::tuple{IDM_FORMAT_AS_UTF_8, IDM_FORMAT_CONV2_AS_UTF_8, 0}, std::tuple{IDM_FORMAT_UTF_8, IDM_FORMAT_CONV2_UTF_8, 1},
		std::tuple{IDM_FORMAT_UTF_16LE, IDM_FORMAT_CONV2_UTF_16LE, 2}, std::tuple{IDM_FORMAT_UTF_16BE, IDM_FORMAT_CONV2_UTF_16BE, 3}})
	{
		bind(select, value, false);
		bind(convert, value, true);
	}
	for (const auto &entry : NppEncodings::entries)
		bind(entry.command, entry.page, false);
}

void PreviewWindow::changeEncoding(Encoding target, bool convert, bool ansi)
{
	auto *page = currentDocument();
	auto &doc = *page->doc;
	const bool same = doc.info.encoding == target && doc.ansiMode == ansi;
	const bool regional = static_cast<unsigned>(target) > 3 || static_cast<unsigned>(doc.info.encoding) > 3;
	const bool empty = page->isUnchangedEmptyDraft();
	if (!convert && regional && !empty)
	{
		const bool dirty = page->isDirty();
		if (dirty || page->send(SCI_CANUNDO))
		{
			const char *key = dirty ? "SaveCurrentModifWarning" : "LoseUndoAbilityWarning";
			QMessageBox warning(QMessageBox::Warning, NppUiLanguage::message(key, "title"), NppUiLanguage::message(key, "message"),
				QMessageBox::Yes | QMessageBox::No, this);
			warning.setInformativeText(page->name());
			if (!confirmFileChange(warning) || (dirty && !saveDocument(page)))
				return;
		}
		if (doc.source != Source::File && !saveAs(page))
			return;
		if (reloadDocument(page, NppFileStatus::inspect(doc.path), ReloadMode::KeepPosition, nullptr, static_cast<int>(target)))
			doc.ansiMode = ansi && doc.info.encoding == target;
		return;
	}
	if (same)
		return;
	doc.info.encoding = target;
	doc.ansiMode = ansi;
	if (empty && !convert)
		doc.savedEncoding = target;
	updateCaption(page, page->isDirty());
	queueSnapshot();
}

void PreviewWindow::updateReadOnlyActions(DocumentPage *page)
{
	const bool available = !page->doc->unavailable;
	const bool writable = available && !page->send(SCI_GETREADONLY);
	const bool monitored = page->doc->monitoring;
	for (const auto &[action, encoding] : _encodingChoices)
	{
		const bool ansi = action->data().toInt() == IDM_FORMAT_ANSI;
		action->setChecked(page->doc->info.encoding == encoding && page->doc->ansiMode == ansi);
		const bool rereads = static_cast<unsigned>(page->doc->info.encoding) > 3 || static_cast<unsigned>(encoding) > 3;
		action->setEnabled(available && !monitored && (writable || (rereads && !page->isDirty() && page->doc->source == Source::File)));
	}
	_menus.command(IDM_FORMAT_CONV2_ANSI)->setEnabled(writable && NppEncodings::systemAnsi() >= 0
		&& static_cast<unsigned>(page->doc->info.encoding) <= 3);
	auto *monitor = _menus.command(IDM_VIEW_MONITORING);
	monitor->setEnabled(available && page->doc->source == Source::File);
	monitor->setChecked(monitored);
	auto *userReadOnly = _menus.command(IDM_EDIT_TOGGLEREADONLY);
	userReadOnly->setEnabled(available && !monitored && !page->doc->diskReadOnly);
	userReadOnly->setChecked(monitored || page->doc->userReadOnly);
	for (int id : {IDM_EDIT_SETREADONLYFORALLDOCS, IDM_EDIT_CLEARREADONLYFORALLDOCS})
		_menus.command(id)->setEnabled(available && !monitored);
	_menus.command(IDM_EDIT_TOGGLESYSTEMREADONLY)->setChecked(available && page->doc->diskReadOnly);
	for (int id : {IDM_VIEW_GOTO_ANOTHER_VIEW, IDM_VIEW_CLONE_TO_ANOTHER_VIEW, IDM_EDIT_COLUMNMODE})
		_menus.command(id)->setEnabled(available);
	// Notepad_plus.cpp:2826-2827 verbatim: both instance commands are off for
	// a dirty, untitled or inaccessible buffer — a clean named document only,
	// so closing it here can never lose a single unsaved byte.
	const bool transferable = available && !page->isDirty() && page->doc->source == Source::File;
	for (int id : {IDM_VIEW_GOTO_NEW_INSTANCE, IDM_VIEW_LOAD_IN_NEW_INSTANCE})
		_menus.command(id)->setEnabled(transferable);
	// The browser commands open the file as it exists on disk; the original
	// enables them whenever the file exists there, unsaved edits or not.
	const bool onDisk = page->doc->source == Source::File && QFileInfo::exists(page->doc->path);
	for (int id : {IDM_VIEW_IN_FIREFOX, IDM_VIEW_IN_CHROME, IDM_VIEW_IN_EDGE, IDM_VIEW_IN_IE})
		_menus.command(id)->setEnabled(onDisk);
	for (int id : NppEdit::commandIds)
		_menus.command(id)->setEnabled(writable);
	for (int id : NppLineSort::commandIds)
		_menus.command(id)->setEnabled(writable);
	for (int id : NppBlankOps::commandIds)
		_menus.command(id)->setEnabled(writable);
	for (int id : NppComments::commandIds)
		_menus.command(id)->setEnabled(writable);
	for (int id : {IDM_EDIT_CUT, IDM_EDIT_DELETE, IDM_EDIT_SORTLINES_LOCALE_ASCENDING, IDM_EDIT_SORTLINES_LOCALE_DESCENDING, IDM_FORMAT_TODOS, IDM_FORMAT_TOUNIX, IDM_FORMAT_TOMAC,
		IDM_FORMAT_CONV2_AS_UTF_8, IDM_FORMAT_CONV2_UTF_8, IDM_FORMAT_CONV2_UTF_16LE, IDM_FORMAT_CONV2_UTF_16BE})
		_menus.command(id)->setEnabled(writable);
}

void PreviewWindow::updateEditActions()
{
	auto *page = currentDocument();
	if (!page)
		return;
	const int pending = _beginEnd[_tabs == _views[1]].command;
	for (int id : {IDM_EDIT_BEGINENDSELECT, IDM_EDIT_BEGINENDSELECT_COLUMNMODE})
	{
		auto *item = _menus.command(id);
		item->setChecked(pending == id);
		item->setEnabled(!pending || pending == id);
	}
	updateUndoActions(page);
	_menus.command(IDM_EDIT_PASTE)->setEnabled(page->send(SCI_CANPASTE));
	_menus.command(IDM_EDIT_CURRENTDIRTOCLIP)->setEnabled(!page->doc->path.isEmpty());
}

void PreviewWindow::updateUndoActions(const DocumentPage *page)
{
	const bool writable = !page->send(SCI_GETREADONLY);
	_menus.command(IDM_EDIT_UNDO)->setEnabled(writable && page->send(SCI_CANUNDO));
	_menus.command(IDM_EDIT_REDO)->setEnabled(writable && page->send(SCI_CANREDO));
}

void PreviewWindow::setViewZoom(DocumentTabs *view, int zoom)
{
	const int index = view == _views[1];
	if (_zoom[index] == zoom)
		return;
	_zoom[index] = zoom;
	_preferences.setValue(index ? "View/Zoom2" : "View/Zoom", zoom);
	for (int i = 0; i < view->count(); ++i)
	{
		auto *page = static_cast<DocumentPage *>(view->widget(i));
		if (page->send(SCI_GETZOOM) != zoom)
			page->send(SCI_SETZOOM, zoom);
	}
}

void PreviewWindow::queueDocumentListRefresh()
{
	if (_documentList && _documentList->isVisible() && !_documentListRefresh.isActive())
		_documentListRefresh.start();
}

void PreviewWindow::refreshDocumentList()
{
	QList<DocumentList::Entry> entries;
	for (int group = 0; group < 2; ++group)
	{
		const auto *view = _views[group];
		const auto *bar = view->tabBar();
		for (int i = 0; i < view->count(); ++i)
			if (auto *page = static_cast<DocumentPage *>(view->widget(i)))
				entries.append({page, group, page->name(), page->doc->path, view->tabIcon(i),
					TabColours::background(*bar, TabColours::colourId(*bar, i))});
	}
	_documentList->refresh(entries, currentDocument());
}

void PreviewWindow::addDocumentListPanel()
{
	_documentList = new DocumentList(this, _preferences,
		[this](QWidget *page) { activatePage(static_cast<DocumentPage *>(page)); },
		[this](const QList<QWidget *> &rows) {
			QList<DocumentPage *> targets;
			for (auto *row : rows)
			{
				auto *page = static_cast<DocumentPage *>(row);
				if (tabsFor(page))
					targets.append(page);
			}
			if (targets.isEmpty() || (targets.size() == 1 && targets.first()->isReplaceableDraft() && allPages().size() == 1))
				return;
			closePages(targets, false);
		},
		[this](QWidget *row, const QPoint &at) {
			auto *page = static_cast<DocumentPage *>(row);
			if (auto *view = tabsFor(page))
			{
				activatePage(page);
				view->findChild<QMenu *>("tabContext")->popup(at);
			}
		},
		[this] { addDocument(Source::Untitled); });
	addDockWidget(Qt::LeftDockWidgetArea, _documentList);
	_documentList->hide();
	_documentListRefresh.setSingleShot(true);
	connect(&_documentListRefresh, &QTimer::timeout, this, &PreviewWindow::refreshDocumentList);
	connect(_documentList, &QDockWidget::visibilityChanged, this, [this](bool visible) {
		if (visible)
			refreshDocumentList();
	});
	auto *toggle = onCommand(IDM_VIEW_DOCLIST, [this](bool checked) {
		_documentList->setVisible(checked);
		if (checked)
			_documentList->raise();
	});
	toggle->setCheckable(true);
	connect(_documentList->toggleViewAction(), &QAction::toggled, toggle, &QAction::setChecked);
	// Upstream exposes this separate focus command in the shortcut mapper, with no default binding.
	auto *focus = new QAction(NppUiLanguage::dialog("ShortcutMapper/MainCommandNames", IDM_VIEW_SWITCHTO_DOCLIST), this);
	focus->setData(IDM_VIEW_SWITCHTO_DOCLIST);
	addAction(focus);
	connect(focus, &QAction::triggered, _documentList, &DocumentList::focusList);
}

void PreviewWindow::addWorkspacePanel()
{
	_workspace = new WorkspacePanel(this, [this](const QString &path) { openPaths({path}); }, [this] {
		const auto *page = currentDocument();
		return page && page->doc->source == Source::File ? page->doc->path : QString();
	}, [this](const QString &directory) { showFindFiles(directory); });
	_workspace->tree()->setAllowSymlinks(_preferences.value(workspaceSymlinks, false).toBool());
	addDockWidget(Qt::LeftDockWidgetArea, _workspace);
	_workspace->hide();
	connect(_workspace, &QDockWidget::visibilityChanged, this, [this](bool shown) {
		if (shown)
			loadWorkspaceState();
	});
	auto *toggle = onCommand(IDM_VIEW_FILEBROWSER, [this](bool checked) {
		if (checked)
			_workspace->focusTree();
		else
			_workspace->hide();
	});
	toggle->setCheckable(true);
	connect(_workspace->toggleViewAction(), &QAction::toggled, toggle, &QAction::setChecked);
	auto *focus = new QAction(NppUiLanguage::dialog("ShortcutMapper/MainCommandNames", IDM_VIEW_SWITCHTO_FILEBROWSER), this);
	focus->setData(IDM_VIEW_SWITCHTO_FILEBROWSER);
	addAction(focus);
	connect(focus, &QAction::triggered, _workspace, &WorkspacePanel::focusTree);
	onCommand(IDM_FILE_OPENFOLDERASWORKSPACE, [this] {
		loadWorkspaceState();
		_workspace->chooseRoot();
	});
	onCommand(IDM_FILE_CONTAININGFOLDERASWORKSPACE, [this] {
		const auto *page = currentDocument();
		if (!page || page->doc->source != Source::File || !QFileInfo(page->doc->path).isFile())
			return;
		const QString path = page->doc->path;
		openWorkspace({QFileInfo(path).absolutePath()}, false);
		_workspace->tree()->selectPath(path);
	});
}

void PreviewWindow::addProjectPanels()
{
	for (int i = 0; i < 3; ++i)
	{
		auto *panel = new ProjectPanel(this, i, [this](const QString &path) { openPaths({path}); }, [this](unsigned panels) {
			if (_findDialog && currentDocument())
				_findDialog->showProjects(panels, textForFind(*currentDocument()));
		}, [this] { return _preferences.value(workspaceFileExtension).toString(); });
		_projects[i] = panel;
		addDockWidget(Qt::LeftDockWidgetArea, panel);
		panel->hide();
		const auto path = _preferences.value(QStringLiteral("Panels/Project%1/Workspace").arg(i + 1)).toString();
		if (!path.isEmpty())
			panel->openWorkspace(path, true);
		const int command = IDM_VIEW_PROJECT_PANEL_1 + i;
		auto *toggle = onCommand(command, [this, i, command](bool checked) {
			auto *panel = _projects[i];
			if (checked)
				panel->focusTree();
			else if (panel->checkIfNeedSave())
				panel->hide();
			else if (auto *action = _menus.command(command))
			{
				QSignalBlocker blocker(action);
				action->setChecked(true);
			}
		});
		toggle->setCheckable(true);
		connect(panel, &QDockWidget::visibilityChanged, this, [this, toggle](bool shown) {
			QSignalBlocker blocker(toggle);
			toggle->setChecked(shown);
			if (_findDialog)
				_findDialog->projectPanelsChanged();
		});
		connect(panel->toggleViewAction(), &QAction::toggled, toggle, &QAction::setChecked);
		auto *focus = new QAction(NppUiLanguage::dialog("ShortcutMapper/MainCommandNames", IDM_VIEW_SWITCHTO_PROJECT_PANEL_1 + i), this);
		focus->setData(IDM_VIEW_SWITCHTO_PROJECT_PANEL_1 + i);
		addAction(focus);
		connect(focus, &QAction::triggered, panel, &ProjectPanel::focusTree);
	}
	if (_findDialog)
		_findDialog->setProjectPanels([this](int index) {
			return index >= 0 && index < 3 && _projects[index] && !_projects[index]->isHidden();
		});
}

void PreviewWindow::addDocumentMapPanel()
{
	_documentMap = new DocumentMapPanel(this, [this]() -> ScintillaEditBase * {
		return currentDocument();
	}, [this] {
		const auto *page = currentDocument();
		return page ? page->doc->language : -1;
	});
	addDockWidget(Qt::RightDockWidgetArea, _documentMap);
	_documentMap->hide();
	_mapSync.setSingleShot(true);
	_mapSync.setInterval(30);
	connect(&_mapSync, &QTimer::timeout, this, [this] {
		if (!_documentMap || _documentMap->isHidden())
			return;
		if (_mapNeedsReload || _documentMap->contractionDiffers())
		{
			_mapNeedsReload = false;
			_documentMap->reload();
		}
		else
			_documentMap->syncZone();
	});
	auto *toggle = onCommand(IDM_VIEW_DOC_MAP, [this](bool checked) {
		_documentMap->setVisible(checked);
		if (checked)
		{
			_documentMap->raise();
			queueMapReload();
		}
	});
	toggle->setCheckable(true);
	connect(_documentMap->toggleViewAction(), &QAction::toggled, toggle, &QAction::setChecked);
}

void PreviewWindow::addFunctionListPanel()
{
	// init() of the original panel: the user profile functionList directory
	// first, the installed one next to the executable as the fallback — both
	// layers feed the override map and the per-language parser files.
	const QString userDir = QFileInfo(_preferences.fileName()).absolutePath() + QStringLiteral("/functionList");
	const QString installedDir = QCoreApplication::applicationDirPath() + QStringLiteral("/functionList");
	_functionParsers = std::make_unique<NppFunctionList::ParsersManager>(userDir, installedDir);
	_functionList = new NppFunctionList::FunctionListPanel(this, _functionParsers.get(),
		[this]() -> ScintillaEditBase * { return currentDocument(); },
		[this] {
			const auto *page = currentDocument();
			return page ? Languages::langType(page->doc->language) : -1;
		},
		[this] {
			const auto *page = currentDocument();
			return page && NppUdl::isCommand(page->doc->language) ? Languages::label(page->doc->language) : QString();
		},
		[this] {
			const auto *page = currentDocument();
			return page && page->doc->source == Source::File ? page->doc->path : (page ? page->name() : QString());
		},
		[this] {
			const auto *page = currentDocument();
			return page ? page->name() : QString();
		},
		[this] {
			const auto *page = currentDocument();
			return page ? static_cast<unsigned>(page->doc->info.encoding) : 0u;
		});
	addDockWidget(Qt::RightDockWidgetArea, _functionList);
	_functionList->hide();
	connect(_functionList, &QDockWidget::visibilityChanged, this, [this](bool shown) {
		// DMN_SWITCHIN of the original docking layer.
		if (shown)
			_functionList->reload();
	});
	auto *toggle = onCommand(IDM_VIEW_FUNC_LIST, [this](bool checked) {
		_functionList->setVisible(checked);
		if (checked)
			_functionList->raise();
	});
	toggle->setCheckable(true);
	connect(_functionList->toggleViewAction(), &QAction::toggled, toggle, &QAction::setChecked);
	// 44108 of the original ShortcutMapper: focus the panel (and show it), no
	// default shortcut either.
	auto *focus = new QAction(NppUiLanguage::dialog("ShortcutMapper/MainCommandNames", IDM_VIEW_SWITCHTO_FUNC_LIST), this);
	focus->setData(IDM_VIEW_SWITCHTO_FUNC_LIST);
	addAction(focus);
	connect(focus, &QAction::triggered, _functionList, &NppFunctionList::FunctionListPanel::focusTree);
}

void PreviewWindow::queueFunctionListReload()
{
	if (_functionList && !_functionList->isHidden())
		_functionList->reload();
}

void PreviewWindow::queueMapSync()
{
	if (_documentMap && !_documentMap->isHidden())
		_mapSync.start();
}

void PreviewWindow::queueMapReload()
{
	if (_documentMap && !_documentMap->isHidden())
	{
		_mapNeedsReload = true;
		_mapSync.start();
	}
}

void PreviewWindow::openWorkspace(const QStringList &directories, bool replace)
{
	if (replace)
	{
		_workspaceLoaded = true;
		_workspace->tree()->clearRoots();
	}
	else
		loadWorkspaceState();
	_workspace->focusTree();
	for (const auto &directory : directories)
	{
		const QFileInfo folder(directory);
		if (folder.isDir())
			_workspace->addRoot(folder.absoluteFilePath());
	}
}

void PreviewWindow::loadWorkspaceState()
{
	if (std::exchange(_workspaceLoaded, true))
		return;
	QXmlStreamReader xml(_preferences.value(workspaceState).toByteArray());
	if (xml.readNextStartElement() && xml.qualifiedName() == QLatin1String("FileBrowser"))
	{
		const auto browser = NppSession::readBrowser(xml);
		if (!xml.hasError())
			_workspace->tree()->restore(browser);
	}
}

void PreviewWindow::saveProjectPanelSettings()
{
	for (int i = 0; i < 3; ++i)
		if (_projects[i])
			_preferences.setValue(QStringLiteral("Panels/Project%1/Workspace").arg(i + 1), _projects[i]->workspaceFilePath());
}

bool PreviewWindow::checkProjectPanels()
{
	for (auto *panel : _projects)
		if (panel && !panel->checkIfNeedSave())
			return false;
	return true;
}

void PreviewWindow::saveDockLayout()
{
	// The original's -nosession branch of createXmlTreeFromGUIParams copies
	// the existing DockingManager node verbatim: a temporary window must not
	// replace the stored layout with the hidden-by-default panels it showed.
	// Only when nothing was ever stored — the first-ever run of a fresh
	// profile — does the temporary window's own layout get written, which is
	// why a fresh portable that first runs -nosession with the map open shows
	// it at the first ordinary start as well.
	if (!(_temporaryWindow && _preferences.contains(QString::fromLatin1(dockLayout))))
		_preferences.setValue(dockLayout, saveState());
	if (_workspaceLoaded)
	{
		QByteArray data;
		QXmlStreamWriter xml(&data);
		NppSession::writeBrowser(xml, _workspace->tree()->state());
		if (!xml.hasError())
			_preferences.setValue(workspaceState, data);
	}
}

void PreviewWindow::showWithDockLayout(bool noSession)
{
	_temporaryWindow = noSession;
	const auto state = _preferences.value(dockLayout).toByteArray();
	if (!state.isEmpty() && restoreState(state))
	{
		// Results belong to the current search, not to a saved window layout.
		_results->hide();
		if (noSession)
		{
			if (!_preferences.value(keepDocumentList, false).toBool())
				_documentList->hide();
			if (!_preferences.value(keepClipboardHistory, false).toBool())
				_clipboardHistory->hide();
			if (!_preferences.value(keepCharacterPanel, false).toBool() && _characterPanel)
				_characterPanel->hide();
			if (!_preferences.value(keepFolderWorkspace, false).toBool())
				_workspace->hide();
			if (!_preferences.value(keepProjectPanels, false).toBool())
				for (auto *panel : _projects)
					if (panel)
						panel->hide();
			// IDM_VIEW_DOC_MAP joins the original list of Notepad_plus.cpp:
			// hidden in a temporary window unless its keep-state is on and the
			// stored layout has it visible (pdi._isVisible && showPanel — the
			// restored state above already supplies the visibility half).
			if (!_preferences.value(keepDocumentMap, false).toBool() && _documentMap)
				_documentMap->hide();
			// IDC_CHECK_FUNCLIST of the same original list — the historical
			// misspelling lives in the upstream config.xml key "fuctionList";
			// the port's own settings key carries the correct spelling.
			if (!_preferences.value(keepFunctionList, false).toBool() && _functionList)
				_functionList->hide();
		}
	}
	show();
}

void PreviewWindow::addViewMenu()
{
	for (int id : NppFolding::commandIds)
		onCommand(id, [this, id] {
		NppFolding::execute(*currentDocument(), id);
		queueMapReload();
	});
	onCommand(IDM_VIEW_SUMMARY, &PreviewWindow::showSummary);
	onCommand(IDM_VIEW_MONITORING, [this] { toggleMonitoring(); })->setCheckable(true);
	_zoom = {_preferences.value("View/Zoom", 0).toInt(), _preferences.value("View/Zoom2", 0).toInt()};
	_syncZoom = _preferences.value("View/SyncZoom", false).toBool();
	auto *syncZoom = onCommand(IDM_VIEW_ZOOM_SYNC, [this](bool enabled) {
		_syncZoom = enabled;
		_preferences.setValue("View/SyncZoom", enabled);
		if (enabled && otherView(_tabs)->count())
			setViewZoom(otherView(_tabs), currentDocument()->send(SCI_GETZOOM));
	});
	syncZoom->setCheckable(true);
	syncZoom->setChecked(_syncZoom);
	for (auto [command, axis] : {std::pair{IDM_VIEW_SYNSCROLLV, Qt::Vertical}, std::pair{IDM_VIEW_SYNSCROLLH, Qt::Horizontal}})
	{
		auto *sync = onCommand(command, [this, axis](bool enabled) { _splitter->setScrollSync(axis, enabled); });
		sync->setCheckable(true);
		sync->setEnabled(false);
	}
	onCommand(IDM_VIEW_ZOOMIN, [this] { currentDocument()->send(SCI_ZOOMIN); });
	onCommand(IDM_VIEW_ZOOMOUT, [this] { currentDocument()->send(SCI_ZOOMOUT); });
	onCommand(IDM_VIEW_ZOOMRESTORE, [this] { currentDocument()->send(SCI_SETZOOM, 0); });
	onCommand(IDM_VIEW_WRAP, [this](bool checked) {
		setDocumentWrap(currentDocument(), checked);
		queueMapReload();
	})->setCheckable(true);
	onCommand(IDM_VIEW_HIDELINES, [this] { NppHiddenLines::hide(*currentDocument()); });
	auto *fullScreen = onCommand(IDM_VIEW_FULLSCREENTOGGLE, [this] {
		if (!_special.distractionFree)
			fullScreenToggle();
	});
	fullScreen->setCheckable(true);
	fullScreen->setShortcutContext(Qt::ApplicationShortcut);
	auto *alwaysOnTop = onCommand(IDM_VIEW_ALWAYSONTOP, [this](bool) {
		++_pinCommandGeneration;
		setAlwaysOnTop(!_alwaysOnTopDesired);
	});
	alwaysOnTop->setCheckable(true);
	// The real state lives in the compositor on both platforms: a window
	// pinned through the window manager's own menu must show as checked when
	// the menu opens, exactly like the original reading its own window style.
	if (auto *viewMenu = qobject_cast<QMenu *>(alwaysOnTop->parent()))
		connect(viewMenu, &QMenu::aboutToShow, this, [this, alwaysOnTop] {
			if (NppKwinAbove::waylandSession())
			{
				const int generation = _alwaysOnTopGeneration;
				QPointer<QAction> action(alwaysOnTop);
				NppKwinAbove::query(this, [this, action, generation](bool ok, bool above) {
					// A late answer must never overwrite newer truth: only the
					// generation the query started in may apply its result.
					if (ok && action && generation == _alwaysOnTopGeneration)
					{
						_alwaysOnTopConfirmed = above;
						_alwaysOnTopDesired = above;
						action->setChecked(above);
					}
				});
				return;
			}
			bool readable = false;
			const bool above = NppKwinAbove::X11::readAbove(xcb_window_t(winId()), readable);
			if (readable)
			{
				_alwaysOnTopConfirmed = above;
				_alwaysOnTopDesired = above;
				alwaysOnTop->setChecked(above);
			}
		});
	auto *postIt = onCommand(IDM_VIEW_POSTIT, [this] {
		if (!_special.distractionFree)
			postItToggle();
	});
	postIt->setShortcutContext(Qt::ApplicationShortcut);
	onCommand(IDM_EDIT_RTL, [this] { setTextDirection(true); })->setCheckable(true);
	onCommand(IDM_EDIT_LTR, [this] { setTextDirection(false); })->setCheckable(true);
	onCommand(IDM_VIEW_DISTRACTIONFREE, [this] {
		if ((_special.distractionFree && _special.fullScreen && _special.postIt) ||
			(!_special.distractionFree && !_special.fullScreen && !_special.postIt))
			distractionFreeToggle();
	})->setShortcutContext(Qt::ApplicationShortcut);
}

// --- View display modes: port of fullScreenToggle/postItToggle/ -------------
// --- distractionFreeToggle from Notepad_plus.cpp. What is hidden exactly: ---
// --- fullscreen hides the menu bar and the toolbars; post-it hides the tab ---
// --- bar, the status bar, menu and toolbars and forces always-on-top; -----
// --- distraction-free combines both and additionally collapses the second --
// --- view and every visible dock panel. Everything is recorded before being -
// --- hidden and restored exactly, including panels the user hid beforehand. -


void PreviewWindow::setAlwaysOnTop(bool enabled)
{
	// Every explicit command — the menu click, a mode entry or exit — starts
	// a new command generation: a late deferred restore or a stale callback
	// of any older generation must never overwrite this newer intent.
	++_pinCommandGeneration;
	applyPinTarget(enabled);
}

void PreviewWindow::applyPinTarget(bool enabled)
{
	auto *action = _menus.command(IDM_VIEW_ALWAYSONTOP);
	if (NppKwinAbove::waylandSession())
	{
		// xdg-shell has no always-on-top state at all: a Wayland client cannot
		// request keep-above, so the Qt flag would never reach the compositor.
		// KDE ships the toggle itself through its own KRunner backend of KWin
		// (kwin-runner-windows) — the same backend the system menu uses. That
		// action is a TOGGLE, so the absolute semantics requested here is
		// built on a freshly queried real state, never on a stale cache: the
		// intent target is recorded, and the serialized driver below queries
		// the actual keepAbove first, runs the toggle only when the real
		// state differs and verifies afterwards. Rapid repeated requests in
		// one direction collapse into the single target; requests in both
		// directions are applied in order because a finished operation
		// re-examines the current target.
		_alwaysOnTopDesired = enabled;
		// The QAction itself has already flipped visually before this handler
		// ran — nothing about the real window has changed yet, so the checkbox
		// is snapped back to the last confirmed state immediately rather than
		// left showing a wish for seconds. Only a compositor-verified answer
		// may move it again.
		action->setChecked(_alwaysOnTopConfirmed);
		applyWaylandPinTarget();
		return;
	}
	// X11: the truth is the _NET_WM_STATE_ABOVE atom of the real window — an
	// external pin through the window manager is honored exactly as the
	// original honors its own style bits. The EWMH add/remove client messages
	// are idempotent INTENTIONS: sending one is not applying it, and the
	// window manager itself serializes duplicates, so the logic converges
	// through the desired target — a rapid pair of opposite requests leaves
	// exactly one effective message of the final direction, and a repeated
	// request in the same direction adds nothing. The actual atom is read
	// back after the compositor had time to apply, never trusted in advance.
	// The comparison is against the REAL atom, never against the desired
	// cache: re-creating the window (frameless toggle) drops the compositor
	// state while the cache still believes the old truth, and an external pin
	// must be honored exactly as it is. Absolute idempotent add/remove intents
	// make duplicate requests in one direction free and opposite rapid
	// requests converge at the final direction through compositor ordering.
	_alwaysOnTopDesired = enabled;
	bool readable = false;
	const bool realNow = NppKwinAbove::X11::readAbove(xcb_window_t(winId()), readable);
	if (readable)
	{
		_alwaysOnTopConfirmed = realNow;
		// The add/remove client messages are absolute idempotent INTENTIONS,
		// so they are sent unconditionally: skipping the send because the atom
		// already reads as the target is wrong whenever an opposite intent is
		// still in flight — the compositor applies messages in order, and the
		// skipped reverse message is exactly the one that had to cancel it.
		// Duplicates in one direction cost nothing by the same idempotence.
		NppKwinAbove::X11::requestAbove(xcb_window_t(winId()), enabled);
		action->setChecked(enabled);
		QPointer<PreviewWindow> guard(this);
		QTimer::singleShot(300, this, [this, guard, enabled] {
			if (!guard || enabled != _alwaysOnTopDesired)
				return; // superseded by a newer intent or a dead window
			bool ok = false;
			const bool now = NppKwinAbove::X11::readAbove(xcb_window_t(winId()), ok);
			if (!ok)
				return;
			_alwaysOnTopConfirmed = now;
			if (now != enabled)
			{
				// The compositor did not apply the intent — one idempotent
				// repeat of the same direction, still without trusting it.
				NppKwinAbove::X11::requestAbove(xcb_window_t(winId()), enabled);
				return;
			}
			if (auto *a = _menus.command(IDM_VIEW_ALWAYSONTOP))
				a->setChecked(now);
		});
		return;
	}
	auto flags = windowFlags();
	const bool active = (flags & Qt::WindowStaysOnTopHint) != 0;
	if (active == enabled)
	{
		action->setChecked(enabled);
		return;
	}
	// Toggling a window flag re-creates the native window on most platforms:
	// Qt hides the widget, so it is shown again right away.
	setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
	show();
	action->setChecked(enabled);
}

void PreviewWindow::applyWaylandPinTarget()
{
	if (!NppKwinAbove::waylandSession() || _alwaysOnTopPinBusy)
		return; // the running chain re-reads the target when it finishes
	_alwaysOnTopPinBusy = true;
	QPointer<PreviewWindow> guard(this);
	NppKwinAbove::query(this, [this, guard](bool ok, bool above) {
		if (!guard)
			return;
		if (!ok)
		{
			// No honest answer — the checkbox keeps the last confirmed state
			// and the target simply waits for the next explicit request.
			_alwaysOnTopPinBusy = false;
			if (auto *a = _menus.command(IDM_VIEW_ALWAYSONTOP))
				a->setChecked(_alwaysOnTopConfirmed);
			return;
		}
		_alwaysOnTopConfirmed = above;
		if (above == _alwaysOnTopDesired)
		{
			// Already there — including the case of an external pin that
			// must survive untouched: nothing is toggled at all.
			_alwaysOnTopPinBusy = false;
			if (auto *a = _menus.command(IDM_VIEW_ALWAYSONTOP))
				a->setChecked(above);
			return;
		}
		NppKwinAbove::toggle(this, [this, guard](bool ok2, bool after) {
			if (!guard)
				return;
			_alwaysOnTopPinBusy = false;
			if (ok2)
				_alwaysOnTopConfirmed = after;
			if (auto *a = _menus.command(IDM_VIEW_ALWAYSONTOP))
				a->setChecked(_alwaysOnTopConfirmed);
			// Convergence: while the operation ran the target may have moved
			// again — re-examine it exactly once per finished operation, so
			// rapid opposite requests end at the final direction and repeated
			// same-direction requests cost nothing. A failed toggle does not
			// loop: the next explicit request starts the chain again.
			if (ok2 && _alwaysOnTopConfirmed != _alwaysOnTopDesired)
				applyWaylandPinTarget();
		});
	});
}

void PreviewWindow::updateRestoreButton()
{
	const bool special = _special.fullScreen || _special.postIt || _special.distractionFree;
	if (!special)
	{
		if (_restoreButton)
			_restoreButton->hide();
		return;
	}
	if (!_restoreButton)
	{
		_restoreButton = new QToolButton(this);
		_restoreButton->setText(QStringLiteral("\u21a9"));
		auto tooltip = NppUiLanguage::port("viewmodes.restore-tooltip");
		const QString text = tooltip.isEmpty() ? QStringLiteral("Restore the normal view") : tooltip;
		_restoreButton->setToolTip(text);
		_restoreButton->setAccessibleName(text);
		_restoreButton->setAutoRaise(true);
		_restoreButton->setCursor(Qt::ArrowCursor);
		connect(_restoreButton, &QToolButton::clicked, this, &PreviewWindow::exitSpecialModes);
	}
	_restoreButton->adjustSize();
	const int x = width() - _restoreButton->width() - 4;
	_restoreButton->move(qMax(0, x), 2);
	_restoreButton->show();
	_restoreButton->raise();
}

void PreviewWindow::exitSpecialModes()
{
	// The guaranteed way back: one click leaves every special display mode,
	// however they were combined.
	if (_special.distractionFree)
		distractionFreeToggle();
	else
	{
		if (_special.postIt)
			postItToggle();
		if (_special.fullScreen)
			fullScreenToggle();
	}
}

void PreviewWindow::captureWindowSnapshot(decltype(_special.normalSnapshot) &snap)
{
	// The maximized state is captured apart from the rect: re-applying any
	// rect of a maximized window would overwrite the compositor's own memory
	// of the pre-maximize normal rect, and the next ordinary unmaximize would
	// land on the wrong geometry. A maximized window therefore contributes
	// only its state bit — the compositor itself keeps the normal rect it
	// already knows, exactly like in the plain unmaximize round trip that
	// never involves a display mode.
	snap.maximized = (windowState() & Qt::WindowMaximized) != 0;
	// normalGeometry() is tracked by Qt itself even while maximized — it is
	// the client rect the window had before the maximization, verified on the
	// live compositor. For a normal window it simply is the current geometry.
	snap.normalRect = normalGeometry();
	snap.valid = true;
	// A new transition supersedes every restoration pass still in flight:
	// the geometry it converges to belongs to the state being left now, not
	// to the one the older series was written from.
	++_restoreGeneration;
	_activeRestore.clear();
}

void PreviewWindow::restoreWindowSnapshot(decltype(_special.normalSnapshot) &snap)
{
	if (!snap.valid)
	{
		showNormal();
		return;
	}
	if (snap.maximized)
	{
		// State only — never a rect. The frameless round trip is skipped in
		// the fullscreen composition exactly so this window is never destroyed
		// mid-flight, the compositor's own memory of the normal rect is never
		// overwritten by the garbage geometries of a re-created window, and an
		// ordinary unmaximize afterwards returns exactly where the user
		// started — verified against the live compositor both ways.
		// Re-asserted through the full transition: after the fullscreen round
		// trip the toolkit can still believe the window already is maximized
		// and silently drop a bare showMaximized, so the state is explicitly
		// re-established out of the normal state.
		showNormal();
		showMaximized();
		return;
	}
	showNormal();
	// move() positions the FRAME of the window and resize() the client area —
	// measured on the live compositor. Applying one through the other is the
	// exact off-by-decoration shift the re-created window used to show.
	// The frame itself re-appears asynchronously after the frameless round
	// trip, so the placement converges through several late passes instead of
	// trusting the first instant. The series is not unconditional: it ends as
	// soon as the saved rect is confirmed achieved, it dies with a newer
	// transition or restoration, and a geometry change that matches nothing
	// the series itself applied — the user dragging or resizing the window
	// right after the exit — cancels it instead of being overwritten seconds
	// later.
	const QRect normalRect = snap.normalRect;
	++_restoreGeneration;
	auto series = QSharedPointer<RestoreSeries>::create();
	series->generation = _restoreGeneration;
	series->target = normalRect;
	_activeRestore = series;
	QPointer<PreviewWindow> guard(this);
	resize(normalRect.size());
	auto pass = [this, guard, series] {
		if (!guard || series->done || series->generation != _restoreGeneration)
			return;
		if ((windowState() & (Qt::WindowFullScreen | Qt::WindowMaximized)) != 0)
			return; // transition in flight or the compositor moved on — leave it
		const QPoint borders = geometry().topLeft() - frameGeometry().topLeft();
		const QPoint targetFramePos = series->target.topLeft() - borders;
		if (frameGeometry().topLeft() == targetFramePos && geometry().size() == series->target.size())
		{
			// The saved rect is confirmed on the compositor — restoration is
			// complete and no later pass may rewrite the position again.
			series->done = true;
			if (_activeRestore == series)
				_activeRestore.clear();
			return;
		}
		_applyingGeometry = true;
		resize(series->target.size());
		move(targetFramePos);
		_applyingGeometry = false;
		series->appliedOnce = true;
		series->lastAppliedFramePos = targetFramePos;
		series->lastAppliedClientSize = series->target.size();
	};
	for (const int delay : {80, 400, 1000, 1800})
		QTimer::singleShot(delay, this, pass);
}

void PreviewWindow::fullScreenToggle()
{
	if (!_special.fullScreen)
	{
		captureWindowSnapshot(_special.normalSnapshot);
		if (!_special.postIt)
		{
			// Hide the menu and the toolbars, remembering what was visible.
			_special.menuWasVisible = !menuBar()->isHidden();
			if (_special.menuWasVisible)
				menuBar()->hide();
			_special.visibleToolbars.clear();
			for (auto *bar : findChildren<QToolBar *>())
				if (!bar->isHidden() && !bar->objectName().contains("restore", Qt::CaseInsensitive))
				{
					_special.visibleToolbars.append(bar);
					bar->hide();
				}
		}
		showFullScreen();
		_special.fullScreen = true;
	}
	else
	{
		restoreWindowSnapshot(_special.normalSnapshot);
		if (!_special.postIt)
		{
			if (_special.menuWasVisible)
				menuBar()->show();
			for (const auto &bar : _special.visibleToolbars)
				if (bar)
					bar->show();
			_special.visibleToolbars.clear();
		}
		_special.fullScreen = false;
	}
	_menus.command(IDM_VIEW_FULLSCREENTOGGLE)->setChecked(_special.fullScreen);
	updateRestoreButton();
	if (currentDocument())
		currentDocument()->setFocus();
}

void PreviewWindow::postItToggle()
{
	if (!_special.postIt)
	{
		// Record and hide: always-on-top state, tab bar, status bar always;
		// menu and toolbars only when fullscreen has not hidden them already.
		// The captured pin is the REAL compositor state, never the Qt flag:
		// a window pinned externally through the window manager keeps its pin
		// inside the mode and after leaving it, exactly like the original
		// keeping its own style bit.
		if (NppKwinAbove::waylandSession())
		{
			// The snapshot of the ORIGINAL compositor state must be complete
			// before a single flag or the surface itself is touched: an answer
			// arriving after the re-creation would describe the NEW unpinned
			// window and overwrite the capture with exactly the wrong truth.
			// The entry therefore performs inside the query callback and the
			// captured value stays immutable for the whole transition.
			if (!_postItSnapshotArmed)
			{
				if (_postItSnapshotPending)
				{
					// A second toggle while the snapshot is still in flight
					// cancels the not-yet-started entry instead of vanishing.
					_postItCancelEntry = !_postItCancelEntry;
					return;
				}
				_postItSnapshotPending = true;
				_postItCancelEntry = false;
				QPointer<PreviewWindow> guard(this);
				NppKwinAbove::query(this, [this, guard](bool ok, bool above) {
					if (!guard)
						return;
					_postItSnapshotPending = false;
					if (_postItCancelEntry)
					{
						_postItCancelEntry = false;
						return; // the user changed their mind before anything moved
					}
					if (ok)
					{
						// A fresh truthful answer outweighs the stale wish:
						// the user may have removed the pin through the window
						// manager itself, and the compositor false then belongs
						// to the same weight class as true. Only a genuinely
						// unfinished command (the driver still serialized)
						// keeps its target as the capture — that intent is
						// still in flight and must not be silently dropped.
						// With no operation in flight the fresh truth replaces
						// BOTH caches: the world changed underneath the wish.
						_alwaysOnTopConfirmed = above;
						if (!_alwaysOnTopPinBusy)
							_alwaysOnTopDesired = above;
					}
					_special.alwaysOnTopWas = _alwaysOnTopPinBusy
						? _alwaysOnTopDesired   // the outstanding command's target
						: _alwaysOnTopConfirmed; // the settled compositor truth
					_postItSnapshotArmed = true;
					postItToggle();
				});
				return;
			}
			_postItSnapshotArmed = false; // consumed: exactly one entry per snapshot
		}
		else
		{
			bool readable = false;
			const bool actual = NppKwinAbove::X11::readAbove(xcb_window_t(winId()), readable);
			_special.alwaysOnTopWas = readable ? actual : _alwaysOnTopDesired;
		}
		// The bar lives inside the tab widget: its visibility is independent
		// from the whole widget's and belongs to each view separately.
		for (int i = 0; i < static_cast<int>(_views.size()); ++i)
			_special.tabWasVisible[i] = _views[i]->tabBar()->isVisible();
		_special.statusWasVisible = !statusBar()->isHidden();
		if (_special.statusWasVisible)
			statusBar()->hide();
		for (auto *view : _views)
			view->tabBar()->hide();
		if (!_special.fullScreen)
		{
			_special.menuWasVisible = !menuBar()->isHidden();
			if (_special.menuWasVisible)
				menuBar()->hide();
			_special.visibleToolbars.clear();
			for (auto *bar : findChildren<QToolBar *>())
				if (!bar->isHidden())
				{
					_special.visibleToolbars.append(bar);
					bar->hide();
				}
		}
		// The original turns the window into WS_POPUP: no caption, no frame.
		// Toggling the flag re-creates the native window, so the geometry is
		// captured first and restored exactly on the way out.
		_special.framelessWas = (windowFlags() & Qt::FramelessWindowHint) != 0;
		if (!_special.framelessWas && !_special.fullScreen)
		{
			// The geometry blob carries the window STATE bits with it. Inside
			// a composition with fullscreen the capture would freeze exactly
			// the fullscreen state into the blob, and restoring it on the way
			// out would re-enter fullscreen behind the back of the mode exit —
			// so the snapshot exists only when the window is genuinely normal.
			if (!_special.fullScreen)
				captureWindowSnapshot(_special.postItSnapshot);
			setWindowFlag(Qt::FramelessWindowHint, true);
			show();
		}
		++_pinCommandGeneration;
		setAlwaysOnTop(true);
		_special.postIt = true;
	}
	else
	{
		if (!_special.fullScreen)
		{
			if (_special.menuWasVisible)
				menuBar()->show();
			for (const auto &bar : _special.visibleToolbars)
				if (bar)
					bar->show();
			_special.visibleToolbars.clear();
		}
		if (_special.statusWasVisible)
			statusBar()->show();
		for (int i = 0; i < static_cast<int>(_views.size()); ++i)
			_views[i]->tabBar()->setVisible(_special.tabWasVisible[i]);
		// The frame and the geometry come back BEFORE the pin: toggling the
		// frameless flag re-creates the native window, and the compositor
		// drops the keep-above state of the old window with it — a pin
		// restored earlier would be lost again immediately.
		if ((windowFlags() & Qt::FramelessWindowHint) != _special.framelessWas)
		{
			setWindowFlag(Qt::FramelessWindowHint, _special.framelessWas);
			show();
		}
		if (_special.postItSnapshot.valid && !_special.fullScreen)
		{
			restoreWindowSnapshot(_special.postItSnapshot);
			_special.postItSnapshot.clear();
		}
		// Wayland re-creates the shell surface together with the frameless
		// flag, and the keep-above state of the old window dies with it. A
		// restore queried right here can still meet the OLD pinned window
		// mid-swap — the comparison against that stale truth would skip the
		// very toggle that rebuilds the pin — so the absolute restore runs
		// once the compositor had the time to settle the new window. The
		// target itself is already recorded, the delayed call only applies it.
		// Both platforms re-create the native window together with the
		// frameless flag, and the keep-above state of the old window dies with
		// it. The restore is bound to the command generation and to the live
		// surface: each attempt captures the generation of THIS exit, and a
		// newer pin command of any kind (menu toggle, re-entering a mode)
		// discards the attempt before it can overwrite newer truth. Two
		// converging attempts cover the re-creation settling without blocking
		// anything; every attempt is absolute-driven through a fresh query of
		// the current window, so a duplicate in the same direction is free.
		{
			++_pinCommandGeneration;
			QPointer<PreviewWindow> guard(this);
			const bool pinTarget = _special.alwaysOnTopWas;
			const int generation = _pinCommandGeneration;
			applyPinTarget(pinTarget);
			for (const int delay : {250, 1200, 2500})
				QTimer::singleShot(delay, this, [this, guard, pinTarget, generation, delay] {
					if (!guard || generation != _pinCommandGeneration)
						return; // superseded by a newer command — the late call dies here
					applyPinTarget(pinTarget);
				});
		}
		_special.postIt = false;
	}
	updateRestoreButton();
	if (currentDocument())
		currentDocument()->setFocus();
}

void PreviewWindow::resizeEvent(QResizeEvent *event)
{
	QMainWindow::resizeEvent(event);
	// Fullscreen entry settles through several resizes; the padding must track
	// the final editor width exactly like the original's docking resize does.
	applyDistractionMargins();
	noteExternalGeometryChange();
}

void PreviewWindow::moveEvent(QMoveEvent *event)
{
	QMainWindow::moveEvent(event);
	noteExternalGeometryChange();
}

void PreviewWindow::noteExternalGeometryChange()
{
	// The compositor reports the geometry asynchronously, after the applying
	// call already returned — the guard alone cannot tell a pass's own move
	// from a user drag. What can: the geometry the event observes. A change
	// landing exactly on the values the active series last applied is its
	// own application arriving; anything else, once the series has applied
	// at least once and before it converged, is the user re-placing the
	// window — the restoration yields instead of snapping it back later.
	if (_applyingGeometry)
		return;
	auto series = _activeRestore;
	if (!series || series->done || !series->appliedOnce)
		return;
	if ((windowState() & (Qt::WindowFullScreen | Qt::WindowMaximized)) != 0)
		return;
	if (frameGeometry().topLeft() == series->lastAppliedFramePos
	    && geometry().size() == series->lastAppliedClientSize)
		return; // the series's own application arriving asynchronously
	series->done = true;
	_activeRestore.clear();
}

void PreviewWindow::applyDistractionMargins()
{
	// Parameters.h getDistractionFreePadding: width divided by the configured
	// part (default 4, valid 3..9 — the preview has no such preference yet, so
	// the upstream default divisor is used).
	if (!_special.distractionFree)
		return;
	// Every document of the remaining visible view receives the padding:
	// the second view is collapsed in this mode, and switching tabs must not
	// drop the margins — the original's single active view is the common case.
	for (auto *view : _views)
	{
		if (view->isHidden())
			continue;
		for (int index = 0; index < view->count(); ++index)
		{
			auto *page = static_cast<ScintillaEditBase *>(view->widget(index));
			if (!page)
				continue;
			bool recorded = false;
			for (const auto &stored : _special.marginsWas)
				if (stored.page == page)
					recorded = true;
			if (!recorded)
				_special.marginsWas.append({page, static_cast<int>(page->send(SCI_GETMARGINLEFT)),
				                            static_cast<int>(page->send(SCI_GETMARGINRIGHT))});
			const int padding = qMax(1, page->width() / 4);
			page->send(SCI_SETMARGINLEFT, 0, padding);
			page->send(SCI_SETMARGINRIGHT, 0, padding);
		}
	}
}

void PreviewWindow::distractionFreeToggle()
{
	if (!_special.distractionFree)
	{
		// Record the second view and the visible dock panels before entering.
		_special.secondViewWasOn = otherView(_tabs)->count() && otherView(_tabs)->isVisible();
		_special.visibleDocks.clear();
		for (auto *dock : findChildren<QDockWidget *>())
			if (!dock->isHidden())
				_special.visibleDocks.append(dock);
		_special.distractionFree = true;
		fullScreenToggle();
		postItToggle();
		if (_special.secondViewWasOn)
		{
			if (otherView(_tabs) == _views[0])
				_splitter->showViews(false, true);
			else
				_splitter->showViews(true, false);
		}
		for (const auto &dock : _special.visibleDocks)
			if (dock)
				dock->hide();
		// Notepad_plus.cpp distractionFreeToggle: SCI_SETMARGINLEFT/RIGHT of
		// editViewWidth/4 on the active view; exact original margins restored.
		applyDistractionMargins();
	}
	else
	{
		// The flag drops BEFORE the margins are restored: leaving the mode
		// resizes the window again, and a live flag would make the resize
		// handler re-apply the padding over the just-restored values.
		_special.distractionFree = false;
		for (const auto &stored : _special.marginsWas)
			if (stored.page)
			{
				stored.page->send(SCI_SETMARGINLEFT, 0, stored.left);
				stored.page->send(SCI_SETMARGINRIGHT, 0, stored.right);
			}
		_special.marginsWas.clear();
		// Fullscreen leaves BEFORE the post-it frame is re-created: while the
		// window is fullscreen the toolkit re-applies that state to the new
		// shell surface of the re-created window, and a late configure can
		// resurrect fullscreen behind the back of the exit — the normal state
		// must already be in effect when the surface is replaced.
		fullScreenToggle();
		postItToggle();
		if (_special.secondViewWasOn)
		{
			_splitter->showViews(true, true);
			_special.secondViewWasOn = false;
		}
		for (const auto &dock : _special.visibleDocks)
			if (dock)
				dock->show();
		_special.visibleDocks.clear();
	}
	updateRestoreButton();
	if (currentDocument())
		currentDocument()->setFocus();
}

void PreviewWindow::setTextDirection(bool rtl)
{
	auto *page = currentDocument();
	if (!page)
		return;
	// One-way commands like the original: re-selecting the active direction is
	// a no-op with an audible hint.
	if (NppTextDirection::isRTL(*page) == rtl)
	{
		QApplication::beep();
		return;
	}
	const auto shared = page->send(SCI_GETDOCPOINTER);
	for (auto *view : _views)
		for (int index = 0; index < view->count(); ++index)
		{
			auto *candidate = static_cast<DocumentPage *>(view->widget(index));
			if (candidate && candidate->send(SCI_GETDOCPOINTER) == shared)
				NppTextDirection::apply(*candidate, rtl);
		}
	_menus.command(IDM_EDIT_RTL)->setChecked(rtl);
	_menus.command(IDM_EDIT_LTR)->setChecked(!rtl);
}

void PreviewWindow::showSummary()
{
	using NppUiLanguage::misc;
	auto *page = currentDocument();
	DocumentStats stats{};
	if (!_stats(page, &stats))
	{
		showFileError(misc("summary"), NppUiLanguage::port("summary.read-error"), page->doc->path);
		return;
	}
	QStringList rows;
	const QLocale locale;
	if (page->doc->source == Source::File)
	{
		const QFileInfo file(page->doc->path);
		rows << misc("summary-filepath") + page->doc->path;
		if (file.birthTime().isValid())
			rows << misc("summary-filecreatetime") + locale.toString(file.birthTime(), QLocale::ShortFormat);
		if (file.lastModified().isValid())
			rows << misc("summary-filemodifytime") + locale.toString(file.lastModified(), QLocale::ShortFormat);
	}
	rows << misc("summary-nbchar") + locale.toString(stats.characters)
	     << misc("summary-nbword") + locale.toString(stats.words)
	     << misc("summary-nbline") + locale.toString(stats.lines)
	     << misc("summary-nbbyte") + locale.toString(stats.bytes)
	     << locale.toString(stats.selectedCharacters) + misc("summary-nbsel1") + locale.toString(stats.selectedBytes)
	            + misc("summary-nbsel2") + locale.toString(stats.selectedRanges) + misc("summary-nbrange");
	QMessageBox dialog(QMessageBox::NoIcon, misc("summary"), rows.join('\n'), QMessageBox::Ok, this);
	dialog.setTextFormat(Qt::PlainText);
	dialog.exec();
}

QString textForFind(ScintillaEditBase &editor, bool limitToFindField)
{
	const auto [start, end] = NppEdit::selectionOrWord(editor, true);
	// The Find field limits the main selection to 1024 characters. A temporary search takes any length.
	constexpr sptr_t maxCharacters = 1024;
	if (end == start || (limitToFindField && (end - start > 4 * maxCharacters
		|| editor.send(SCI_COUNTCHARACTERS, start, end) > maxCharacters)))
		return {};
	const auto size = editor.send(SCI_GETSELTEXT);
	QByteArray text(size + 1, Qt::Uninitialized);
	editor.send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(text.data()));
	return QString::fromUtf8(text.constData(), size);
}

QString PreviewWindow::replaceAllInOpenedDocs(const QByteArray &needle, const QByteArray &insert, unsigned mode, unsigned flags, intptr_t *countOut)
{
	intptr_t count = 0;
	const auto whole = (flags | FindDialog::Wrap) & ~FindDialog::InSelection;
	for (auto *page : uniqueDocuments())
	{
		if (page->send(SCI_GETREADONLY))
			continue;
		intptr_t replaced = 0;
		const auto result = _search(page, static_cast<unsigned>(FindDialog::Action::ReplaceAll),
			mode, whole, needle.constData(), insert.constData(), &replaced);
		if (replaced < 0)
		{
			*countOut = count;
			return NppSearchMessages::text(result);
		}
		count += replaced;
	}
	*countOut = count;
	return NppUiLanguage::misc(count == 1 ? "find-status-replaceinopenedfiles-1-replaced" : "find-status-replaceinopenedfiles-nb-replaced");
}

QString PreviewWindow::findAll(const QByteArray &needle, unsigned mode, unsigned flags, bool allDocuments)
{
	_results->beginSearch(QString::fromUtf8(needle));
	flags |= FindDialog::Wrap;
	if (allDocuments)
		flags &= ~FindDialog::InSelection;
	const auto files = allDocuments ? uniqueDocuments() : QList<DocumentPage *>{currentDocument()};
	for (auto *page : files)
	{
		_results->beginFile(page, page->doc->path.isEmpty() ? page->name() : page->doc->path, page->doc->path);
		if (auto *error = _matches(page, mode, flags, needle.constData(), MatchDetails::LineExcerpt, _results, &SearchResults::receive))
		{
			_results->discardSearch();
			return NppSearchMessages::text(error);
		}
	}
	return finishFindAll(files.size());
}

QString PreviewWindow::finishFindAll(qsizetype filesSearched)
{
	const auto count = _results->finishSearch(filesSearched);
	for (int id : {IDM_FOCUS_ON_FOUND_RESULTS, IDM_SEARCH_GOTONEXTFOUND, IDM_SEARCH_GOTOPREVFOUND})
		_menus.command(id)->setEnabled(true);
	if (count && !_preferences.value(keepFindDialog, false).toBool())
	{
		_findDialog->hide();
		activateWindow();
		_results->focusResults();
	}
	return NppUiLanguage::port("search.results-count").arg(count);
}

void PreviewWindow::showFindFiles(const QString &directory)
{
	_menus.command(IDM_SEARCH_FINDNEXT)->setEnabled(true);
	_menus.command(IDM_SEARCH_FINDPREV)->setEnabled(true);
	_findDialog->showFiles(directory, textForFind(*currentDocument()));
}

// Closing the progress window must also work while a network mount is still
// reading. Jobs only own their input and output; none retains a pointer to a widget.
template <typename T>
std::optional<T> awaitSearchJob(QFuture<T> future, QProgressDialog &progress)
{
	QFutureWatcher<T> job;
	QEventLoop loop;
	QObject::connect(&job, &QFutureWatcher<T>::finished, &loop, &QEventLoop::quit);
	QObject::connect(&progress, &QProgressDialog::canceled, &loop, &QEventLoop::quit);
	job.setFuture(future);
	if (!job.isFinished() && !progress.wasCanceled())
		loop.exec();
	if (progress.wasCanceled() || !job.isFinished())
		return std::nullopt;
	return job.result();
}

QList<ProjectPanel::FileEntry> PreviewWindow::projectFiles(unsigned panels) const
{
	QList<ProjectPanel::FileEntry> paths;
	for (int i = 0; i < 3; ++i)
		if ((panels & (1u << i)) && _projects[i] && !_projects[i]->isHidden())
			paths += _projects[i]->fileEntries();
	return paths;
}

std::optional<NppFindFiles::Result> PreviewWindow::discoverFiles(const FindDialog::FileRequest &request,
	QProgressDialog &progress, const std::shared_ptr<std::atomic_bool> &cancelled)
{
	progress.setObjectName("findFilesProgress");
	progress.setWindowModality(Qt::ApplicationModal);
	progress.setAutoClose(false);
	progress.setAutoReset(false);
	connect(&progress, &QProgressDialog::canceled, &progress, [cancelled] { cancelled->store(true); });
	if (request.project)
	{
		NppFindFiles::Result result;
		result.validDirectory = true;
		const NppFindFiles::detail::Masks masks(request.filters);
		for (const auto &entry : projectFiles(request.panels))
			if (masks.file(entry.first))
				result.files.append(entry.second);
		return result;
	}
	const NppFindFiles::Request scope{request.directory, request.filters, request.recursive, request.hidden};
	progress.setWindowTitle(NppUiLanguage::misc("discover-file-candidates-title"));
	progress.setRange(0, 0);
	progress.setLabelText(request.directory);
	progress.show();
	return awaitSearchJob(QtConcurrent::run([scope, cancelled] {
		return NppFindFiles::candidates(scope, *cancelled);
	}), progress);
}

QString PreviewWindow::findFiles(const FindDialog::FileRequest &request)
{
	auto cancelled = std::make_shared<std::atomic_bool>(false);
	const auto stopReading = qScopeGuard([cancelled] { cancelled->store(true); });
	QProgressDialog progress(_findDialog);
	const auto files = discoverFiles(request, progress, cancelled);
	if (!files || files->cancelled)
		return {};
	_findDialog->fileDirectoryChecked(files->validDirectory);
	if (!files->validDirectory)
		return {};

	progress.setWindowTitle(NppUiLanguage::misc("find-in-files-progress-title"));
	progress.setRange(0, qMax(1, static_cast<int>(qMin<qsizetype>(files->files.size(), std::numeric_limits<int>::max()))));
	const bool useBuffers = !_preferences.value(preferSearchDisk, false).toBool();
	QHash<QString, QPointer<DocumentPage>> open;
	if (useBuffers)
		for (auto *page : uniqueDocuments(_tabs))
			if (page->doc->source == Source::File && !page->doc->unavailable)
				open.insert(fileKey(page->doc->path), page);

	ScintillaEditBase scratch;
	scratch.send(SCI_SETCODEPAGE, SC_CP_UTF8);
	connect(&scratch, &ScintillaEditBase::destroyed, this, [&scratch, this] {
		_editorGone(reinterpret_cast<ptrdiff_t>(&scratch));
	});
	connect(&scratch, &ScintillaEditBase::modified, this, [&scratch, this](Scintilla::ModificationFlags flags,
		Scintilla::Position position, Scintilla::Position length) {
		const int type = static_cast<int>(flags);
		if (type & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))
			_track(scratch.send(SCI_GETDOCPOINTER, 0, 0), reinterpret_cast<ptrdiff_t>(&scratch), position, length,
				(type & SC_MOD_INSERTTEXT) != 0, static_cast<unsigned>(type));
	});
	const auto needle = request.pattern.toUtf8();
	const auto flags = (request.flags | FindDialog::Wrap) & ~(FindDialog::InSelection | FindDialog::Backwards);
	const auto options = readOptions(-1, NppNewDocument::settings(_preferences));
	_results->beginSearch(request.pattern);
	qsizetype searched = 0;
	for (const auto &path : files->files)
	{
		progress.setLabelText(path);
		progress.setValue(static_cast<int>(qMin<qsizetype>(searched, progress.maximum())));
		if (progress.wasCanceled())
			break;
		auto *page = open.isEmpty() ? nullptr : open.value(fileKey(path)).data();
		if (page)
			scratch.send(SCI_SETDOCPOINTER, 0, page->send(SCI_GETDOCPOINTER));
		else
		{
			const auto data = awaitSearchJob(QtConcurrent::run([loader = _fileLoader, path, options, cancelled] {
				void *prepared = nullptr;
				loader.prepare(QFile::encodeName(path).constData(), nullptr, cancelled.get(), options, &prepared);
				return std::shared_ptr<void>(prepared, loader.release);
			}), progress);
			if (!data)
				break;
			DocumentInfo info{};
			if (!*data || _fileLoader.install(&scratch, data->get(), &info, false))
			{
				++searched;
				continue;
			}
		}
		++searched;
		_results->beginFile(page, path, path);
		if (const auto *error = _matches(&scratch, static_cast<unsigned>(request.mode), flags,
			needle.constData(), MatchDetails::LineExcerpt, _results, &SearchResults::receive))
		{
			_results->discardSearch();
			return NppSearchMessages::text(error);
		}
	}
	progress.hide();
	const auto message = finishFindAll(searched);
	statusBar()->showMessage(message);
	return message;
}


bool PreviewWindow::saveReplacedFile(ScintillaEditBase &editor, const QString &path, DocumentInfo &info,
	const QString &approved, QString *failureReason, NppFileStatus::Observation *written)
{
	auto disk = NppFileStatus::inspect(path);
	if (disk.state != NppFileStatus::State::Present || disk.readOnly)
	{
		if (failureReason)
			*failureReason = disk.state == NppFileStatus::State::Present
				? NppUiLanguage::message("ReadOnlyFileCannotBeSaved", "message")
				: QString::fromLocal8Bit(std::strerror(disk.error));
		return false;
	}
	SaveDestination destination(path, approved);
	destination.strictRevision = true;
	if (const char *error = _save(&editor, &destination, &info, true))
	{
		if (failureReason)
		{
			if (destination.targetChanged)
				*failureReason = NppUiLanguage::port("file.changed-during-save");
			else if (destination.systemError)
				*failureReason = QString::fromLocal8Bit(std::strerror(destination.systemError));
			else if (destination.file.error() != QFileDevice::NoError)
				*failureReason = destination.file.errorString();
			else
				*failureReason = NppUiLanguage::port(error);
		}
		return false;
	}
	// The page finalization is deliberately NOT here: for an open document the
	// replacement is applied to the live document only after this write succeeds,
	// and the session snapshot must never publish the intermediate state in which
	// the disk already holds the replacement while the dirty buffer still shows
	// the pre-replacement bytes — a crash recovery would trust that stale backup
	// over the correct published file. replaceFiles finalizes the page after the
	// live document matches the published bytes and reaches its save point.
	if (written)
		*written = destination.written;
	return true;
}

QString PreviewWindow::replaceFiles(const FindDialog::FileRequest &request)
{
	auto cancelled = std::make_shared<std::atomic_bool>(false);
	const auto stopReading = qScopeGuard([cancelled] { cancelled->store(true); });
	QProgressDialog progress(_findDialog);
	const auto files = discoverFiles(request, progress, cancelled);
	if (!files || files->cancelled)
		return {};
	_findDialog->fileDirectoryChecked(files->validDirectory);
	if (!files->validDirectory)
		return {};

	progress.setWindowTitle(NppUiLanguage::misc("replace-in-files-progress-title", "Replace In Files progress..."));
	progress.setRange(0, qMax(1, static_cast<int>(qMin<qsizetype>(files->files.size(), std::numeric_limits<int>::max()))));
	const bool useBuffers = !_preferences.value(preferSearchDisk, false).toBool();
	QHash<QString, QPointer<DocumentPage>> open;
	if (useBuffers)
		for (auto *page : uniqueDocuments(_tabs))
			if (page->doc->source == Source::File && !page->doc->unavailable)
				open.insert(fileKey(page->doc->path), page);

	ScintillaEditBase scratch;
	scratch.send(SCI_SETCODEPAGE, SC_CP_UTF8);
	connect(&scratch, &ScintillaEditBase::destroyed, this, [&scratch, this] {
		_editorGone(reinterpret_cast<ptrdiff_t>(&scratch));
	});
	connect(&scratch, &ScintillaEditBase::modified, this, [&scratch, this](Scintilla::ModificationFlags flags,
		Scintilla::Position position, Scintilla::Position length) {
		const int type = static_cast<int>(flags);
		if (type & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))
			_track(scratch.send(SCI_GETDOCPOINTER, 0, 0), reinterpret_cast<ptrdiff_t>(&scratch), position, length,
				(type & SC_MOD_INSERTTEXT) != 0, static_cast<unsigned>(type));
	});
	const auto needle = request.pattern.toUtf8();
	const auto insert = request.replacement.toUtf8();
	const auto flags = (request.flags | FindDialog::Wrap) & ~(FindDialog::InSelection | FindDialog::Backwards);
	auto options = readOptions(-1, NppNewDocument::settings(_preferences));
	// Batch replacement writes the files it reads, so the background loader also hashes
	// the exact bytes it read. The hash never runs on the interface thread.
	options.needDigest = true;
	qsizetype processed = 0, total = 0;
	QSet<QString> physicalTargets;
	QString failurePath, failureReason;
	const auto recordFailure = [&failurePath, &failureReason](const QString &path, const QString &reason) {
		if (failureReason.isEmpty())
		{
			failurePath = path;
			failureReason = reason;
		}
	};
	for (const auto &path : files->files)
	{
		progress.setLabelText(path);
		progress.setValue(static_cast<int>(qMin<qsizetype>(processed, progress.maximum())));
		if (progress.wasCanceled())
			break;
		++processed;
		auto disk = NppFileStatus::inspect(path);
		if (disk.state != NppFileStatus::State::Present || disk.readOnly)
			continue;
		// Atomic replacement creates a new inode, so symlink aliases must be compared by canonical path.
		const auto target = QFileInfo(path).canonicalFilePath();
		if (target.isEmpty() || physicalTargets.contains(target))
			continue;
		physicalTargets.insert(target);
		auto *page = open.isEmpty() ? nullptr : open.value(fileKey(path)).data();
		if (page && (page->doc->userReadOnly || page->doc->diskReadOnly || page->send(SCI_GETREADONLY)))
			continue;
		DocumentInfo fileInfo{};
		DocumentInfo *info = page ? &page->doc->info : &fileInfo;
		if (page)
		{
			// The replacement is computed on a private copy of the open document, never on
			// the shared document itself: the shared document is mutated only after the
			// revision verification and the atomic write have both succeeded, so a refused
			// or failed save leaves the buffer, its undo history and any enclosing macro
			// playback group exactly as they were. An unconditional SCI_UNDO on the shared
			// document would revert unrelated earlier steps of the same undo group.
			const auto length = page->send(SCI_GETLENGTH, 0, 0);
			QByteArray bytes(static_cast<qsizetype>(length) + 1, 0);
			page->send(SCI_GETTEXT, length + 1, reinterpret_cast<sptr_t>(bytes.data()));
			bytes.truncate(length);
			if (!install_document(&scratch, bytes.constData(), static_cast<size_t>(length)))
				continue;
		}
		else
		{
			const auto data = awaitSearchJob(QtConcurrent::run([loader = _fileLoader, path, options, cancelled] {
				void *prepared = nullptr;
				loader.prepare(QFile::encodeName(path).constData(), nullptr, cancelled.get(), options, &prepared);
				return std::shared_ptr<void>(prepared, loader.release);
			}), progress);
			if (!data)
				break;
			if (!*data || _fileLoader.install(&scratch, data->get(), info, false))
				continue;
		}
		intptr_t replaced = 0;
		const auto *error = _search(&scratch, static_cast<unsigned>(FindDialog::Action::ReplaceAll),
			static_cast<unsigned>(request.mode), flags, needle.constData(), insert.constData(), &replaced);
		if (replaced < 0)
		{
			if (error && std::strcmp(error, "find-status-replaceall-readonly") == 0)
				continue;
			progress.hide();
			return NppSearchMessages::text(error);
		}
		if (!replaced)
			continue;
		// Bind the check to the exact bytes the replacement was computed from: the buffer
		// revision for open documents, or the inode metadata and hash captured while
		// reading the file. The descriptor stat still names the read inode even when an
		// atomic replacement published a different file at the same path.
		QString approved;
		if (page)
			approved = page->doc->diskStamp;
		else if (info->inode)
		{
			const auto stamp = QStringLiteral("%1:%2:%3:%4:%5:%6:%7").arg(info->device).arg(info->inode)
				.arg(info->size).arg(info->mtimeSec).arg(info->mtimeNsec).arg(info->ctimeSec).arg(info->ctimeNsec);
			const QByteArray digest(reinterpret_cast<const char *>(info->digest), sizeof(info->digest));
			approved = NppFileStatus::stampWithDigest(stamp, digest);
		}
		if (approved.isEmpty())
		{
			recordFailure(path, NppUiLanguage::port("file.changed-during-save"));
			continue;
		}
		// Verifying can mean hashing the target again when metadata alone is ambiguous.
		// Run it on a worker so the interface keeps processing input and cancellation.
		const auto verification = awaitSearchJob(QtConcurrent::run([path, approved] {
			auto target = NppFileStatus::inspect(path);
			auto known = approved;
			return std::make_pair(NppFileStatus::matchesRevision(path, target, known), known);
		}), progress);
		if (!verification)
			break;
		if (!verification->first)
		{
			recordFailure(path, NppUiLanguage::port("file.changed-during-save"));
			continue;
		}
		QString saveFailure;
		NppFileStatus::Observation written;
		if (!saveReplacedFile(scratch, path, *info, verification->second, &saveFailure, &written))
		{
			recordFailure(path, saveFailure);
			continue;
		}
		total += replaced;
		if (page)
		{
			// The write has already published the exact bytes computed on the private copy;
			// replay the same deterministic pass on the live document so the editor shows
			// the replacement with the usual per-occurrence undo structure. This in-memory
			// pass cannot fail the save: the file is already written.
			// The pass goes through the scratch view like the computation always did:
			// replacement messages of a live recording session must not appear as
			// spurious macro steps — only the page views report macro records.
			scratch.send(SCI_SETDOCPOINTER, 0, page->send(SCI_GETDOCPOINTER));
			intptr_t applied = 0;
			_search(&scratch, static_cast<unsigned>(FindDialog::Action::ReplaceAll),
				static_cast<unsigned>(request.mode), flags, needle.constData(), insert.constData(), &applied);
			// The save engine marked the private copy saved; the published bytes are the
			// live document's content now, so the document is at its save point as well.
			scratch.send(SCI_SETSAVEPOINT, 0, 0);
			// Only now — the disk bytes, the live document and the save point agree —
			// the page state is finalized and the session snapshot published. Every
			// snapshot after this point captures either a clean document matching the
			// disk or the user's genuinely newer edits, never the pre-replacement text.
			page->doc->savedEncoding = info->encoding;
			page->doc->rememberDecoder(-1);
			page->doc->recordDiskRevision(written);
			setDiskReadOnly(page, NppFileStatus::inspect(path).readOnly);
			_retirePrevious = true;
			updateCaption(page, false);
			if (currentDocument() && page->doc == currentDocument()->doc)
				updateActiveInfo(currentDocument());
			periodicSnapshot();
		}
	}
	progress.hide();
	if (!failureReason.isEmpty())
		showFileError(NppUiLanguage::message("FileLockedWarning", "title"), failureReason, failurePath);
	auto message = NppUiLanguage::misc(total == 1 ? "find-status-replaceinfiles-1-replaced" : "find-status-replaceinfiles-nb-replaced",
		total == 1 ? "Replace in Files: 1 occurrence was replaced." : "Replace in Files: $INT_REPLACE$ occurrences were replaced.");
	message.replace("$INT_REPLACE$", QString::number(total));
	statusBar()->showMessage(message);
	return message;
}

QString PreviewWindow::markAll(const QByteArray &needle, unsigned mode, unsigned flags, QString &hint, bool &succeeded)
{
	auto &editor = *currentDocument();
	const bool selected = flags & FindDialog::InSelection;
	const bool wrap = flags & FindDialog::Wrap;
	const bool backwards = flags & FindDialog::Backwards;
	const bool bookmark = flags & FindDialog::BookmarkLine;
	if ((flags & FindDialog::PurgeMarks) && !needle.isEmpty() && NppMark::hasSearchRange(editor, selected, wrap, backwards))
		NppMark::clear(editor, selected, bookmark);

	struct Matches {
		ScintillaEditBase &editor;
		bool bookmark;
		intptr_t count = 0;
		bool emptyMatch = false;
	} matches{editor, bookmark};
	const auto receive = [](void *context, const SearchHit *hit) {
		auto &found = *static_cast<Matches *>(context);
		NppMark::add(found.editor, hit->start, hit->end, found.bookmark);
		found.emptyMatch |= hit->start == hit->end;
		++found.count;
	};
	if (const auto *error = _matches(&editor, mode, flags, needle.constData(), MatchDetails::Offsets, &matches, receive))
	{
		succeeded = false;
		if (mode == static_cast<unsigned>(FindDialog::Mode::Regex))
			hint = QString::fromStdString(g_exceptionMessage);
		return NppSearchMessages::text(error);
	}
	succeeded = true;
	if (!matches.count && (!wrap || (flags & (FindDialog::MatchCase | FindDialog::WholeWord))))
		hint = NppUiLanguage::misc("find-status-cannot-find-pebkac-maybe");
	else if (matches.emptyMatch)
		hint = NppUiLanguage::misc("find-status-regex-find-empty-string");
	const char *scope = selected ? "find-status-scope-selection" : wrap ? "find-status-scope-all" :
		backwards ? "find-status-scope-backward" : "find-status-scope-forward";
	auto result = NppUiLanguage::misc(matches.count == 1 ? "find-status-mark-1-match" : "find-status-mark-nb-matches");
	return result.replace("$INT_REPLACE$", QString::number(matches.count)) + u' ' + NppUiLanguage::misc(scope);
}

void PreviewWindow::addSearchMenu()
{
	_results = new SearchResults(this, [this](QWidget *document, const QString &path, qintptr start, qintptr end) {
		auto *page = static_cast<DocumentPage *>(document);
		if (!tabsFor(page))
			page = nullptr;
		if (!page && !path.isEmpty())
		{
			page = findFile(path);
			if (!page && QFileInfo(path).isFile())
			{
				openPaths({path});
				page = findFile(path);
			}
		}
		if (!page)
		{
			statusBar()->showMessage(NppUiLanguage::port("search.document-closed"));
			return;
		}
		activatePage(page);
		const auto length = page->send(SCI_GETLENGTH);
		page->send(SCI_SETSEL, qMin(start, length), qMin(end, length));
		page->send(SCI_SCROLLCARET);
		activateWindow();
		page->setFocus();
	});
	addDockWidget(Qt::BottomDockWidgetArea, _results);
	_results->hide();
	onCommand(IDM_FOCUS_ON_FOUND_RESULTS, [this] { _results->focusResults(); })->setEnabled(false);
	onCommand(IDM_SEARCH_GOTONEXTFOUND, [this] { _results->nextHit(false); })->setEnabled(false);
	onCommand(IDM_SEARCH_GOTOPREVFOUND, [this] { _results->nextHit(true); })->setEnabled(false);
	auto run = [this](FindDialog::Action action, FindDialog::Mode mode, unsigned flags,
		const QString &pattern, const QString &replacement, QString &hint, bool &markSucceeded) {
		const auto needle = pattern.toUtf8();
		const auto insert = replacement.toUtf8();
		// saveInMacro of the original: the in-document dialog actions record
		// their parameters as a type-3 sequence — init, search text, mode,
		// replacement, booleans, exec — in the exact IDC/IDF numbering of
		// FindReplaceDlg_rc.h, so the macro is interchangeable with the
		// original. File/project scans and count are not macro-recorded there.
		if (_recordingMacro && !pattern.isEmpty())
		{
			int execCmd = 0;
			unsigned opFlags = 0;
			if (action == FindDialog::Action::Replace)
				execCmd = 1608; // IDREPLACE
			else if (action == FindDialog::Action::ReplaceAll)
				execCmd = 1609; // IDREPLACEALL
			else if (action == FindDialog::Action::MarkAll)
				execCmd = 1615; // IDCMARKALL
			else if (action == FindDialog::Action::Count)
				execCmd = 1614; // IDCCOUNTALL
			else if (action == FindDialog::Action::ClearMarks)
				execCmd = 1633; // IDC_CLEAR_ALL
			else if (action == FindDialog::Action::Next || action == FindDialog::Action::Previous)
				execCmd = 1; // IDOK — both directions record as IDOK since 7.8.5
			if (execCmd)
			{
				if (flags & FindDialog::WholeWord)
					opFlags |= 1; // IDF_WHOLEWORD
				if (flags & FindDialog::MatchCase)
					opFlags |= 2; // IDF_MATCHCASE
				if (flags & FindDialog::DotNewline)
					opFlags |= 1024; // IDF_REDOTMATCHNL
				if (action == FindDialog::Action::MarkAll)
				{
					if (flags & FindDialog::PurgeMarks)
						opFlags |= 4; // IDF_PURGE_CHECK
					if (flags & FindDialog::BookmarkLine)
						opFlags |= 16; // IDF_MARKLINE_CHECK
				}
				if (execCmd == 1633)
				{
					// saveInMacro of the original narrows the clear command to
					// exactly these two bits, dropping everything else.
					opFlags = 0;
					if (flags & FindDialog::BookmarkLine)
						opFlags |= 16; // IDF_MARKLINE_CHECK
					if (flags & FindDialog::InSelection)
						opFlags |= 128; // IDF_IN_SELECTION_CHECK
				}
				else
				{
					// saveInMacro of the original writes these three bits for
					// every non-global in-document operation — single find and
					// replace once, but equally replace-all, count and mark.
					if (flags & FindDialog::InSelection)
						opFlags |= 128; // IDF_IN_SELECTION_CHECK
					if (flags & FindDialog::Wrap)
						opFlags |= 256; // IDF_WRAP
					// IDF_WHICH_DIRECTION upstream means DIR_DOWN when SET
					// (FindReplaceDlg.h: DIR_DOWN=true): the bit is the forward
					// direction, not the backward one.
					if (!(flags & FindDialog::Backwards))
						opFlags |= 512; // IDF_WHICH_DIRECTION — set means down
				}
				const auto pushInt = [this](int msg, sptr_t value) {
					NppMacro::Step step;
					step.type = 3;
					step.message = msg;
					step.lParam = value;
					_macro.append(step);
				};
				const auto pushStr = [this](int msg, const QByteArray &value) {
					NppMacro::Step step;
					step.type = 3;
					step.message = msg;
					step.sParam = value;
					_macro.append(step);
				};
				pushInt(1700, 0); // IDC_FRCOMMAND_INIT
				pushStr(1601, needle); // IDFINDWHAT
				pushInt(1625, mode == FindDialog::Mode::Extended ? 1 : mode == FindDialog::Mode::Regex ? 2 : 0); // IDNORMAL
				if (action == FindDialog::Action::Replace || action == FindDialog::Action::ReplaceAll)
					pushStr(1602, insert); // IDREPLACEWITH
				pushInt(1702, opFlags); // IDC_FRCOMMAND_BOOLEANS
				pushInt(1701, execCmd); // IDC_FRCOMMAND_EXEC — the command is in the numeric payload
			}
		}
		intptr_t count = 0;
		QString message;
		if (action == FindDialog::Action::CopyMarked)
		{
			NppMark::copy(*currentDocument());
			return QString();
		}
		if (action == FindDialog::Action::ClearMarks)
			NppMark::clear(*currentDocument(), flags & FindDialog::InSelection, flags & FindDialog::BookmarkLine);
		else if (action == FindDialog::Action::MarkAll)
			message = markAll(needle, static_cast<unsigned>(mode), flags, hint, markSucceeded);
		else if (action == FindDialog::Action::FindAllCurrent || action == FindDialog::Action::FindAllOpen)
		{
			message = findAll(needle, static_cast<unsigned>(mode), flags, action == FindDialog::Action::FindAllOpen);
		}
		else if (action == FindDialog::Action::ReplaceAllOpen)
		{
			intptr_t replaced = 0;
			message = replaceAllInOpenedDocs(needle, insert, static_cast<unsigned>(mode), flags, &replaced);
			count = replaced;
		}
		else
		{
			message = NppSearchMessages::text(_search(currentDocument(), static_cast<unsigned>(action),
				static_cast<unsigned>(mode), flags, needle.constData(), insert.constData(), &count));
		}
		message.replace("$INT_REPLACE$", QString::number(count)).replace("$STR_REPLACE$", pattern);
		statusBar()->showMessage(message);
		return message;
	};
	auto selectedCharacters = [this]() -> qsizetype {
		auto *editor = currentDocument();
		if (!editor || editor->send(SCI_GETSELECTIONS) > 1 || editor->send(SCI_GETSELECTIONMODE) == SC_SEL_RECTANGLE)
			return 0;
		return editor->send(SCI_COUNTCHARACTERS, editor->send(SCI_GETSELECTIONSTART), editor->send(SCI_GETSELECTIONEND));
	};
	auto *dialog = new FindDialog(this, run, [this] {
		activateWindow();
		if (auto *editor = currentDocument())
			editor->setFocus();
	}, selectedCharacters, &_preferences);
	_findDialog = dialog;
	// saveInMacro of the original lives in the dialog: it hands over the
	// exact step sequence of a file/project/global operation — after the
	// user's confirmation, before execution. Steps land in the recording only
	// while it is active, mirroring isMacroRecording of the original.
	dialog->setMacroRecording([this](const QVector<FindDialog::MacroStepRecord> &records) {
		if (!_recordingMacro)
			return;
		for (const auto &record : records)
		{
			NppMacro::Step step;
			step.type = 3;
			step.message = record.message;
			step.lParam = record.numeric;
			if (record.isText)
			{
				step.lParam = 0;
				step.sParam = record.text.toUtf8();
			}
			_macro.append(step);
		}
	});
	dialog->setFileSearch([this](const FindDialog::FileRequest &request) { return request.replace ? replaceFiles(request) : findFiles(request); }, [this] {
		const auto *page = currentDocument();
		if (!page || page->doc->source != Source::File || !QFileInfo(page->doc->path).isFile())
			return QString();
		return QFileInfo(page->doc->path).absolutePath();
	}, [this] { return Languages::fileFilters(currentDocument()->doc->language); });
	if (_projects[0])
		dialog->setProjectPanels([this](int index) {
			return index >= 0 && index < 3 && _projects[index] && !_projects[index]->isHidden();
		});
	onCommand(IDM_SEARCH_FINDINFILES, [this] { showFindFiles(); });
	auto *next = onCommand(IDM_SEARCH_FINDNEXT, [dialog] { dialog->repeat(false, FindDialog::Query::Last); });
	auto *previous = onCommand(IDM_SEARCH_FINDPREV, [dialog] { dialog->repeat(true, FindDialog::Query::Last); });
	next->setEnabled(false);
	previous->setEnabled(false);
	for (int id : {IDM_SEARCH_SETANDFINDNEXT, IDM_SEARCH_SETANDFINDPREV, IDM_SEARCH_VOLATILE_FINDNEXT, IDM_SEARCH_VOLATILE_FINDPREV})
	{
		onCommand(id, [this, dialog, next, previous, id] {
			const bool setFindText = id == IDM_SEARCH_SETANDFINDNEXT || id == IDM_SEARCH_SETANDFINDPREV;
			if (setFindText)
			{
				next->setEnabled(true);
				previous->setEnabled(true);
			}
			const bool backwards = id == IDM_SEARCH_SETANDFINDPREV || id == IDM_SEARCH_VOLATILE_FINDPREV;
			dialog->findSelection(textForFind(*currentDocument(), setFindText), backwards, setFindText);
		});
	}
	auto show = [this, dialog, next, previous, selectedCharacters](int id) {
		next->setEnabled(true);
		previous->setEnabled(true);
		auto &editor = *currentDocument();
		const auto selection = selectedCharacters();
		const auto text = textForFind(editor);
		if (id == IDM_SEARCH_MARK)
			dialog->showMark(text, selection);
		else
			dialog->showTab(id == IDM_SEARCH_REPLACE, text, selection);
	};
	for (int id : {IDM_SEARCH_FIND, IDM_SEARCH_REPLACE, IDM_SEARCH_MARK})
		onCommand(id, [show, id] { show(id); });
	onCommand(IDM_SEARCH_FINDINCREMENT, [this] {
		if (!_incrementalFind->isVisible())
			_incrementalFind->present(currentDocument());
		else
			_incrementalFind->focusOrAdvance();
	});
	onCommand(IDM_SEARCH_FINDCHARINRANGE, [this] {
		if (!_findCharsDialog)
			_findCharsDialog = new FindCharsInRangeDialog(this, [this]() -> ScintillaEditBase * { return currentDocument(); });
		_findCharsDialog->show();
		_findCharsDialog->raise();
		_findCharsDialog->activateWindow();
	});
	onCommand(IDM_SEARCH_CHANGED_NEXT, [this] {
		if (auto *editor = currentDocument())
			NppChangeHistory::goTo(*editor, true);
	});
	onCommand(IDM_SEARCH_CHANGED_PREV, [this] {
		if (auto *editor = currentDocument())
			NppChangeHistory::goTo(*editor, false);
	});
	onCommand(IDM_SEARCH_CLEAR_CHANGE_HISTORY, [this] { clearChangesHistory(); });
	onCommand(IDM_MACRO_STARTRECORDINGMACRO, [this] { if (!_recordingMacro) toggleMacroRecording(); });
	onCommand(IDM_MACRO_STOPRECORDINGMACRO, [this] { if (_recordingMacro) toggleMacroRecording(); });
	onCommand(IDM_MACRO_PLAYBACKRECORDEDMACRO, [this] {
		if (!_macro.isEmpty() && !_recordingMacro)
			macroPlayback(_macro);
	});
	onCommand(IDM_MACRO_SAVECURRENTMACRO, [this] { saveCurrentMacro(); });
	onCommand(IDM_MACRO_RUNMULTIMACRODLG, [this] { showMultiMacroDialog(); });
	updateMacroState();
	onCommand(IDM_SEARCH_MARKEDTOCLIP, [this] { NppMark::copy(*currentDocument()); });
	onCommand(IDM_SEARCH_GONEXTMARKER_DEF, [this] { NppMark::goTo(*currentDocument(), true); });
	onCommand(IDM_SEARCH_GOPREVMARKER_DEF, [this] { NppMark::goTo(*currentDocument(), false); });
	NppMarkStyles::install(_menus, _preferences, _matches, [this] { return currentDocument(); });
	NppMarkStyles::menuColours(_menus, palette());
}

void PreviewWindow::setTabColour(DocumentPage *page, int colour)
{
	for (auto *view : _views)
		if (auto *peer = peerIn(page, view))
		{
			auto *bar = view->tabBar();
			const int index = view->indexOf(peer);
			if (TabColours::colourId(*bar, index) != colour)
			{
				bar->setTabData(index, colour);
				bar->update(bar->tabRect(index));
				queueDocumentListRefresh();
				queueSnapshot();
			}
		}
}

QList<NppWindowOrder::Entry> PreviewWindow::windowEntries(DocumentTabs *view) const
{
	QList<NppWindowOrder::Entry> entries;
	for (int i = 0; i < view->count(); ++i)
	{
		auto *page = static_cast<DocumentPage *>(view->widget(i));
		const auto &doc = *page->doc;
		auto modified = _session && page->isDirty() ? _session->backupModified(doc.sessionId) : std::nullopt;
		if (!modified)
			modified = modifiedFromStamp(doc.diskStamp);
		QDateTime date;
		int ticks = 0;
		if (modified)
		{
			date = QDateTime::fromSecsSinceEpoch(modified->tv_sec).addMSecs(modified->tv_nsec / 1000000);
			ticks = (modified->tv_nsec % 1000000) / 100;
		}
		entries.append({page, page->name(), doc.path, Languages::internalName(doc.language),
			page->send(SCI_GETLENGTH), date, page->isDirty(), bool(page->send(SCI_GETREADONLY)), ticks});
	}
	return entries;
}

bool PreviewWindow::applyWindowOrder(DocumentTabs *view, const QList<QWidget *> &pages)
{
	const QSet<QWidget *> requested(pages.cbegin(), pages.cend());
	if (view->count() != pages.size() || requested.size() != pages.size())
		return false;
	for (int i = 0; i < view->count(); ++i)
		if (!requested.contains(view->widget(i)))
			return false;
	if (view->pinnedCount())
	{
		auto *dialog = QApplication::activeModalWidget();
		if (QMessageBox::question(dialog ? dialog : this, NppUiLanguage::message("UnPin2Sort", "title"),
			NppUiLanguage::message("UnPin2Sort", "message"), QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
			return false;
		// Start in the other view so shared pins leave its pinned group in their original order.
		auto *other = otherView(view);
		for (int i = other->pinnedCount() - 1; i >= 0; --i)
		{
			auto *peer = static_cast<DocumentPage *>(other->widget(i));
			if (peerIn(peer, view))
				other->setPinned(peer, false);
		}
		for (int i = view->pinnedCount() - 1; i >= 0; --i)
			view->setPinned(view->widget(i), false);
	}
	view->reorder(pages);
	return true;
}

void PreviewWindow::showWindowsDialog()
{
	auto *view = _tabs;
	WindowsDialog dialog(this, [this, view] { return windowEntries(view); }, view->currentWidget(),
		[this](QWidget *page) { activatePage(static_cast<DocumentPage *>(page)); },
		[this](QWidget *page) { saveDocument(static_cast<DocumentPage *>(page)); },
		[this, view](QWidget *page) {
			const int index = view->indexOf(page);
			if (index < 0)
				return false;
			selectView(view);
			return closeTab(index);
		},
		[this, view](const QList<QWidget *> &pages) {
			const int index = view->currentIndex();
			if (!applyWindowOrder(view, pages))
				return false;
			view->setCurrentIndex(index);
			return true;
		});
	dialog.exec();
}

void PreviewWindow::addTabMenu()
{
	onCommand(IDM_WINDOW_WINDOWS, &PreviewWindow::showWindowsDialog);
	for (int id = IDM_WINDOW_SORT_FN_ASC; id <= IDM_WINDOW_SORT_FD_DSC; ++id)
		onCommand(id, [this, id] {
			auto *view = _tabs;
			auto entries = windowEntries(view);
			const int offset = id - IDM_WINDOW_SORT_FN_ASC;
			NppWindowOrder::sort(entries, offset / 2, (offset % 2) != 0);
			QList<QWidget *> pages;
			for (const auto &entry : entries)
				pages.append(entry.page);
			applyWindowOrder(view, pages);
		});
	onCommand(IDM_VIEW_GOTO_ANOTHER_VIEW, [this] { transferPage(currentDocument(), false); });
	onCommand(IDM_VIEW_CLONE_TO_ANOTHER_VIEW, [this] { transferPage(currentDocument(), true); });
	// docOpenInNewInstance of the original: GOTO moves the document, LOAD only opens it.
	onCommand(IDM_VIEW_GOTO_NEW_INSTANCE, [this] { openInNewInstance(true); });
	onCommand(IDM_VIEW_LOAD_IN_NEW_INSTANCE, [this] { openInNewInstance(false); });
	for (int id : {IDM_VIEW_IN_FIREFOX, IDM_VIEW_IN_CHROME, IDM_VIEW_IN_EDGE, IDM_VIEW_IN_IE})
		onCommand(id, [this, id] { viewInBrowser(id); });
	onCommand(IDM_EXECUTE, [this] { showRunDialog(); });
	onCommand(IDM_EXECUTE_VALIDATE_SHORTCUTSXML, [this] {
		// Validate shortcuts.xml of the original: the user has reviewed the
		// current file content and confirms it — the content hash becomes the
		// trusted one and the user commands load. Like the original this is
		// silent on success; the appearing menu entries are the visible result.
		const QString path = QFileInfo(_preferences.fileName()).absolutePath() + QStringLiteral("/shortcuts.xml");
		// When the file is open in an editor buffer with UNSAVED edits, what
		// the user reviewed is not what this confirmation would bless: the
		// buffer shows the edits, the disk carries different bytes. The
		// mismatch is explained and nothing is confirmed — save or revert the
		// buffer first so that reviewed and confirmed content are identical.
		if (auto *review = findFile(QFileInfo(path).absoluteFilePath()); review && review->send(SCI_GETMODIFY))
		{
			activatePage(review);
			QMessageBox::warning(this, NppUiLanguage::commandCaption(IDM_EXECUTE_VALIDATE_SHORTCUTSXML),
				NppUiLanguage::port("run.validate-dirty"));
			return;
		}
		QFile file(path);
		if (!file.exists() || !file.open(QIODevice::ReadOnly))
			return;
		const QByteArray bytes = file.readAll();
		bool parsedOk = false;
		const QDomDocument doc = parseShortcutsXml(bytes, &parsedOk);
		if (!parsedOk || doc.documentElement().tagName() != QStringLiteral("NotepadPlus"))
		{
			QMessageBox::warning(this, NppUiLanguage::commandCaption(IDM_EXECUTE_VALIDATE_SHORTCUTSXML),
				NppUiLanguage::port("run.validate-bad"));
			return;
		}
		_shortcutsBaseline = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
		_preferences.setValue(QStringLiteral("run/shortcutsTrustedHash"), _shortcutsBaseline);
		_preferences.sync();
		loadUserCommands();
		rebuildRunMenu();
	});
	QTimer::singleShot(0, this, [this] {
		// The commands are listed unconditionally — the integrity check fires
		// only when the user actually runs one, never at startup, and nothing
		// steals the focus of the opening document.
		rebuildRunMenu();
	});
	onCommand(IDM_VIEW_SWITCHTO_OTHER_VIEW, [this] {
		auto *other = otherView(_tabs);
		auto *focus = QApplication::focusWidget();
		if (other->count() && (!focus || _tabs->isAncestorOf(focus)))
			activatePage(static_cast<DocumentPage *>(other->currentWidget()));
		else
			activatePage(currentDocument());
	});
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

void PreviewWindow::refreshUserLanguageMenu()
{
	auto &store = NppUdl::Store::instance();
	store.reload();
	auto *generic = _menus.command(IDM_LANG_USER);
	auto *menu = generic ? qobject_cast<QMenu *>(generic->parent()) : nullptr;
	if (!menu)
		return;
	for (auto *action : _udlActions)
	{
		menu->removeAction(action);
		delete action;
	}
	_udlActions.clear();
	for (int i = 0; i < store.count(); ++i)
	{
		const int id = IDM_LANG_USER + 1 + i;
		auto *item = new QAction(store.at(i)->name, menu);
		item->setData(id);
		item->setCheckable(true);
		menu->insertAction(generic, item);
		connect(item, &QAction::triggered, this, [this, id] {
			auto *page = currentDocument();
			if (setDocumentLanguage(page, id))
				page->doc->manualLanguage = true;
			updateActiveInfo(page);
		});
		_udlActions.append(item);
	}
	generic->setVisible(store.count() == 0);
	if (auto *page = currentDocument())
		updateActiveInfo(page);
}

void PreviewWindow::addLanguageActions()
{
	refreshUserLanguageMenu();
	auto &store = NppUdl::Store::instance();
	onCommand(IDM_LANG_OPENUDLDIR, [&store] {
		QDir().mkpath(store.folderPath());
		QDesktopServices::openUrl(QUrl::fromLocalFile(store.folderPath()));
	});
	onCommand(IDM_LANG_UDLCOLLECTION_PROJECT_SITE, [] {
		QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/notepad-plus-plus/userDefinedLanguages")));
	});
	onCommand(IDM_LANG_USER_DLG, [this] { showUserDefineDialog(); });
	for (int id : Languages::commands())
	{
		auto *action = onCommand(id, [this, id] {
			auto *page = currentDocument();
			if (setDocumentLanguage(page, id))
				page->doc->manualLanguage = true;
			updateActiveInfo(page);
		});
		action->setCheckable(true);
	}
}

PreviewWindow::PreviewWindow(TrackEdit track, EditorGone editorGone, ForgetDocument forget, ExportSpellings exportSpellings, Load load, Restore restore, Save save, Search search, FindMatches matches, CollectStats stats, NppLineSort::Sort sort, FileLoader fileLoader) :
	_load(load), _fileLoader(fileLoader), _track(track), _editorGone(editorGone), _forget(forget), _exportSpellings(exportSpellings), _restore(restore), _save(save), _search(search), _matches(matches), _stats(stats), _sort(sort), _menus(menuBar())
{
	NppUdl::configureFromSettings();
	onCommand(IDM_FILE_NEW, [this] { addDocument(Source::Untitled); });
	connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
		if (state == Qt::ApplicationActive)
			queueFileCheck(true);
	});
	onCommand(IDM_FILE_OPEN, &PreviewWindow::openFiles);
	onCommand(IDM_FILE_SAVESESSION, &PreviewWindow::saveSessionFile);
	onCommand(IDM_FILE_LOADSESSION, [this] {
		const auto path = QFileDialog::getOpenFileName(this, NppUiLanguage::commandCaption(IDM_FILE_LOADSESSION));
		if (!path.isEmpty())
			loadSessionFile(path);
	});
	_saveAction = onCommand(IDM_FILE_SAVE, [this] { saveDocument(currentDocument()); });
	onCommand(IDM_FILE_SAVEAS, [this] { saveAs(currentDocument()); });
	onCommand(IDM_FILE_RENAME, &PreviewWindow::renameDocument);
	onCommand(IDM_FILE_DELETE, &PreviewWindow::trashDocument);
	onCommand(IDM_FILE_OPEN_DEFAULT_VIEWER, [this] {
		const auto *page = currentDocument();
		if (!page || page->doc->source != Source::File)
			return;
		const QString path = page->doc->path;
		if (const auto error = NppDefaultViewer::open(path))
			showFileError(NppUiLanguage::commandCaption(IDM_FILE_OPEN_DEFAULT_VIEWER),
				NppUiLanguage::port("file.viewer-open-failed").arg(error->code).arg(error->message), path);
	})->setEnabled(false);
	for (int command : {IDM_FILE_OPEN_FOLDER, IDM_FILE_OPEN_CMD, IDM_FILE_OPEN_POWERSHELL})
		onCommand(command, [this, command] { openContainingFolder(command); });
	connect(qobject_cast<QMenu *>(_menus.command(IDM_FILE_OPEN_FOLDER)->parent()), &QMenu::aboutToShow, this, [this] { refreshDiskActions(); });
	onCommand(IDM_FILE_SAVECOPYAS, [this] {
		auto *page = currentDocument();
		const auto path = QFileDialog::getSaveFileName(this, NppUiLanguage::commandCaption(IDM_FILE_SAVECOPYAS), page->suggestedPath());
		if (!path.isEmpty())
			writeFile(page, path, true);
	});
	addEncodingMenu();
	for (auto [id, mode] : {std::pair{IDM_FORMAT_TODOS, SC_EOL_CRLF}, std::pair{IDM_FORMAT_TOUNIX, SC_EOL_LF},
		std::pair{IDM_FORMAT_TOMAC, SC_EOL_CR}})
	{
		onCommand(id, [this, mode] {
			auto *page = currentDocument();
			page->send(SCI_SETEOLMODE, mode);
			page->send(SCI_CONVERTEOLS, mode);
			page->doc->info.endings = mode == SC_EOL_CRLF ? "CRLF" : mode == SC_EOL_CR ? "CR" : "LF";
			updateActiveInfo(page);
		});
	}
	_saveAllAction = onCommand(IDM_FILE_SAVEALL, &PreviewWindow::saveAll);
	onCommand(IDM_FILE_CLOSE, [this] { closeTab(_tabs->currentIndex()); });
	auto *reload = onCommand(IDM_FILE_RELOAD, &PreviewWindow::reloadFile);
	// Desktop associations can change while a document stays open.
	const auto refreshFileMenu = [this] { refreshDiskActions(true); };
	connect(qobject_cast<QMenu *>(reload->parent()), &QMenu::aboutToShow, this, refreshFileMenu);
	connect(&_absentDirectory, &QFileSystemWatcher::directoryChanged, this, [this] { refreshDiskActions(); });
	for (int id : {IDM_FILE_CLOSEALL, IDM_FILE_CLOSEALL_BUT_CURRENT, IDM_FILE_CLOSEALL_TOLEFT,
		IDM_FILE_CLOSEALL_TORIGHT, IDM_FILE_CLOSEALL_UNCHANGED, IDM_FILE_CLOSEALL_BUT_PINNED})
		onCommand(id, [this, id] { closeGroup(id); });
	onCommand(IDM_FILE_EXIT, &QWidget::close);
	_views = {new DocumentTabs(this), new DocumentTabs(this)};
	_tabs = _views[0];
	_splitter = new EditorSplitter(_preferences, *_views[0], *_views[1], this);
	auto *central = new QWidget(this);
	auto *centralLayout = new QVBoxLayout(central);
	centralLayout->setContentsMargins(0, 0, 0, 0);
	centralLayout->setSpacing(0);
	_incrementalFind = new IncrementalFindBar(central, &_preferences);
	_incrementalFind->editor = [this]() -> ScintillaEditBase * { return currentDocument(); };
	_incrementalFind->refocus = [this] {
		activateWindow();
		if (auto *editor = currentDocument())
			editor->setFocus();
	};
	// NPPM_INTERNAL_INCSEARCHBARPOSITION of the original: the bar is docked above
	// or below the editor area and the position persists in the find history.
	if (_incrementalFind->atTop())
	{
		centralLayout->addWidget(_incrementalFind);
		centralLayout->addWidget(_splitter, 1);
	}
	else
	{
		centralLayout->addWidget(_splitter, 1);
		centralLayout->addWidget(_incrementalFind);
	}
	_incrementalFind->relocate = [this, centralLayout](bool atTop) {
		centralLayout->removeWidget(_incrementalFind);
		centralLayout->insertWidget(atTop ? 0 : 1, _incrementalFind);
	};
	setCentralWidget(central);
	for (auto *view : _views)
	{
		view->setDocumentMode(true);
		view->setCommandsActive(view == _tabs);
		view->activated = [this, view] { selectView(view); };
		view->canTransfer = [](QWidget *page) { return !static_cast<DocumentPage *>(page)->doc->unavailable; };
		view->transferRequested = [this](QWidget *page, bool clone) { transferPage(static_cast<DocumentPage *>(page), clone); };
		view->pinnedChanged = [this, view](QWidget *widget, bool pinned) {
			auto *page = static_cast<DocumentPage *>(widget);
			auto *other = otherView(view);
			if (auto *peer = peerIn(page, other); peer && other->isPinned(peer) != pinned)
				other->setPinned(peer, pinned);
			queueSnapshot();
		};
		new TabColours(*view->tabBar(), _menus);
	}
	_splitter->showViews(true, false);
	_tabPreferences = std::make_unique<TabPreferences>(_preferences, *_views[0], _views[1]);
	addEditMenu();
	addViewMenu();
	_viewOptions = new ViewOptions(_menus, _preferences, *_views[0], _views[1]);
	addSearchMenu();
	for (int id : NppBookmarks::commandIds)
		onCommand(id, [this, id] { NppBookmarks::execute(*currentDocument(), id); });
	addTabMenu();
	for (auto *view : _views)
		connect(new TabContext(*view, _menus), &QMenu::aboutToShow, this, refreshFileMenu);
	addDocumentListPanel();
	addWorkspacePanel();
	addProjectPanels();
	addDocumentMapPanel();
	addFunctionListPanel();
	setAcceptDrops(true);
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
	for (auto *view : _views)
	{
		connect(view->tabBar(), &QTabBar::tabMoved, this, [this] {
			queueDocumentListRefresh();
			queueSnapshot();
		});
		connect(view, &QTabWidget::currentChanged, this, [this, view](int index) {
			if (view == _tabs && index >= 0)
			{
				auto *editor = static_cast<DocumentPage *>(view->widget(index));
				statusBar()->clearMessage();
				updateActiveInfo(editor);
				queueFileCheck();
				editor->setFocus();
			}
			queueSnapshot();
			queueMapReload();
			queueFunctionListReload();
		});
		connect(view, &QTabWidget::tabCloseRequested, this, [this, view](int index) {
			selectView(view);
			closeTab(index);
		});
		connect(view, &QTabWidget::tabBarDoubleClicked, this, [this, view](int index) {
			if (index < 0)
			{
				selectView(view);
				addDocument(Source::Untitled);
			}
		});
	}
	connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *focus) {
		for (auto *view : _views)
			if (focus && view->isAncestorOf(focus))
				selectView(view);
	});

	resize(qMin(screen()->availableGeometry().width(), qMax(810, menuBar()->sizeHint().width() + 12)), 550);
}
}


extern "C" int open_window(int argc, char **argv, TrackEdit track, EditorGone editorGone, ForgetDocument forget, ExportSpellings exportSpellings, Load load, Restore restore, Save save, Search search, FindMatches matches, CollectStats stats, NppLineSort::Sort sort, FileLoader fileLoader)
{
	if (argc > 1 && std::strcmp(argv[1], "--linux-run-picker") == 0)
		return runFilePickerMain(argc, argv);
	const QLocale regionalFormats;
	const auto &catalog = NppUiLanguage::catalog(QFile::decodeName(argv[0]));
	if (!catalog.ready)
	{
		qCritical("Cannot load the Notepad++ interface language pack (ui-languages.rcc).");
		return 1;
	}
	NppAutoCompletion::registerDictionaries(QFile::decodeName(argv[0]));
	const auto language = catalog.languages.value(catalog.id).toObject();
	const auto locale = language.value("locale").toString();
	// KDE's platform theme loads button translations while QApplication is constructed.
	// KIO also reads LANGUAGE when the user opens the native file chooser.
	const auto platformLocale = locale.isEmpty() ? QStringLiteral("en_US") : QLocale(locale).name();
	qputenv("LANGUAGE", platformLocale == "en_US" ? QByteArray("en_US") : platformLocale.toLatin1() + ":en_US");
	QApplication app(argc, argv);
	if (QGuiApplication::desktopFileName().isEmpty())
		QGuiApplication::setDesktopFileName(QStringLiteral("notepad-plus-plus"));
	QLocale::setDefault(regionalFormats);
	app.setLayoutDirection(language.value("rtl").toBool() ? Qt::RightToLeft : Qt::LeftToRight);
	QTranslator qtBase;
	if (!locale.isEmpty() && qtBase.load(QLocale(locale), "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
		app.installTranslator(&qtBase);
	auto loadAppIcon = []() {
		QImageReader reader(QStringLiteral(":/app/npp.ico"));
		QMap<int, QImage> best;
		const int count = reader.imageCount();
		for (int i = 0; i < count; ++i)
		{
			if (!reader.jumpToImage(i))
				continue;
			QImage img = reader.read();
			if (img.isNull() || img.width() != img.height())
				continue;
			const auto it = best.constFind(img.width());
			if (it == best.constEnd() || img.depth() > it->depth())
				best.insert(img.width(), img);
		}
		QIcon icon;
		for (const QImage &img : std::as_const(best))
			icon.addPixmap(QPixmap::fromImage(img));
		return icon.isNull() ? QIcon(QStringLiteral(":/app/npp.ico")) : icon;
	};
	app.setWindowIcon(QIcon::fromTheme(QStringLiteral("notepad-plus-plus"), loadAppIcon()));
	PreviewWindow window(track, editorGone, forget, exportSpellings, load, restore, save, search, matches, stats, sort, fileLoader);
	QStringList paths;
	bool parseOptions = true, demo = false, noSession = false, openSession = false, monitor = false, foldersAsWorkspace = false;
	QString cmdlineLang, cmdlineUdl, transferAck;
	int cmdlineLine = 0, cmdlineColumn = 0, cmdlineX = -1, cmdlineY = -1;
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
		else if (parseOptions && arg == "-openFoldersAsWorkspace")
			foldersAsWorkspace = true;
		else if (parseOptions && arg == "-monitor")
			monitor = true;
		else if (parseOptions && arg == "-multiInst")
		{
			// Accepted for the original's command line compatibility: the port
			// has no single-instance handoff to opt out of — every process is
			// already independent, which is exactly what -multiInst asks for.
		}
		else if (parseOptions && arg.startsWith("-l") && arg.size() > 2)
			cmdlineLang = arg.mid(2);
		else if (parseOptions && arg.startsWith("-udl=") && arg.size() > 5)
			cmdlineUdl = arg.mid(5);
		else if (parseOptions && arg.startsWith("-n") && arg.size() > 2)
			cmdlineLine = arg.mid(2).toInt();
		else if (parseOptions && arg.startsWith("-c") && arg.size() > 2)
			cmdlineColumn = arg.mid(2).toInt();
		else if (parseOptions && arg.startsWith("-x") && arg.size() > 2)
			cmdlineX = arg.mid(2).toInt();
		else if (parseOptions && arg.startsWith("-y") && arg.size() > 2)
			cmdlineY = arg.mid(2).toInt();
		else if (parseOptions && arg.startsWith("-transferAck="))
			transferAck = arg.mid(strlen("-transferAck="));
		else
			paths.append(arg);
	}
	if (!window.startSession(noSession || demo, demo, monitor))
		return 1;
	if (foldersAsWorkspace)
		window.openWorkspace(paths, true);
	else if (openSession)
	{
		for (const auto &path : paths)
			window.loadSessionFile(path);
	}
	else
		window.openPaths(paths, monitor);
	// The original's instance handoff options, applied to the document they
	// traveled with: the explicitly chosen language (overriding detection),
	// then the exact 1-based line and column the caret came from.
	if (!cmdlineUdl.isEmpty())
		if (auto *page = window.currentDocumentPublic())
			if (const int command = NppUdl::Store::instance().commandForName(cmdlineUdl))
				window.setDocumentLanguagePublic(page, command);
	if (!cmdlineLang.isEmpty())
		if (auto *page = window.currentDocumentPublic())
		{
			const auto needle = cmdlineLang.toUtf8();
			for (int command : Languages::commands())
				if (Languages::internalName(command).toUtf8() == needle)
				{
					window.setDocumentLanguagePublic(page, command);
					break;
				}
			// getLangIDFromStr of the original scans the complete
			// _langNameInfoArray, where the embedded-JavaScript row carries
			// the exact public name "javascript" before the standalone
			// "javascript.js" row. langTypeToCommandID maps both rows to
			// the same JavaScript menu command, so honouring that hidden
			// alias here preserves the user's -ljavascript route without
			// inventing a separate embedded-language menu entry.
			if (needle == "javascript")
				window.setDocumentLanguagePublic(page, IDM_LANG_JS);
		}
	if (cmdlineLine > 0 || cmdlineColumn > 0)
	{
		// Loading is synchronous in openPaths, so the original's caret handoff
		// is applied exactly once, right now, in the document it traveled
		// with. Anything later — the user's first keystroke included — is
		// never repositioned again.
		if (auto *page = window.currentDocumentPublic())
		{
			const auto line = static_cast<sptr_t>(qMax(0, cmdlineLine - 1));
			sptr_t pos = 0;
			if (cmdlineColumn > 0)
				pos = page->send(SCI_FINDCOLUMN, static_cast<uptr_t>(line), static_cast<sptr_t>(cmdlineColumn - 1));
			else
				pos = page->send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line));
			page->send(SCI_SETSEL, static_cast<uptr_t>(pos), static_cast<sptr_t>(pos));
			page->send(SCI_ENSUREVISIBLE, static_cast<uptr_t>(line));
			page->send(SCI_SCROLLCARET);
		}
	}
	if (!transferAck.isEmpty())
	{
		// The instance-transfer handshake: the parent keeps its copy of the
		// document until the private channel reports exactly which disk
		// revision this process actually loaded — the same content digest the
		// session store uses, so a moved or replaced file can never match by
		// accident. Nothing is written to any path: the answer is a few bytes
		// on the abstract socket the parent owns for this one transfer, and
		// a failed load simply sends nothing — the parent then keeps its
		// original, which is the safe side.
		if (auto *page = window.currentDocumentPublic())
			if (!page->doc->diskStamp.isEmpty() && page->doc->source == Source::File)
			{
				const int fd = transferSocket(transferAck.toUtf8(), false);
				if (fd >= 0)
				{
					const auto answer = page->doc->diskStamp.toUtf8() + '\n';
					size_t sent = 0;
					while (sent < static_cast<size_t>(answer.size()))
					{
						const auto written = ::write(fd, answer.constData() + sent, answer.size() - sent);
						if (written <= 0)
							break;
						sent += written;
					}
					::close(fd);
				}
			}
	}
	if (cmdlineX >= 0 || cmdlineY >= 0)
	{
		const auto frame = window.frameGeometry();
		window.move(cmdlineX >= 0 ? cmdlineX : frame.x(), cmdlineY >= 0 ? cmdlineY : frame.y());
	}
	if (!demo)
		window.finishStartup();
	const auto snapshot = qEnvironmentVariable("NPP_PREVIEW_SNAPSHOT");
	if (!snapshot.isEmpty())
		QTimer::singleShot(350, &window, [&window, snapshot] { window.grab().save(snapshot); });
	return app.exec();
}
