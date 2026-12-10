// JsonTools native plugin for the Notepad++ Linux preview.
//
// Implements the core JsonTools workflow for Notepad++:
//   - Pretty-print JSON (Ctrl+Alt+Shift+J) — preserves key order and exact numbers
//   - Compress JSON (Ctrl+Alt+Shift+M)
//   - Sort keys alphabetically
//   - Validate JSON (reports exact line/column and jumps to the error position)
//   - Open JSON tree viewer (interactive non-modal tree with filter, JSONPath,
//     and click-to-jump navigation into the editor)
//
// Uses an embedded RFC 8259 parser so object key ordering, 64-bit integer
// precision, and exact source byte offsets are preserved faithfully.

#include "../../plugin-api.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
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

std::string editorIndent()
{
	if (sci(SCI_GETUSETABS))
		return "\t";
	int width = static_cast<int>(sci(SCI_GETTABWIDTH));
	if (width <= 0)
		width = 4;
	return std::string(static_cast<size_t>(width), ' ');
}

std::string editorEol()
{
	switch (sci(SCI_GETEOLMODE)) {
		case SC_EOL_CRLF: return "\r\n";
		case SC_EOL_CR: return "\r";
		default: return "\n";
	}
}

// --- RFC 8259 JSON AST & Parser ---

enum class JsonType { Null, Bool, Number, String, Array, Object };

struct JsonValue {
	JsonType type = JsonType::Null;
	bool boolVal = false;
	std::string raw;       // raw number token or decoded UTF-8 string
	std::string rawLiteral; // exact JSON string literal (including quotes) for lossless round-trip
	std::vector<JsonValue> arrayItems;
	std::vector<std::pair<std::string, JsonValue>> objectItems; // preserves insertion order
	size_t startPos = 0;
	size_t endPos = 0;
};

struct ParseError {
	std::string message;
	size_t offset = 0;
	size_t line = 1;
	size_t column = 1;
};

class JsonParser {
public:
	explicit JsonParser(const std::string &src) : _s(src), _n(src.size()) {}

	bool parse(JsonValue &root, ParseError &err)
	{
		// Skip optional UTF-8 BOM at offset 0.
		if (_n >= 3 && static_cast<unsigned char>(_s[0]) == 0xEF
			&& static_cast<unsigned char>(_s[1]) == 0xBB
			&& static_cast<unsigned char>(_s[2]) == 0xBF) {
			_pos = 3;
		}
		skipWs();
		if (_pos >= _n)
			return fail(err, "Empty JSON input.");
		if (!parseValue(root, err, 0))
			return false;
		skipWs();
		if (_pos < _n)
			return fail(err, "Unexpected trailing content after JSON value.");
		return true;
	}

private:
	const std::string &_s;
	size_t _n = 0;
	size_t _pos = 0;
	size_t _line = 1;
	size_t _col = 1;
	static constexpr int kMaxDepth = 512;

	char peek() const { return _pos < _n ? _s[_pos] : '\0'; }

	char advance()
	{
		const char c = _s[_pos++];
		if (c == '\n') {
			++_line;
			_col = 1;
		}
		else {
			++_col;
		}
		return c;
	}

	void skipWs()
	{
		while (_pos < _n) {
			const char c = _s[_pos];
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
				advance();
			else
				break;
		}
	}

	bool fail(ParseError &err, const std::string &msg) const
	{
		err.message = msg;
		err.offset = _pos;
		err.line = _line;
		err.column = _col;
		return false;
	}

	static void appendUtf8(std::string &out, uint32_t cp)
	{
		if (cp <= 0x7F) {
			out.push_back(static_cast<char>(cp));
		}
		else if (cp <= 0x7FF) {
			out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
		else if (cp <= 0xFFFF) {
			out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
		else {
			out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
	}

	bool parseHex4(uint32_t &value, ParseError &err)
	{
		value = 0;
		for (int i = 0; i < 4; ++i) {
			if (_pos >= _n)
				return fail(err, "Incomplete \\uXXXX escape sequence.");
			const unsigned char c = static_cast<unsigned char>(advance());
			value <<= 4;
			if (c >= '0' && c <= '9') value |= (c - '0');
			else if (c >= 'A' && c <= 'F') value |= (c - 'A' + 10);
			else if (c >= 'a' && c <= 'f') value |= (c - 'a' + 10);
			else return fail(err, "Invalid hexadecimal digit in \\uXXXX escape.");
		}
		return true;
	}

	bool parseString(std::string &decoded, std::string &literal, ParseError &err)
	{
		const size_t start = _pos;
		if (peek() != '"')
			return fail(err, "Expected '\"' to start string.");
		advance();
		decoded.clear();
		while (_pos < _n) {
			const unsigned char c = static_cast<unsigned char>(advance());
			if (c == '"') {
				literal = _s.substr(start, _pos - start);
				return true;
			}
			if (c < 0x20)
				return fail(err, "Unescaped control character in string.");
			if (c == '\\') {
				if (_pos >= _n)
					return fail(err, "Unterminated escape sequence in string.");
				const char esc = advance();
				switch (esc) {
					case '"': decoded.push_back('"'); break;
					case '\\': decoded.push_back('\\'); break;
					case '/': decoded.push_back('/'); break;
					case 'b': decoded.push_back('\b'); break;
					case 'f': decoded.push_back('\f'); break;
					case 'n': decoded.push_back('\n'); break;
					case 'r': decoded.push_back('\r'); break;
					case 't': decoded.push_back('\t'); break;
					case 'u': {
						uint32_t cp = 0;
						if (!parseHex4(cp, err))
							return false;
						if (cp >= 0xD800 && cp <= 0xDBFF) {
							if (_pos + 1 < _n && _s[_pos] == '\\' && _s[_pos + 1] == 'u') {
								advance();
								advance();
								uint32_t low = 0;
								if (!parseHex4(low, err))
									return false;
								if (low >= 0xDC00 && low <= 0xDFFF)
									cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
								else
									return fail(err, "Invalid UTF-16 low surrogate in \\uXXXX escape.");
							}
							else {
								return fail(err, "Unpaired UTF-16 high surrogate in \\uXXXX escape.");
							}
						}
						else if (cp >= 0xDC00 && cp <= 0xDFFF) {
							return fail(err, "Unexpected UTF-16 low surrogate in \\uXXXX escape.");
						}
						appendUtf8(decoded, cp);
						break;
					}
					default:
						return fail(err, "Invalid escape character in string.");
				}
			}
			else {
				decoded.push_back(static_cast<char>(c));
			}
		}
		return fail(err, "Unterminated string literal.");
	}

	bool parseNumber(JsonValue &out, ParseError &err)
	{
		const size_t start = _pos;
		if (peek() == '-')
			advance();
		if (_pos >= _n)
			return fail(err, "Unexpected end of input in number.");
		if (peek() == '0') {
			advance();
		}
		else if (peek() >= '1' && peek() <= '9') {
			while (_pos < _n && std::isdigit(static_cast<unsigned char>(peek())))
				advance();
		}
		else {
			return fail(err, "Invalid number syntax.");
		}
		if (_pos < _n && peek() == '.') {
			advance();
			if (_pos >= _n || !std::isdigit(static_cast<unsigned char>(peek())))
				return fail(err, "Expected digit after decimal point.");
			while (_pos < _n && std::isdigit(static_cast<unsigned char>(peek())))
				advance();
		}
		if (_pos < _n && (peek() == 'e' || peek() == 'E')) {
			advance();
			if (_pos < _n && (peek() == '+' || peek() == '-'))
				advance();
			if (_pos >= _n || !std::isdigit(static_cast<unsigned char>(peek())))
				return fail(err, "Expected digit in exponent.");
			while (_pos < _n && std::isdigit(static_cast<unsigned char>(peek())))
				advance();
		}
		out.type = JsonType::Number;
		out.raw = _s.substr(start, _pos - start);
		out.startPos = start;
		out.endPos = _pos;
		return true;
	}

	bool parseLiteral(const char *lit, JsonType type, bool bval, JsonValue &out, ParseError &err)
	{
		const size_t start = _pos;
		const size_t len = std::strlen(lit);
		if (_pos + len > _n || _s.compare(_pos, len, lit) != 0)
			return fail(err, std::string("Unexpected token (expected '") + lit + "').");
		for (size_t i = 0; i < len; ++i)
			advance();
		out.type = type;
		out.boolVal = bval;
		out.raw = lit;
		out.startPos = start;
		out.endPos = _pos;
		return true;
	}

	bool parseArray(JsonValue &out, ParseError &err, int depth)
	{
		const size_t start = _pos;
		advance(); // '['
		out.type = JsonType::Array;
		out.startPos = start;
		skipWs();
		if (peek() == ']') {
			advance();
			out.endPos = _pos;
			return true;
		}
		while (true) {
			skipWs();
			JsonValue item;
			if (!parseValue(item, err, depth + 1))
				return false;
			out.arrayItems.push_back(std::move(item));
			skipWs();
			if (peek() == ',') {
				advance();
				continue;
			}
			if (peek() == ']') {
				advance();
				out.endPos = _pos;
				return true;
			}
			return fail(err, "Expected ',' or ']' in array.");
		}
	}

	bool parseObject(JsonValue &out, ParseError &err, int depth)
	{
		const size_t start = _pos;
		advance(); // '{'
		out.type = JsonType::Object;
		out.startPos = start;
		skipWs();
		if (peek() == '}') {
			advance();
			out.endPos = _pos;
			return true;
		}
		while (true) {
			skipWs();
			if (peek() != '"')
				return fail(err, "Expected string key in object.");
			std::string key, keyLit;
			if (!parseString(key, keyLit, err))
				return false;
			skipWs();
			if (peek() != ':')
				return fail(err, "Expected ':' after object key.");
			advance();
			skipWs();
			JsonValue val;
			if (!parseValue(val, err, depth + 1))
				return false;
			out.objectItems.emplace_back(std::move(key), std::move(val));
			skipWs();
			if (peek() == ',') {
				advance();
				continue;
			}
			if (peek() == '}') {
				advance();
				out.endPos = _pos;
				return true;
			}
			return fail(err, "Expected ',' or '}' in object.");
		}
	}

	bool parseValue(JsonValue &out, ParseError &err, int depth)
	{
		if (depth > kMaxDepth)
			return fail(err, "Maximum JSON nesting depth exceeded.");
		skipWs();
		if (_pos >= _n)
			return fail(err, "Unexpected end of JSON input.");
		const char c = peek();
		if (c == '{') return parseObject(out, err, depth);
		if (c == '[') return parseArray(out, err, depth);
		if (c == '"') {
			out.type = JsonType::String;
			out.startPos = _pos;
			if (!parseString(out.raw, out.rawLiteral, err))
				return false;
			out.endPos = _pos;
			return true;
		}
		if (c == 't') return parseLiteral("true", JsonType::Bool, true, out, err);
		if (c == 'f') return parseLiteral("false", JsonType::Bool, false, out, err);
		if (c == 'n') return parseLiteral("null", JsonType::Null, false, out, err);
		if (c == '-' || (c >= '0' && c <= '9')) return parseNumber(out, err);
		return fail(err, std::string("Unexpected character '") + c + "' in JSON.");
	}
};

// --- Serialization & Sorting ---

void escapeJsonString(const std::string &s, std::string &out)
{
	static constexpr char kHex[] = "0123456789abcdef";
	out.push_back('"');
	for (unsigned char c : s) {
		switch (c) {
			case '"': out.append("\\\""); break;
			case '\\': out.append("\\\\"); break;
			case '\b': out.append("\\b"); break;
			case '\f': out.append("\\f"); break;
			case '\n': out.append("\\n"); break;
			case '\r': out.append("\\r"); break;
			case '\t': out.append("\\t"); break;
			default:
				if (c < 0x20) {
					out.append("\\u00");
					out.push_back(kHex[(c >> 4) & 0x0F]);
					out.push_back(kHex[c & 0x0F]);
				}
				else {
					out.push_back(static_cast<char>(c));
				}
				break;
		}
	}
	out.push_back('"');
}

void sortKeysRecursive(JsonValue &node)
{
	if (node.type == JsonType::Object) {
		std::stable_sort(node.objectItems.begin(), node.objectItems.end(),
			[](const auto &a, const auto &b) { return a.first < b.first; });
		for (auto &kv : node.objectItems)
			sortKeysRecursive(kv.second);
	}
	else if (node.type == JsonType::Array) {
		for (auto &item : node.arrayItems)
			sortKeysRecursive(item);
	}
}

void serializeJson(const JsonValue &node, bool pretty, const std::string &indentUnit,
	const std::string &eol, int level, std::string &out)
{
	auto emitIndent = [&](int depth) {
		for (int i = 0; i < depth; ++i)
			out.append(indentUnit);
	};

	switch (node.type) {
		case JsonType::Null:
			out.append("null");
			break;
		case JsonType::Bool:
			out.append(node.boolVal ? "true" : "false");
			break;
		case JsonType::Number:
			out.append(node.raw);
			break;
		case JsonType::String:
			escapeJsonString(node.raw, out);
			break;
		case JsonType::Array: {
			if (node.arrayItems.empty()) {
				out.append("[]");
				break;
			}
			out.push_back('[');
			for (size_t i = 0; i < node.arrayItems.size(); ++i) {
				if (i > 0)
					out.push_back(',');
				if (pretty) {
					out.append(eol);
					emitIndent(level + 1);
				}
				serializeJson(node.arrayItems[i], pretty, indentUnit, eol, level + 1, out);
			}
			if (pretty) {
				out.append(eol);
				emitIndent(level);
			}
			out.push_back(']');
			break;
		}
		case JsonType::Object: {
			if (node.objectItems.empty()) {
				out.append("{}");
				break;
			}
			out.push_back('{');
			for (size_t i = 0; i < node.objectItems.size(); ++i) {
				if (i > 0)
					out.push_back(',');
				if (pretty) {
					out.append(eol);
					emitIndent(level + 1);
				}
				escapeJsonString(node.objectItems[i].first, out);
				out.append(pretty ? ": " : ":");
				serializeJson(node.objectItems[i].second, pretty, indentUnit, eol, level + 1, out);
			}
			if (pretty) {
				out.append(eol);
				emitIndent(level);
			}
			out.push_back('}');
			break;
		}
	}
}

void reportParseError(const char *title, const WorkText &work, const ParseError &err)
{
	const intptr_t docPos = work.start + static_cast<intptr_t>(err.offset);
	sci(SCI_GOTOPOS, static_cast<uintptr_t>(docPos));
	const QString msg = QStringLiteral("JSON syntax error at line %1, column %2:\n%3")
		.arg(err.line).arg(err.column).arg(QString::fromUtf8(err.message.c_str()));
	host->messageBox(hostUser, 1, title, msg.toUtf8().constData());
}

// --- JSON Tree Viewer Dialog ---

constexpr int kRoleStartPos = Qt::UserRole + 1;
constexpr int kRoleEndPos = Qt::UserRole + 2;
constexpr int kRoleJsonPath = Qt::UserRole + 3;

bool isSimpleIdentifier(const std::string &key)
{
	if (key.empty())
		return false;
	const unsigned char first = static_cast<unsigned char>(key[0]);
	if (!(std::isalpha(first) || first == '_' || first == '$'))
		return false;
	for (size_t i = 1; i < key.size(); ++i) {
		const unsigned char c = static_cast<unsigned char>(key[i]);
		if (!(std::isalnum(c) || c == '_' || c == '$'))
			return false;
	}
	return true;
}

QString childJsonPath(const QString &parentPath, const std::string &key)
{
	if (isSimpleIdentifier(key))
		return parentPath + QLatin1Char('.') + QString::fromUtf8(key.data(), static_cast<qsizetype>(key.size()));
	std::string escaped;
	escapeJsonString(key, escaped);
	return parentPath + QLatin1Char('[') + QString::fromUtf8(escaped.data(), static_cast<qsizetype>(escaped.size())) + QLatin1Char(']');
}

QString summaryForNode(const JsonValue &node)
{
	switch (node.type) {
		case JsonType::Null: return QStringLiteral("null");
		case JsonType::Bool: return node.boolVal ? QStringLiteral("true") : QStringLiteral("false");
		case JsonType::Number: return QString::fromUtf8(node.raw.data(), static_cast<qsizetype>(node.raw.size()));
		case JsonType::String: {
			QString s = QString::fromUtf8(node.raw.data(), static_cast<qsizetype>(node.raw.size()));
			if (s.size() > 120)
				s = s.left(117) + QStringLiteral("...");
			return QLatin1Char('"') + s + QLatin1Char('"');
		}
		case JsonType::Array:
			return QStringLiteral("[%1]").arg(node.arrayItems.size());
		case JsonType::Object:
			return QStringLiteral("{%1}").arg(node.objectItems.size());
	}
	return {};
}

void populateTreeItem(QTreeWidgetItem *item, const JsonValue &node, intptr_t baseOffset, const QString &path)
{
	item->setText(1, summaryForNode(node));
	item->setData(0, kRoleStartPos, QVariant::fromValue<qlonglong>(baseOffset + static_cast<intptr_t>(node.startPos)));
	item->setData(0, kRoleEndPos, QVariant::fromValue<qlonglong>(baseOffset + static_cast<intptr_t>(node.endPos)));
	item->setData(0, kRoleJsonPath, path);

	if (node.type == JsonType::Object) {
		for (const auto &kv : node.objectItems) {
			auto *child = new QTreeWidgetItem(item);
			child->setText(0, QString::fromUtf8(kv.first.data(), static_cast<qsizetype>(kv.first.size())));
			populateTreeItem(child, kv.second, baseOffset, childJsonPath(path, kv.first));
		}
	}
	else if (node.type == JsonType::Array) {
		for (size_t i = 0; i < node.arrayItems.size(); ++i) {
			auto *child = new QTreeWidgetItem(item);
			child->setText(0, QStringLiteral("[%1]").arg(i));
			populateTreeItem(child, node.arrayItems[i], baseOffset, path + QStringLiteral("[%1]").arg(i));
		}
	}
}

class JsonTreeDialog final : public QDialog {
public:
	explicit JsonTreeDialog(QWidget *parent)
		: QDialog(parent)
	{
		setObjectName(QStringLiteral("jsonToolsTreeDialog"));
		setWindowTitle(QStringLiteral("JSON Tree Viewer"));
		setModal(false);

		auto *layout = new QVBoxLayout(this);

		auto *topRow = new QHBoxLayout();
		_filter = new QLineEdit(this);
		_filter->setObjectName(QStringLiteral("jsonTreeFilter"));
		_filter->setPlaceholderText(QStringLiteral("Filter keys or values..."));
		_filter->setClearButtonEnabled(true);
		auto *refreshBtn = new QPushButton(QStringLiteral("Refresh"), this);
		refreshBtn->setObjectName(QStringLiteral("jsonTreeRefresh"));
		topRow->addWidget(_filter, 1);
		topRow->addWidget(refreshBtn);
		layout->addLayout(topRow);

		_tree = new QTreeWidget(this);
		_tree->setObjectName(QStringLiteral("jsonTreeWidget"));
		_tree->setColumnCount(2);
		_tree->setHeaderLabels({QStringLiteral("Key"), QStringLiteral("Value")});
		_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
		_tree->header()->setStretchLastSection(true);
		layout->addWidget(_tree, 1);

		auto *pathRow = new QHBoxLayout();
		_pathEdit = new QLineEdit(this);
		_pathEdit->setObjectName(QStringLiteral("jsonTreePath"));
		_pathEdit->setReadOnly(true);
		_pathEdit->setPlaceholderText(QStringLiteral("JSONPath"));
		auto *copyPathBtn = new QPushButton(QStringLiteral("Copy Path"), this);
		pathRow->addWidget(new QLabel(QStringLiteral("Path:"), this));
		pathRow->addWidget(_pathEdit, 1);
		pathRow->addWidget(copyPathBtn);
		layout->addLayout(pathRow);

		_status = new QLabel(this);
		_status->setObjectName(QStringLiteral("jsonTreeStatus"));
		layout->addWidget(_status);

		connect(refreshBtn, &QPushButton::clicked, this, [this] { reload(); });
		connect(_filter, &QLineEdit::textChanged, this, [this](const QString &q) { applyFilter(q); });
		connect(_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *current, QTreeWidgetItem *) {
			_pathEdit->setText(current ? current->data(0, kRoleJsonPath).toString() : QString());
		});
		connect(_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
			jumpToItem(item);
		});
		connect(copyPathBtn, &QPushButton::clicked, this, [this] {
			if (!_pathEdit->text().isEmpty() && QApplication::clipboard())
				QApplication::clipboard()->setText(_pathEdit->text());
		});

		resize(520, 480);
	}

	bool reload()
	{
		_tree->clear();
		_pathEdit->clear();
		const WorkText work = workText();
		JsonValue root;
		ParseError err;
		JsonParser parser(work.text);
		if (!parser.parse(root, err)) {
			_status->setText(QStringLiteral("Parse error at line %1, col %2: %3")
				.arg(err.line).arg(err.column).arg(QString::fromUtf8(err.message.c_str())));
			return false;
		}
		auto *top = new QTreeWidgetItem(_tree);
		top->setText(0, QStringLiteral("$"));
		populateTreeItem(top, root, work.start, QStringLiteral("$"));
		_tree->expandToDepth(2);
		_tree->setCurrentItem(top);
		_status->setText(QStringLiteral("Valid JSON"));
		if (!_filter->text().isEmpty())
			applyFilter(_filter->text());
		return true;
	}

private:
	QLineEdit *_filter = nullptr;
	QTreeWidget *_tree = nullptr;
	QLineEdit *_pathEdit = nullptr;
	QLabel *_status = nullptr;

	static bool filterRecursive(QTreeWidgetItem *item, const QString &needle)
	{
		bool match = needle.isEmpty()
			|| item->text(0).contains(needle, Qt::CaseInsensitive)
			|| item->text(1).contains(needle, Qt::CaseInsensitive);
		bool childMatch = false;
		for (int i = 0; i < item->childCount(); ++i) {
			if (filterRecursive(item->child(i), needle))
				childMatch = true;
		}
		const bool visible = match || childMatch;
		item->setHidden(!visible);
		if (childMatch && !needle.isEmpty())
			item->setExpanded(true);
		return visible;
	}

	void applyFilter(const QString &query)
	{
		const QString needle = query.trimmed();
		for (int i = 0; i < _tree->topLevelItemCount(); ++i)
			filterRecursive(_tree->topLevelItem(i), needle);
	}

	static void jumpToItem(QTreeWidgetItem *item)
	{
		if (!item)
			return;
		const auto start = static_cast<intptr_t>(item->data(0, kRoleStartPos).toLongLong());
		const auto end = static_cast<intptr_t>(item->data(0, kRoleEndPos).toLongLong());
		sci(SCI_GOTOPOS, static_cast<uintptr_t>(start));
		sci(SCI_SETSEL, static_cast<uintptr_t>(start), end);
	}
};

QPointer<JsonTreeDialog> treeDialog;

// --- Command callbacks ---

void runFormat(bool pretty, bool sortKeys, const char *title)
{
	if (!ensureWritable(title))
		return;
	const WorkText work = workText();
	JsonValue root;
	ParseError err;
	JsonParser parser(work.text);
	if (!parser.parse(root, err)) {
		reportParseError(title, work, err);
		return;
	}
	if (sortKeys)
		sortKeysRecursive(root);
	std::string formatted;
	formatted.reserve(work.text.size() + work.text.size() / 4);
	serializeJson(root, pretty, editorIndent(), editorEol(), 0, formatted);
	setWorkText(work, formatted);
}

void cmdPrettyPrint(void *) { runFormat(true, false, "JsonTools - Pretty-print JSON"); }
void cmdCompress(void *) { runFormat(false, false, "JsonTools - Compress JSON"); }
void cmdSortKeys(void *) { runFormat(true, true, "JsonTools - Sort keys alphabetically"); }

void cmdValidate(void *)
{
	const WorkText work = workText();
	JsonValue root;
	ParseError err;
	JsonParser parser(work.text);
	if (!parser.parse(root, err)) {
		reportParseError("JsonTools - Validate JSON", work, err);
		return;
	}
	host->messageBox(hostUser, 0, "JsonTools - Validate JSON", "No syntax errors found. Valid JSON.");
}

void cmdOpenTreeViewer(void *)
{
	if (!treeDialog) {
		QWidget *parent = QApplication::activeWindow();
		treeDialog = new JsonTreeDialog(parent);
		treeDialog->setAttribute(Qt::WA_DeleteOnClose);
	}
	treeDialog->reload();
	treeDialog->show();
	treeDialog->raise();
	treeDialog->activateWindow();
}

} // namespace

extern "C" int nppPluginEntry(const NppPluginHostV1 *interface, void *user)
{
	if (!interface || !interface->scintilla || !interface->addCommand)
		return 1;
	host = interface;
	hostUser = user;
	interface->addCommand(user, "JsonTools", "Pretty-print JSON", "Ctrl+Alt+Shift+J", cmdPrettyPrint, nullptr);
	interface->addCommand(user, "JsonTools", "Compress JSON", "Ctrl+Alt+Shift+M", cmdCompress, nullptr);
	interface->addCommand(user, "JsonTools", "Sort keys alphabetically", nullptr, cmdSortKeys, nullptr);
	interface->addCommand(user, "JsonTools", "Validate JSON", nullptr, cmdValidate, nullptr);
	interface->addCommand(user, "JsonTools", "Open JSON tree viewer", nullptr, cmdOpenTreeViewer, nullptr);
	return 0;
}
