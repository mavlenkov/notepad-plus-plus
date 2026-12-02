// Drive ProjectPanel::saveWorkspaceAs through the real native file dialog (KDE KFileWidget
// or the standard Qt dialog) with synthetic user input, counting overwrite confirmations.
#include <QtWidgets>
#include <QTest>
#include <cstdio>

#include "project-panel.h"

namespace {

struct Scenario
{
	QString name;
	QString typed;
	bool overwrite = false;
	bool readOnlyDirectory = false;
};

const QList<Scenario> scenarios{
	{QStringLiteral("noext-cancel"), QStringLiteral("existing"), false, false},
	{QStringLiteral("noext-overwrite"), QStringLiteral("existing"), true, false},
	{QStringLiteral("explicit-overwrite"), QStringLiteral("existing.nppwsp"), true, false},
	{QStringLiteral("newname"), QStringLiteral("newname"), true, false},
	{QStringLiteral("readonly-target"), QStringLiteral("existing"), true, true},
};

void line(const QString &message)
{
	fprintf(stdout, "%s\n", qPrintable(message));
	fflush(stdout);
}

QByteArray readFile(const QString &path)
{
	QFile file(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool validWorkspaceXml(const QByteArray &data)
{
	return data.contains("<NotepadPlus>") && data.contains("<Project name=\"ProbeProject\"");
}

// Purely drives whatever file dialog is open while saveWorkspaceAs blocks in main().
class Driver final : public QObject
{
public:
	void begin(const Scenario &scenario)
	{
		_scenario = &scenario;
		_ticks = 0;
		_state = FindShell;
		_confirmsOwn = 0;
		_confirmsNative = 0;
		_errors = 0;
		_confirmInFlight = false;
		_errorInFlight = false;
		_cancelShell = false;
		_shell = nullptr;
		_active = true;
		if (!_timer)
		{
			_timer = new QTimer(this);
			_timer->setInterval(100);
			connect(_timer, &QTimer::timeout, this, &Driver::drive);
			_timer->start();
		}
	}

	int ownConfirms() const { return _confirmsOwn; }
	int nativeConfirms() const { return _confirmsNative; }
	int errors() const { return _errors; }

private:
	enum State { FindShell, Filter, Type, SaveClick, Watch };

	QWidget *findShell()
	{
		// With the KDE platform theme Qt can show an empty widget-based QFileDialog next to
		// the real native dialog. Prefer the window that actually hosts a KFileWidget.
		for (auto *w : QApplication::topLevelWidgets())
		{
			if (!w->isVisible())
				continue;
			for (auto *p : w->findChildren<QWidget *>())
				if (p->inherits("KFileWidget"))
					return w;
		}
		for (auto *w : QApplication::topLevelWidgets())
			if (w->isVisible() && qobject_cast<QFileDialog *>(w) && !w->findChildren<QWidget *>().isEmpty())
				return w;
		return nullptr;
	}

	bool selectAllFilesFilter(QWidget *shell)
	{
		for (auto *combo : shell->findChildren<QComboBox *>())
		{
			int index = combo->findText(QStringLiteral("All files"), Qt::MatchStartsWith);
			if (index < 0)
				index = combo->findText(QString::fromUtf8("\xd0\x92\xd1\x81\xd0\xb5 \xd1\x84\xd0\xb0\xd0\xb9\xd0\xbb\xd1\x8b"), Qt::MatchStartsWith);
			if (index < 0)
				continue;
			if (combo->currentIndex() != index)
			{
				combo->setCurrentIndex(index);
				QMetaObject::invokeMethod(combo, "activated", Qt::DirectConnection, Q_ARG(int, index));
			}
			line(QStringLiteral("filter=") + combo->currentText());
			return true;
		}
		return false;
	}

	QLineEdit *filenameField(QWidget *shell)
	{
		QLineEdit *fallback = nullptr;
		for (auto *p : shell->findChildren<QLineEdit *>())
		{
			if (!p->isVisible())
				continue;
			bool insideFilter = false, insideUrl = false;
			for (auto *parent = p->parentWidget(); parent; parent = parent->parentWidget())
			{
				if (parent->inherits("KFileFilterCombo"))
					insideFilter = true;
				if (parent->inherits("KUrlComboBox"))
					insideUrl = true;
			}
			if (insideFilter)
				continue;
			if (insideUrl)
				return p;
			if (!fallback)
				fallback = p;
		}
		return fallback;
	}

	QPushButton *dialogButton(QWidget *shell, const QString &text)
	{
		for (auto *button : shell->findChildren<QPushButton *>())
			if (button->isVisible() && button->text().remove('&').compare(text, Qt::CaseInsensitive) == 0)
				return button;
		return nullptr;
	}

	QPushButton *dialogButtonAny(QWidget *shell, const QStringList &captions)
	{
		for (const auto &caption : captions)
			if (auto *button = dialogButton(shell, caption))
				return button;
		return nullptr;
	}

	QStringList confirmCaptions(bool overwrite)
	{
		// The box must show exactly these translated actions; both languages are accepted
		// here so the driver clicks the actually shown caption, and the runner verifies
		// the captions against the active interface language.
		return overwrite ? QStringList{QStringLiteral("Overwrite"), QString::fromUtf8("\xd0\x9f\xd0\xb5\xd1\x80\xd0\xb5\xd0\xb7\xd0\xb0\xd0\xbf\xd0\xb8\xd1\x81\xd0\xb0\xd1\x82\xd1\x8c")}
			: QStringList{QStringLiteral("Cancel"), QString::fromUtf8("\xd0\x9e\xd1\x82\xd0\xbc\xd0\xb5\xd0\xbd\xd0\xb0")};
	}

	QString captionOf(QAbstractButton *button)
	{
		return button->text().remove('&').remove('_');
	}

	void clickConfirm(QMessageBox *box, bool overwrite)
	{
		QAbstractButton *button = nullptr;
		const auto captions = confirmCaptions(overwrite);
		for (auto *candidate : box->findChildren<QPushButton *>())
		{
			if (candidate->isVisible() && captions.contains(captionOf(candidate)))
			{
				button = candidate;
				break;
			}
		}
		if (!button)
			qFatal("confirmation button missing");
		QTimer::singleShot(0, button, [button] { QTest::mouseClick(button, Qt::LeftButton); });
	}

	void drive()
	{
		if (!_active)
			return;
		if (++_ticks > 450)
		{
			line("TIMEOUT");
			std::exit(4);
		}
		// Confirmation and error dialogs take precedence over driving the file dialog.
		bool anyConfirm = false, anyError = false;
		QMessageBox *overwriteBox = nullptr;
		bool ownIncident = false;
		QMessageBox *errorBox = nullptr;
		for (auto *w : QApplication::topLevelWidgets())
		{
			auto *box = qobject_cast<QMessageBox *>(w);
			if (!box || !box->isVisible())
				continue;
			const bool overwriteText = box->text().contains(QStringLiteral("already exists"))
				|| box->informativeText().contains(QStringLiteral("already exists"))
				|| box->text().contains(QString::fromUtf8("\xd1\x83\xd0\xb6\xd0\xb5 \xd1\x81\xd1\x83\xd1\x89\xd0\xb5\xd1\x81\xd1\x82\xd0\xb2\xd1\x83\xd0\xb5\xd1\x82"))
				|| box->informativeText().contains(QString::fromUtf8("\xd1\x83\xd0\xb6\xd0\xb5 \xd1\x81\xd1\x83\xd1\x89\xd0\xb5\xd1\x81\xd1\x82\xd0\xb2\xd1\x83\xd0\xb5\xd1\x82"));
			if (overwriteText)
			{
				if (!overwriteBox)
					overwriteBox = box;
				if (box->objectName() == QLatin1String("workspaceOverwriteConfirm"))
					ownIncident = true;
			}
			else if (box->standardButtons() == QMessageBox::Ok && !errorBox)
				errorBox = box;
		}
		if (overwriteBox)
		{
			anyConfirm = true;
			if (!_confirmInFlight)
			{
				_confirmInFlight = true;
				if (ownIncident)
				{
					++_confirmsOwn;
					QStringList captions;
					for (auto *candidate : overwriteBox->findChildren<QPushButton *>())
						if (candidate->isVisible())
							captions << captionOf(candidate);
					line(QStringLiteral("confirm-own buttons=%1 text=%2").arg(captions.join('|'), overwriteBox->text()));
				}
				else
				{
					++_confirmsNative;
					line(QStringLiteral("confirm-native class=%1 text=%2").arg(QString::fromLatin1(overwriteBox->metaObject()->className()), overwriteBox->text()));
				}
				if (!_scenario->overwrite)
					_cancelShell = true;
				clickConfirm(overwriteBox, _scenario->overwrite);
				return;
			}
		}
		else if (errorBox)
		{
			anyError = true;
			if (!_errorInFlight)
			{
				_errorInFlight = true;
				++_errors;
				line(QStringLiteral("error-box text=%1").arg(errorBox->text()));
				if (auto *ok = errorBox->button(QMessageBox::Ok))
					QTimer::singleShot(0, ok, [ok] { QTest::mouseClick(ok, Qt::LeftButton); });
				return;
			}
		}
		if (!anyConfirm)
			_confirmInFlight = false;
		if (!anyError)
			_errorInFlight = false;

		switch (_state)
		{
			case FindShell:
				_shell = findShell();
				if (_shell)
				{
					line(QStringLiteral("shell=") + _shell->metaObject()->className());
					_state = Filter;
				}
				return;
			case Filter:
				if (_shell && selectAllFilesFilter(_shell))
					_state = Type;
				return;
			case Type:
				if (_shell)
					if (auto *field = filenameField(_shell))
					{
						field->setFocus();
						field->selectAll();
						QTest::keyClicks(field, _scenario->typed);
						line(QStringLiteral("typed=") + field->text());
						_state = SaveClick;
					}
				return;
			case SaveClick:
				if (_shell)
					if (auto *save = dialogButtonAny(_shell, {QStringLiteral("Save"), QString::fromUtf8("\xd0\xa1\xd0\be\xd1\x85\xd1\x80\xd0\xb0\xd0\xbd\xd0\xb8\xd1\x82\xd1\x8c")}))
					{
						line("save-clicked");
						_state = Watch;
						QTimer::singleShot(0, save, [save] { QTest::mouseClick(save, Qt::LeftButton); });
					}
				return;
			case Watch:
				if (_cancelShell && _shell && _shell->isVisible())
					if (auto *cancel = dialogButtonAny(_shell, {QStringLiteral("Cancel"), QString::fromUtf8("\xd0\x9e\xd1\x82\xd0\xbc\xd0\xb5\xd0\xbd\xd0\xb0")}))
					{
						_cancelShell = false;
						QTimer::singleShot(0, cancel, [cancel] { QTest::mouseClick(cancel, Qt::LeftButton); });
					}
				return;
		}
	}

	const Scenario *_scenario = nullptr;
	QTimer *_timer = nullptr;
	bool _active = false;
	int _ticks = 0;
	int _state = FindShell;
	int _confirmsOwn = 0, _confirmsNative = 0, _errors = 0;
	bool _confirmInFlight = false, _errorInFlight = false, _cancelShell = false;
	QWidget *_shell = nullptr;
};

}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	const QString area = QFileInfo(QCoreApplication::applicationFilePath()).absolutePath();
	QMainWindow window;
	window.show();
	Driver driver;
	for (int index = 0; index < scenarios.size(); ++index)
	{
		const auto &scenario = scenarios[index];
		const auto only = qEnvironmentVariable("TEST_ONLY");
		if (!only.isEmpty() && scenario.name != QLatin1String(only.toLatin1()))
			continue;
		const QString fixture = area + QStringLiteral("/fixture") + QString::number(index);
		if (QFileInfo::exists(fixture))
			QDir(fixture).removeRecursively();
		QDir().mkpath(fixture);
		const auto seed = fixture + QStringLiteral("/seed.xml");
		QFile input(seed);
		if (!input.open(QIODevice::WriteOnly))
			qFatal("cannot write seed");
		input.write("<NotepadPlus>\n    <Project name=\"ProbeProject\">\n        <File name=\"file.rs\" />\n    </Project>\n</NotepadPlus>\n");
		input.close();
		if (scenario.name != QLatin1String("newname"))
		{
			QFile target(fixture + QStringLiteral("/existing.nppwsp"));
			if (!target.open(QIODevice::WriteOnly))
				qFatal("cannot write target fixture");
			target.write("sentinel-previous-bytes");
			target.close();
		}
		if (scenario.readOnlyDirectory)
			QFile::setPermissions(fixture, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
		auto *panel = new ProjectPanel(&window, 0, [](const QString &) {}, [](int) {},
			[] { return QStringLiteral("nppwsp"); });
		window.addDockWidget(Qt::LeftDockWidgetArea, panel);
		if (!panel->openWorkspace(seed, true))
			qFatal("seed workspace did not load");
		line(QStringLiteral("scenario-start=") + scenario.name);
		driver.begin(scenario);
		const bool saved = panel->saveWorkspaceAs(true);
		if (scenario.readOnlyDirectory)
			QFile::setPermissions(fixture, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
		const auto target = fixture + QStringLiteral("/existing.nppwsp");
		const auto bytes = readFile(target);
		const auto created = QFileInfo::exists(fixture + QStringLiteral("/newname.nppwsp"));
		const auto validNew = validWorkspaceXml(readFile(fixture + QStringLiteral("/newname.nppwsp")));
		line(QStringLiteral("RESULT scenario=%1 own=%2 native=%3 errors=%4 saved=%5 preserved=%6 valid=%7 created=%8 createdvalid=%9 extensionless=%10")
			.arg(scenario.name).arg(driver.ownConfirms()).arg(driver.nativeConfirms()).arg(driver.errors()).arg(saved ? 1 : 0)
			.arg(bytes == "sentinel-previous-bytes" ? 1 : 0).arg(validWorkspaceXml(bytes) ? 1 : 0)
			.arg(created ? 1 : 0).arg(validNew ? 1 : 0).arg(QFileInfo::exists(fixture + QStringLiteral("/existing")) ? 1 : 0));
		delete panel;
	}
	line("ALL-DONE");
	return 0;
}
