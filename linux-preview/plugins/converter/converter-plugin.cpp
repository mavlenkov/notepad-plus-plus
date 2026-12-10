// Converter native plugin for the Notepad++ Linux preview.
//
// Implements the standard NppConverter command set shipped with Notepad++:
//   - ASCII -> HEX
//   - HEX -> ASCII
//   - Conversion Panel (live ASCII / Decimal / Hexadecimal / Binary / Octal panel)
//
// Text transformations apply to the active selection when non-empty, or to the
// entire document otherwise, as a single undoable target replacement.

#include "../../plugin-api.h"

#include <cstdint>
#include <string>

#include <QApplication>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

#include "Scintilla.h"

namespace {

const NppPluginHostV1 *host = nullptr;
void *hostUser = nullptr;

intptr_t sci(unsigned int message, uintptr_t wParam = 0, intptr_t lParam = 0)
{
	return host->scintilla(message, wParam, lParam);
}

struct WorkText {
	std::string text;
	intptr_t start = 0;
	intptr_t end = 0;
	bool hasSelection = false;
};

WorkText workText()
{
	WorkText work;
	const intptr_t selStart = sci(SCI_GETSELECTIONSTART);
	const intptr_t selEnd = sci(SCI_GETSELECTIONEND);
	if (selEnd > selStart) {
		work.start = selStart;
		work.end = selEnd;
		work.hasSelection = true;
		work.text.resize(static_cast<size_t>(selEnd - selStart) + 1, '\0');
		Sci_TextRangeFull range{};
		range.chrg.cpMin = selStart;
		range.chrg.cpMax = selEnd;
		range.lpstrText = work.text.data();
		sci(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<intptr_t>(&range));
		work.text.resize(static_cast<size_t>(selEnd - selStart));
	}
	else {
		const intptr_t length = sci(SCI_GETLENGTH);
		work.end = length;
		work.text.resize(static_cast<size_t>(length) + 1, '\0');
		sci(SCI_GETTEXT, static_cast<uintptr_t>(length + 1), reinterpret_cast<intptr_t>(work.text.data()));
		work.text.resize(static_cast<size_t>(length));
	}
	return work;
}

void setWorkText(const WorkText &work, const std::string &result)
{
	sci(SCI_SETTARGETSTART, static_cast<uintptr_t>(work.start));
	sci(SCI_SETTARGETEND, static_cast<uintptr_t>(work.end));
	sci(SCI_REPLACETARGET, static_cast<uintptr_t>(result.size()), reinterpret_cast<intptr_t>(result.data()));
	if (work.hasSelection)
		sci(SCI_SETSEL, static_cast<uintptr_t>(work.start), work.start + static_cast<intptr_t>(result.size()));
}

bool ensureWritable(const char *title)
{
	if (sci(SCI_GETREADONLY)) {
		host->messageBox(hostUser, 1, title, "The current document is read-only.");
		return false;
	}
	return true;
}

constexpr char kHexUpper[] = "0123456789ABCDEF";

int hexDigit(unsigned char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

std::string asciiToHex(const std::string &input)
{
	std::string out;
	out.reserve(input.size() * 2);
	for (unsigned char c : input) {
		out.push_back(kHexUpper[(c >> 4) & 0x0F]);
		out.push_back(kHexUpper[c & 0x0F]);
	}
	return out;
}

bool hexToAscii(const std::string &input, std::string &output, std::string &error)
{
	output.clear();
	std::string digits;
	digits.reserve(input.size());
	for (unsigned char c : input) {
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
			continue;
		if (hexDigit(c) < 0) {
			error = "Invalid hexadecimal character encountered.";
			return false;
		}
		digits.push_back(static_cast<char>(c));
	}
	if (digits.size() % 2 != 0) {
		error = "Invalid hexadecimal length: an even number of hex digits is required.";
		return false;
	}
	output.reserve(digits.size() / 2);
	for (size_t i = 0; i < digits.size(); i += 2) {
		const int hi = hexDigit(static_cast<unsigned char>(digits[i]));
		const int lo = hexDigit(static_cast<unsigned char>(digits[i + 1]));
		output.push_back(static_cast<char>((hi << 4) | lo));
	}
	return true;
}

class ConversionPanelDialog final : public QDialog {
public:
	explicit ConversionPanelDialog(QWidget *parent)
		: QDialog(parent)
	{
		setObjectName(QStringLiteral("converterPanelDialog"));
		setWindowTitle(QStringLiteral("Conversion Panel"));
		setModal(false);

		auto *layout = new QVBoxLayout(this);
		auto *form = new QFormLayout();

		_ascii = new QLineEdit(this);
		_ascii->setObjectName(QStringLiteral("converterAscii"));
		_ascii->setMaxLength(1);
		_dec = new QLineEdit(this);
		_dec->setObjectName(QStringLiteral("converterDec"));
		_hex = new QLineEdit(this);
		_hex->setObjectName(QStringLiteral("converterHex"));
		_bin = new QLineEdit(this);
		_bin->setObjectName(QStringLiteral("converterBin"));
		_oct = new QLineEdit(this);
		_oct->setObjectName(QStringLiteral("converterOct"));

		form->addRow(QStringLiteral("ASCII:"), _ascii);
		form->addRow(QStringLiteral("Decimal:"), _dec);
		form->addRow(QStringLiteral("Hexadecimal:"), _hex);
		form->addRow(QStringLiteral("Binary:"), _bin);
		form->addRow(QStringLiteral("Octal:"), _oct);
		layout->addLayout(form);

		auto *buttons = new QHBoxLayout();
		auto *clearBtn = new QPushButton(QStringLiteral("Clear"), this);
		auto *closeBtn = new QPushButton(QStringLiteral("Close"), this);
		buttons->addStretch();
		buttons->addWidget(clearBtn);
		buttons->addWidget(closeBtn);
		layout->addLayout(buttons);

		connect(_ascii, &QLineEdit::textEdited, this, [this](const QString &text) { onAsciiEdited(text); });
		connect(_dec, &QLineEdit::textEdited, this, [this](const QString &text) { onNumberEdited(text, 10, _dec); });
		connect(_hex, &QLineEdit::textEdited, this, [this](const QString &text) { onNumberEdited(text, 16, _hex); });
		connect(_bin, &QLineEdit::textEdited, this, [this](const QString &text) { onNumberEdited(text, 2, _bin); });
		connect(_oct, &QLineEdit::textEdited, this, [this](const QString &text) { onNumberEdited(text, 8, _oct); });
		connect(clearBtn, &QPushButton::clicked, this, [this] { clearAll(nullptr); });
		connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

		resize(320, 210);
	}

private:
	QLineEdit *_ascii = nullptr;
	QLineEdit *_dec = nullptr;
	QLineEdit *_hex = nullptr;
	QLineEdit *_bin = nullptr;
	QLineEdit *_oct = nullptr;
	bool _updating = false;

	void clearAll(QLineEdit *except)
	{
		_updating = true;
		for (QLineEdit *field : {_ascii, _dec, _hex, _bin, _oct}) {
			if (field != except)
				field->clear();
		}
		_updating = false;
	}

	void applyValue(int value, QLineEdit *source)
	{
		_updating = true;
		if (source != _ascii) {
			if (value >= 32 && value <= 126)
				_ascii->setText(QString(QChar(value)));
			else
				_ascii->clear();
		}
		if (source != _dec)
			_dec->setText(QString::number(value, 10));
		if (source != _hex)
			_hex->setText(QString::number(value, 16).toUpper().rightJustified(2, QLatin1Char('0')));
		if (source != _bin)
			_bin->setText(QString::number(value, 2).rightJustified(8, QLatin1Char('0')));
		if (source != _oct)
			_oct->setText(QString::number(value, 8).rightJustified(3, QLatin1Char('0')));
		_updating = false;
	}

	void onAsciiEdited(const QString &text)
	{
		if (_updating)
			return;
		if (text.isEmpty()) {
			clearAll(_ascii);
			return;
		}
		const uint code = text.at(0).unicode();
		if (code > 255) {
			clearAll(_ascii);
			return;
		}
		applyValue(static_cast<int>(code), _ascii);
	}

	void onNumberEdited(const QString &text, int base, QLineEdit *source)
	{
		if (_updating)
			return;
		const QString trimmed = text.trimmed();
		if (trimmed.isEmpty()) {
			clearAll(source);
			return;
		}
		bool ok = false;
		const int value = trimmed.toInt(&ok, base);
		if (!ok || value < 0 || value > 255) {
			clearAll(source);
			return;
		}
		applyValue(value, source);
	}
};

QPointer<ConversionPanelDialog> panelDialog;

void cmdAsciiToHex(void *)
{
	if (!ensureWritable("Converter"))
		return;
	const WorkText work = workText();
	setWorkText(work, asciiToHex(work.text));
}

void cmdHexToAscii(void *)
{
	if (!ensureWritable("Converter"))
		return;
	const WorkText work = workText();
	std::string result, error;
	if (!hexToAscii(work.text, result, error)) {
		host->messageBox(hostUser, 1, "Converter - HEX -> ASCII", error.c_str());
		return;
	}
	setWorkText(work, result);
}

void cmdConversionPanel(void *)
{
	if (!panelDialog) {
		QWidget *parent = QApplication::activeWindow();
		panelDialog = new ConversionPanelDialog(parent);
		panelDialog->setAttribute(Qt::WA_DeleteOnClose);
	}
	panelDialog->show();
	panelDialog->raise();
	panelDialog->activateWindow();
}

} // namespace

extern "C" int nppPluginEntry(const NppPluginHostV1 *interface, void *user)
{
	if (!interface || !interface->scintilla || !interface->addCommand)
		return 1;
	host = interface;
	hostUser = user;
	interface->addCommand(user, "Converter", "ASCII -> HEX", nullptr, cmdAsciiToHex, nullptr);
	interface->addCommand(user, "Converter", "HEX -> ASCII", nullptr, cmdHexToAscii, nullptr);
	interface->addCommand(user, "Converter", "Conversion Panel", nullptr, cmdConversionPanel, nullptr);
	return 0;
}
