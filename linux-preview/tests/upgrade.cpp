// Probe for the package upgrade path: seed a user setting with the old build,
// verify it plus session state and a crash-draft with the new build.
// Driven by NPP_SESSION_TEST_STAGE.
#include "ScintillaEditBase.h"
#include "menuCmdID.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QFile>
#include <QMainWindow>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>

namespace {

void require(bool ok, const char *message)
{
	if (!ok)
		qFatal("Upgrade stage %s: %s", qgetenv("NPP_SESSION_TEST_STAGE").constData(), message);
}

QByteArray text(const ScintillaEditBase &page)
{
	return {reinterpret_cast<const char *>(page.send(SCI_GETCHARACTERPOINTER)), page.send(SCI_GETLENGTH)};
}

QByteArray expectation()
{
	const auto path = qgetenv("NPP_EXPECT_EDITOR");
	require(!path.isEmpty(), "expectation variable set");
	QFile file(QString::fromUtf8(path));
	require(file.open(QIODevice::ReadOnly), "expectation file readable");
	return file.readAll();
}

void command(QMainWindow &window, int id)
{
	for (auto *action : window.findChildren<QAction *>())
		if (action->data().toInt() == id && action->isEnabled())
		{
			action->trigger();
			return;
		}
	qFatal("Upgrade stage %s: missing enabled menu command %d", qgetenv("NPP_SESSION_TEST_STAGE").constData(), id);
}

struct Context
{
	QMainWindow *window = nullptr;
	QTabWidget *tabs = nullptr;
	ScintillaEditBase *page = nullptr;
	QByteArray stage;
	int step = 0;
};

Context context;

// Seed run of the OLD build: change a persistent user setting through the user
// command path, then close cleanly with no unsaved edits so the settings store
// is flushed. The draft itself is seeded separately by the driver crash run.
void upgradeSeed()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_SEED_LEN").toLongLong();
	if (page.send(SCI_GETLENGTH) != wantLength)
		return; // still loading
	if (context.step == 0)
	{
		require(!context.window->isWindowModified(), "seed document clean");
		const int before = page.send(SCI_GETZOOM);
		command(*context.window, IDM_VIEW_ZOOMIN);
		command(*context.window, IDM_VIEW_ZOOMIN);
		require(page.send(SCI_GETZOOM) == before + 2, "zoom-in commands applied");
		fprintf(stderr, "upgrade-seed: zoom %d -> %d\n", before, int(page.send(SCI_GETZOOM)));
		context.step = 1;
		return;
	}
	// The zoom change is not a document edit: a clean close must not prompt.
	require(!context.window->isWindowModified(), "zoom is a view setting, not a document edit");
	fprintf(stderr, "upgrade-seed: closing cleanly\n");
	context.window->close();
}

// Verify run of the NEW build on the old profile: the user setting survived,
// the session reopened the tab and the crash-draft content is exact.
void upgradeVerify()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_VERIFY_LEN").toLongLong();
	if (page.send(SCI_GETLENGTH) != wantLength)
	{
		// Diagnostics that survive the driver timeout: what the probe actually sees.
		static int reported = 0;
		if (++reported % 20 == 1)
		{
			const auto *modal = QApplication::activeModalWidget();
			fprintf(stderr, "upgrade-verify waiting: length %lld want %lld, modified %d, tabs %d, modal [%s]\n",
				(long long)page.send(SCI_GETLENGTH), (long long)wantLength,
				int(context.window->isWindowModified()), context.tabs->count(),
				modal ? qPrintable(modal->objectName().isEmpty() ? modal->metaObject()->className() : modal->objectName()) : "-");
		}
		return; // restore still in progress
	}
	if (context.step == 0)
	{
		require(context.window->isWindowModified(), "recovered draft is marked modified");
		require(text(page) == expectation(), "recovered draft content byte-exact");
		const auto wantZoom = qgetenv("NPP_EXPECT_ZOOM").toInt();
		require(page.send(SCI_GETZOOM) == wantZoom, "user zoom setting survived the upgrade");
		fprintf(stderr, "upgrade-verify: setting, session tab and draft exact, zoom %d\n",
			int(page.send(SCI_GETZOOM)));
		context.step = 1;
		// Discard the recovered draft on exit: recovery itself is already proven.
		// The prompts — the save/discard question for the modified draft and, when the
		// store had to consult older generations, the recovery confirmation still modal
		// from startup — do not follow a fixed schedule, so a single timed shot cannot
		// answer them: pump modal dialogs until none remain, preferring destructive
		// (discard) buttons and rejecting anything else, then close.
		auto *pump = new QTimer(context.window);
		QObject::connect(pump, &QTimer::timeout, [] {
			auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			if (!dialog)
				return;
			for (auto *button : dialog->buttons())
				if (dialog->buttonRole(button) == QMessageBox::DestructiveRole)
				{
					fprintf(stderr, "upgrade-verify: discarding via destructive button\n");
					button->click();
					return;
				}
			fprintf(stderr, "upgrade-verify: dismissing modal [%s]\n",
				qPrintable(dialog->objectName().isEmpty() ? dialog->metaObject()->className() : dialog->objectName()));
			dialog->reject();
		});
		pump->start(60);
		context.window->close();
	}
}

// Draft seeding run of the OLD build: an unsaved edit that the periodic
// snapshot writes out; the driver then SIGKILLs the process, so this stage
// never closes the window on purpose.
void upgradeDraft()
{
	auto &page = *context.page;
	const auto wantLength = qgetenv("NPP_SEED_LEN").toLongLong();
	if (page.send(SCI_GETLENGTH) != wantLength)
		return;
	if (context.step == 0)
	{
		page.send(SCI_GOTOPOS, page.send(SCI_GETLENGTH));
		const QByteArray marker = "\r\n" + qgetenv("NPP_DRAFT_MARKER");
		page.sends(SCI_ADDTEXT, marker.size(), marker.constData());
		require(context.window->isWindowModified(), "draft edit pending");
		fprintf(stderr, "upgrade-draft: unsaved edit made, waiting for the periodic snapshot\n");
		context.step = 1;
	}
}

void poll()
{
	if (context.stage == "upgrade-seed")
		upgradeSeed();
	else if (context.stage == "upgrade-draft")
		upgradeDraft();
	else if (context.stage == "upgrade-verify")
		upgradeVerify();
	else
		qFatal("Unknown upgrade stage %s", context.stage.constData());
}

void schedule()
{
	context.stage = qgetenv("NPP_SESSION_TEST_STAGE");
	QTimer::singleShot(0, [] {
		for (auto *widget : QApplication::topLevelWidgets())
			if (auto *main = qobject_cast<QMainWindow *>(widget))
				context.window = main;
		require(context.window, "main window exists");
		context.tabs = context.window->findChild<QTabWidget *>("mainDocumentTabs");
		require(context.tabs, "document tabs exist");
		require(context.tabs->count() >= 1, "document tab opened");
		context.page = qobject_cast<ScintillaEditBase *>(context.tabs->widget(0));
		require(context.page, "editor page in first tab");
		auto *timer = new QTimer(context.window);
		QObject::connect(timer, &QTimer::timeout, [] {
			static int ticks = 0;
			if (++ticks > 1200)
				qFatal("Upgrade stage %s: timed out waiting for progress", context.stage.constData());
			poll();
		});
		timer->start(50);
	});
}
}
Q_COREAPP_STARTUP_FUNCTION(schedule)
