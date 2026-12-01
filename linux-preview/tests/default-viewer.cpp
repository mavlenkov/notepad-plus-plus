#include "../default-viewer.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <cstdio>

int main(int argc, char **argv)
{
	QGuiApplication app(argc, argv);
	const auto arguments = app.arguments();
	if (arguments.size() == 2)
	{
		// A workspace file may be opened by this very application.
		QSaveFile log(QFile::decodeName(qgetenv("NPP_TEST_SELF_LOG")));
		if (!log.open(QIODevice::WriteOnly))
			return 1;
		const auto path = QFile::encodeName(arguments.at(1));
		return log.write(path) != path.size() || !log.commit();
	}
	if (arguments.size() != 3)
		return 2;
	QGuiApplication::setDesktopFileName(QString::fromUtf8(qgetenv("NPP_TEST_DESKTOP_ID")));
	if (qEnvironmentVariableIsSet("NPP_TEST_MATCH_PID"))
		qputenv("GIO_LAUNCHED_DESKTOP_FILE_PID", QByteArray::number(app.applicationPid()));

	const auto &command = arguments.at(1);
	auto path = arguments.at(2);
	if (command == QStringLiteral("null-path"))
		path.append(QChar::Null);
	QJsonObject result{{QStringLiteral("available"), NppDefaultViewer::available(path)}};
	if (command != QStringLiteral("query"))
	{
		if (command == QStringLiteral("removed") && !QFile::remove(path))
			return 3;
		const auto source = command == QStringLiteral("workspace") ? NppDefaultViewer::Source::Workspace :
			NppDefaultViewer::Source::Document;
		const auto error = NppDefaultViewer::open(path, source);
		result.insert(QStringLiteral("success"), !error);
		if (error)
		{
			result.insert(QStringLiteral("message"), error->message);
			result.insert(QStringLiteral("code"), error->code);
		}
	}
	const auto output = QJsonDocument(result).toJson(QJsonDocument::Compact);
	return std::fwrite(output.constData(), 1, static_cast<size_t>(output.size()), stdout) !=
		static_cast<size_t>(output.size());
}
