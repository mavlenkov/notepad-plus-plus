#pragma once

// Port of PowerEditor/src/WinControls/AnsiCharPanel/ansiCharPanel.cpp and
// asciiListView.cpp: the dockable ASCII insertion table, its six nativeLang
// columns, code-page dependent character names and the two-step insertion
// (replace the selection, then add text) that intentionally remains two Undo
// operations in the editor.

#include "ScintillaEditBase.h"
#include "encodings.h"
#include "ui-language.h"

#include <QDockWidget>
#include <QHeaderView>
#include <QKeyEvent>
#include <QTreeWidget>

#include <functional>

class CharacterPanel final : public QDockWidget
{
public:
	using ActiveEditor = std::function<ScintillaEditBase *()>;

	class Table final : public QTreeWidget
	{
	public:
		explicit Table(QWidget *parent) : QTreeWidget(parent) {}
		std::function<void(int)> onReturn;
	protected:
		void keyPressEvent(QKeyEvent *event) override
		{
			if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && currentItem())
			{
				if (onReturn)
					onReturn(indexOfTopLevelItem(currentItem()));
				event->accept();
				return;
			}
			QTreeWidget::keyPressEvent(event);
		}
	};

	CharacterPanel(QWidget *parent, ActiveEditor active) :
		QDockWidget(NppUiLanguage::panel("AsciiInsertion", "PanelTitle"), parent), _active(std::move(active))
	{
		setObjectName(QStringLiteral("characterPanel"));
		_table = new Table(this);
		_table->setObjectName(QStringLiteral("characterPanelTable"));
		_table->setColumnCount(6);
		_table->setRootIsDecorated(false);
		_table->setUniformRowHeights(true);
		_table->setSelectionBehavior(QAbstractItemView::SelectRows);
		_table->setSelectionMode(QAbstractItemView::SingleSelection);
		_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
		_table->setHeaderLabels({
			NppUiLanguage::panel("AsciiInsertion", "ColumnVal"),
			NppUiLanguage::panel("AsciiInsertion", "ColumnHex"),
			NppUiLanguage::panel("AsciiInsertion", "ColumnChar"),
			NppUiLanguage::panel("AsciiInsertion", "ColumnHtmlName"),
			NppUiLanguage::panel("AsciiInsertion", "ColumnHtmlNumber"),
			NppUiLanguage::panel("AsciiInsertion", "ColumnHtmlHexNb")});
		for (int column = 0; column < 6; ++column)
			_table->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
		setWidget(_table);
		setFocusProxy(_table);
		_table->onReturn = [this](int row) { insertChar(row); };
		connect(_table, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int column) {
			if (!item)
				return;
			const int row = _table->indexOfTopLevelItem(item);
			if (column == 2)
				insertChar(row);
			else
				insertText(item->text(column).toUtf8());
		});
	}

	void setDocument(unsigned encoding, bool ansiMode)
	{
		// Upstream normalizes Unicode/ANSI buffers to codepage zero for this
		// table. Zero means the system ANSI codepage for decoding and selects
		// the CP1252 HTML entity table; an explicitly selected regional page
		// suppresses the entity columns except CP1252 itself.
		const bool generic = ansiMode || encoding <= 3;
		const int system = generic ? NppEncodings::systemAnsi() : -1;
		const int decoding = generic ? (system >= 0 ? system : 1252) : static_cast<int>(encoding);
		const unsigned key = (generic ? 0u : encoding) | (ansiMode ? 0x10000u : 0u);
		if (_encodingKey == key)
			return;
		_encodingKey = key;
		_decodingPage = decoding;
		_htmlEntities = generic || encoding == 1252;
		fill();
	}

private:
	ActiveEditor _active;
	Table *_table;
	unsigned _encodingKey = ~0u;
	int _decodingPage = 1252;
	bool _htmlEntities = true;

	static QString asciiName(unsigned char value)
	{
		switch (value)
		{
		case 0: return QStringLiteral("NULL");
		case 1: return QStringLiteral("SOH");
		case 2: return QStringLiteral("STX");
		case 3: return QStringLiteral("ETX");
		case 4: return QStringLiteral("EOT");
		case 5: return QStringLiteral("ENQ");
		case 6: return QStringLiteral("ACK");
		case 7: return QStringLiteral("BEL");
		case 8: return QStringLiteral("BS");
		case 9: return QStringLiteral("TAB");
		case 10: return QStringLiteral("LF");
		case 11: return QStringLiteral("VT");
		case 12: return QStringLiteral("FF");
		case 13: return QStringLiteral("CR");
		case 14: return QStringLiteral("SO");
		case 15: return QStringLiteral("SI");
		case 16: return QStringLiteral("DLE");
		case 17: return QStringLiteral("DC1");
		case 18: return QStringLiteral("DC2");
		case 19: return QStringLiteral("DC3");
		case 20: return QStringLiteral("DC4");
		case 21: return QStringLiteral("NAK");
		case 22: return QStringLiteral("SYN");
		case 23: return QStringLiteral("ETB");
		case 24: return QStringLiteral("CAN");
		case 25: return QStringLiteral("EM");
		case 26: return QStringLiteral("SUB");
		case 27: return QStringLiteral("ESC");
		case 28: return QStringLiteral("FS");
		case 29: return QStringLiteral("GS");
		case 30: return QStringLiteral("RS");
		case 31: return QStringLiteral("US");
		case 32: return QStringLiteral("Space");
		case 127: return QStringLiteral("DEL");
		default: return {};
		}
	}

	static QString htmlName(unsigned char value)
	{
		switch (value)
		{
		case 33: return QStringLiteral("&excl;");
		case 34: return QStringLiteral("&quot;");
		case 35: return QStringLiteral("&num;");
		case 36: return QStringLiteral("&dollar;");
		case 37: return QStringLiteral("&percnt;");
		case 38: return QStringLiteral("&amp;");
		case 39: return QStringLiteral("&apos;");
		case 40: return QStringLiteral("&lpar;");
		case 41: return QStringLiteral("&rpar;");
		case 42: return QStringLiteral("&ast;");
		case 43: return QStringLiteral("&plus;");
		case 44: return QStringLiteral("&comma;");
		case 45: return QStringLiteral("&minus;");
		case 46: return QStringLiteral("&period;");
		case 47: return QStringLiteral("&sol;");
		case 58: return QStringLiteral("&colon;");
		case 59: return QStringLiteral("&semi;");
		case 60: return QStringLiteral("&lt;");
		case 61: return QStringLiteral("&equals;");
		case 62: return QStringLiteral("&gt;");
		case 63: return QStringLiteral("&quest;");
		case 64: return QStringLiteral("&commat;");
		case 91: return QStringLiteral("&lbrack;");
		case 92: return QStringLiteral("&bsol;");
		case 93: return QStringLiteral("&rbrack;");
		case 94: return QStringLiteral("&Hat;");
		case 95: return QStringLiteral("&lowbar;");
		case 96: return QStringLiteral("&grave;");
		case 123: return QStringLiteral("&lbrace;");
		case 124: return QStringLiteral("&vert;");
		case 125: return QStringLiteral("&rbrace;");
		case 126: return QStringLiteral("");
		case 128: return QStringLiteral("&euro;");
		case 130: return QStringLiteral("&sbquo;");
		case 131: return QStringLiteral("&fnof;");
		case 132: return QStringLiteral("&bdquo;");
		case 133: return QStringLiteral("&hellip;");
		case 134: return QStringLiteral("&dagger;");
		case 135: return QStringLiteral("&Dagger;");
		case 136: return QStringLiteral("&circ;");
		case 137: return QStringLiteral("&permil;");
		case 138: return QStringLiteral("&Scaron;");
		case 139: return QStringLiteral("&lsaquo;");
		case 140: return QStringLiteral("&OElig;");
		case 142: return QStringLiteral("&Zcaron;");
		case 145: return QStringLiteral("&lsquo;");
		case 146: return QStringLiteral("&rsquo;");
		case 147: return QStringLiteral("&ldquo;");
		case 148: return QStringLiteral("&rdquo;");
		case 149: return QStringLiteral("&bull;");
		case 150: return QStringLiteral("&ndash;");
		case 151: return QStringLiteral("&mdash;");
		case 152: return QStringLiteral("&tilde;");
		case 153: return QStringLiteral("&trade;");
		case 154: return QStringLiteral("&scaron;");
		case 155: return QStringLiteral("&rsaquo;");
		case 156: return QStringLiteral("&oelig;");
		case 158: return QStringLiteral("&zcaron;");
		case 159: return QStringLiteral("&Yuml;");
		case 160: return QStringLiteral("&nbsp;");
		case 161: return QStringLiteral("&iexcl;");
		case 162: return QStringLiteral("&cent;");
		case 163: return QStringLiteral("&pound;");
		case 164: return QStringLiteral("&curren;");
		case 165: return QStringLiteral("&yen;");
		case 166: return QStringLiteral("&brvbar;");
		case 167: return QStringLiteral("&sect;");
		case 168: return QStringLiteral("&uml;");
		case 169: return QStringLiteral("&copy;");
		case 170: return QStringLiteral("&ordf;");
		case 171: return QStringLiteral("&laquo;");
		case 172: return QStringLiteral("&not;");
		case 173: return QStringLiteral("&shy;");
		case 174: return QStringLiteral("&reg;");
		case 175: return QStringLiteral("&macr;");
		case 176: return QStringLiteral("&deg;");
		case 177: return QStringLiteral("&plusmn;");
		case 178: return QStringLiteral("&sup2;");
		case 179: return QStringLiteral("&sup3;");
		case 180: return QStringLiteral("&acute;");
		case 181: return QStringLiteral("&micro;");
		case 182: return QStringLiteral("&para;");
		case 183: return QStringLiteral("&middot;");
		case 184: return QStringLiteral("&cedil;");
		case 185: return QStringLiteral("&sup1;");
		case 186: return QStringLiteral("&ordm;");
		case 187: return QStringLiteral("&raquo;");
		case 188: return QStringLiteral("&frac14;");
		case 189: return QStringLiteral("&frac12;");
		case 190: return QStringLiteral("&frac34;");
		case 191: return QStringLiteral("&iquest;");
		case 192: return QStringLiteral("&Agrave;");
		case 193: return QStringLiteral("&Aacute;");
		case 194: return QStringLiteral("&Acirc;");
		case 195: return QStringLiteral("&Atilde;");
		case 196: return QStringLiteral("&Auml;");
		case 197: return QStringLiteral("&Aring;");
		case 198: return QStringLiteral("&AElig;");
		case 199: return QStringLiteral("&Ccedil;");
		case 200: return QStringLiteral("&Egrave;");
		case 201: return QStringLiteral("&Eacute;");
		case 202: return QStringLiteral("&Ecirc;");
		case 203: return QStringLiteral("&Euml;");
		case 204: return QStringLiteral("&Igrave;");
		case 205: return QStringLiteral("&Iacute;");
		case 206: return QStringLiteral("&Icirc;");
		case 207: return QStringLiteral("&Iuml;");
		case 208: return QStringLiteral("&ETH;");
		case 209: return QStringLiteral("&Ntilde;");
		case 210: return QStringLiteral("&Ograve;");
		case 211: return QStringLiteral("&Oacute;");
		case 212: return QStringLiteral("&Ocirc;");
		case 213: return QStringLiteral("&Otilde;");
		case 214: return QStringLiteral("&Ouml;");
		case 215: return QStringLiteral("&times;");
		case 216: return QStringLiteral("&Oslash;");
		case 217: return QStringLiteral("&Ugrave;");
		case 218: return QStringLiteral("&Uacute;");
		case 219: return QStringLiteral("&Ucirc;");
		case 220: return QStringLiteral("&Uuml;");
		case 221: return QStringLiteral("&Yacute;");
		case 222: return QStringLiteral("&THORN;");
		case 223: return QStringLiteral("&szlig;");
		case 224: return QStringLiteral("&agrave;");
		case 225: return QStringLiteral("&aacute;");
		case 226: return QStringLiteral("&acirc;");
		case 227: return QStringLiteral("&atilde;");
		case 228: return QStringLiteral("&auml;");
		case 229: return QStringLiteral("&aring;");
		case 230: return QStringLiteral("&aelig;");
		case 231: return QStringLiteral("&ccedil;");
		case 232: return QStringLiteral("&egrave;");
		case 233: return QStringLiteral("&eacute;");
		case 234: return QStringLiteral("&ecirc;");
		case 235: return QStringLiteral("&euml;");
		case 236: return QStringLiteral("&igrave;");
		case 237: return QStringLiteral("&iacute;");
		case 238: return QStringLiteral("&icirc;");
		case 239: return QStringLiteral("&iuml;");
		case 240: return QStringLiteral("&eth;");
		case 241: return QStringLiteral("&ntilde;");
		case 242: return QStringLiteral("&ograve;");
		case 243: return QStringLiteral("&oacute;");
		case 244: return QStringLiteral("&ocirc;");
		case 245: return QStringLiteral("&otilde;");
		case 246: return QStringLiteral("&ouml;");
		case 247: return QStringLiteral("&divide;");
		case 248: return QStringLiteral("&oslash;");
		case 249: return QStringLiteral("&ugrave;");
		case 250: return QStringLiteral("&uacute;");
		case 251: return QStringLiteral("&ucirc;");
		case 252: return QStringLiteral("&uuml;");
		case 253: return QStringLiteral("&yacute;");
		case 254: return QStringLiteral("&thorn;");
		case 255: return QStringLiteral("&yuml;");
		default: return {};
		}
	}

	static int htmlNumber(unsigned char value)
	{
		switch (value)
		{
		case 45: return 8722;
		case 128: return 8364;
		case 130: return 8218;
		case 131: return 402;
		case 132: return 8222;
		case 133: return 8230;
		case 134: return 8224;
		case 135: return 8225;
		case 136: return 710;
		case 137: return 8240;
		case 138: return 352;
		case 139: return 8249;
		case 140: return 338;
		case 142: return 381;
		case 145: return 8216;
		case 146: return 8217;
		case 147: return 8220;
		case 148: return 8221;
		case 149: return 8226;
		case 150: return 8211;
		case 151: return 8212;
		case 152: return 732;
		case 153: return 8482;
		case 154: return 353;
		case 155: return 8250;
		case 156: return 339;
		case 158: return 382;
		case 159: return 376;
		default: return -1;
		}
	}

	static QByteArray codecFor(int page)
	{
		for (const auto &entry : NppEncodings::entries)
			if (static_cast<int>(entry.page) == page)
				return QByteArray(entry.aliases).split(' ').first();
		return "windows-1252";
	}

	QString character(unsigned char value) const
	{
		if (const auto name = asciiName(value); !name.isEmpty())
			return name;
		const QByteArray raw(1, static_cast<char>(value));
		QStringDecoder decoder(codecFor(_decodingPage).constData());
		return decoder.isValid() ? decoder.decode(raw) : QString(QChar(value));
	}

	void fill()
	{
		_table->clear();
		for (int value = 0; value < 256; ++value)
		{
			QString html, number, hexNumber;
			if (_htmlEntities)
			{
				html = htmlName(static_cast<unsigned char>(value));
				int code = -1;
				if ((value >= 32 && value <= 126 && value != 45) || value >= 160)
					code = value;
				else
					code = htmlNumber(static_cast<unsigned char>(value));
				if (code >= 0)
				{
					number = QStringLiteral("&#%1;").arg(code);
					hexNumber = QStringLiteral("&#x%1;").arg(code, 0, 16);
				}
			}
			auto *row = new QTreeWidgetItem(_table, {
				QString::number(value), QStringLiteral("%1").arg(value, 2, 16, QLatin1Char('0')).toUpper(),
				character(static_cast<unsigned char>(value)), html, number, hexNumber});
			row->setFlags(row->flags() & ~Qt::ItemIsEditable);
		}
	}

	QByteArray encodedChar(unsigned char value) const
	{
		if (value < 128)
			return QByteArray(1, static_cast<char>(value));
		const QByteArray raw(1, static_cast<char>(value));
		QStringDecoder decoder(codecFor(_decodingPage).constData());
		const QString unicode = decoder.isValid() ? decoder.decode(raw) : QString(QChar(value));
		return unicode.toUtf8();
	}

	void insertText(const QByteArray &bytes)
	{
		auto *editor = _active();
		if (!editor)
			return;
		// No read-only precheck here either: Scintilla itself refuses both
		// mutations, just as the upstream direct REPLACESEL/ADDTEXT pair does.
		editor->sends(SCI_REPLACESEL, 0, "");
		editor->send(SCI_ADDTEXT, bytes.size(), reinterpret_cast<sptr_t>(bytes.constData()));
		editor->setFocus();
	}

	void insertChar(int row)
	{
		if (row < 0 || row > 255)
			return;
		insertText(encodedChar(static_cast<unsigned char>(row)));
	}
};
