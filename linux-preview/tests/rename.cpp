#include "ScintillaEditBase.h"
#include "../../lexilla/include/SciLexer.h"
#include "menuCmdID.h"

#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>

namespace {
const QString source = QStringLiteral("исходный.txt"), opened = QStringLiteral("открытая цель.txt");
const QString dest = QStringLiteral("другая папка/новое имя.rs"), draft = QStringLiteral("На проверку.txt");
const QByteArray edit = QStringLiteral("правка в памяти\r\n").toUtf8();
const QByteArray draftText = QStringLiteral("Первая строка документа\nЗдесь сохранён черновик.\n").toUtf8();
QByteArray stage;

void check(bool condition, const QString &message)
{
	if (!condition)
		qFatal("Rename [%s]: %s", stage.constData(), qPrintable(message));
}

QByteArray disk(const QString &name)
{
	QFile f(name);
	check(f.open(QIODevice::ReadOnly), "could not read " + name);
	return f.readAll();
}

QAction &action(QMainWindow &window, int id)
{
	for (auto *item : window.findChildren<QAction *>())
		if (item->data().toInt() == id && qobject_cast<QMenu *>(item->parent()))
			return *item;
	qFatal("Rename: missing command %d", id);
}

void command(QMainWindow &window, int id)
{
	auto &item = action(window, id);
	check(item.isEnabled(), "expected enabled command: " + item.text());
	item.trigger();
}

ScintillaEditBase &at(QTabWidget &view, int index)
{
	auto *page = static_cast<ScintillaEditBase *>(view.widget(index));
	check(page, QString("expected editor at index %1").arg(index));
	return *page;
}

void activate(QTabWidget &view, int index)
{
	view.window()->activateWindow();
	QApplication::processEvents();
	view.setCurrentIndex(index);
	at(view, index).setFocus();
	QApplication::processEvents();
}

QByteArray body(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void escape(QWidget &dialog)
{
	QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
	QApplication::sendEvent(&dialog, &key);
}

enum class Reply { Accept, Escape, Decline, OpenConflict, Duplicate, DiskConflict };

// The file chooser can run its own modal overwrite confirmation inside accept().
class Dialogs
{
public:
	void run(QMainWindow &window, int commandId, const QString &suggested, const QString &choice, Reply response = Reply::Accept)
	{
		original = suggested;
		target = choice;
		reply = response;
		picked = confirmed = warned = false;
		active = true;
		command(window, commandId);
		active = false;
		check(picked, "requested rename or Save As dialog appeared");
		if (reply == Reply::Decline)
			check(confirmed, "existing target offered an overwrite confirmation");
		if (reply == Reply::OpenConflict || reply == Reply::Duplicate)
			check(warned, "the editor reported a name conflict");
		if (reply == Reply::OpenConflict)
			check(!confirmed, "an open destination cannot offer to overwrite the other document");
	}

	void poll()
	{
		auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!dialog || !dialog->isVisible() || dialog->property("renameTestHandled").toBool())
			return;
		dialog->setProperty("renameTestHandled", true);
		QTimer::singleShot(0, dialog, [this, dialog] { handle(*dialog); });
	}

	void declineChangedFile(QMainWindow &window)
	{
		reply = Reply::DiskConflict;
		active = true;
		confirmed = false;
		command(window, IDM_FILE_SAVE);
		active = false;
		check(confirmed, "Save warned before overwriting an independent disk revision");
	}

private:
	QString original, target;
	Reply reply = Reply::Accept;
	bool active = false, picked = false, confirmed = false, warned = false;
	QPointer<QFileDialog> chooser;

	void handle(QDialog &dialog)
	{
		if (auto *message = qobject_cast<QMessageBox *>(&dialog))
		{
			if (stage == "placeholder" && message->objectName() == "sessionAbsentFilesQuestion")
			{
				message->button(QMessageBox::Yes)->click();
				return;
			}
			check(active, message->text());
			if (message->button(QMessageBox::Yes) && message->button(QMessageBox::No))
			{
				confirmed = true;
				if (reply == Reply::DiskConflict)
					check(message->informativeText() == QFileInfo(dest).absoluteFilePath(), "overwrite warning names the renamed file");
				const bool decline = reply == Reply::Decline || reply == Reply::DiskConflict;
				message->button(decline ? QMessageBox::No : QMessageBox::Yes)->click();
				if (decline && chooser)
					QTimer::singleShot(15, chooser, [this] { if (chooser && chooser->isVisible()) escape(*chooser); });
				return;
			}
			const auto text = message->text() + message->informativeText();
			check((reply == Reply::OpenConflict && text.contains(QStringLiteral("открыт"), Qt::CaseInsensitive))
				|| (reply == Reply::Duplicate && text.contains(QStringLiteral("используется"))), text);
			check(message->button(QMessageBox::Ok), "conflict warning has an OK button");
			warned = true;
			message->button(QMessageBox::Ok)->click();
			return;
		}
		check(active && !picked, "unexpected modal window: " + dialog.windowTitle());
		picked = true;
		if (auto *file = qobject_cast<QFileDialog *>(&dialog))
		{
			chooser = file;
			auto *field = file->findChild<QLineEdit *>("fileNameEdit");
			check(field && (original.isEmpty() || QFileInfo(field->text()).fileName() == original), "initial file name: " + (field ? field->text() : QString()));
			const auto title = file->windowTitle();
			check(title.contains(QStringLiteral("Переименовать")) || title.contains(QStringLiteral("Сохранить")) || title.contains(QStringLiteral("Открыть")), title);
			if (reply == Reply::Escape)
				escape(*file);
			else
			{
				field->setText(QFileInfo(target).absoluteFilePath());
				QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
			}
			return;
		}
		auto *field = dialog.findChild<QLineEdit *>("renameTabName");
		auto *buttons = dialog.findChild<QDialogButtonBox *>();
		check(dialog.objectName() == "renameTabDialog" && dialog.windowTitle() == QStringLiteral("Задать Новое Имя"),
			"temporary tab name dialog: " + dialog.windowTitle());
		check(field && field->text() == original && buttons && buttons->button(QDialogButtonBox::Ok), "current draft name is preselected");
		if (reply == Reply::Escape)
			escape(dialog);
		else
		{
			field->setText(target);
			buttons->button(QDialogButtonBox::Ok)->click();
		}
	}
};

void named(QMainWindow &window, QTabWidget &main, QTabWidget &sub, Dialogs &dialogs)
{
	const auto filename = QFileInfo(dest).fileName();
	const auto saved = disk(source), existing = disk(opened), previous = disk(dest);
	const auto original = saved.sliced(3); // UTF-8 BOM is absent from the editor text.
	auto &first = at(main, 1);
	check(body(first) == original && saved.startsWith(QByteArray::fromHex("efbbbf")), "original BOM, embedded NUL and CRLF fixture");
	activate(main, 0);
	auto &other = at(main, 0);
	other.sends(SCI_APPENDTEXT, 1, "!");
	activate(main, 1);
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &clone = at(sub, 0);
	check(first.send(SCI_GETDOCPOINTER) == clone.send(SCI_GETDOCPOINTER), "named views share the document");
	clone.sends(SCI_APPENDTEXT, edit.size(), edit.constData());
	first.send(SCI_SETSEL, 7, 2);
	clone.send(SCI_SETSEL, 1, 8);
	const auto originalState = [&] {
		check(main.tabText(1) == source + '*' && sub.tabText(0) == source + '*', "both original dirty labels");
		check(disk(source) == saved && disk(opened) == existing && disk(dest) == previous, "source, open target and overwrite candidate keep their own bytes");
		check(body(first) == original + edit && body(other) == existing + '!', "both pending edits retained");
	};
	dialogs.run(window, IDM_FILE_RENAME, source, {}, Reply::Escape);
	originalState();
	dialogs.run(window, IDM_FILE_RENAME, source, opened, Reply::OpenConflict);
	originalState();
	activate(sub, 0);
	dialogs.run(window, IDM_FILE_RENAME, source, dest, Reply::Decline);
	originalState();
	dialogs.run(window, IDM_FILE_RENAME, source, dest);
	check(!QFileInfo::exists(source) && disk(dest) == saved, "rename moved disk contents without writing the pending edit");
	check(main.tabText(1) == filename + '*' && sub.tabText(0) == filename + '*' && window.isWindowModified(), "both changed names stay dirty");
	check(window.windowFilePath() == QFileInfo(dest).absoluteFilePath(), "active title points at the new location");
	check(first.send(SCI_GETLEXER) == SCLEX_RUST && clone.send(SCI_GETLEXER) == SCLEX_RUST, "automatic language follows the new extension in both panes");
	check(first.send(SCI_GETANCHOR) == 7 && first.send(SCI_GETCURRENTPOS) == 2
		&& clone.send(SCI_GETANCHOR) == 1 && clone.send(SCI_GETCURRENTPOS) == 8, "independent view positions survive rename");
	command(window, IDM_FILE_SAVE);
	check(disk(dest) == saved + edit && !first.send(SCI_GETMODIFY) && !QFileInfo::exists(source), "Save updates only the new path with the original encoding and EOL");
	activate(main, 1);
	command(window, IDM_EDIT_UNDO);
	check(first.send(SCI_GETMODIFY) && body(clone) == original && disk(dest) == saved + edit, "Undo in the other pane retains the rename and reverses its pending content edit");
	command(window, IDM_FILE_SAVE);
	check(disk(dest) == saved && !clone.send(SCI_GETMODIFY), "restored file bytes are now saved");
}

void divergent(QMainWindow &window, QTabWidget &main, Dialogs &dialogs)
{
	auto &editor = at(main, 1);
	const auto original = body(editor);
	command(window, IDM_LANG_PYTHON);
	editor.sends(SCI_APPENDTEXT, edit.size(), edit.constData());
	QFile external(source);
	const QByteArray outside("independent contents on disk\n");
	check(external.open(QIODevice::WriteOnly | QIODevice::Truncate) && external.write(outside) == outside.size(), "external writer modified the source path");
	external.close();
	dialogs.run(window, IDM_FILE_RENAME, source, dest);
	check(!QFileInfo::exists(source) && disk(dest) == outside && body(editor) == original + edit, "rename preserves independently modified disk and memory versions");
	check(editor.send(SCI_GETLEXER) == SCLEX_PYTHON, "explicit language survives a rename to a Rust extension");
	dialogs.declineChangedFile(window);
	check(disk(dest) == outside && editor.send(SCI_GETMODIFY) && body(editor) == original + edit, "declining overwrite preserves the external bytes and the dirty editor");
}

void drafts(QMainWindow &window, QTabWidget &main, QTabWidget &sub, Dialogs &dialogs)
{
	const auto fresh = main.tabText(0);
	auto &first = at(main, 0);
	dialogs.run(window, IDM_FILE_RENAME, fresh, {}, Reply::Escape);
	check(main.tabText(0) == fresh && !first.send(SCI_GETMODIFY), "Escape on draft leaves original name");
	dialogs.run(window, IDM_FILE_RENAME, fresh, "  " + draft + "  ");
	check(main.tabText(0) == draft && !window.isWindowModified() && !QFileInfo::exists(draft), "a title by itself neither marks text dirty nor creates a file");
	first.sends(SCI_APPENDTEXT, draftText.size(), draftText.constData());
	command(window, IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
	auto &clone = at(sub, 0);
	check(body(clone) == draftText && main.tabText(0) == draft + '*' && sub.tabText(0) == draft + '*', "explicit title wins over the changing first line");
	first.send(SCI_SETSEL, 2, 8);
	clone.send(SCI_SETSEL, 12, 4);
	command(window, IDM_FILE_NEW);
	const auto another = sub.tabText(1);
	dialogs.run(window, IDM_FILE_RENAME, another, draft.toUpper(), Reply::Duplicate);
	check(sub.tabText(1) == another, "a case-insensitive collision with a draft in the other pane retains its name");
	dialogs.run(window, IDM_FILE_RENAME, another, QStringLiteral("Только имя.txt"));
	check(!at(sub, 1).send(SCI_GETMODIFY), "unmodified empty draft remains clean");
	dialogs.run(window, IDM_FILE_OPEN, {}, QStringLiteral("внешний.txt"));
	check(sub.count() == 3 && sub.tabText(1) == QStringLiteral("Только имя.txt") && sub.tabText(2) == QStringLiteral("внешний.txt"),
		"opening a file keeps the explicitly named empty draft");
	command(window, IDM_FILE_CLOSE);
	activate(sub, 0);
}

void verify(QMainWindow &window, QTabWidget &main, QTabWidget &sub, Dialogs &dialogs)
{
	check(action(window, IDM_FILE_RENAME).text().contains(QStringLiteral("Переименовать")), "localized Rename item is present");
	if (stage == "file")
		named(window, main, sub, dialogs);
	else if (stage == "external")
		divergent(window, main, dialogs);
	else if (stage == "draft")
		drafts(window, main, sub, dialogs);
	else if (stage == "file-restored")
	{
		const auto filename = QFileInfo(dest).fileName();
		check(main.tabText(1) == filename && sub.tabText(0) == filename && body(at(main, 1)) == disk(dest).sliced(3), "renamed file and its second view reopened on the right disk contents");
		check(at(main, 1).send(SCI_GETDOCPOINTER) == at(sub, 0).send(SCI_GETDOCPOINTER), "restored clones still share one buffer");
	}
	else if (stage == "draft-restored")
	{
		check(main.tabText(0) == draft + '*' && sub.tabText(0) == draft + '*' && body(at(main, 0)) == draftText, "custom draft name, text and dirty state survive restart");
		check(at(sub, 0).send(SCI_GETANCHOR) == 12 && at(sub, 0).send(SCI_GETCURRENTPOS) == 4, "restored draft retains the active selection");
		dialogs.run(window, IDM_FILE_SAVEAS, draft, {}, Reply::Escape);
		check(!QFileInfo::exists(draft) && at(main, 0).send(SCI_GETMODIFY), "Save As offered the chosen draft name; Escape kept the buffer");
	}
	else
	{
		check(stage == "placeholder" && at(main, 1).send(SCI_GETREADONLY) && !action(window, IDM_FILE_RENAME).isEnabled(), "cannot rename an unavailable placeholder");
		activate(main, 0);
		check(action(window, IDM_FILE_RENAME).isEnabled(), "the adjacent available file permits Rename");
	}
	check(window.close(), "window closes normally");
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, [] {
		stage = qgetenv("NPP_SESSION_TEST_STAGE");
		static Dialogs dialogs;
		auto *watch = new QTimer(qApp);
		QObject::connect(watch, &QTimer::timeout, [] { dialogs.poll(); });
		watch->start(10);
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready] {
			if (QApplication::activeModalWidget())
				return;
			for (auto *w : QApplication::topLevelWidgets())
			{
				auto *window = qobject_cast<QMainWindow *>(w);
				if (!window || !window->isVisible())
					continue;
				auto *main = window->findChild<QTabWidget *>("mainDocumentTabs");
				auto *sub = window->findChild<QTabWidget *>("subDocumentTabs");
				const auto leftCount = stage.startsWith("draft") ? 1 : 2;
				const auto rightCount = stage.endsWith("-restored") ? 1 : 0;
				if (main && sub && main->count() == leftCount && sub->count() == rightCount)
				{
					ready->stop();
					verify(*window, *main, *sub, dialogs);
				}
				return;
			}
		});
		ready->start(50);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
