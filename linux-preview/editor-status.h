#pragma once

#include <algorithm>
#include <array>
#include <functional>
#include <utility>
#include <vector>

#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QStatusBar>
#include <QTimer>

#include "ScintillaEditBase.h"

class EditorStatus final : public QStatusBar
{
public:
	enum class Part { Language, Size, Position, Endings, Charset, Typing };
	using Activate = std::function<void(Part, QPoint)>;

	EditorStatus(QWidget *parent, Activate activate) : QStatusBar(parent), _activate(std::move(activate))
	{
		// Widths at 96 DPI in Notepad_plus.cpp. Qt measures them in logical pixels.
		constexpr int widths[] = {0, 220, 260, 110, 120, 45};
		constexpr const char *names[] = {"statusLanguage", "statusSize", "statusPosition", "statusEndings", "statusCharset", "statusTyping"};
		for (size_t i = 0; i < _fields.size(); ++i)
		{
			auto *field = new Field(widths[i], this);
			field->setObjectName(QString::fromLatin1(names[i]));
			field->setTextFormat(Qt::PlainText);
			field->setIndent(5);
			field->installEventFilter(this);
			_fields[i] = field;
			if (i == 0)
				addWidget(field, 1);
			else
				addPermanentWidget(field);
		}
		// QStatusBar temporarily replaces the language pane with command feedback.
		// Restore the pane even if a caller uses showMessage() with its default timeout.
		_notice.setSingleShot(true);
		connect(&_notice, &QTimer::timeout, this, &QStatusBar::clearMessage);
		connect(this, &QStatusBar::messageChanged, this, [this](const QString &message) {
			if (message.isEmpty())
				_notice.stop();
			else
				_notice.start(3500);
		});
	}

	void setDocument(ScintillaEditBase &page, const QString &description, unsigned encoding, const char *endings)
	{
		if (_page != &page)
		{
			// In Notepad++ overtype belongs to the editor view shared by its tabs.
			// Each Linux tab has a Scintilla widget, so transfer the active view's mode.
			if (_page)
				_overType = _page->send(SCI_GETOVERTYPE) != 0;
			page.send(SCI_SETOVERTYPE, _overType);
		}
		_page = &page;
		field(Part::Language)->setText(description);
		const QString eol = eolName(page.send(SCI_GETEOLMODE));
		// Preserve the preview's distinction between mixed endings and the editing mode.
		const QString detail = QString::fromUtf8(endings ? endings : "");
		auto *format = field(Part::Endings);
		format->setText(detail == QStringLiteral("Смешанные") ? detail : eol);
		format->setToolTip(detail == QStringLiteral("Смешанные")
			? tr("Смешанные окончания строк. При вводе: %1").arg(eol) : eol);
		if (detail.contains(QStringLiteral("при вводе")))
			format->setToolTip(tr("Перевод строки при вводе: %1").arg(eol));
		static constexpr std::array<const char *, 4> charsets{"UTF-8", "UTF-8-BOM", "UTF-16 LE BOM", "UTF-16 BE BOM"};
		field(Part::Charset)->setText(encoding < charsets.size() ? QString::fromLatin1(charsets[encoding]) : QString());
		refresh(page);
	}

	void refresh(const ScintillaEditBase &page)
	{
		field(Part::Size)->setText(tr("длина: %1    строк: %2").arg(number(page.send(SCI_GETLENGTH)), number(page.send(SCI_GETLINECOUNT))));
		const auto pos = page.send(SCI_GETCURRENTPOS);
		field(Part::Position)->setText(tr("Стр: %1    Кол: %2    %3").arg(number(page.send(SCI_LINEFROMPOSITION, pos) + 1),
			number(page.send(SCI_GETCOLUMN, pos) + 1), selection(page, pos)));
		_overType = page.send(SCI_GETOVERTYPE) != 0;
		field(Part::Typing)->setText(_overType ? QStringLiteral("OVR") : QStringLiteral("INS"));
	}

protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		const bool single = event->type() == QEvent::MouseButtonPress;
		const bool twice = event->type() == QEvent::MouseButtonDblClick;
		const bool released = event->type() == QEvent::MouseButtonRelease;
		if (single || twice || released)
		{
			auto *mouse = static_cast<QMouseEvent *>(event);
			auto item = std::find(_fields.begin(), _fields.end(), object);
			if (item != _fields.end())
			{
				const auto part = static_cast<Part>(item - _fields.begin());
				const bool left = mouse->button() == Qt::LeftButton;
				const bool popup = part == Part::Language || part == Part::Endings || part == Part::Charset;
				if (part == Part::Typing && left && single && _page)
				{
					_page->send(SCI_SETOVERTYPE, !_page->send(SCI_GETOVERTYPE));
					refresh(*_page);
					_page->setFocus();
					return true;
				}
				if (_activate && ((part != Part::Typing && left && twice)
					|| (popup && released && mouse->button() == Qt::RightButton)))
				{
					_activate(part, mouse->globalPosition().toPoint());
					return true;
				}
			}
		}
		return QStatusBar::eventFilter(object, event);
	}

private:
	class Field final : public QLabel
	{
	public:
		Field(int width, QWidget *parent) : QLabel(parent), _width(width) {}

		QSize sizeHint() const override
		{
			auto size = QLabel::sizeHint();
			if (_width)
				size.setWidth(_width);
			return size;
		}
		QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }

	protected:
		void paintEvent(QPaintEvent *event) override
		{
			QLabel::paintEvent(event);
			if (_width)
			{
				QPainter painter(this);
				painter.setPen(palette().color(QPalette::Midlight));
				painter.drawLine(0, 2, 0, height() - 3);
			}
		}
	private:
		int _width;
	};

	std::array<Field *, 6> _fields{};
	QPointer<ScintillaEditBase> _page;
	bool _overType = false;
	Activate _activate;
	QTimer _notice;

	Field *field(Part part) const { return _fields[static_cast<size_t>(part)]; }
	static QString number(qintptr value) { return QLocale().toString(static_cast<qlonglong>(value)); }

	static QString eolName(qintptr mode)
	{
		switch (mode)
		{
			case SC_EOL_CRLF: return QStringLiteral("Windows (CR LF)");
			case SC_EOL_CR: return QStringLiteral("Macintosh (CR)");
			case SC_EOL_LF: return QStringLiteral("Unix (LF)");
			default: return QStringLiteral("Unknown");
		}
	}

	static QString selection(const ScintillaEditBase &page, qintptr pos)
	{
		const auto count = page.send(SCI_GETSELECTIONS);
		if (count == 1 && page.send(SCI_GETSELECTIONEMPTY))
			return tr("Поз: %1").arg(number(pos + 1));

		const bool rectangle = count > 1 && page.send(SCI_SELECTIONISRECTANGLE);
		// The upstream formatter omits the line tally after 99 stream selections.
		const bool countLines = !rectangle && count <= 99;
		std::vector<std::pair<qintptr, qintptr>> ranges;
		qintptr characters = 0, width = 0;
		bool equalWidths = true;
		for (qintptr i = 0; i < count; ++i)
		{
			const auto start = page.send(SCI_GETSELECTIONNSTART, i);
			const auto end = page.send(SCI_GETSELECTIONNEND, i);
			const qintptr selected = page.send(SCI_COUNTCHARACTERS, start, end);
			characters += selected;
			if (rectangle)
			{
				equalWidths = equalWidths && (i == 0 || width == selected);
				width = std::max(width, selected);
			}
			else if (countLines)
			{
				const auto first = page.send(SCI_LINEFROMPOSITION, start);
				auto last = page.send(SCI_LINEFROMPOSITION, end);
				if (first != last && end == page.send(SCI_POSITIONFROMLINE, last))
					--last; // The following line has no selected character.
				ranges.emplace_back(first, last);
			}
		}
		if (rectangle)
			return tr("Выд: %1x%2%3%4").arg(number(count), number(width), equalWidths ? QStringLiteral(" = ") : QStringLiteral(" -> "), number(characters));

		std::sort(ranges.begin(), ranges.end());
		qintptr lines = 0, previous = -1;
		for (const auto &[first, last] : ranges)
		{
			lines += std::max<qintptr>(0, last - std::max(first, previous + 1) + 1);
			previous = std::max(previous, last);
		}
		if (count == 1)
			return tr("Выд: %1 | %2").arg(number(characters), number(lines));
		return tr("Выд %1 : %2 | %3").arg(number(count), number(characters), countLines ? number(lines) : QStringLiteral("..."));
	}
};
