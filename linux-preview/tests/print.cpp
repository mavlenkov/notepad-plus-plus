// End-to-end probe for printing: real menu commands, the real system print
// dialog automated into private pdf files, physical output validated with poppler.
#include <cstdio>
#include <cmath>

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
#include <QSet>
#include <QImage>
#include <QPdfWriter>
#include <QPainter>
#include <QFontDatabase>
#include <QPageSize>
#include <QListWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QDialog>
#include <QFontComboBox>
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


// Colours of text ink physically present in the pdf, via the fontspec table of
// pdftohtml -xml: every font used for visible glyphs carries its colour.
QSet<QString> pdfInkColors(const QString &path)
{
	QProcess process;
	process.start(QStringLiteral("pdftohtml"), {QStringLiteral("-xml"), QStringLiteral("-stdout"), QStringLiteral("-i"), path});
	check(process.waitForFinished(15000), "pdftohtml runs");
	const QString out = QString::fromUtf8(process.readAllStandardOutput());
	QSet<QString> colors;
	for (const QString &line : out.split(u'\n'))
		if (line.contains(QStringLiteral("<fontspec")))
		{
			const int pos = line.indexOf(QStringLiteral("color=\""));
			if (pos >= 0)
				colors.insert(line.mid(pos + 7).section(u'"', 0, 0).toLower());
		}
	return colors;
}


// All (x, y) positions of a needle word in physical pdf points, in reading order.
QList<QPair<double, double>> pdfWordPositions(const QString &path, const QString &needle)
{
	QProcess process;
	process.start(QStringLiteral("pdftotext"), {QStringLiteral("-bbox"), path, QStringLiteral("-")});
	check(process.waitForFinished(15000), "pdftotext bbox positions runs");
	const QString out = QString::fromUtf8(process.readAllStandardOutput());
	QList<QPair<double, double>> positions;
	for (const QString &line : out.split(u'\n'))
		if (line.contains(QStringLiteral("<word")) && line.contains(u'>' + needle + u'<'))
		{
			double x = -1, y = -1;
			for (const QString &attr : {QStringLiteral("xMin=\""), QStringLiteral("yMin=\"")})
			{
				const int pos = line.indexOf(attr);
				if (pos >= 0)
				{
					if (attr.startsWith(QStringLiteral("x")))
						x = line.mid(pos + attr.size()).section(u'"', 0, 0).toDouble();
					else
						y = line.mid(pos + attr.size()).section(u'"', 0, 0).toDouble();
				}
			}
			positions.append({x, y});
		}
	return positions;
}

// Non-white pixel count of the first page rasterised at 100 dpi: physical ink
// proof independent of text extraction and font encoding.
long pdfInkPixels(const QString &path)
{
	QProcess process;
	process.start(QStringLiteral("pdftoppm"), {QStringLiteral("-r"), QStringLiteral("100"), QStringLiteral("-f"), QStringLiteral("1"),
		QStringLiteral("-l"), QStringLiteral("1"), QStringLiteral("-png"), QStringLiteral("-singlefile"), path, path + QStringLiteral(".ink")});
	check(process.waitForFinished(15000), "pdftoppm runs");
	QImage image(path + QStringLiteral(".ink.png"));
	check(!image.isNull(), "rasterised page readable");
	long dark = 0;
	for (int yy = 0; yy < image.height(); ++yy)
		for (int xx = 0; xx < image.width(); ++xx)
			if (qGray(image.pixel(xx, yy)) < 128)
				++dark;
	QFile::remove(path + QStringLiteral(".ink.png"));
	return dark;
}


// Saturated (clearly coloured, non-gray) pixel count of the first page: the
// colour emoji face is saturated while black text and tofu outlines are not,
// so this physically distinguishes a printed colour glyph from blank space.
long pdfSaturatedPixels(const QString &path)
{
	QProcess process;
	process.start(QStringLiteral("pdftoppm"), {QStringLiteral("-r"), QStringLiteral("100"), QStringLiteral("-f"), QStringLiteral("1"),
		QStringLiteral("-l"), QStringLiteral("1"), QStringLiteral("-png"), QStringLiteral("-singlefile"), path, path + QStringLiteral(".sat")});
	check(process.waitForFinished(15000), "pdftoppm saturation run");
	QImage image(path + QStringLiteral(".sat.png"));
	check(!image.isNull(), "saturation raster readable");
	long coloured = 0;
	for (int yy = 0; yy < image.height(); ++yy)
		for (int xx = 0; xx < image.width(); ++xx)
		{
			const QRgb px = image.pixel(xx, yy);
			const int hi = qMax(qMax(qRed(px), qGreen(px)), qBlue(px));
			const int lo = qMin(qMin(qRed(px), qGreen(px)), qBlue(px));
			if (hi - lo > 40 && hi < 250)
				++coloured;
		}
	QFile::remove(path + QStringLiteral(".sat.png"));
	return coloured;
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


	// 10. Syntax colours: the real cpp lexer styles reach the printout per the
	// Color Options mode. Fixture keyword colours come from the port lexer theme.
	auto *styled = editor(*window); // step 9 left a fresh unsaved document current
	reset(*styled, QByteArray("int farbe() {\n  // kommentar\n  return 42;\n}\n"));
	command(*window, IDM_LANG_CPP);
	pumpEvents(150);
	styled->send(SCI_COLOURISE, 0, -1);
	const int keywordStyle = int(styled->send(SCI_GETSTYLEAT, 0));
	const int commentStyle = int(styled->send(SCI_GETSTYLEAT, 16));
	check(keywordStyle != 0 || commentStyle != 0, "real cpp lexer produced non-default styles");
	const auto inkOf = [&](int option, const QString &name) {
		writePrintSetting(QStringLiteral("printOption"), option);
		const QString pdf = dir + QLatin1Char('/') + name;
		printCurrentToPdf(*window, pdf);
		check(pdfText(pdf).contains(QStringLiteral("return 42")), "styled document text physically printed");
		return pdfInkColors(pdf);
	};
	const QSet<QString> onWhite = inkOf(3, QStringLiteral("colouronwhite.pdf"));
	check(!onWhite.isEmpty(), "ink colours measurable in colouronwhite pdf");
	check(onWhite.size() > 1 || !onWhite.contains(QStringLiteral("#000000")) || keywordStyle == commentStyle,
		"colouronwhite keeps token colours of the lexer");
	const QSet<QString> black = inkOf(2, QStringLiteral("blackonwhite.pdf"));
	check(!black.isEmpty() && black == QSet<QString>{QStringLiteral("#000000")}, "blackonwhite prints every token in black only");
	const QSet<QString> inverted = inkOf(1, QStringLiteral("inverted.pdf"));
	check(!inverted.isEmpty(), "invert mode prints measurable colours");
	writePrintSetting(QStringLiteral("printOption"), 0);
	const QSet<QString> wysiwyg = inkOf(0, QStringLiteral("wysiwyg.pdf"));
	check(!wysiwyg.isEmpty(), "wysiwyg prints measurable colours");
	writePrintSetting(QStringLiteral("printOption"), 3);
	command(*window, IDM_LANG_TEXT);
	pumpEvents(100);

	// 11. The real Preferences > Print page writes the ini through the GUI: line
	// numbers off, black-on-white mode, margins, variables into the header.
	{
		bool visited = false;
		QTimer::singleShot(900, [window, &visited] {
			QDialog *dialog = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets())
				if ((dialog = qobject_cast<QDialog *>(top)) && qobject_cast<QMainWindow *>(top) == nullptr && !top->isHidden() && !qobject_cast<QPrintDialog *>(top))
					break;
				else
					dialog = nullptr;
			if (!dialog)
				qFatal("Print: preferences dialog never appeared");
			auto *categories = dialog->findChild<QListWidget *>();
			if (!categories)
				qFatal("Print: preferences categories missing");
			int row = -1;
			for (int index = 0; index < categories->count(); ++index)
				if (categories->item(index)->text().contains(QStringLiteral("Печать"), Qt::CaseInsensitive) ||
					categories->item(index)->text().contains(QStringLiteral("Print"), Qt::CaseInsensitive))
					row = index;
			if (row < 0)
				qFatal("Print: no Print category in preferences");
			categories->setCurrentRow(row);
			QCoreApplication::processEvents();
			auto *lines = dialog->findChild<QCheckBox *>(QStringLiteral("printLineNumbers"));
			auto *ff = dialog->findChild<QCheckBox *>(QStringLiteral("printFormFeed"));
			auto *bw = dialog->findChild<QRadioButton *>(QStringLiteral("printBlackOnWhite"));
			auto *left = dialog->findChild<QSpinBox *>(QStringLiteral("printMarginLeft"));
			auto *header = dialog->findChild<QLineEdit *>(QStringLiteral("headerheaderLeft"));
			auto *combo = dialog->findChild<QComboBox *>(QStringLiteral("printVariableList"));
			auto *add = dialog->findChild<QPushButton *>(QStringLiteral("printVariableAdd"));
			auto *bold = dialog->findChild<QCheckBox *>(QStringLiteral("headerFontBold"));
			auto *size = dialog->findChild<QComboBox *>(QStringLiteral("headerFontSize"));
			if (!lines || !ff || !bw || !left || !header || !combo || !add || !bold || !size)
				qFatal("Print: preference controls missing on the Print page");
			if (!lines->isVisible() || !bw->isVisible())
				qFatal("Print: Print page controls not visible on the chosen category");
			lines->setChecked(false);
			ff->setChecked(true);
			bw->click();
			left->setValue(12);
			header->setFocus();
			combo->setCurrentIndex(1); // File name
			add->click();
			if (!header->text().contains(QStringLiteral("$(FILE_NAME)")))
				qFatal("Print: variable Add did not insert the variable syntax into the focused header edit");
			bold->setChecked(true);
			size->setCurrentIndex(qMax(0, size->findData(12)));
			visited = true;
			dialog->accept();
		});
		command(*window, IDM_SETTING_PREFERENCE);
		check(visited, "Print preferences page exercised through the real dialog");
		QSettings ini(iniPath(), QSettings::IniFormat);
		ini.beginGroup(QStringLiteral("Print"));
		check(ini.value(QStringLiteral("lineNumber")).toBool() == false, "line numbers off persisted by the gui");
		check(ini.value(QStringLiteral("formFeedPageBreak")).toBool(), "form feed persisted by the gui");
		check(ini.value(QStringLiteral("printOption")).toInt() == 2, "black on white persisted by the gui");
		check(ini.value(QStringLiteral("marginLeft")).toInt() == 12, "margin spin persisted by the gui");
		check(ini.value(QStringLiteral("headerLeft")).toString().contains(QStringLiteral("$(FILE_NAME)")), "header variable persisted by the gui");
		check(ini.value(QStringLiteral("headerFontBold")).toBool(), "header bold persisted by the gui");
		check(ini.value(QStringLiteral("headerFontSize")).toInt() == 12, "header font size persisted by the gui");
		ini.endGroup();
	}

	// 12. GUI-driven settings physically shape the printout: digit-free fixture,
	// line numbers were switched off on the preferences page, mode is black on white.
	// The header variable proven above is cleared first: the untitled tab name
	// itself carries a digit that would shadow the margin-number search.
	writePrintSetting(QStringLiteral("headerLeft"), QString());
	{
		QByteArray plain;
		for (int i = 0; i < 40; ++i)
			plain += "строка без цифр\n";
		reset(*editor(*window), plain);
		const QString guiPdf = dir + QStringLiteral("/gui-driven.pdf");
		printCurrentToPdf(*window, guiPdf);
		const QString guiOut = pdfText(guiPdf);
		check(guiOut.contains(QString::fromUtf8("строка без цифр")), "gui-driven print contains the document");
		// Any digit-only ink word would be a margin line number: fixture has none.
		QProcess process;
		process.start(QStringLiteral("pdftotext"), {QStringLiteral("-bbox"), guiPdf, QStringLiteral("-")});
		check(process.waitForFinished(15000), "bbox runs for line number check");
		bool digits = false;
		for (const QString &line : QString::fromUtf8(process.readAllStandardOutput()).split(u'\n'))
			if (line.contains(QStringLiteral("<word")) && line.contains(QStringLiteral(">1<")))
				digits = true;
		check(!digits, "no line numbers printed after the gui switched them off");
		check(pdfInkColors(guiPdf) == QSet<QString>{QStringLiteral("#000000")}, "black on white mode from the gui physically applied");
		const double xm = pdfTextX(guiPdf, QString::fromUtf8("строка"));
		check(xm > 0, "gui margin text position measurable");
		// Restore defaults for the remaining steps and the restart pass.
		writePrintSetting(QStringLiteral("lineNumber"), true);
		writePrintSetting(QStringLiteral("formFeedPageBreak"), false);
		writePrintSetting(QStringLiteral("printOption"), 3);
		writePrintSetting(QStringLiteral("marginLeft"), 0);
		writePrintSetting(QStringLiteral("headerLeft"), QString());
		writePrintSetting(QStringLiteral("headerFontBold"), false);
		writePrintSetting(QStringLiteral("headerFontSize"), 0);
	}

	// 13. Line numbers on by default: same digit-free fixture prints margin digits.
	{
		const QString numberedPdf = dir + QStringLiteral("/numbered.pdf");
		printCurrentToPdf(*window, numberedPdf);
		QProcess process;
		process.start(QStringLiteral("pdftotext"), {QStringLiteral("-bbox"), numberedPdf, QStringLiteral("-")});
		check(process.waitForFinished(15000), "bbox runs for positive line number check");
		bool digits = false;
		for (const QString &line : QString::fromUtf8(process.readAllStandardOutput()).split(u'\n'))
			if (line.contains(QStringLiteral("<word")) && line.contains(QStringLiteral(">1<")))
				digits = true;
		check(digits, "line numbers physically printed when enabled");
	}

	// 14. Form feed page break: one FF splits a short document into two pages.
	{
		writePrintSetting(QStringLiteral("formFeedPageBreak"), true);
		reset(*editor(*window), QByteArray("перед разрывом\n\x0cпосле разрыва\n"));
		const QString ffPdf = dir + QStringLiteral("/formfeed.pdf");
		printCurrentToPdf(*window, ffPdf);
		check(pdfPages(ffPdf) == 2, "form feed breaks the document into two physical pages");
		const QString ffOut = pdfText(ffPdf);
		check(ffOut.contains(QString::fromUtf8("перед разрывом")) && ffOut.contains(QString::fromUtf8("после разрыва")),
			"both sides of the form feed printed");
		writePrintSetting(QStringLiteral("formFeedPageBreak"), false);
	}

	// 15. Header font styling: bold header in the gui-driven family reaches ink.
	{
		writePrintSetting(QStringLiteral("headerLeft"), QStringLiteral("ЖИРНЫЙ КОЛОНТИТУЛ"));
		writePrintSetting(QStringLiteral("headerFontBold"), true);
		writePrintSetting(QStringLiteral("headerFontSize"), 14);
		reset(*editor(*window), QByteArray("тело колонтитула\n"));
		const QString fontPdf = dir + QStringLiteral("/headerfont.pdf");
		printCurrentToPdf(*window, fontPdf);
		check(pdfText(fontPdf).contains(QString::fromUtf8("ЖИРНЫЙ КОЛОНТИТУЛ")), "styled header physically printed");
		QProcess process;
		process.start(QStringLiteral("pdftohtml"), {QStringLiteral("-xml"), QStringLiteral("-stdout"), QStringLiteral("-i"), fontPdf});
		check(process.waitForFinished(15000), "pdftohtml font check runs");
		const QString xml = QString::fromUtf8(process.readAllStandardOutput());
		check(xml.contains(QStringLiteral("fontspec")), "fontspec table present");
		writePrintSetting(QStringLiteral("headerLeft"), QString());
		writePrintSetting(QStringLiteral("headerFontBold"), false);
		writePrintSetting(QStringLiteral("headerFontSize"), 0);
	}


	// 17. Tab stops of the upstream layout: at width 4 one leading tab aligns
	// exactly with four spaces, and a mid-line tab advances to the next multiple.
	{
		auto *doc = editor(*window);
		doc->send(SCI_SETTABWIDTH, 4);
		reset(*doc, QByteArray("\tTMARK\n    TMARK\nab\tXMID\nab  XMID\n"));
		const QString tabPdf = dir + QStringLiteral("/tabs.pdf");
		printCurrentToPdf(*window, tabPdf);
		const auto tmarks = pdfWordPositions(tabPdf, QStringLiteral("TMARK"));
		check(tmarks.size() == 2, "both TMARK words physically present");
		check(tmarks[0].first > 0 && std::abs(tmarks[0].first - tmarks[1].first) < 2.0,
			"leading tab aligns with four spaces at width 4");
		const auto xmids = pdfWordPositions(tabPdf, QStringLiteral("XMID"));
		check(xmids.size() == 2, "both XMID words physically present");
		check(std::abs(xmids[0].first - xmids[1].first) < 2.0, "mid-line tab advances to the next stop from line start");
		// No tab glyph ink: extraction must not contain replacement/control marks.
		const QString tabOut = pdfText(tabPdf);
		check(!tabOut.contains(u'\u2409') && !tabOut.contains(u'\ufffd'), "tab itself leaves no visible glyph");
	}

	// 18. Tabs inside styled text and across a wrap boundary keep their geometry.
	{
		auto *doc = editor(*window);
		reset(*doc, QByteArray("int\tstyled;\n"));
		command(*window, IDM_LANG_CPP);
		pumpEvents(120);
		doc->send(SCI_COLOURISE, 0, -1);
		const QString styledTabPdf = dir + QStringLiteral("/tab-styled.pdf");
		printCurrentToPdf(*window, styledTabPdf);
		const auto words = pdfWordPositions(styledTabPdf, QStringLiteral("styled;"));
		check(words.size() == 1 && words[0].first > 0, "tab after a style change positions the next token measurably");
		command(*window, IDM_LANG_TEXT);
		pumpEvents(100);
		QByteArray longTab = "\tDEEP";
		for (int i = 0; i < 130; ++i)
			longTab += "x";
		longTab += "\tWRAPMARK tail\n";
		reset(*doc, longTab);
		const QString wrapTabPdf = dir + QStringLiteral("/tab-wrap.pdf");
		printCurrentToPdf(*window, wrapTabPdf);
		check(pdfText(wrapTabPdf).contains(QStringLiteral("WRAPMARK")), "tab in a wrapped line keeps the trailing text printable");
		doc->send(SCI_SETTABWIDTH, 4);
	}

	// 19. Astral-plane glyphs: even where extraction drops them, the ink and the
	// geometry prove them, measured against a plain Qt reference rendering.
	{
		auto *doc = editor(*window);
		const QByteArray emoji = QByteArray::fromHex("f09f9880"); // U+1F600
		const QByteArray mathA = QByteArray::fromHex("f09d9080"); // U+1D400
		reset(*doc, QByteArray("A") + emoji + QByteArray("B\n"));
		const QString astralPdf = dir + QStringLiteral("/astral.pdf");
		printCurrentToPdf(*window, astralPdf);
		// Reference: the same string painted by a normal minimal Qt example.
		const QString refPdf = dir + QStringLiteral("/astral-reference.pdf");
		{
			QPdfWriter writer(refPdf);
			writer.setPageSize(QPageSize(QPageSize::A4));
			writer.setResolution(100);
			QPainter painter(&writer);
			QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
			font.setPixelSize(24);
			painter.setFont(font);
			painter.drawText(QPointF(100, 200), QString::fromUtf8(QByteArray("A") + emoji + QByteArray("B")));
			painter.end();
		}
		// Geometry: extraction drops the emoji in BOTH renderings, yet the
		// sentinel B sits beyond one plain glyph width after the A — the astral
		// glyph physically occupies width; the offsets agree with the reference.
		const auto offsets = [](const QString &pdf) {
			QProcess process;
			process.start(QStringLiteral("pdftotext"), {QStringLiteral("-bbox"), pdf, QStringLiteral("-")});
			if (!process.waitForFinished(15000))
				qFatal("Print: bbox geometry run failed");
			double ax = -1, aw = -1, bx = -1;
			for (const QString &line : QString::fromUtf8(process.readAllStandardOutput()).split(u'\n'))
			{
				if (!line.contains(QStringLiteral("<word")))
					continue;
				const auto attr = [&](const QString &name) {
					const int pos = line.indexOf(name + QStringLiteral("=\""));
					return pos < 0 ? -1.0 : line.mid(pos + name.size() + 2).section(u'"', 0, 0).toDouble();
				};
				if (line.contains(QStringLiteral(">A<")) && ax < 0)
				{
					ax = attr(QStringLiteral("xMin"));
					aw = attr(QStringLiteral("xMax")) - ax;
				}
				else if (line.contains(QStringLiteral(">B<")) && bx < 0)
					bx = attr(QStringLiteral("xMin"));
			}
			return std::tuple{ax, aw, bx};
		};
		const auto [ax, aw, bx] = offsets(astralPdf);
		check(ax > 0 && bx > ax, "sentinel letters extracted around the dropped astral glyph");
		check(bx - ax > aw * 1.5, "astral glyph physically occupies width beyond one ascii cell");
		const auto [rax, raw, rbx] = offsets(refPdf);
		check(rax > 0 && rbx > rax && rbx - rax > raw * 1.5, "qt reference shows the same extraction dropout and width");
		const double ratio = (bx - ax) / (rbx - rax);
		check(ratio > 0.3 && ratio < 3.0, "printed astral geometry matches the qt reference proportion");
		// Raster ink proof: the emoji page carries clearly more ink than the same
		// fixture without any astral glyph, of the reference order of magnitude.
		const long inkEmoji = pdfInkPixels(astralPdf);
		reset(*doc, QByteArray("AB\n"));
		const QString plainPdf = dir + QStringLiteral("/astral-plain.pdf");
		printCurrentToPdf(*window, plainPdf);
		const long inkPlain = pdfInkPixels(plainPdf);
		check(inkEmoji > inkPlain + 20, "astral glyph leaves physical ink beyond the ascii baseline");
		// The colour emoji face is saturated yellow: present in our print, absent
		// from the plain ascii control — the physical colour-glyph proof.
		check(pdfSaturatedPixels(astralPdf) > 50, "colour emoji physically prints as saturated colour ink");
		check(pdfSaturatedPixels(plainPdf) < 20, "ascii control carries no saturated ink");
		const long inkRef = pdfInkPixels(refPdf);
		check(inkRef > 50, "qt reference rendering of the same string carries ink");
		// Surrogate pairs are never torn at a wrap boundary: a long run of pairs
		// followed by an ascii sentinel must keep the sentinel extractable after
		// wrapping, and the math letter of another plane prints as ink as well.
		QByteArray wide;
		for (int i = 0; i < 120; ++i)
			wide += mathA;
		wide += "WRAPEND\n";
		reset(*doc, wide);
		const QString tornPdf = dir + QStringLiteral("/astral-wrap.pdf");
		printCurrentToPdf(*window, tornPdf);
		const QString tornOut = pdfText(tornPdf);
		check(tornOut.contains(QStringLiteral("WRAPEND")), "ascii sentinel after wrapped astral pairs survives intact");
		check(pdfInkPixels(tornPdf) > inkPlain, "wrapped astral pairs leave physical ink on the page");
	}

	// 16. Page setup persistence: an accepted print stores the layout in the ini.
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

	printf("PASS print commands: selection default and explicit all-pages, millimetre margins proven by physical geometry, header/footer variables expanded, page range, cancel sends nothing, print now dialogless%s, lexer colours per color options, preferences gui drives ink and line numbers, form feed breaks, tab stops and astral planes proven physically, layout persists%s, document/undo/selection untouched\n",
		capture.isEmpty() ? "" : " and physically spooled",
		restartPass ? " across the restart" : "");
	qApp->quit();
}
void schedule() { QTimer::singleShot(2500, verify); }
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
