#include "menuCmdID.h"
#include "ScintillaEditBase.h"
#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>
#include <cassert>
#include <cstdio>

namespace {
QByteArray read(const QString &path)
{
	QFile f(path);
	assert(f.open(QIODevice::ReadOnly));
	return f.readAll();
}

void verify()
{
	QMainWindow *window = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *main = qobject_cast<QMainWindow *>(widget))
			window = main;
	assert(window);
	auto *tabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	assert(tabs && tabs->count() == 2);
	auto command = [window](int id) {
		for (auto *a : window->findChildren<QAction *>())
			if (a->data().toInt() == id)
			{
				assert(a->isEnabled());
				a->trigger();
				return;
			}
		assert(false && "missing menu action");
	};
	auto *doc = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	auto text = [doc]() -> QByteArray {
		return {reinterpret_cast<const char *>(doc->send(SCI_GETCHARACTERPOINTER)), doc->send(SCI_GETLENGTH)};
	};
	const QByteArray utf8 = QString::fromUtf8("Я🌍\r\n").toUtf8();
	const QByteArray original = read("unicode.txt");
	assert(text() == utf8);
	doc->send(SCI_SETSEL, 0, 6);
	QTimer::singleShot(0, [] {
		auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		assert(dialog && dialog->windowTitle() == "Информация о Файле");
		const auto lines = dialog->text().split('\n');
		assert(lines.first().endsWith("/unicode.txt"));
		assert(lines.contains("Символов (без окончания строки) :  2"));
		assert(lines.contains("Слов :  1") && lines.contains("Строк :  2") && lines.contains("Длина :  8"));
		assert(lines.contains("2 выделенных символов (6 байт) в 1 диапазоне(ах)"));
		dialog->accept();
	});
	command(IDM_VIEW_SUMMARY);
	assert(doc->send(SCI_GETANCHOR) == 0 && doc->send(SCI_GETCURRENTPOS) == 6 && !window->isWindowModified());
	command(IDM_FORMAT_CONV2_UTF_16BE);
	assert(window->isWindowModified());
	QTimer::singleShot(0, [] {
		auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
		assert(dialog);
		dialog->selectFile(QDir::current().filePath("copy.txt"));
		QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
	});
	command(IDM_FILE_SAVECOPYAS);
	const auto be = QByteArray::fromHex("feff042fd83cdf0d000d000a");
	assert(read("copy.txt") == be && read("unicode.txt") == original);
	assert(window->isWindowModified() && window->windowFilePath().endsWith("unicode.txt"));
	command(IDM_FILE_SAVE);
	assert(!window->isWindowModified() && read("unicode.txt") == be);
	command(IDM_FORMAT_CONV2_UTF_8);
	command(IDM_FILE_SAVE);
	assert(read("unicode.txt") == QByteArray::fromHex("efbbbf") + utf8);
	command(IDM_FORMAT_CONV2_AS_UTF_8);
	command(IDM_FILE_SAVE);
	assert(read("unicode.txt") == utf8);
	doc->sends(SCI_APPENDTEXT, 3, "abc");
	QTimer::singleShot(0, [] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		assert(box);
		box->done(QMessageBox::No);
	});
	command(IDM_FILE_RELOAD);
	assert(text() == utf8 + "abc" && window->isWindowModified());
	QTimer::singleShot(0, [] {
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		assert(box);
		box->button(QMessageBox::Yes)->click();
	});
	command(IDM_FILE_RELOAD);
	assert(text() == utf8 && !window->isWindowModified());
	command(IDM_FORMAT_TOUNIX);
	assert(doc->send(SCI_GETEOLMODE) == SC_EOL_LF && text() == QString::fromUtf8("Я🌍\n").toUtf8());
	doc->send(SCI_UNDO);
	assert(text() == utf8);
	command(IDM_VIEW_WRAP);
	assert(doc->send(SCI_GETWRAPMODE) == SC_WRAP_WORD);
	command(IDM_VIEW_ZOOMIN);
	const auto zoom = doc->send(SCI_GETZOOM);
	assert(zoom > 0);
	command(IDM_VIEW_TAB_PREV);
	auto *other = static_cast<ScintillaEditBase *>(tabs->currentWidget());
	assert(other != doc && other->send(SCI_GETWRAPMODE) == SC_WRAP_NONE && other->send(SCI_GETZOOM) == zoom);
	command(IDM_VIEW_ZOOMRESTORE);
	command(IDM_VIEW_TAB_NEXT);
	assert(tabs->currentWidget() == doc && doc->send(SCI_GETZOOM) == 0);
	command(IDM_FILE_CLOSEALL_TOLEFT);
	assert(tabs->count() == 1 && tabs->currentWidget() == doc);
	command(IDM_FILE_NEW);
	command(IDM_FILE_CLOSEALL_BUT_CURRENT);
	assert(tabs->count() == 1 && !window->isWindowModified());
	command(IDM_FILE_CLOSEALL);
	assert(tabs->count() == 1);
	std::puts("PASS UTF-16, conversion, save copy, reload, close to left, close others and close all");
	qApp->quit();
}

void schedule()
{
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	QTimer::singleShot(0, verify);
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
