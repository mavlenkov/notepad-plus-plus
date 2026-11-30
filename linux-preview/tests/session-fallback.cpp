#include "ScintillaEditBase.h"

#include <QApplication>
#include <QMainWindow>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>

namespace
{
void require(bool ok, const char *description)
{
	if (!ok)
		qFatal("Session fallback (%s): %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), description);
}

void click(QAbstractButton *button)
{
	require(button && button->isVisible() && button->isEnabled(), "expected visible and enabled dialog button");
	const auto display = qgetenv("DISPLAY");
	require(display.startsWith(':') && display.mid(1).split('.').first().toInt() > 0, "private X11 display required");
	const auto pos = button->mapTo(button->window(), button->rect().center());
	auto env = QProcessEnvironment::systemEnvironment();
	env.remove("LD_PRELOAD");
	QProcess mouse;
	mouse.setProcessEnvironment(env);
	mouse.start("xdotool", {"mousemove", "--window", QString::number(button->window()->winId()),
		QString::number(pos.x()), QString::number(pos.y()), "click", "1"});
	require(mouse.waitForFinished(5000) && mouse.exitCode() == 0, "send real pointer click");
}

void verifyEditor()
{
	require(!QApplication::activeModalWidget(), "unexpected dialog after startup");
	QMainWindow *main = nullptr;
	for (auto *widget : QApplication::topLevelWidgets())
		if (auto *window = qobject_cast<QMainWindow *>(widget))
			main = window;
	auto *tabs = main ? main->findChild<QTabWidget *>("mainDocumentTabs") : nullptr;
	require(tabs && tabs->count() == 1, "one restored named document");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	require(editor, "restored Scintilla page");
	const QByteArray content(reinterpret_cast<const char *>(editor->send(SCI_GETCHARACTERPOINTER)), editor->send(SCI_GETLENGTH));
	require(content == qgetenv("NPP_FALLBACK_EXPECT"), "recovered editor bytes");
	const auto addition = qgetenv("NPP_FALLBACK_ADD");
	if (!addition.isEmpty())
	{
		editor->send(SCI_GOTOPOS, editor->send(SCI_GETLENGTH));
		editor->sends(SCI_ADDTEXT, addition.size(), addition.constData());
		require(main->isWindowModified(), "edit was recorded by the real document");
	}
	const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
	if (stage == "fallback-use")
		return; // Python stops this process only after it sees the periodic snapshot on disk.
	if (stage == "fallback-open-only")
	{
		// Leave ample time for the one-second timer to fire before declining to save edits.
		QTimer::singleShot(1800, main, [main] {
			QTimer::singleShot(0, main, [] {
				auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
				require(box && box->windowTitle() == QStringLiteral("Сохранить изменения?"), "explicit discard prompt");
				for (auto *button : box->buttons())
					if (box->buttonRole(button) == QMessageBox::DestructiveRole)
					{
						click(button);
						return;
					}
				qFatal("Missing discard button");
			});
			require(main->close(), "only-open session closes after discarding temporary edits");
		});
		return;
	}
	QTimer::singleShot(0, main, [] { require(!QApplication::activeModalWidget(), "normal close needs no prompt"); });
	require(main->close(), "normal close saved editor snapshot");
}

void start()
{
	QTimer::singleShot(0, [] {
		const auto stage = qgetenv("NPP_SESSION_TEST_STAGE");
		if (stage != "fallback-open-only" && stage != "fallback-use")
		{
			verifyEditor();
			return;
		}
		auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		require(box && box->windowTitle() == QStringLiteral("Восстановление сессии"), "production recovery dialog");
		QAbstractButton *use = nullptr, *openOnly = nullptr;
		for (auto *button : box->buttons())
		{
			if (button->text() == QStringLiteral("Использовать восстановленную сессию"))
				use = button;
			if (button->text() == QStringLiteral("Только открыть"))
				openOnly = button;
		}
		require(use && openOnly && box->defaultButton() == openOnly && box->escapeButton() == openOnly,
			"both recovery decisions and safe default");
		QObject::connect(box, &QDialog::finished, qApp, [] { QTimer::singleShot(0, verifyEditor); });
		click(stage == "fallback-use" ? use : openOnly);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(start)
