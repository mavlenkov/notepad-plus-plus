#pragma once

// KDE Wayland keep-above integration through the stock KRunner backend that
// KWin itself ships (/usr/share/krunner/dbusplugins/kwin-runner-windows.desktop,
// KDE 6.x src/plugins/krunner-integration/windowsrunnerinterface.cpp):
//   Match("<term> <localized 'keep above' keyword>") returns matches whose id
//   is "<action>_<window uuid>" with KeepAboveAction == 6 in KWin 6;
//   Run(id, "") toggles keepAbove of exactly that window (KDE ignores the
//   optional second argument); org.kde.KWin /KWin getWindowInfo(uuid) reports
//   pid/uuid/type/keepAbove. The window is never identified by caption or
//   focus alone: the match uuid is verified against our own pid and a normal
//   window type before and after Run, and only matches whose id carries the
//   real KeepAboveAction are eligible at all. No KWin scripts, no role
//   spoofing, no writes to the compositor settings.

#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFile>
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>
#include <qguiapplication_platform.h>

#include <xcb/xcb.h>

#include <cstdlib>
#include <cstring>

#include <functional>

namespace NppKwinAbove {

inline bool waylandSession()
{
	return QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
}

// ---------------------------------------------------------------------------
// The runner keyword is whatever the KWin gettext catalog of the SYSTEM
// desktop language says — independent of the language chosen inside the
// editor. The catalog (kwin.mo, msgctxt "Note this is a KRunner keyword") is
// read directly: no process locale is ever mutated for this, and no manual
// per-language list is maintained. English is the inherent fallback because
// the msgid itself is the English keyword.
namespace Catalog {

// The editor rewrites LANGUAGE for the KIO file chooser early in main() —
// the desktop language must be captured before that, and static initializers
// are the only place guaranteed to run earlier still.
struct StartupLocale
{
	QByteArray language, lcAll, lcMessages, lang;
	StartupLocale()
	{
		language = qgetenv("LANGUAGE");
		lcAll = qgetenv("LC_ALL");
		lcMessages = qgetenv("LC_MESSAGES");
		lang = qgetenv("LANG");
	}
};
inline const StartupLocale startupCapture{};
inline const StartupLocale &startupLocale()
{
	return startupCapture;
}

// Candidate languages of the system desktop, most authoritative first.
// KI18n does not follow the glibc LC_ALL short-circuit (proven on a machine
// where LC_ALL=C.UTF-8 yet the russian KWin answers the russian keyword), so
// every variable contributes its candidates rather than cancelling the rest:
// LANGUAGE entries, then LC_ALL/LC_MESSAGES/LANG, C/POSIX simply skipped.
// Over-inclusion is harmless by design: each candidate language adds exactly
// one extra runner query, and a wrong keyword merely matches nothing.
inline QStringList systemLanguages()
{
	auto normalized = [](QByteArray value) {
		value = value.split('.').first();
		value = value.split('@').first();
		return QString::fromUtf8(value);
	};
	QStringList chain;
	const StartupLocale &startup = startupLocale();
	if (!startup.language.isEmpty())
		chain << QString::fromUtf8(startup.language).split(QLatin1Char(':'), Qt::SkipEmptyParts);
	for (const QByteArray *variable : {&startup.lcAll, &startup.lcMessages, &startup.lang})
	{
		const QString primary = normalized(*variable);
		if (!primary.isEmpty())
			chain << primary;
	}
	QStringList expanded;
	for (const QString &entry : chain)
	{
		if (entry == QLatin1String("C") || entry == QLatin1String("POSIX"))
			continue;
		expanded << entry;
		const int underscore = entry.indexOf(QLatin1Char('_'));
		if (underscore > 0)
			expanded << entry.left(underscore);
	}
	expanded.removeDuplicates();
	return expanded;
}

// Minimal reader of the binary gettext catalog: header magic, revision,
// count and the two string tables — originals are scanned linearly because
// the lookup happens once per session.
inline QString lookup(const QString &path, const QByteArray &key)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return {};
	const QByteArray data = file.readAll();
	if (data.size() < 28)
		return {};
	auto u32 = [&data](int at) -> quint32 {
		return quint32(quint8(data[at])) | (quint32(quint8(data[at + 1])) << 8) |
		       (quint32(quint8(data[at + 2])) << 16) | (quint32(quint8(data[at + 3])) << 24);
	};
	if (u32(0) != 0x950412de)
		return {};
	const quint32 count = u32(8);
	const quint32 originals = u32(12);
	const quint32 translations = u32(16);
	for (quint32 i = 0; i < count; ++i)
	{
		const int entry = originals + i * 8;
		if (entry + 8 > data.size())
			return {};
		const quint32 length = u32(entry);
		const quint32 offset = u32(entry + 4);
		if (offset + length > quint32(data.size()))
			return {};
		if (int(length) == key.size() && data.mid(offset, length) == key)
		{
			const int tentry = translations + i * 8;
			const quint32 tlength = u32(tentry);
			const quint32 toffset = u32(tentry + 4);
			if (toffset + tlength > quint32(data.size()))
				return {};
			return QString::fromUtf8(data.mid(toffset, tlength));
		}
	}
	return {};
}

// "keep above" in every candidate system language, English last as the
// inherent msgid fallback. Multiple entries cost one extra runner query each
// and a wrong keyword merely matches nothing — while a missed language loses
// the feature entirely, so coverage wins over minimalism here.
inline QStringList keepAboveKeywords()
{
	static const QStringList keywords = [] {
		const QByteArray key = QByteArrayLiteral("Note this is a KRunner keyword\x04keep above");
		QStringList result;
		for (const QString &language : systemLanguages())
		{
			const QString found = lookup(QStringLiteral("/usr/share/locale/") + language +
			                             QStringLiteral("/LC_MESSAGES/kwin.mo"), key);
			if (!found.isEmpty() && !result.contains(found))
				result << found;
		}
		if (!result.contains(QStringLiteral("keep above")))
			result << QStringLiteral("keep above");
		return result;
	}();
	return keywords;
}

} // namespace Catalog

// The runner wire types registered properly: Qt then demarshals natively and
// no manual QDBusArgument iteration is involved at all. Signature a(sssida{sv})
// as introspected on KWin 6.x: id, text, iconName, type, relevance, properties.
struct RemoteMatch
{
	QString id;
	QString text;
	QString iconName;
	int type = 0;
	double relevance = 0;
	QVariantMap properties;
};
using RemoteMatches = QList<RemoteMatch>;

inline QDBusArgument &operator<<(QDBusArgument &argument, const RemoteMatch &match)
{
	argument.beginStructure();
	argument << match.id;
	argument << match.text;
	argument << match.iconName;
	argument << match.type;
	argument << match.relevance;
	argument << match.properties;
	argument.endStructure();
	return argument;
}

inline const QDBusArgument &operator>>(const QDBusArgument &argument, RemoteMatch &match)
{
	argument.beginStructure();
	argument >> match.id;
	argument >> match.text;
	argument >> match.iconName;
	argument >> match.type;
	argument >> match.relevance;
	argument >> match.properties;
	argument.endStructure();
	return argument;
}

inline void registerTypes()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	qDBusRegisterMetaType<RemoteMatch>();
	qDBusRegisterMetaType<RemoteMatches>();
}

class Operation : public QObject
{
public:
	// Toggles keep-above of the given top-level window and reports the verified
	// resulting state; ok=false means no verified change happened — the caller
	// never hears a fabricated success. With queryOnly=true nothing is toggled:
	// the callback receives the verified current state (used to reflect
	// external pinning in the menu). The owner parent guarantees the whole
	// chain dies with the window instead of completing against a deleted one.
	Operation(QObject *owner, std::function<void(bool, bool)> done, bool queryOnly = false)
		: QObject(owner), _done(std::move(done)), _queryOnly(queryOnly)
	{
		registerTypes();
		// A short stable fragment of the application caption — deliberately
		// NOT the document title, which is unknowable (it can itself contain
		// the "[*]" placeholder or nothing stable at all). Strict own-window
		// selection happens afterwards through pid/type/uuid, so the fuzzy
		// part is only a pre-filter exactly as designed by the runner.
		for (const QString &keyword : Catalog::keepAboveKeywords())
			_queries << QStringLiteral("Notepad++ ") + keyword;
		_allQueries = _queries;
		matchNext();
		// A dead bus or a hung backend must never leave the operation
		// unresolved: without a connection the pending call may never finish
		// at all, so the answer is bounded here and honestly negative.
		QTimer::singleShot(6000, this, [this] {
			if (!_finished)
				finish(false, false);
		});
	}

private:
	void fail() { finish(false, false); }
	void finish(bool ok, bool above)
	{
		if (_finished)
			return;
		_finished = true;
		if (_done)
			_done(ok, above);
		deleteLater();
	}

	void call(const QString &path, const QString &interface, const QString &method,
	          const QVariantList &arguments, std::function<void(const QDBusMessage &)> then)
	{
		auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), path, interface, method);
		message.setArguments(arguments);
		auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 5000), this);
		connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, then](QDBusPendingCallWatcher *w) {
			const QDBusMessage reply = w->reply();
			w->deleteLater();
			then(reply);
		});
	}

	void matchNext()
	{
		if (_queries.isEmpty())
		{
			if (_retries > 0)
			{
				--_retries;
				_queries = _allQueries;
				QTimer::singleShot(500, this, [this] { matchNext(); });
				return;
			}
			fail();
			return;
		}
		const QString query = _queries.takeFirst();
		call(QStringLiteral("/WindowsRunner"), QStringLiteral("org.kde.krunner1"),
		     QStringLiteral("Match"), {query}, [this](const QDBusMessage &reply) {
			const auto args = reply.arguments();
			if (reply.type() != QDBusMessage::ReplyMessage || args.isEmpty())
			{
				matchNext();
				return;
			}
			const auto matches = qdbus_cast<RemoteMatches>(args.first());
			for (const auto &match : matches)
			{
				// Only matches whose id really carries the keep-above action
				// of KWin 6 ("6_<uuid>") are eligible — never a constructed or
				// foreign action id. The uuid half must be present and sane.
				const int split = match.id.indexOf(QLatin1Char('_'));
				if (split < 1)
					continue;
				if (match.id.left(split) != QStringLiteral("6"))
					continue;
				const QString uuid = match.id.mid(split + 1);
				if (uuid.size() < 32)
					continue;
				_candidates.append({match.id, uuid});
			}
			verifyNext();
		});
	}

	void verifyNext()
	{
		while (!_candidates.isEmpty())
		{
			const auto candidate = _candidates.takeFirst();
			call(QStringLiteral("/KWin"), QStringLiteral("org.kde.KWin"),
			     QStringLiteral("getWindowInfo"), {candidate.uuid}, [this, candidate](const QDBusMessage &reply) {
				const auto args = reply.arguments();
				if (reply.type() != QDBusMessage::ReplyMessage || args.isEmpty())
				{
					verifyNext();
					return;
				}
				const QVariantMap info = qdbus_cast<QVariantMap>(args.first());
				// Mandatory fields must be present at all — a degraded reply
				// is not an identity. Own process only, a normal window only:
				// never the caption or the focus alone.
				if (!info.contains(QStringLiteral("pid")) || !info.contains(QStringLiteral("type")) ||
				    !info.contains(QStringLiteral("keepAbove")) || !info.contains(QStringLiteral("uuid")))
				{
					verifyNext();
					return;
				}
				const bool mine = info.value(QStringLiteral("pid")).toLongLong() == QCoreApplication::applicationPid();
				const bool normal = info.value(QStringLiteral("type")).toInt() == 0;
				if (mine && normal)
				{
					_uuid = candidate.uuid;
					_matchId = candidate.id;
					_before = info.value(QStringLiteral("keepAbove")).toBool();
					if (_queryOnly)
						finish(true, _before);
					else
						run();
				}
				else
					verifyNext();
			});
			return;
		}
		matchNext();
	}

	void run()
	{
		// KDE ignores the optional second argument (the id itself already
		// carries the action); the empty string is what the reference
		// implementation and the independent verification both pass.
		call(QStringLiteral("/WindowsRunner"), QStringLiteral("org.kde.krunner1"),
		     QStringLiteral("Run"), {_matchId, QString()}, [this](const QDBusMessage &reply) {
			if (reply.type() != QDBusMessage::ReplyMessage)
			{
				fail();
				return;
			}
			confirm();
		});
	}

	void confirm()
	{
		call(QStringLiteral("/KWin"), QStringLiteral("org.kde.KWin"),
		     QStringLiteral("getWindowInfo"), {_uuid}, [this](const QDBusMessage &reply) {
			const auto args = reply.arguments();
			if (reply.type() != QDBusMessage::ReplyMessage || args.isEmpty())
			{
				fail();
				return;
			}
			const bool after = qdbus_cast<QVariantMap>(args.first()).value(QStringLiteral("keepAbove")).toBool();
			finish(after != _before, after);
		});
	}

	struct Candidate { QString id; QString uuid; };
	std::function<void(bool, bool)> _done;
	QStringList _queries;
	QStringList _allQueries;
	int _retries = 2;
	QList<Candidate> _candidates;
	QString _uuid;
	QString _matchId;
	bool _before = false;
	bool _queryOnly = false;
	bool _finished = false;
};

inline Operation *toggle(QObject *owner, std::function<void(bool, bool)> done)
{
	return new Operation(owner, std::move(done));
}

inline Operation *query(QObject *owner, std::function<void(bool, bool)> done)
{
	return new Operation(owner, std::move(done), true);
}


// ---------------------------------------------------------------------------
// X11: the real state lives in the _NET_WM_STATE of the actual window — an
// external pin through the window manager (or a leftover state) must read
// exactly what the compositor has, not what the application last asked for.
// Setting and clearing go through the EWMH client message, which the window
// manager applies in place — no window re-creation at all.
namespace X11 {

inline xcb_connection_t *connection()
{
	auto *native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
	return native ? native->connection() : nullptr;
}

inline xcb_atom_t atom(xcb_connection_t *connection, const char *name)
{
	const xcb_intern_atom_cookie_t cookie = xcb_intern_atom(connection, 0, quint16(strlen(name)), name);
	xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(connection, cookie, nullptr);
	if (!reply)
		return XCB_ATOM_NONE;
	const xcb_atom_t result = reply->atom;
	free(reply);
	return result;
}

// true/false when the atom is authoritatively present/absent; the out flag
// reports whether the read succeeded at all.
inline bool readAbove(xcb_window_t window, bool &readable)
{
	readable = false;
	xcb_connection_t *connection = X11::connection();
	if (!connection)
		return false;
	const xcb_atom_t state = atom(connection, "_NET_WM_STATE");
	const xcb_atom_t above = atom(connection, "_NET_WM_STATE_ABOVE");
	if (!state || !above)
		return false;
	const xcb_get_property_cookie_t cookie = xcb_get_property(connection, 0, window, state, XCB_ATOM_ATOM, 0, 64);
	xcb_get_property_reply_t *reply = xcb_get_property_reply(connection, cookie, nullptr);
	if (!reply)
		return false;
	bool found = false;
	if (reply->type == XCB_ATOM_ATOM)
	{
		auto *atoms = static_cast<xcb_atom_t *>(xcb_get_property_value(reply));
		const int count = xcb_get_property_value_length(reply) / int(sizeof(xcb_atom_t));
		for (int i = 0; i < count; ++i)
			if (atoms[i] == above)
				found = true;
	}
	free(reply);
	readable = true;
	return found;
}

// EWMH _NET_WM_STATE client message: 1 = add, 0 = remove. In-place, exactly
// like the window manager's own menu — no window re-creation.
inline bool requestAbove(xcb_window_t window, bool enable)
{
	xcb_connection_t *connection = X11::connection();
	if (!connection)
		return false;
	const xcb_atom_t state = atom(connection, "_NET_WM_STATE");
	const xcb_atom_t above = atom(connection, "_NET_WM_STATE_ABOVE");
	if (!state || !above)
		return false;
	const xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(connection)).data;
	if (!screen)
		return false;
	xcb_client_message_event_t event = {};
	event.response_type = XCB_CLIENT_MESSAGE;
	event.format = 32;
	event.window = window;
	event.type = state;
	event.data.data32[0] = enable ? 1 : 0;
	event.data.data32[1] = above;
	event.data.data32[2] = 0;
	event.data.data32[3] = 1; // normal application source
	event.data.data32[4] = 0;
	xcb_send_event(connection, 0, screen->root,
	               XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
	               reinterpret_cast<const char *>(&event));
	xcb_flush(connection);
	return true;
}

} // namespace X11

} // namespace NppKwinAbove

Q_DECLARE_METATYPE(NppKwinAbove::RemoteMatch)
