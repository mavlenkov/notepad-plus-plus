#pragma once

// Port of the Tools menu hash commands: HashFromTextDlg/HashFromFilesDlg from
// PowerEditor/src/MISC/md5/md5Dlgs.cpp and the GENERATEINTOCLIPBOARD handlers
// from PowerEditor/src/NppCommands.cpp. Digests use QCryptographicHash.
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QCryptographicHash>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QApplication>
#include <QClipboard>
#include <QVBoxLayout>

#include <ScintillaEditBase.h>

#include "ui-language.h"

namespace NppHash
{
enum class Algorithm { Md5, Sha1, Sha256, Sha512 };

inline QCryptographicHash::Algorithm qtAlgorithm(Algorithm algorithm)
{
	switch (algorithm)
	{
	case Algorithm::Md5: return QCryptographicHash::Md5;
	case Algorithm::Sha1: return QCryptographicHash::Sha1;
	case Algorithm::Sha256: return QCryptographicHash::Sha256;
	case Algorithm::Sha512: return QCryptographicHash::Sha512;
	}
	return QCryptographicHash::Md5;
}

inline const char *dialogStem(Algorithm algorithm)
{
	switch (algorithm)
	{
	case Algorithm::Md5: return "MD5";
	case Algorithm::Sha1: return "SHA1";
	case Algorithm::Sha256: return "SHA256";
	case Algorithm::Sha512: return "SHA512";
	}
	return "MD5";
}

inline QString digest(const QByteArray &bytes, Algorithm algorithm)
{
	return QString::fromLatin1(QCryptographicHash::hash(bytes, qtAlgorithm(algorithm)).toHex());
}

// Streams the file through the digest without any recoding, including bytes after NUL.
inline bool digestFile(const QString &path, Algorithm algorithm, QString &result)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return false;
	QCryptographicHash hash(qtAlgorithm(algorithm));
	QByteArray block;
	while (!file.atEnd())
	{
		block = file.read(65536);
		if (block.isEmpty() && file.error() != QFile::NoError)
			return false;
		hash.addData(block);
	}
	result = QString::fromLatin1(hash.result().toHex());
	return true;
}

// Splits like std::getline on the upstream wide stream: '\n' is the separator,
// a trailing separator does not produce a final empty line.
inline QStringList upstreamLines(const QString &text)
{
	QStringList lines;
	int from = 0;
	while (true)
	{
		const int newline = text.indexOf(QLatin1Char('\n'), from);
		if (newline < 0)
		{
			if (from < text.size())
				lines.append(text.mid(from));
			break;
		}
		lines.append(text.mid(from, newline - from));
		from = newline + 1;
		if (from == text.size())
			break;
	}
	return lines;
}

inline QString digestPerLine(const QString &text, Algorithm algorithm)
{
	QString result;
	for (QString line : upstreamLines(text))
	{
		if (line.endsWith(QLatin1Char('\r')))
			line.chop(1);
		if (!line.isEmpty())
			result += digest(line.toUtf8(), algorithm);
		result += QStringLiteral("\r\n");
	}
	return result;
}

inline QString digestWhole(const QString &text, Algorithm algorithm)
{
	// The upstream multiline EDIT control stores line breaks as CRLF and GetDlgItemText
	// returns them verbatim, so the digested UTF-8 bytes carry \r\n even though the Qt
	// edit normalizes its display to LF. Per-line mode is unaffected: line breaks never
	// enter the digested bytes there.
	auto win32Bytes = text;
	win32Bytes.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
	return digest(win32Bytes.toUtf8(), algorithm);
}

// Qt text edits normalize CRLF to LF on display; the clipboard keeps the upstream CRLF.
inline QString upstreamClipboardText(QString text)
{
	return text.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
}

class HashFromTextDialog : public QDialog
{
public:
	HashFromTextDialog(QWidget *parent, Algorithm algorithm) : QDialog(parent), _algorithm(algorithm)
	{
		const auto stem = dialogStem(algorithm);
		const auto section = QByteArray(stem) + "FromTextDlg";
		setObjectName(QString::fromLatin1(stem) + QStringLiteral("FromTextDlg"));
		setWindowTitle(NppUiLanguage::attribute(section.constData(), "title"));
		setWindowFlag(Qt::WindowContextHelpButtonHint, false);
		auto *layout = new QVBoxLayout(this);
		_perLine = new QCheckBox(NppUiLanguage::dialog(section.constData(), 1932), this);
		_perLine->setObjectName(QStringLiteral("hashEachLine"));
		layout->addWidget(_perLine);
		_input = new QPlainTextEdit(this);
		_input->setObjectName(QStringLiteral("hashTextInput"));
		layout->addWidget(_input, 1);
		_result = new QPlainTextEdit(this);
		_result->setObjectName(QStringLiteral("hashTextResult"));
		_result->setReadOnly(true);
		layout->addWidget(_result, 1);
		auto *buttons = new QHBoxLayout;
		buttons->addStretch();
		_copy = new QPushButton(NppUiLanguage::dialog(section.constData(), 1934), this);
		_copy->setObjectName(QStringLiteral("hashTextCopy"));
		auto *close = new QPushButton(NppUiLanguage::dialog(section.constData(), 2), this);
		close->setObjectName(QStringLiteral("hashTextClose"));
		buttons->addWidget(_copy);
		buttons->addWidget(close);
		layout->addLayout(buttons);
		resize(560, 420);

		connect(_input, &QPlainTextEdit::textChanged, this, &HashFromTextDialog::regenerate);
		connect(_perLine, &QCheckBox::toggled, this, &HashFromTextDialog::regenerate);
		connect(_copy, &QPushButton::clicked, this, [this] {
			const auto text = upstreamClipboardText(_result->toPlainText());
			if (!text.isEmpty())
				QApplication::clipboard()->setText(text);
		});
		connect(close, &QPushButton::clicked, this, &QWidget::hide);
	}

	void regenerate()
	{
		const auto text = _input->toPlainText();
		if (text.isEmpty())
		{
			_result->setPlainText(QString());
			return;
		}
		_result->setPlainText(_perLine->isChecked() ? digestPerLine(text, _algorithm) : digestWhole(text, _algorithm));
	}

private:
	Algorithm _algorithm;
	QCheckBox *_perLine;
	QPlainTextEdit *_input, *_result;
	QPushButton *_copy;
};

class HashFromFilesDialog : public QDialog
{
public:
	HashFromFilesDialog(QWidget *parent, Algorithm algorithm) : QDialog(parent), _algorithm(algorithm)
	{
		const auto stem = dialogStem(algorithm);
		const auto section = QByteArray(stem) + "FromFilesDlg";
		setObjectName(QString::fromLatin1(stem) + QStringLiteral("FromFilesDlg"));
		setWindowTitle(NppUiLanguage::attribute(section.constData(), "title"));
		setWindowFlag(Qt::WindowContextHelpButtonHint, false);
		auto *layout = new QVBoxLayout(this);
		_browse = new QPushButton(NppUiLanguage::dialog(section.constData(), 1922), this);
		_browse->setObjectName(QStringLiteral("hashFilesBrowse"));
		layout->addWidget(_browse, 0, Qt::AlignLeft);
		_paths = new QPlainTextEdit(this);
		_paths->setObjectName(QStringLiteral("hashFilesPaths"));
		_paths->setReadOnly(true);
		layout->addWidget(_paths, 1);
		_result = new QPlainTextEdit(this);
		_result->setObjectName(QStringLiteral("hashFilesResult"));
		_result->setReadOnly(true);
		layout->addWidget(_result, 1);
		auto *buttons = new QHBoxLayout;
		buttons->addStretch();
		_copy = new QPushButton(NppUiLanguage::dialog(section.constData(), 1924), this);
		_copy->setObjectName(QStringLiteral("hashFilesCopy"));
		auto *close = new QPushButton(NppUiLanguage::dialog(section.constData(), 2), this);
		close->setObjectName(QStringLiteral("hashFilesClose"));
		buttons->addWidget(_copy);
		buttons->addWidget(close);
		layout->addLayout(buttons);
		resize(560, 420);

		connect(_browse, &QPushButton::clicked, this, [this] {
			const auto files = QFileDialog::getOpenFileNames(this, windowTitle());
			if (!files.isEmpty())
				addFiles(files);
		});
		connect(_copy, &QPushButton::clicked, this, [this] {
			const auto text = upstreamClipboardText(_result->toPlainText());
			if (!text.isEmpty())
				QApplication::clipboard()->setText(text);
		});
		connect(close, &QPushButton::clicked, this, &QWidget::hide);
	}

	// Upstream: MD5 silently skips unreadable files; the SHA family aborts the whole
	// batch on the first unreadable file leaving both edits untouched.
	void addFiles(const QStringList &files)
	{
		QString paths, results;
		for (const auto &path : files)
		{
			QString hex;
			if (!digestFile(path, _algorithm, hex))
			{
				if (_algorithm == Algorithm::Md5)
					continue;
				return;
			}
			paths += path + QStringLiteral("\r\n");
			results += hex + QStringLiteral("  ") + QFileInfo(path).fileName() + QStringLiteral("\r\n");
		}
		if (!paths.isEmpty() && !results.isEmpty())
		{
			_paths->setPlainText(paths);
			_result->setPlainText(results);
		}
	}

private:
	Algorithm _algorithm;
	QPushButton *_browse, *_copy;
	QPlainTextEdit *_paths, *_result;
};

// IDM_TOOL_*_GENERATEINTOCLIPBOARD: single non-empty selection only; upstream hashes
// the selection as a NUL-terminated byte string in the document encoding.
inline void selectionIntoClipboard(ScintillaEditBase &editor, Algorithm algorithm)
{
	if (editor.send(SCI_GETSELECTIONS) != 1)
		return;
	const auto start = editor.send(SCI_GETSELECTIONSTART);
	const auto end = editor.send(SCI_GETSELECTIONEND);
	if (end <= start)
		return;
	QByteArray bytes(end - start + 1, '\0');
	editor.send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(bytes.data()));
	bytes.truncate(qstrlen(bytes.constData()));
	if (bytes.isEmpty())
		return;
	QApplication::clipboard()->setText(digest(bytes, algorithm));
}

inline Algorithm algorithmFor(int id)
{
	switch (id)
	{
	case IDM_TOOL_MD5_GENERATE: case IDM_TOOL_MD5_GENERATEFROMFILE: case IDM_TOOL_MD5_GENERATEINTOCLIPBOARD:
		return Algorithm::Md5;
	case IDM_TOOL_SHA1_GENERATE: case IDM_TOOL_SHA1_GENERATEFROMFILE: case IDM_TOOL_SHA1_GENERATEINTOCLIPBOARD:
		return Algorithm::Sha1;
	case IDM_TOOL_SHA256_GENERATE: case IDM_TOOL_SHA256_GENERATEFROMFILE: case IDM_TOOL_SHA256_GENERATEINTOCLIPBOARD:
		return Algorithm::Sha256;
	default:
		return Algorithm::Sha512;
	}
}
}
