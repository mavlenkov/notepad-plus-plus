#include "ScintillaEditBase.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSemaphore>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <fcntl.h>
#include <sys/stat.h>
#include <cstdio>

namespace {
const QString project = QStringLiteral("Проект замены #1");
const QString dirtyFile = project + QStringLiteral("/открытый.rs");
const QString word = QStringLiteral("МЕТКА"), replacement = QStringLiteral("ЗАМЕНА🌨");
QByteArray slowDirectory, waitingFile;
std::atomic<int> readsUntilHold{0};
QSemaphore reading, releaseRead;
std::atomic<int> raceReadFd{-1};

QString absolute(const QString &name) { return QDir::current().absoluteFilePath(name); }
QString label(const char *en, const char *ru) { return QString::fromUtf8(qgetenv("NPP_UI_LANGUAGE") == "russian" ? ru : en); }

void check(bool condition, const QString &reason)
{
	if (!condition)
		qFatal("Replace in Files [%s]: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), qPrintable(reason));
}

template <typename T>
T &control(QObject &owner, const char *name)
{
	auto *item = owner.findChild<T *>(name);
	check(item, "missing control " + QString::fromLatin1(name));
	return *item;
}

template <typename Condition>
void waitUntil(Condition done, const QString &reason)
{
	QElapsedTimer clock;
	clock.start();
	while (!done())
	{
		check(clock.elapsed() < 7000, reason);
		QEventLoop turn;
		QTimer::singleShot(10, &turn, &QEventLoop::quit);
		turn.exec();
	}
}

void key(QWidget &w, Qt::Key k, Qt::KeyboardModifiers mods = {})
{
	QKeyEvent down(QEvent::KeyPress, k, mods), up(QEvent::KeyRelease, k, mods);
	QApplication::sendEvent(&w, &down);
	QApplication::sendEvent(&w, &up);
}

QAction &command(QMainWindow &w, int id)
{
	for (auto *item : w.menuBar()->findChildren<QAction *>())
		if (item->data().toInt() == id)
			return *item;
	qFatal("Replace in Files: missing menu item %d", id);
}

QDialog &dialog(QMainWindow &w)
{
	auto &find = control<QDialog>(w, "findDialog");
	waitUntil([&] { return find.isVisible(); }, "find dialog is visible");
	auto *tabs = find.findChild<QTabBar *>();
	check(tabs && tabs->currentIndex() == 2 && tabs->tabText(2).remove('&') == label("Find in Files", "Найти в файлах"),
		"the localized Find in Files tab is active");
	return find;
}

QDialog &shortcut(QMainWindow &w, QWidget &page)
{
	w.activateWindow();
	page.setFocus();
	QApplication::processEvents();
	key(page, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
	return dialog(w);
}

QByteArray contents(ScintillaEditBase &editor)
{
	return {reinterpret_cast<const char *>(editor.send(SCI_GETCHARACTERPOINTER)), editor.send(SCI_GETLENGTH)};
}

QByteArray disk(const QString &name)
{
	QFile file(absolute(name));
	check(file.open(QIODevice::ReadOnly), "read fixture " + name);
	return file.readAll();
}

struct Replace
{
	QDialog &find;
	QComboBox &what = control<QComboBox>(find, "findWhat");
	QComboBox &with = control<QComboBox>(find, "replaceWith");
	QComboBox &dir = control<QComboBox>(find, "findDirectory");
	QComboBox &patterns = control<QComboBox>(find, "findFilters");
	QPushButton &replace = control<QPushButton>(find, "replaceInFiles");
	QLabel &status = control<QLabel>(find, "findStatus");

	explicit Replace(QDialog &dialog) : find(dialog) {}

	void fill(const QString &needle, const QString &insert, const QString &mask, const QString &folder)
	{
		what.setEditText(needle);
		with.setEditText(insert);
		patterns.setEditText(mask);
		dir.setEditText(folder);
	}

	void answer(QMessageBox::StandardButton choice, const QString &folder, const QString &mask)
	{
		bool answered = false;
		QTimer::singleShot(30, qApp, [this, choice, folder, mask, &answered] {
			auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			check(box && box->objectName() == "replaceInFilesConfirm", "replacement confirmation is modal");
			check(box->windowTitle() == label("Are you sure?", "Вы уверены?"), "localized confirmation title");
			check(box->text().contains(label("Are you sure you want to replace all occurrences in:", "Вы точно хотите заменить все совпадения в директории:")) &&
				box->text().contains(folder) && box->text().contains(label("For file type:", "Для типа файла(ов):")) && box->text().contains(mask),
				"confirmation names the directory and file type");
			check(box->standardButtons() == (QMessageBox::Ok | QMessageBox::Cancel) && box->defaultButton() == box->button(QMessageBox::Cancel) &&
				box->escapeButton() == box->button(QMessageBox::Cancel), "OK/Cancel with Cancel as the safe default");
			answered = true;
			box->button(choice)->click();
		});
		replace.click();
		check(answered, "confirmation answer was delivered");
		waitUntil([&] { return !QApplication::activeModalWidget(); }, "confirmation and replacement finished");
	}
};

void mainReplacement(QMainWindow &w, QTabWidget &main, QTabWidget &sub)
{
	auto &editor = *static_cast<ScintillaEditBase *>(main.widget(0));
	auto &clone = *static_cast<ScintillaEditBase *>(sub.widget(0));
	check(editor.send(SCI_GETDOCPOINTER) == clone.send(SCI_GETDOCPOINTER), "two panes share the named source");
	const auto original = contents(editor);
	const auto extra = QStringLiteral("память МЕТКА\r\nчерновик\r\n").toUtf8();
	editor.sends(SCI_APPENDTEXT, extra.size(), extra.constData());
	const auto dirty = original + extra;
	auto &action = command(w, IDM_SEARCH_FINDINFILES);
	check(action.isEnabled() && action.shortcuts().contains(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F)), "standard Ctrl+Shift+F binding");
	Replace r(shortcut(w, editor));
	check(r.replace.isEnabled() && r.replace.text().remove('&') == label("Replace in Files", "Заменить в Файлах"), "localized Replace in Files button");
	const auto folder = absolute(project), mask = QStringLiteral("*.rs *.txt");
	r.fill(word, QStringLiteral("НЕ_ЗАПОМНИТЬ"), mask, folder);
	r.answer(QMessageBox::Cancel, folder, mask);
	check(contents(editor) == dirty && editor.send(SCI_GETMODIFY) && disk(dirtyFile) == original,
		"Cancel leaves the buffer and every file untouched");
	r.fill(word, replacement, mask, folder);
	r.answer(QMessageBox::Ok, folder, mask);
	auto expected = dirty;
	expected.replace(word.toUtf8(), replacement.toUtf8());
	check(contents(editor) == expected && contents(clone) == expected && !editor.send(SCI_GETMODIFY) && !clone.send(SCI_GETMODIFY),
		"replacement uses and saves the dirty shared buffer");
	check(disk(dirtyFile) == expected, "the saved file includes unrelated unsaved edits, as in Notepad++");
	check(main.count() == 2 && sub.count() == 1, "closed replacement targets do not open editor tabs");
	check(r.status.text().contains('4') && r.status.text().startsWith(label("Replace in Files", "Замена в файлах")),
		"localized status counts four saved replacements: " + r.status.text());
	check(editor.send(SCI_CANUNDO), "the batch replacement is a single undoable edit");
	editor.send(SCI_UNDO);
	check(contents(editor) == dirty && editor.send(SCI_GETMODIFY), "Undo restores the pre-replacement dirty buffer");
	editor.send(SCI_REDO);
	check(contents(editor) == expected && !editor.send(SCI_GETMODIFY), "Redo returns exactly to the saved state");
}

void ignoreUnsaved(QMainWindow &w, ScintillaEditBase &editor)
{
	Replace r(shortcut(w, editor));
	check(r.with.count() > 0 && r.with.itemText(0) == replacement && r.with.findText(QStringLiteral("НЕ_ЗАПОМНИТЬ")) < 0,
		"only the confirmed replacement enters the history");
	QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "notepad-plus-plus", "linux-preview");
	prefs.setValue("Search/FiF_ignoreunsavedChangesInOpenedFiles", true);
	prefs.sync();
	const auto before = disk(dirtyFile);
	const auto memory = QStringLiteral("ТОЛЬКО_В_ПАМЯТИ МЕТКА\r\n").toUtf8();
	editor.send(SCI_SELECTALL);
	editor.sends(SCI_REPLACESEL, 0, memory.constData());
	const auto folder = absolute(project), mask = QStringLiteral("открытый.rs");
	r.fill(word, replacement, mask, folder);
	r.answer(QMessageBox::Ok, folder, mask);
	auto expected = before;
	expected.replace(word.toUtf8(), replacement.toUtf8());
	check(disk(dirtyFile) == expected, "disk-only replacement writes the disk version");
	check(contents(editor) == memory && editor.send(SCI_GETMODIFY), "the divergent open buffer remains untouched and dirty");
	check(r.status.text().contains('1'), "disk-only replacement counts one file occurrence");
	editor.send(SCI_EMPTYUNDOBUFFER);
	editor.send(SCI_SETSAVEPOINT);
}


void runSafetyReplacement(Replace &r, const QString &folder, const QString &needle, const QString &insert,
	bool expectError, bool externalRace = false)
{
	if (externalRace)
	{
		slowDirectory = QFile::encodeName(folder + '/');
		readsUntilHold = 1;
	}
	bool confirmed = false, errorSeen = false, mutated = false;
	QTimer watcher;
	QObject::connect(&watcher, &QTimer::timeout, [&] {
		if (externalRace && !mutated && reading.tryAcquire())
		{
			const auto temp = folder + QStringLiteral("/новая-версия");
			QFile file(temp);
			check(file.open(QIODevice::WriteOnly), "create external replacement");
			file.write("EXTERNAL\n");
			file.close();
			check(::rename(QFile::encodeName(temp).constData(), QFile::encodeName(folder + QStringLiteral("/цель.txt")).constData()) == 0,
				"atomically replace the race target");
			mutated = true;
			releaseRead.release();
		}
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box)
			return;
		if (box->objectName() == "replaceInFilesConfirm")
		{
			confirmed = true;
			box->button(QMessageBox::Ok)->click();
		}
		else if (box->standardButtons() == QMessageBox::Ok)
		{
			errorSeen = true;
			box->button(QMessageBox::Ok)->click();
		}
	});
	watcher.start(5);
	r.fill(needle, insert, "*.txt", folder);
	r.replace.click();
	waitUntil([&] { return confirmed && errorSeen == expectError && !QApplication::activeModalWidget(); },
		QStringLiteral("replacement confirmation/error flow for %1").arg(folder));
	watcher.stop();
	check(!externalRace || mutated, "external replacement raced the file read");
}

void safetyReplacement(QMainWindow &w, ScintillaEditBase &editor)
{
	Replace r(shortcut(w, editor));
	const auto base = absolute(QStringLiteral("Безопасность"));
	runSafetyReplacement(r, base + QStringLiteral("/ссылки"), QStringLiteral("HIT"), QStringLiteral("HIT+"), false);
	const auto aliasBytes = disk(QStringLiteral("Безопасность/ссылки/цель.txt"));
	check(aliasBytes == "HIT+\n", "a symlinked physical target is replaced exactly once even when the replacement contains the needle: " + aliasBytes);
	runSafetyReplacement(r, base + QStringLiteral("/заблокировано"), QStringLiteral("HIT"), QStringLiteral("NO"), true);
	check(disk(QStringLiteral("Безопасность/заблокировано/цель.txt")) == "HIT\n",
		"an unwritable target keeps its original bytes");
	runSafetyReplacement(r, base + QStringLiteral("/гонка"), QStringLiteral("HIT"), QStringLiteral("NO"), true, true);
	check(disk(QStringLiteral("Безопасность/гонка/цель.txt")) == "EXTERNAL\n",
		"an externally replaced revision is never overwritten by batch replacement");
}

void cancelReplacement(QMainWindow &w, ScintillaEditBase &editor)
{
	Replace r(shortcut(w, editor));
	const auto folder = absolute(QStringLiteral("ЗадержкаЗамены"));
	r.fill(QStringLiteral("ОБЩИЙ_ТЕКСТ"), replacement, "*.txt", folder);
	slowDirectory = QFile::encodeName(folder + '/');
	readsUntilHold = 2;
	bool clicked = false;
	QTimer cancelWhenReading;
	QObject::connect(&cancelWhenReading, &QTimer::timeout, [&] {
		auto *progress = w.findChild<QProgressDialog *>("findFilesProgress");
		if (clicked || !progress || !progress->isVisible() || !reading.tryAcquire())
			return;
		auto *button = progress->findChild<QPushButton *>();
		check(button && button->isEnabled(), "visible cancellation action during replacement");
		clicked = true;
		button->click();
	});
	cancelWhenReading.start(10);
	r.answer(QMessageBox::Ok, folder, "*.txt");
	check(clicked, "cancellation returns while a replacement file read is pending");
	releaseRead.release();
	check(!editor.send(SCI_GETMODIFY), "an unrelated empty editor is not modified");
}

// Drive replacement over an externally modified open document. With no matches neither
// a write nor a conflict warning may happen; with a match the newer disk version wins.
void staleOpenDocument(QMainWindow &w, ScintillaEditBase &editor, bool matches)
{
	check(contents(editor) == "alpha HIT\n", "open tab holds the original bytes");
	{
		QFile changed(absolute(QStringLiteral("targets/document.txt")));
		check(changed.open(QIODevice::WriteOnly | QIODevice::Truncate), "external edit opens");
		changed.write("EXTERNAL EDIT TO KEEP\nalpha HIT\n");
	}
	Replace r(shortcut(w, editor));
	const auto folder = absolute(QStringLiteral("targets"));
	bool warned = false, confirmed = false;
	QTimer watcher;
	QObject::connect(&watcher, &QTimer::timeout, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box)
			return;
		if (box->objectName() == "replaceInFilesConfirm")
		{
			confirmed = true;
			box->button(QMessageBox::Ok)->click();
		}
		else if (box->standardButtons() == QMessageBox::Ok)
		{
			warned = true;
			check(box->informativeText().contains(QStringLiteral("document.txt")), "warning names the conflicted file");
			box->button(QMessageBox::Ok)->click();
		}
	});
	watcher.start(5);
	r.fill(matches ? QStringLiteral("HIT") : QStringLiteral("ABSENT"), QStringLiteral("NO"), "*.txt", folder);
	r.replace.click();
	waitUntil([&] { return confirmed && !QApplication::activeModalWidget() && !r.status.text().isEmpty(); },
		"stale replacement flow finishes");
	watcher.stop();
	check(warned == matches, matches ? "a real conflict is reported when replacement would overwrite external edits"
		: "no false conflict for a file without any replacement");
	check(disk(QStringLiteral("targets/document.txt")) == "EXTERNAL EDIT TO KEEP\nalpha HIT\n",
		"the newer external version is never overwritten");
	check(contents(editor) == "alpha HIT\n", "the open buffer keeps its unmodified text");
	check(r.status.text().contains('0'), "no replacement is counted for a conflicted or unmatched file");
	r.find.close();
}

// Same length and the same timestamps must not disguise changed bytes: the digest binds
// the replacement to the exact bytes it was computed from.
void disguisedSubstitution(QMainWindow &w, ScintillaEditBase &editor)
{
	check(contents(editor) == "alpha HIT\n", "open tab holds the original bytes");
	const auto target = QFile::encodeName(absolute(QStringLiteral("targets/document.txt")));
	struct stat before {};
	check(::stat(target.constData(), &before) == 0, "stat the original fixture");
	{
		// Same length, same inode, one byte different: digest, not metadata, decides.
		QFile changed(absolute(QStringLiteral("targets/document.txt")));
		check(changed.open(QIODevice::WriteOnly), "in-place rewrite opens");
		changed.write("alpha HIT\x21");
	}
	const timespec times[2] = {before.st_mtim, before.st_mtim};
	check(::utimensat(AT_FDCWD, target.constData(), times, 0) == 0, "restore the original timestamps");
	Replace r(shortcut(w, editor));
	const auto folder = absolute(QStringLiteral("targets"));
	bool warned = false, confirmed = false;
	QTimer watcher;
	QObject::connect(&watcher, &QTimer::timeout, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box)
			return;
		if (box->objectName() == "replaceInFilesConfirm")
		{
			confirmed = true;
			box->button(QMessageBox::Ok)->click();
		}
		else if (box->standardButtons() == QMessageBox::Ok)
		{
			warned = true;
			box->button(QMessageBox::Ok)->click();
		}
	});
	watcher.start(5);
	r.fill(QStringLiteral("HIT"), QStringLiteral("NO"), "*.txt", folder);
	r.replace.click();
	waitUntil([&] { return confirmed && !QApplication::activeModalWidget() && !r.status.text().isEmpty(); },
		"disguised substitution flow finishes");
	watcher.stop();
	check(warned, "a same-size same-timestamp substitution is reported as a conflict");
	check(disk(QStringLiteral("targets/document.txt")) == "alpha HIT\x21", "the disguised newer bytes are preserved");
	check(contents(editor) == "alpha HIT\n", "the open buffer keeps its unmodified text");
	r.find.close();
}

// A large file without matches is read and hashed off the interface thread, and Cancel
// is processed while that read is still pending. Any GUI-thread hashing aborts the probe
// through the QCryptographicHash interposition below.
void responsiveLargeFile(QMainWindow &w, ScintillaEditBase &editor)
{
	Replace r(shortcut(w, editor));
	const auto folder = absolute(QStringLiteral("БольшиеФайлы"));
	r.fill(QStringLiteral("ОТСУТСТВУЕТ"), replacement, "*.bin", folder);
	slowDirectory = QFile::encodeName(folder + '/');
	readsUntilHold = 1;
	bool clicked = false;
	QTimer cancelWhenReading;
	QObject::connect(&cancelWhenReading, &QTimer::timeout, [&] {
		auto *progress = w.findChild<QProgressDialog *>("findFilesProgress");
		if (clicked || !progress || !progress->isVisible() || !reading.tryAcquire())
			return;
		auto *button = progress->findChild<QPushButton *>();
		check(button && button->isEnabled(), "visible cancellation action during the large read");
		clicked = true;
		button->click();
	});
	cancelWhenReading.start(10);
	r.answer(QMessageBox::Ok, folder, "*.bin");
	check(clicked, "cancellation is processed while the large file read is pending");
	releaseRead.release();
	check(disk(QStringLiteral("БольшиеФайлы/большой.bin")).size() == 64 * 1024 * 1024,
		"the cancelled replacement leaves every byte of the large file intact");
	check(r.status.text().isEmpty() || r.status.text().contains('0'), "a cancelled replacement writes nothing");
	r.find.close();
}

// A concurrent writer edits the target inode after the background reader started.
// The replacement is computed from the older snapshot and must never clobber the
// newer bytes: the conflict is reported and nothing is written.
void concurrentWriteRace(QMainWindow &w, ScintillaEditBase &editor, bool append)
{
	Replace r(shortcut(w, editor));
	const auto folder = absolute(QStringLiteral("targets"));
	const auto file = folder + QStringLiteral("/document.txt");
	bool warned = false, confirmed = false;
	QTimer watcher;
	QObject::connect(&watcher, &QTimer::timeout, [&] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (!box)
			return;
		if (box->objectName() == "replaceInFilesConfirm")
		{
			confirmed = true;
			box->button(QMessageBox::Ok)->click();
		}
		else if (box->standardButtons() == QMessageBox::Ok)
		{
			warned = true;
			check(box->informativeText().contains(QStringLiteral("document.txt")), "race warning names the target");
			box->button(QMessageBox::Ok)->click();
		}
	});
	watcher.start(5);
	r.fill(QStringLiteral("HIT"), QStringLiteral("CHANGED"), "*.txt", folder);
	r.replace.click();
	waitUntil([&] { return confirmed && !QApplication::activeModalWidget() && !r.status.text().isEmpty(); },
		"concurrent write race flow finishes");
	watcher.stop();
	const auto bytes = disk(QStringLiteral("targets/document.txt"));
	qInfo().noquote() << "RACE" << append << bytes.left(80);
	check(warned, append ? "a concurrent append during the read is reported as a conflict"
		: "a concurrent in-place rewrite during the read is reported as a conflict");
	check(!bytes.contains("CHANGED"), "the newer external bytes are never overwritten");
	check(r.status.text().contains('0'), "a conflicted file is not counted as replaced");
	r.find.close();
}

void schedule()
{
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (!stage.startsWith("replace-files-"))
		return;
	QTimer::singleShot(0, [stage] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [stage, ready] {
			for (auto *widget : QApplication::topLevelWidgets())
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible())
				{
					auto &main = control<QTabWidget>(*window, "mainDocumentTabs");
					auto &sub = control<QTabWidget>(*window, "subDocumentTabs");
					const bool first = stage == "replace-files-main";
					if (main.count() != (first ? 2 : 1) || sub.count() != (first ? 1 : 0))
						return;
					ready->stop();
					if (first)
						mainReplacement(*window, main, sub);
					else if (stage == "replace-files-ignore")
						ignoreUnsaved(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()));
					else if (stage == "replace-files-cancel")
						cancelReplacement(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()));
					else if (stage == "replace-files-safety")
						safetyReplacement(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()));
					else if (stage == "replace-files-stale-nomatch")
						staleOpenDocument(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()), false);
					else if (stage == "replace-files-stale-match")
						staleOpenDocument(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()), true);
					else if (stage == "replace-files-disguised")
						disguisedSubstitution(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()));
					else if (stage == "replace-files-responsive")
						responsiveLargeFile(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()));
					else if (stage == "replace-files-append-race")
						concurrentWriteRace(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()), true);
					else if (stage == "replace-files-rewrite-race")
						concurrentWriteRace(*window, *static_cast<ScintillaEditBase *>(main.currentWidget()), false);
					else
						qFatal("Replace in Files: unknown stage %s", stage.constData());
					check(window->close(), "normal exit after replacement checks");
					return;
				}
		});
		ready->start(30);
	});
}
}

extern "C" int open_read_nonblocking(const char *path)
{
	const int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd >= 0 && readsUntilHold.load() > 0 && QByteArrayView(path).startsWith(slowDirectory) && readsUntilHold.fetch_sub(1) == 1)
	{
		check(QThread::currentThread() != qApp->thread(), "replacement file read runs off the GUI thread");
		waitingFile = path;
		reading.release();
		check(releaseRead.tryAcquire(1, 7000), "editor responds to cancellation during pending replacement I/O");
	}
	if (fd >= 0 && qgetenv("NPP_RACE_TARGET") == path)
		raceReadFd.store(fd);
	return fd;
}

#include <sys/syscall.h>
#include <unistd.h>
// Once the background reader receives the first bytes of the race target, another
// process edit lands on the same inode: an append for replace-files-append-race,
// an in-place rewrite for replace-files-rewrite-race. The edit must be detected
// through the pre-read metadata binding instead of being silently overwritten.
extern "C" ssize_t read(int fd, void *bytes, size_t length)
{
	const auto result = static_cast<ssize_t>(::syscall(SYS_read, fd, bytes, length));
	int expected = fd;
	if (result > 0 && raceReadFd.compare_exchange_strong(expected, -1))
	{
		const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
		const auto fixture = QFile::encodeName(QString::fromLocal8Bit(qgetenv("NPP_RACE_TARGET")));
		if (stage == "replace-files-append-race")
		{
			const int writer = ::open(fixture.constData(), O_WRONLY | O_APPEND | O_CLOEXEC);
			static const char line[] = "other process appended a line\n";
			if (writer < 0 || ::write(writer, line, sizeof(line) - 1) != sizeof(line) - 1)
				std::_Exit(7);
			::close(writer);
		}
		else
		{
			const int writer = ::open(fixture.constData(), O_WRONLY | O_CLOEXEC);
			static const char edit[] = "rewritten!";
			if (writer < 0 || ::pwrite(writer, edit, sizeof(edit) - 1, 0) != sizeof(edit) - 1)
				std::_Exit(7);
			::close(writer);
		}
	}
	return result;
}
#include <QCryptographicHash>
#include <dlfcn.h>
// Batch replacement must never hash file contents on the interface thread. The read-time
// digest is computed by the worker that reads the bytes, and the pre-write verification
// runs in its own worker as well.
bool QCryptographicHash::addData(QIODevice *io)
{
	using Function = bool (*)(QCryptographicHash *, QIODevice *);
	static const auto original = reinterpret_cast<Function>(dlsym(RTLD_NEXT, "_ZN18QCryptographicHash7addDataEP9QIODevice"));
	if (!original)
		qFatal("missing Qt hash function");
	if (QThread::currentThread() == qApp->thread())
		qFatal("Replace in Files [%s]: file content is hashed on the interface thread", qgetenv("NPP_SESSION_TEST_STAGE").constData());
	return original(this, io);
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
