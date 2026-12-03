// End-to-end probe for printing: real menu commands, the real system print
// dialog automated into a private pdf, physical output validated with poppler.
#include <cstdio>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QMainWindow>
#include <QMenu>
#include <QLineEdit>
#include <QPrintDialog>
#include <QPrinter>
#include <QProcess>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <QThread>

#include <ScintillaEditBase.h>

#include "menuCmdID.h"

namespace
{
void check(bool condition, const char *message)
{
	if (!condition)
		qFatal("Print: %s", message);
}

QAction *action(QMainWindow &window, int id)
{
	for (auto *menu : window.findChildren<QMenu *>())
		for (auto *candidate : menu->actions())
			if (candidate->data().toInt() == id)
				return candidate;
	qFatal("Print: no menu action for command %d", id);
	return nullptr;
}

void command(QMainWindow &window, int id)
{
	auto *item = action(window, id);
	check(item->isEnabled(), "menu entry enabled");
	item->trigger();
	QApplication::processEvents();
}

ScintillaEditBase *editor(QMainWindow &window)
{
	auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	if (!tabs || !tabs->currentWidget())
		qFatal("Print: no editor");
	return static_cast<ScintillaEditBase *>(tabs->currentWidget());
}

QByteArray contents(ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

void reset(ScintillaEditBase &page, const QByteArray &bytes)
{
	page.send(SCI_CANCEL);
	page.send(SCI_CLEARALL);
	page.sends(SCI_ADDTEXT, bytes.size(), bytes.constData());
	page.send(SCI_SETSEL, 0, 0);
	page.send(SCI_EMPTYUNDOBUFFER);
	page.send(SCI_SETSAVEPOINT);
	check(contents(page) == bytes, "fixture bytes in editor");
}

QString pdfText(const QString &path)
{
	QProcess process;
	process.start(QStringLiteral("pdftotext"), {QStringLiteral("-layout"), path, QStringLiteral("-")});
	check(process.waitForFinished(15000), "pdftotext runs");
	return QString::fromUtf8(process.readAllStandardOutput());
}

int pdfPages(const QString &path)
{
	QProcess process;
	process.start(QStringLiteral("pdfinfo"), {path});
	check(process.waitForFinished(15000), "pdfinfo runs");
	for (const QString &line : QString::fromUtf8(process.readAllStandardOutput()).split(u'\n'))
		if (line.startsWith(QStringLiteral("Pages:")))
			return line.mid(6).trimmed().toInt();
	return -1;
}

// Schedules interaction with the modal print dialog that a print command is
// about to open; the timer fires inside the dialog event loop.
void automateDialog(bool accept, const QString &pdfPath)
{
	QTimer::singleShot(900, [accept, pdfPath] {
		for (int attempt = 0; attempt < 200; ++attempt)
		{
			QPrintDialog *dialog = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets())
				if ((dialog = qobject_cast<QPrintDialog *>(top)) && !top->isHidden())
					break;
				else
					dialog = nullptr;
			if (dialog)
			{
				if (accept)
				{
					// The print dialog applies its own filename field over the
					// printer on accept, so the target pdf goes through the real
					// dialog control instead of printer setters.
					auto *filename = dialog->findChild<QLineEdit *>(QStringLiteral("filename"));
					if (!filename)
						qFatal("Print: dialog filename control missing");
					filename->setText(pdfPath);
					dialog->accept();
				}
				else
					dialog->reject();
				return;
			}
			QCoreApplication::processEvents();
			QThread::msleep(15);
		}
		qFatal("Print: print dialog never appeared");
	});
}

bool waitFile(const QString &path, int timeoutMs)
{
	for (int i = 0; i < timeoutMs / 20; ++i)
	{
		QCoreApplication::processEvents();
		if (QFile::exists(path))
			return true;
		QThread::msleep(20);
	}
	return QFile::exists(path);
}

void verify()
{
	auto *window = qobject_cast<QMainWindow *>(QApplication::activeWindow());
	if (!window)
		for (auto *candidate : QApplication::topLevelWidgets())
			if ((window = qobject_cast<QMainWindow *>(candidate)))
				break;
	if (!window)
		qFatal("Print: no main window");
	auto *page = editor(*window);

	// 1. Whole document: cyrillic/UTF-8, empty lines, wrapped long lines, several pages.
	QByteArray text;
	text += QByteArray("Первая строка с кириллицей\n") + "\n" + "latin second line\n";
	for (int i = 0; i < 120; ++i)
		text += QByteArray("строка номер ") + QByteArray::number(i + 4) + QByteArray(" тело документа\n");
	QByteArray longLine = QByteArray("Очень длинная строка ");
	for (int i = 0; i < 40; ++i)
		longLine += QByteArray::number(i) + QByteArray("сегмент ");
	text += longLine + "\n" + QByteArray("последняя строка");
	reset(*page, text);
	check(page->send(SCI_GETMODIFY) == 0, "fixture starts unmodified");

	const QString wholePdf = QDir::current().absoluteFilePath(QStringLiteral("whole.pdf"));
	QFile::remove(wholePdf);
	automateDialog(true, wholePdf);
	command(*window, IDM_FILE_PRINT);
	check(waitFile(wholePdf, 8000), "pdf physically created through the real print dialog");
	const int pages = pdfPages(wholePdf);
	check(pages >= 2, "long document physically paginates into several pages");
	const QString out = pdfText(wholePdf);
	check(out.contains(QString::fromUtf8("Первая строка с кириллицей")), "cyrillic first line physically in pdf");
	check(out.contains(QStringLiteral("latin second line")), "latin line physically in pdf");
	check(out.contains(QString::fromUtf8("строка номер 50")), "middle line physically in pdf");
	check(out.contains(QString::fromUtf8("последняя строка")), "final unterminated line physically in pdf");
	check(out.contains(QString::fromUtf8("сегмент")), "wrapped long line content physically in pdf");
	check(contents(*page).startsWith(QByteArray("Первая строка")), "document bytes untouched by printing");
	check(page->send(SCI_GETMODIFY) == 0, "modified state untouched by printing");
	check(page->send(SCI_CANUNDO) == 0, "undo buffer untouched by printing");
	check(page->send(SCI_GETSELECTIONSTART) == page->send(SCI_GETSELECTIONEND), "selection untouched by printing");

	// 2. Cancel: nothing is sent anywhere, no output file appears.
	const QString cancelPdf = QDir::current().absoluteFilePath(QStringLiteral("cancelled.pdf"));
	QFile::remove(cancelPdf);
	automateDialog(false, cancelPdf);
	command(*window, IDM_FILE_PRINT);
	QThread::msleep(200);
	QCoreApplication::processEvents();
	check(!QFile::exists(cancelPdf), "cancelled print creates no output file");
	check(contents(*page).startsWith(QByteArray("Первая строка")), "document intact after cancel");

	// 3. Print Now: never opens a dialog; without a default printer nothing prints.
	reset(*page, QByteArray("print now документ\nвторая строка\n"));
	bool dialogSeen = false;
	QTimer::singleShot(500, [&dialogSeen] {
		for (QWidget *top : QApplication::topLevelWidgets())
			if (qobject_cast<QPrintDialog *>(top) && !top->isHidden())
				dialogSeen = true;
	});
	command(*window, IDM_FILE_PRINTNOW);
	for (int i = 0; i < 40; ++i)
	{
		QCoreApplication::processEvents();
		QThread::msleep(20);
	}
	check(!dialogSeen, "print now opens no dialog");
	check(!QFile::exists(QDir::current().absoluteFilePath(QStringLiteral("print.pdf"))), "print now without printer writes no fallback file");
	check(contents(*page).startsWith("print now"), "document intact after print now");
	check(page->send(SCI_GETMODIFY) == 0, "print now leaves modify state alone");

	// 4. Page setup persistence: an accepted print stores the layout in the ini.
	const QString ini = QSettings(QSettings::IniFormat, QSettings::UserScope,
		QStringLiteral("notepad-plus-plus"), QStringLiteral("linux-preview")).fileName();
	check(QFile::exists(ini), "isolated settings ini exists");
	QSettings reader(ini, QSettings::IniFormat);
	reader.beginGroup(QStringLiteral("PrintPage"));
	check(reader.contains(QStringLiteral("orientation")), "page orientation persisted after print");
	check(reader.contains(QStringLiteral("marginLeft")), "page margins persisted after print");
	reader.endGroup();

	// Clean modified state so the window closes without prompting.
	page->send(SCI_CLEARALL);
	page->send(SCI_EMPTYUNDOBUFFER);
	page->send(SCI_SETSAVEPOINT);
	QApplication::processEvents();

	printf("PASS print commands through the real menu and print dialog: physical pdf output with cyrillic, wrapping and pagination, cancel sends nothing, print now dialogless, page layout persisted, document/undo/selection untouched\n");
	qApp->quit();
}
void schedule() { QTimer::singleShot(2500, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
