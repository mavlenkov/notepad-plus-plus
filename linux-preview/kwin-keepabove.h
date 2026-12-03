#pragma once

// KDE Wayland keep-above integration through the stock KRunner backend that
// KWin itself ships (/usr/share/krunner/dbusplugins/kwin-runner-windows.desktop,
// KDE 6.x src/plugins/krunner-integration/windowsrunnerinterface.cpp):
//   Match("… caption … <localized 'keep above' keyword>") returns matches whose
//   id is "<action>_<window uuid>"; Run(id, …) toggles keepAbove of exactly that
//   window; org.kde.KWin /KWin getWindowInfo(uuid) reports pid/uuid/type/keepAbove.
// The window is never identified by caption or focus alone: the match uuid is
// verified against our own pid and a normal window type before and after Run.
// No KWin scripts, no role spoofing, no writes to the compositor settings.

#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>

#include <functional>
#include <cstdio>

namespace NppKwinAbove {

inline bool waylandSession()
{
	return QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
}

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
	// resulting state; ok=false means no verified change happened.
	// With queryOnly=true nothing is toggled: the callback receives the
	// verified current state (used to reflect external pinning in the menu).
	Operation(QWindow *window, const QString &title, std::function<void(bool, bool)> done, bool queryOnly = false)
		: _window(window), _title(title), _done(std::move(done)), _queryOnly(queryOnly)
	{
		registerTypes();
		// The runner keyword follows the desktop locale, which is independent
		// from the application language: try the known translations in turn.
		_queries = { _title + QStringLiteral(" keep above"),
		             _title + QString::fromUtf8(" \xd0\xbf\xd0\xbe\xd0\xb4\xd0\xb4\xd0\xb5\xd1\x80\xd0\xb6\xd0\xb8\xd0\xb2\xd0\xb0\xd1\x82\xd1\x8c \xd0\xbf\xd0\xbe\xd0\xb2\xd0\xb5\xd1\x80\xd1\x85 \xd0\xb4\xd1\x80\xd1\x83\xd0\xb3\xd0\xb8\xd1\x85") };
		_allQueries = _queries;
		matchNext();
	}

private:
	void trace(const char *step, const QString &detail = {})
	{
		if (qEnvironmentVariableIsSet("NPP_VM_DEBUG"))
			std::fprintf(stderr, "VMDBG kwin-above %s %s\n", step, qPrintable(detail));
	}
	void fail() { trace("fail"); finish(false, false); }
	void finish(bool ok, bool above)
	{
		if (_done)
			_done(ok, above);
		deleteLater();
	}

	void call(const QString &service, const QString &path, const QString &interface, const QString &method,
	          const QVariantList &arguments, std::function<void(const QDBusMessage &)> then)
	{
		auto message = QDBusMessage::createMethodCall(service, path, interface, method);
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
		trace("querying", query);
		call(QStringLiteral("org.kde.KWin"), QStringLiteral("/WindowsRunner"), QStringLiteral("org.kde.krunner1"),
		     QStringLiteral("Match"), {query}, [this, query](const QDBusMessage &reply) {
			trace("match-reply", QString("type=%1 err=%2").arg(reply.type()).arg(reply.errorMessage()));
			const auto args = reply.arguments();
			if (reply.type() != QDBusMessage::ReplyMessage || args.isEmpty())
			{
				trace("match-error", reply.errorMessage() + " query=" + query);
				matchNext();
				return;
			}
			const auto matches = qdbus_cast<RemoteMatches>(args.first());
			trace("match", QString::number(matches.size()) + " matches query=" + query);
			for (const auto &match : matches)
			{
				const int split = match.id.indexOf(QLatin1Char('_'));
				if (split < 1)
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
			call(QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"), QStringLiteral("org.kde.KWin"),
			     QStringLiteral("getWindowInfo"), {candidate.uuid}, [this, candidate](const QDBusMessage &reply) {
				const auto args = reply.arguments();
				if (reply.type() != QDBusMessage::ReplyMessage || args.isEmpty())
				{
					verifyNext();
					return;
				}
				const QVariantMap info = qdbus_cast<QVariantMap>(args.first());
				// Own process only, a normal window only — never caption or focus alone.
				const bool mine = info.value(QStringLiteral("pid")).toLongLong() == QCoreApplication::applicationPid();
				const bool normal = !info.contains(QStringLiteral("type")) || info.value(QStringLiteral("type")).toInt() == 0;
				trace("info", QString("pid=%1 type=%2 keepAbove=%3 mine=%4").arg(info.value(QStringLiteral("pid")).toLongLong())
				      .arg(info.value(QStringLiteral("type")).toInt()).arg(info.value(QStringLiteral("keepAbove")).toBool()).arg(mine));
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
		call(QStringLiteral("org.kde.KWin"), QStringLiteral("/WindowsRunner"), QStringLiteral("org.kde.krunner1"),
		     QStringLiteral("Run"), {_matchId, _matchId}, [this](const QDBusMessage &reply) {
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
		call(QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"), QStringLiteral("org.kde.KWin"),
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
	QWindow *_window;
	QString _title;
	std::function<void(bool, bool)> _done;
	QStringList _queries;
	QStringList _allQueries;
	int _retries = 2;
	QList<Candidate> _candidates;
	QString _uuid;
	QString _matchId;
	bool _before = false;
	bool _queryOnly = false;
};

inline Operation *toggle(QWindow *window, const QString &title, std::function<void(bool, bool)> done)
{
	return new Operation(window, title, std::move(done));
}

inline Operation *query(QWindow *window, const QString &title, std::function<void(bool, bool)> done)
{
	return new Operation(window, title, std::move(done), true);
}

// windowTitle() keeps the raw "[*]" modified-placeholder of Qt which the
// compositor caption never shows — it must not enter the runner query.
inline QString captionOf(const QString &windowTitle)
{
	QString caption = windowTitle;
	caption.remove(QStringLiteral("[*]"));
	return caption.simplified();
}

}

Q_DECLARE_METATYPE(NppKwinAbove::RemoteMatch)
