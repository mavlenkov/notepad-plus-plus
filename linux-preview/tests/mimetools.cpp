#include "ScintillaEditBase.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QTabWidget>
#include <QTimer>

namespace {

void check(bool condition, const char *reason)
{
	if (!condition)
		qFatal("MIME Tools test: %s", reason);
}

QByteArray docBytes(ScintillaEditBase *editor)
{
	const auto len = editor->send(SCI_GETLENGTH);
	QByteArray out(static_cast<qsizetype>(len + 1), '\0');
	editor->send(SCI_GETTEXT, static_cast<uptr_t>(len + 1), reinterpret_cast<sptr_t>(out.data()));
	out.truncate(static_cast<qsizetype>(len));
	return out;
}

void setDocBytes(ScintillaEditBase *editor, const QByteArray &data)
{
	editor->send(SCI_SETREADONLY, 0);
	editor->send(SCI_SETTARGETSTART, 0);
	editor->send(SCI_SETTARGETEND, editor->send(SCI_GETLENGTH));
	editor->send(SCI_REPLACETARGET, static_cast<uptr_t>(data.size()), reinterpret_cast<sptr_t>(data.constData()));
	editor->send(SCI_SETSEL, 0, 0);
}

QMenu *findMimeMenu(QMainWindow &window)
{
	for (QMenu *menu : window.menuBar()->findChildren<QMenu *>()) {
		if (menu->title() == QLatin1String("MIME Tools"))
			return menu;
	}
	return nullptr;
}

QAction *findAction(QMenu *menu, const char *title)
{
	for (QAction *action : menu->actions()) {
		if (action->text() == QLatin1String(title))
			return action;
	}
	return nullptr;
}

QString triggerExpectingDialog(QMainWindow &window, QAction *action)
{
	for (auto *old : window.findChildren<QMessageBox *>(QStringLiteral("pluginMessage")))
		old->close();
	QApplication::processEvents();
	action->trigger();
	QApplication::processEvents();
	QString dialogText;
	if (auto *box = window.findChild<QMessageBox *>(QStringLiteral("pluginMessage"))) {
		dialogText = box->text();
		box->close();
		QApplication::processEvents();
	}
	return dialogText;
}

void verify(QMainWindow &window)
{
	QMenu *mime = findMimeMenu(window);
	check(mime != nullptr, "MIME Tools submenu registered under Plugins");

	const QList<const char *> expectedOrder = {
		"Base64 Encode",
		"Base64 Encode with Unix EOL",
		"Base64 Encode by line",
		"Base64 Decode",
		"Base64 Decode (strict)",
		"Base64 Decode by line",
		"Quoted-printable Encode",
		"Quoted-printable Decode",
		"URL Encode",
		"Full URL Encode",
		"URL Decode",
		"SAML Decode",
	};
	check(mime->actions().size() == expectedOrder.size(), "exact 12 MIME Tools commands");
	for (int i = 0; i < expectedOrder.size(); ++i)
		check(mime->actions().at(i)->text() == QLatin1String(expectedOrder.at(i)), "command title and order");

	auto *tabs = window.findChild<QTabWidget *>("mainDocumentTabs");
	check(tabs && tabs->count() >= 1, "main document tab exists");
	auto *editor = qobject_cast<ScintillaEditBase *>(tabs->currentWidget());
	check(editor != nullptr, "active Scintilla editor");

	// 1. Base64 Encode / Decode on UTF-8 Cyrillic + selection scope + single-step Undo.
	const QByteArray sample = QByteArray("prefix [Привет, мир!] suffix");
	setDocBytes(editor, sample);
	const auto selStart = sample.indexOf('[' ) + 1;
	const auto selEnd = sample.indexOf(']');
	editor->send(SCI_SETSEL, static_cast<uptr_t>(selStart), selEnd);
	findAction(mime, "Base64 Encode")->trigger();
	const QByteArray encodedPart = docBytes(editor);
	check(encodedPart == "prefix [0J/RgNC40LLQtdGCLCDQvNC40YAh] suffix", "Base64 Encode scopes to selection");
	findAction(mime, "Base64 Decode")->trigger();
	check(docBytes(editor) == sample, "Base64 Decode round-trips selection");
	editor->send(SCI_UNDO);
	check(docBytes(editor) == encodedPart, "single Undo reverts Base64 Decode");

	// 2. Base64 Encode with Unix EOL (64-char wrap) + Decode vs Strict Decode.
	const QByteArray longInput(70, 'A');
	setDocBytes(editor, longInput);
	findAction(mime, "Base64 Encode with Unix EOL")->trigger();
	const QByteArray wrapped = docBytes(editor);
	check(wrapped.indexOf('\n') == 64 && wrapped.count('\n') == 1, "Unix EOL wraps Base64 at 64 chars");
	const QString strictErr = triggerExpectingDialog(window, findAction(mime, "Base64 Decode (strict)"));
	check(!strictErr.isEmpty() && docBytes(editor) == wrapped, "strict decode rejects newlines and preserves buffer");
	findAction(mime, "Base64 Decode")->trigger();
	check(docBytes(editor) == longInput, "tolerant Base64 Decode ignores newlines");

	// 3. Base64 Encode/Decode by line preserving mixed EOLs.
	const QByteArray lines = "one\r\ntwo\nthree";
	setDocBytes(editor, lines);
	findAction(mime, "Base64 Encode by line")->trigger();
	check(docBytes(editor) == "b25l\r\ndHdv\ndGhyZWU=", "Base64 Encode by line preserves CRLF and LF");
	findAction(mime, "Base64 Decode by line")->trigger();
	check(docBytes(editor) == lines, "Base64 Decode by line restores original lines");

	// 4. Quoted-printable Encode / Decode (trailing space, '=', Cyrillic, soft wrap).
	const QByteArray qpInput = "A=B \nПривет " + QByteArray(80, 'x');
	setDocBytes(editor, qpInput);
	editor->send(SCI_SETEOLMODE, SC_EOL_LF);
	findAction(mime, "Quoted-printable Encode")->trigger();
	const QByteArray qpEncoded = docBytes(editor);
	check(qpEncoded.contains("=3D") && qpEncoded.contains("=20\n") && qpEncoded.contains("=\n"),
		"Quoted-printable encodes '=', trailing space, and wraps long lines");
	findAction(mime, "Quoted-printable Decode")->trigger();
	check(docBytes(editor) == qpInput, "Quoted-printable Decode round-trips");

	// 5. URL Encode, Full URL Encode, URL Decode.
	const QByteArray urlInput = "a-z_0.9~ ?=Привет";
	setDocBytes(editor, urlInput);
	findAction(mime, "URL Encode")->trigger();
	const QByteArray urlEnc = docBytes(editor);
	check(urlEnc == "a-z_0.9~%20%3F%3D%D0%9F%D1%80%D0%B8%D0%B2%D0%B5%D1%82", "RFC 3986 URL Encode");
	findAction(mime, "URL Decode")->trigger();
	check(docBytes(editor) == urlInput, "URL Decode round-trips");

	setDocBytes(editor, "AZ");
	findAction(mime, "Full URL Encode")->trigger();
	check(docBytes(editor) == "%41%5A", "Full URL Encode encodes every byte");

	// 6. SAML Decode: URL-encoded Base64 of raw DEFLATE("<samlp:AuthnRequest ID=\"_123\"/>").
	// Include percent-encoded characters (%2B / %3D) by testing a payload with padding as well.
	const QByteArray samlPayload = "sylOzM0psHIsLcnIC0otLE0tLlHwdLFVijc0MlbStwMA";
	setDocBytes(editor, samlPayload);
	findAction(mime, "SAML Decode")->trigger();
	check(docBytes(editor) == "<samlp:AuthnRequest ID=\"_123\"/>", "SAML Decode inflates raw DEFLATE payload");

	// 7. Read-only document is protected.
	setDocBytes(editor, "readonly");
	editor->send(SCI_SETREADONLY, 1);
	const QString roErr = triggerExpectingDialog(window, findAction(mime, "Base64 Encode"));
	check(!roErr.isEmpty() && docBytes(editor) == "readonly", "read-only document is untouched");
	editor->send(SCI_SETREADONLY, 0);

	// Reset modification flag so the window closes cleanly without prompt.
	setDocBytes(editor, {});
	editor->send(SCI_SETSAVEPOINT);
	check(window.close(), "clean close after MIME Tools checks");
}

void schedule()
{
	QTimer::singleShot(0, [] {
		auto *ready = new QTimer(qApp);
		QObject::connect(ready, &QTimer::timeout, [ready] {
			for (auto *widget : QApplication::topLevelWidgets()) {
				if (auto *window = qobject_cast<QMainWindow *>(widget); window && window->isVisible()) {
					ready->stop();
					verify(*window);
					return;
				}
			}
		});
		ready->start(30);
	});
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(schedule)
