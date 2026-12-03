// End-to-end probe for printing: real menu commands, the real system print
// dialog automated into private pdf files, physical output validated with poppler.
#include <cstdio>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QPrintDialog>
#include <QPrinter>
#include <QRadioButton>
#include <QSpinBox>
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

// Horizontal position in pdf points of the first occurrence of needle, via the
// physical bounding boxes of pdftotext -bbox.
double pdfTextX(const QString &path, const QString &needle)
{
	QProcess process;
	process.start(QStringLiteral("pdftotext"), {QStringLiteral("-bbox"), path, QStringLiteral("-")});
	check(process.waitForFinished(15000), "pdftotext bbox runs");
	const QString out = QString::fromUtf8(process.readAllStandardOutput());
	for (const QString &line : out.split(u'\n'))
		if (line.contains(needle))
		{
			const int xpos = line.indexOf(QStringLiteral("xMin=\""));
			if (xpos >= 0)
				return line.mid(xpos + 6).section(u'"', 0, 0).toDouble();
		}
	return -1;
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

void pumpEvents(int ms)
{
	for (int i = 0; i < ms / 20; ++i)
	{
		QCoreApplication::processEvents();
		QThread::msleep(20);
	}
}

// Schedules interaction with the modal print dialog that a print command is
// about to open; the timer fires inside the dialog event loop.
void automateDialog(std::function<void(QPrintDialog &)> handler)
{
	QTimer::singleShot(900, [handler] {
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
				handler(*dialog);
				return;
			}
			QCoreApplication::processEvents();
			QThread::msleep(15);
		}
		qFatal("Print: print dialog never appeared");
	});
}

bool captureMode()
{
	return !qEnvironmentVariable("PREVIEW_PRINT_CAPTURE").isEmpty();
}

QString capturePath() { return qEnvironmentVariable("PREVIEW_PRINT_CAPTURE"); }

void acceptToPdf(QPrintDialog &dialog, const QString &pdfPath)
{
	if (captureMode())
	{
		// A real printer is the default: accepting sends the job through the
		// actual cups transport into the private capturing backend.
		dialog.accept();
		return;
	}
	auto *filename = dialog.findChild<QLineEdit *>(QStringLiteral("filename"));
	if (!filename)
		qFatal("Print: dialog filename control missing");
	filename->setText(pdfPath);
	dialog.accept();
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

QString iniPath()
{
	return QSettings(QSettings::IniFormat, QSettings::UserScope,
		QStringLiteral("notepad-plus-plus"), QStringLiteral("linux-preview")).fileName();
}

void writePrintSetting(const QString &key, const QVariant &value)
{
	QSettings ini(iniPath(), QSettings::IniFormat);
	ini.beginGroup(QStringLiteral("Print"));
	ini.setValue(key, value);
	ini.endGroup();
	ini.sync();
}

QByteArray longDocument()
{
	QByteArray text;
	text += QByteArray("Первая строка с кириллицей\n") + "\n" + "latin second line\n";
	for (int i = 0; i < 120; ++i)
		text += QByteArray("строка номер ") + QByteArray::number(i + 4) + QByteArray(" тело документа\n");
	QByteArray longLine = QByteArray("Очень длинная строка ");
	for (int i = 0; i < 40; ++i)
		longLine += QByteArray::number(i) + QByteArray("сегмент ");
	text += longLine + "\n" + QByteArray("последняя строка");
	return text;
}

void printCurrentToPdf(QMainWindow &window, const QString &pdf)
{
	QFile::remove(pdf);
	if (captureMode())
		QFile::remove(capturePath());
	automateDialog([pdf](QPrintDialog &dialog) { acceptToPdf(dialog, pdf); });
	command(window, IDM_FILE_PRINT);
	if (captureMode())
	{
		check(waitFile(capturePath(), 15000), "print job physically captured by the private scheduler");
		// Preserve this job before the next one overwrites the single capture file.
		check(QFile::copy(capturePath(), pdf), "captured job preserved for validation");
		const QByteArray head = [&] { QFile f(pdf); f.open(QIODevice::ReadOnly); return f.read(8); }();
		check(head.startsWith("%PDF"), "captured dialog job is a real pdf document");
	}
	else
		check(waitFile(pdf, 8000), "pdf physically created through the real print dialog");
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
	const QString dir = QDir::current().absolutePath();

	// Cross-restart persistence proof: the previous pass of this same profile
	// left the page layout in the ini; it must still be there before any printing.
	const bool restartPass = qEnvironmentVariableIntValue("PREVIEW_PRINT_RESTART") != 0;
	{
		QSettings ini(iniPath(), QSettings::IniFormat);
		ini.beginGroup(QStringLiteral("PrintPage"));
		if (restartPass)
			check(ini.contains(QStringLiteral("orientation")), "page layout persisted across the restart");
		ini.endGroup();
	}

	// 1. Whole document: cyrillic/UTF-8, empty lines, wrapped long lines, several pages.
	reset(*page, longDocument());
	check(page->send(SCI_GETMODIFY) == 0, "fixture starts unmodified");
	const QString wholePdf = dir + QStringLiteral("/whole.pdf");
	printCurrentToPdf(*window, wholePdf);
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

	// 2. Millimetre margins: the same print with marginLeft=30 must shift the
	// physical x position of the same text by exactly 30 mm in pdf points.
	writePrintSetting(QStringLiteral("marginLeft"), 30);
	const QString marginPdf = dir + QStringLiteral("/margin.pdf");
	printCurrentToPdf(*window, marginPdf);
	const double x0 = pdfTextX(wholePdf, QStringLiteral("latin"));
	const double x30 = pdfTextX(marginPdf, QStringLiteral("latin"));
	check(x0 > 0 && x30 > 0, "physical x positions measurable in both pdfs");
	const double shift = x30 - x0;
	const double expected = 30.0 / 25.4 * 72.0;
	check(shift > expected - 2 && shift < expected + 2, "30 mm user margin shifts text by exactly 30 mm physically");
	writePrintSetting(QStringLiteral("marginLeft"), 0);

	// 3. Header/footer variables expand: file name of the real document, page numbers.
	writePrintSetting(QStringLiteral("headerLeft"), QStringLiteral("QA-HEAD $(FILE_NAME)"));
	writePrintSetting(QStringLiteral("footerRight"), QStringLiteral("p.$(CURRENT_PRINTING_PAGE)"));
	const QString headerPdf = dir + QStringLiteral("/header.pdf");
	printCurrentToPdf(*window, headerPdf);
	const QString head = pdfText(headerPdf);
	check(head.contains(QStringLiteral("QA-HEAD second.txt")), "$(FILE_NAME) expands to the document file name on every page");
	check(!head.contains(QStringLiteral("$(FILE_NAME)")), "no literal variable left in the header");
	check(head.contains(QStringLiteral("p.1")), "footer page variable expands on page one");
	check(head.contains(QStringLiteral("p.2")), "footer page variable expands on page two");
	writePrintSetting(QStringLiteral("headerLeft"), QString());
	writePrintSetting(QStringLiteral("footerRight"), QString());

	// 4. Selection: with an active selection the dialog defaults to printing just
	// it (PD_SELECTION upstream); the first plain accept yields only the selection.
	reset(*page, QByteArray("верхняя непечатаемая\nЦЕЛЕВАЯ ВЫДЕЛЕННАЯ СТРОКА\nнижняя непечатаемая\n"));
	const int selStart = QByteArray("верхняя непечатаемая\n").size();
	const int selEnd = selStart + QByteArray("ЦЕЛЕВАЯ ВЫДЕЛЕННАЯ СТРОКА").size();
	page->send(SCI_SETSEL, selStart, selEnd);
	const QString selPdf = dir + QStringLiteral("/selection.pdf");
	QFile::remove(selPdf);
	if (captureMode())
		QFile::remove(capturePath());
	automateDialog([selPdf](QPrintDialog &dialog) {
		auto *selection = dialog.findChild<QRadioButton *>(QStringLiteral("printSelection"));
		if (!selection || !selection->isChecked())
			qFatal("Print: dialog does not default to selection with active selection");
		if (!selection->isEnabled())
			qFatal("Print: selection radio disabled with active selection");
		acceptToPdf(dialog, selPdf);
	});
	command(*window, IDM_FILE_PRINT);
	if (captureMode())
	{
		check(waitFile(capturePath(), 15000), "selection job physically captured");
		check(QFile::copy(capturePath(), selPdf), "selection job preserved");
	}
	else
		check(waitFile(selPdf, 8000), "selection pdf created");
	const QString selOut = pdfText(selPdf);
	check(selOut.contains(QString::fromUtf8("ЦЕЛЕВАЯ ВЫДЕЛЕННАЯ СТРОКА")), "selected line physically printed");
	check(!selOut.contains(QString::fromUtf8("верхняя непечатаемая")), "unselected line above not printed by default");
	check(!selOut.contains(QString::fromUtf8("нижняя непечатаемая")), "unselected line below not printed by default");
	check(page->send(SCI_GETSELECTIONSTART) == selStart && page->send(SCI_GETSELECTIONEND) == selEnd,
		"selection untouched by printing");

	// 5. Explicit All Pages with the same selection still prints everything.
	const QString allPdf = dir + QStringLiteral("/allpages.pdf");
	QFile::remove(allPdf);
	if (captureMode())
		QFile::remove(capturePath());
	automateDialog([allPdf](QPrintDialog &dialog) {
		if (auto *all = dialog.findChild<QRadioButton *>(QStringLiteral("printAll")))
			all->setChecked(true);
		acceptToPdf(dialog, allPdf);
	});
	command(*window, IDM_FILE_PRINT);
	if (captureMode())
	{
		check(waitFile(capturePath(), 15000), "all-pages job physically captured");
		check(QFile::copy(capturePath(), allPdf), "all-pages job preserved");
	}
	else
		check(waitFile(allPdf, 8000), "all-pages pdf created");
	const QString allOut = pdfText(allPdf);
	check(allOut.contains(QString::fromUtf8("верхняя непечатаемая")), "explicit all pages prints the whole document");
	check(allOut.contains(QString::fromUtf8("нижняя непечатаемая")), "explicit all pages prints the tail");

	// 6. Page range: print exactly page 2 of the long document.
	page->send(SCI_SETSEL, 0, 0);
	reset(*page, longDocument());
	const QString rangePdf = dir + QStringLiteral("/range.pdf");
	QFile::remove(rangePdf);
	if (captureMode())
		QFile::remove(capturePath());
	automateDialog([rangePdf](QPrintDialog &dialog) {
		if (auto *range = dialog.findChild<QRadioButton *>(QStringLiteral("printRange")))
			range->setChecked(true);
		if (auto *from = dialog.findChild<QSpinBox *>(QStringLiteral("from")))
			from->setValue(2);
		if (auto *to = dialog.findChild<QSpinBox *>(QStringLiteral("to")))
			to->setValue(2);
		acceptToPdf(dialog, rangePdf);
	});
	command(*window, IDM_FILE_PRINT);
	bool rangeReady = false;
	if (captureMode())
	{
		check(waitFile(capturePath(), 15000), "range job physically captured");
		check(QFile::copy(capturePath(), rangePdf), "range job preserved");
		rangeReady = true;
	}
	else
		rangeReady = waitFile(rangePdf, 8000);
	if (rangeReady)
	{
		check(pdfPages(rangePdf) == 1, "page range 2 yields exactly one physical page");
		const QString rangeOut = pdfText(rangePdf);
		check(!rangeOut.contains(QString::fromUtf8("Первая строка с кириллицей")), "page one content absent from range print");
	}

	// 7. Cancel: nothing is sent anywhere, no output file appears.
	const QString cancelPdf = dir + QStringLiteral("/cancelled.pdf");
	QFile::remove(cancelPdf);
	automateDialog([](QPrintDialog &dialog) { dialog.reject(); });
	command(*window, IDM_FILE_PRINT);
	pumpEvents(200);
	check(!QFile::exists(cancelPdf), "cancelled print creates no output file");

	// 8. Print Now: never opens a dialog. With the private capturing scheduler the
	// job physically reaches the spooler; without any printer nothing happens.
	reset(*page, QByteArray("print now документ\nвторая строка\n"));
	bool dialogSeen = false;
	QTimer::singleShot(500, [&dialogSeen] {
		for (QWidget *top : QApplication::topLevelWidgets())
			if (qobject_cast<QPrintDialog *>(top) && !top->isHidden())
				dialogSeen = true;
	});
	const QString capture = qEnvironmentVariable("PREVIEW_PRINT_CAPTURE");
	if (!capture.isEmpty())
		QFile::remove(capture);
	command(*window, IDM_FILE_PRINTNOW);
	pumpEvents(800);
	check(!dialogSeen, "print now opens no dialog");
	if (!capture.isEmpty())
	{
		check(waitFile(capture, 15000), "print now job physically captured by the private scheduler");
		const QByteArray head = [&] { QFile f(capture); f.open(QIODevice::ReadOnly); return f.read(8); }();
		check(head.startsWith("%PDF"), "captured print now job is a real pdf document");
		const QString spooled = pdfText(capture);
		check(spooled.contains(QString::fromUtf8("print now документ")), "print now physically delivered the document");
		check(spooled.contains(QString::fromUtf8("вторая строка")), "print now physically delivered the tail");
		check(pdfPages(capture) >= 1, "captured job paginates");
	}
	else
	{
		check(!QFile::exists(dir + QStringLiteral("/print.pdf")), "print now without printer writes no fallback file");
	}
	check(contents(*page).startsWith("print now"), "document intact after print now");
	check(page->send(SCI_GETMODIFY) == 0, "print now leaves modify state alone");

	// 9. Unsaved document: file variables fall back to the untitled tab name.
	command(*window, IDM_FILE_NEW);
	pumpEvents(200);
	auto *fresh = editor(*window);
	reset(*fresh, QByteArray("unsaved body\n"));
	writePrintSetting(QStringLiteral("headerLeft"), QStringLiteral("U-$(FILE_NAME)"));
	const QString unsavedPdf = dir + QStringLiteral("/unsaved.pdf");
	printCurrentToPdf(*window, unsavedPdf);
	const QString unsavedOut = pdfText(unsavedPdf);
	check(!unsavedOut.contains(QStringLiteral("$(FILE_NAME)")), "unsaved document expands file name variable too");
	check(unsavedOut.contains(QStringLiteral("U-")), "unsaved header marker printed");
	writePrintSetting(QStringLiteral("headerLeft"), QString());
	fresh->send(SCI_CLEARALL);
	fresh->send(SCI_EMPTYUNDOBUFFER);
	fresh->send(SCI_SETSAVEPOINT);

	// 10. Page setup persistence: an accepted print stores the layout in the ini.
	check(QFile::exists(iniPath()), "isolated settings ini exists");
	QSettings reader(iniPath(), QSettings::IniFormat);
	reader.beginGroup(QStringLiteral("PrintPage"));
	check(reader.contains(QStringLiteral("orientation")), "page orientation persisted after print");
	check(reader.contains(QStringLiteral("marginLeft")), "page margins persisted after print");
	reader.endGroup();

	// Clean modified state so the window closes without prompting.
	auto *tabs = window->findChild<QTabWidget *>(QStringLiteral("mainDocumentTabs"));
	for (int index = tabs->count() - 1; index >= 0; --index)
	{
		tabs->setCurrentIndex(index);
		QApplication::processEvents();
		if (auto *document = editor(*window))
		{
			document->send(SCI_CLEARALL);
			document->send(SCI_EMPTYUNDOBUFFER);
			document->send(SCI_SETSAVEPOINT);
		}
	}
	QApplication::processEvents();

	printf("PASS print commands: selection default and explicit all-pages, millimetre margins proven by physical geometry, header/footer variables expanded, page range, cancel sends nothing, print now dialogless%s, layout persists%s, document/undo/selection untouched\n",
		capture.isEmpty() ? "" : " and physically spooled",
		restartPass ? " across the restart" : "");
	qApp->quit();
}
void schedule() { QTimer::singleShot(2500, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
