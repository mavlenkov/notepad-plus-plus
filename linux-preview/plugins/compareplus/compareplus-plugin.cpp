// ComparePlus native plugin for the Notepad++ Linux preview.
//
// Provides side-by-side visual diffing for Notepad++ documents:
//   - Compare (Ctrl+Alt+C): compares the marked "First" tab against the active
//     tab, or the active tabs of the two split views, or the active tab against
//     its adjacent tab.
//   - Set as First to Compare (Ctrl+Alt+1): marks the current tab as the base.
//   - Compare with Clipboard: diffs the current document against the clipboard.
//   - Compare with Saved: diffs the current unsaved buffer against the file on disk.
//   - Clear Active Compare (Ctrl+Alt+X): clears the base marker and closes the diff view.

#include "../../plugin-api.h"
#include "ScintillaEditBase.h"
#include "Scintilla.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QDialog>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QString>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVBoxLayout>

namespace {

const NppPluginHostV1 *host = nullptr;
void *hostUser = nullptr;

QMainWindow *findMainWindow()
{
	if (auto *w = qobject_cast<QMainWindow *>(QApplication::activeWindow()))
		return w;
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (auto *mw = qobject_cast<QMainWindow *>(w); mw && mw->findChild<QTabWidget *>("mainDocumentTabs"))
			return mw;
	}
	return nullptr;
}

QByteArray readEditorBytes(ScintillaEditBase *editor)
{
	if (!editor)
		return {};
	const auto len = editor->send(SCI_GETLENGTH);
	if (len <= 0)
		return {};
	QByteArray out(static_cast<qsizetype>(len + 1), '\0');
	editor->send(SCI_GETTEXT, static_cast<uptr_t>(len + 1), reinterpret_cast<sptr_t>(out.data()));
	out.truncate(static_cast<qsizetype>(len));
	return out;
}

struct TabRef {
	QPointer<QTabWidget> tabs;
	QPointer<ScintillaEditBase> editor;
	QString title;
	QString filePath;
};

TabRef activeTabOf(QMainWindow *window)
{
	TabRef ref;
	if (!window)
		return ref;
	auto *mainTabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	auto *subTabs = window->findChild<QTabWidget *>("subDocumentTabs");
	QWidget *focused = QApplication::focusWidget();
	QTabWidget *chosen = mainTabs;
	if (subTabs && subTabs->isVisible() && subTabs->count() > 0 && focused && subTabs->isAncestorOf(focused))
		chosen = subTabs;
	if (!chosen || chosen->count() == 0)
		return ref;
	const int idx = chosen->currentIndex();
	ref.tabs = chosen;
	ref.editor = qobject_cast<ScintillaEditBase *>(chosen->widget(idx));
	ref.title = chosen->tabText(idx);
	ref.filePath = chosen->tabToolTip(idx);
	if (ref.filePath.isEmpty() || !QFileInfo::exists(ref.filePath))
		ref.filePath = window->windowFilePath();
	return ref;
}

TabRef markedFirst;

// --- Line-level LCS Diff Engine ---

enum class RowKind { Equal, Added, Deleted, Changed };

struct DiffRow {
	RowKind kind = RowKind::Equal;
	int leftLine = 0;  // 1-based, 0 means placeholder
	int rightLine = 0; // 1-based, 0 means placeholder
	QString leftText;
	QString rightText;
};

QStringList splitLines(const QString &text)
{
	QString normalized = text;
	normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
	if (normalized.isEmpty())
		return {};
	return normalized.split(QLatin1Char('\n'));
}

QString normalizeForCompare(const QString &line, bool ignoreWs, bool ignoreCase)
{
	QString out = line;
	if (ignoreWs) {
		QString compact;
		compact.reserve(out.size());
		for (QChar ch : out) {
			if (!ch.isSpace())
				compact.append(ch);
		}
		out = std::move(compact);
	}
	if (ignoreCase)
		out = out.toCaseFolded();
	return out;
}

std::vector<DiffRow> computeDiff(const QString &leftDoc, const QString &rightDoc, bool ignoreWs, bool ignoreCase)
{
	const QStringList a = splitLines(leftDoc);
	const QStringList b = splitLines(rightDoc);
	const int n = static_cast<int>(a.size());
	const int m = static_cast<int>(b.size());

	QStringList na, nb;
	na.reserve(n);
	nb.reserve(m);
	for (const QString &s : a) na.append(normalizeForCompare(s, ignoreWs, ignoreCase));
	for (const QString &s : b) nb.append(normalizeForCompare(s, ignoreWs, ignoreCase));

	// Trim matching prefix and suffix to keep DP matrix small even on large files.
	int prefix = 0;
	while (prefix < n && prefix < m && na[prefix] == nb[prefix])
		++prefix;
	int suffix = 0;
	while (suffix < (n - prefix) && suffix < (m - prefix) && na[n - 1 - suffix] == nb[m - 1 - suffix])
		++suffix;

	const int midN = n - prefix - suffix;
	const int midM = m - prefix - suffix;

	struct Op { char kind; int ai; int bi; }; // '=', '-', '+'
	std::vector<Op> ops;
	ops.reserve(static_cast<size_t>(n + m));

	for (int i = 0; i < prefix; ++i)
		ops.push_back({'=', i, i});

	constexpr int64_t kMaxCells = 8'000'000;
	if (static_cast<int64_t>(midN + 1) * static_cast<int64_t>(midM + 1) <= kMaxCells) {
		const size_t stride = static_cast<size_t>(midM + 1);
		std::vector<uint32_t> dp(static_cast<size_t>(midN + 1) * stride, 0);
		for (int i = midN - 1; i >= 0; --i) {
			for (int j = midM - 1; j >= 0; --j) {
				if (na[prefix + i] == nb[prefix + j])
					dp[static_cast<size_t>(i) * stride + static_cast<size_t>(j)] =
						dp[static_cast<size_t>(i + 1) * stride + static_cast<size_t>(j + 1)] + 1;
				else
					dp[static_cast<size_t>(i) * stride + static_cast<size_t>(j)] = std::max(
						dp[static_cast<size_t>(i + 1) * stride + static_cast<size_t>(j)],
						dp[static_cast<size_t>(i) * stride + static_cast<size_t>(j + 1)]);
			}
		}
		int i = 0, j = 0;
		while (i < midN && j < midM) {
			if (na[prefix + i] == nb[prefix + j]) {
				ops.push_back({'=', prefix + i, prefix + j});
				++i; ++j;
			}
			else if (dp[static_cast<size_t>(i + 1) * stride + static_cast<size_t>(j)]
				>= dp[static_cast<size_t>(i) * stride + static_cast<size_t>(j + 1)]) {
				ops.push_back({'-', prefix + i, -1});
				++i;
			}
			else {
				ops.push_back({'+', -1, prefix + j});
				++j;
			}
		}
		while (i < midN) { ops.push_back({'-', prefix + i, -1}); ++i; }
		while (j < midM) { ops.push_back({'+', -1, prefix + j}); ++j; }
	}
	else {
		// Fallback for huge middle hunks: align line-by-line without O(N*M) memory.
		for (int i = 0; i < midN; ++i) ops.push_back({'-', prefix + i, -1});
		for (int j = 0; j < midM; ++j) ops.push_back({'+', -1, prefix + j});
	}

	for (int s = 0; s < suffix; ++s)
		ops.push_back({'=', n - suffix + s, m - suffix + s});

	// Pair consecutive '-' and '+' runs as Changed rows for clean side-by-side alignment.
	std::vector<DiffRow> rows;
	rows.reserve(ops.size());
	size_t idx = 0;
	while (idx < ops.size()) {
		if (ops[idx].kind == '=') {
			rows.push_back({RowKind::Equal, ops[idx].ai + 1, ops[idx].bi + 1, a[ops[idx].ai], b[ops[idx].bi]});
			++idx;
			continue;
		}
		std::vector<int> dels, adds;
		while (idx < ops.size() && ops[idx].kind != '=') {
			if (ops[idx].kind == '-') dels.push_back(ops[idx].ai);
			else adds.push_back(ops[idx].bi);
			++idx;
		}
		const size_t paired = std::min(dels.size(), adds.size());
		for (size_t k = 0; k < paired; ++k)
			rows.push_back({RowKind::Changed, dels[k] + 1, adds[k] + 1, a[dels[k]], b[adds[k]]});
		for (size_t k = paired; k < dels.size(); ++k)
			rows.push_back({RowKind::Deleted, dels[k] + 1, 0, a[dels[k]], {}});
		for (size_t k = paired; k < adds.size(); ++k)
			rows.push_back({RowKind::Added, 0, adds[k] + 1, {}, b[adds[k]]});
	}
	return rows;
}

// --- Side-by-Side Diff Viewer Dialog ---

class ComparePlusDialog final : public QDialog {
public:
	explicit ComparePlusDialog(QWidget *parent)
		: QDialog(parent)
	{
		setObjectName(QStringLiteral("comparePlusDialog"));
		setWindowTitle(QStringLiteral("ComparePlus"));
		setModal(false);

		auto *layout = new QVBoxLayout(this);

		auto *bar = new QHBoxLayout();
		_prevBtn = new QPushButton(QStringLiteral("Prev Diff"), this);
		_prevBtn->setObjectName(QStringLiteral("comparePrevDiff"));
		_prevBtn->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Up));
		_nextBtn = new QPushButton(QStringLiteral("Next Diff"), this);
		_nextBtn->setObjectName(QStringLiteral("compareNextDiff"));
		_nextBtn->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Down));
		_ignoreWs = new QCheckBox(QStringLiteral("Ignore whitespace"), this);
		_ignoreWs->setObjectName(QStringLiteral("compareIgnoreWs"));
		_ignoreCase = new QCheckBox(QStringLiteral("Ignore case"), this);
		_ignoreCase->setObjectName(QStringLiteral("compareIgnoreCase"));
		_summary = new QLabel(this);
		_summary->setObjectName(QStringLiteral("compareSummary"));

		bar->addWidget(_prevBtn);
		bar->addWidget(_nextBtn);
		bar->addSpacing(12);
		bar->addWidget(_ignoreWs);
		bar->addWidget(_ignoreCase);
		bar->addStretch();
		bar->addWidget(_summary);
		layout->addLayout(bar);

		auto *headers = new QHBoxLayout();
		_leftHeader = new QLabel(this);
		_leftHeader->setObjectName(QStringLiteral("compareLeftHeader"));
		_rightHeader = new QLabel(this);
		_rightHeader->setObjectName(QStringLiteral("compareRightHeader"));
		headers->addWidget(_leftHeader, 1);
		headers->addWidget(_rightHeader, 1);
		layout->addLayout(headers);

		auto *splitter = new QSplitter(Qt::Horizontal, this);
		const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
		_leftView = new QPlainTextEdit(splitter);
		_leftView->setObjectName(QStringLiteral("compareLeftView"));
		_leftView->setReadOnly(true);
		_leftView->setLineWrapMode(QPlainTextEdit::NoWrap);
		_leftView->setFont(mono);

		_rightView = new QPlainTextEdit(splitter);
		_rightView->setObjectName(QStringLiteral("compareRightView"));
		_rightView->setReadOnly(true);
		_rightView->setLineWrapMode(QPlainTextEdit::NoWrap);
		_rightView->setFont(mono);

		splitter->addWidget(_leftView);
		splitter->addWidget(_rightView);
		splitter->setStretchFactor(0, 1);
		splitter->setStretchFactor(1, 1);
		layout->addWidget(splitter, 1);

		// Synchronize vertical & horizontal scrollbars between both panes.
		connect(_leftView->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
			if (!_syncScroll) { _syncScroll = true; _rightView->verticalScrollBar()->setValue(v); _syncScroll = false; }
		});
		connect(_rightView->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
			if (!_syncScroll) { _syncScroll = true; _leftView->verticalScrollBar()->setValue(v); _syncScroll = false; }
		});
		connect(_leftView->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
			if (!_syncScroll) { _syncScroll = true; _rightView->horizontalScrollBar()->setValue(v); _syncScroll = false; }
		});
		connect(_rightView->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
			if (!_syncScroll) { _syncScroll = true; _leftView->horizontalScrollBar()->setValue(v); _syncScroll = false; }
		});

		connect(_ignoreWs, &QCheckBox::toggled, this, [this] { recompute(); });
		connect(_ignoreCase, &QCheckBox::toggled, this, [this] { recompute(); });
		connect(_prevBtn, &QPushButton::clicked, this, [this] { stepDiff(-1); });
		connect(_nextBtn, &QPushButton::clicked, this, [this] { stepDiff(+1); });

		resize(960, 620);
	}

	void setComparison(const QString &leftTitle, const QString &leftText,
		const QString &rightTitle, const QString &rightText)
	{
		_leftTitle = leftTitle;
		_rightTitle = rightTitle;
		_leftText = leftText;
		_rightText = rightText;
		_leftHeader->setText(QStringLiteral("Base: %1").arg(leftTitle));
		_rightHeader->setText(QStringLiteral("Compare: %1").arg(rightTitle));
		setWindowTitle(QStringLiteral("ComparePlus — %1 vs %2").arg(leftTitle, rightTitle));
		recompute();
	}

private:
	QPushButton *_prevBtn = nullptr;
	QPushButton *_nextBtn = nullptr;
	QCheckBox *_ignoreWs = nullptr;
	QCheckBox *_ignoreCase = nullptr;
	QLabel *_summary = nullptr;
	QLabel *_leftHeader = nullptr;
	QLabel *_rightHeader = nullptr;
	QPlainTextEdit *_leftView = nullptr;
	QPlainTextEdit *_rightView = nullptr;

	QString _leftTitle, _rightTitle;
	QString _leftText, _rightText;
	std::vector<int> _diffBlocks; // starting row indices of each diff hunk
	int _currentBlock = -1;
	bool _syncScroll = false;

	void recompute()
	{
		const auto rows = computeDiff(_leftText, _rightText, _ignoreWs->isChecked(), _ignoreCase->isChecked());
		_diffBlocks.clear();
		_currentBlock = -1;

		QString leftOut, rightOut;
		QList<QTextEdit::ExtraSelection> leftSel, rightSel;

		const QColor bgDel(255, 214, 214);
		const QColor bgAdd(214, 245, 214);
		const QColor bgChg(255, 243, 196);
		const QColor bgPad(236, 236, 236);

		bool inHunk = false;
		int added = 0, deleted = 0, changed = 0;

		for (size_t i = 0; i < rows.size(); ++i) {
			const DiffRow &r = rows[i];
			if (i > 0) {
				leftOut.append(QLatin1Char('\n'));
				rightOut.append(QLatin1Char('\n'));
			}
			const QString lNum = r.leftLine > 0 ? QStringLiteral("%1 | ").arg(r.leftLine, 4) : QStringLiteral("     | ");
			const QString rNum = r.rightLine > 0 ? QStringLiteral("%1 | ").arg(r.rightLine, 4) : QStringLiteral("     | ");
			leftOut.append(lNum + r.leftText);
			rightOut.append(rNum + r.rightText);

			if (r.kind != RowKind::Equal) {
				if (!inHunk) {
					_diffBlocks.push_back(static_cast<int>(i));
					inHunk = true;
				}
				if (r.kind == RowKind::Added) ++added;
				else if (r.kind == RowKind::Deleted) ++deleted;
				else if (r.kind == RowKind::Changed) ++changed;
			}
			else {
				inHunk = false;
			}
		}

		_leftView->setPlainText(leftOut);
		_rightView->setPlainText(rightOut);

		for (size_t i = 0; i < rows.size(); ++i) {
			const DiffRow &r = rows[i];
			if (r.kind == RowKind::Equal)
				continue;
			auto addHighlight = [](QPlainTextEdit *view, QList<QTextEdit::ExtraSelection> &list, int row, const QColor &bg) {
				QTextBlock blk = view->document()->findBlockByNumber(row);
				if (!blk.isValid())
					return;
				QTextEdit::ExtraSelection es;
				es.format.setBackground(bg);
				es.format.setProperty(QTextFormat::FullWidthSelection, true);
				es.cursor = QTextCursor(blk);
				list.append(es);
			};
			if (r.kind == RowKind::Deleted) {
				addHighlight(_leftView, leftSel, static_cast<int>(i), bgDel);
				addHighlight(_rightView, rightSel, static_cast<int>(i), bgPad);
			}
			else if (r.kind == RowKind::Added) {
				addHighlight(_leftView, leftSel, static_cast<int>(i), bgPad);
				addHighlight(_rightView, rightSel, static_cast<int>(i), bgAdd);
			}
			else if (r.kind == RowKind::Changed) {
				addHighlight(_leftView, leftSel, static_cast<int>(i), bgChg);
				addHighlight(_rightView, rightSel, static_cast<int>(i), bgChg);
			}
		}

		_leftView->setExtraSelections(leftSel);
		_rightView->setExtraSelections(rightSel);

		const bool hasDiffs = !_diffBlocks.empty();
		_prevBtn->setEnabled(hasDiffs);
		_nextBtn->setEnabled(hasDiffs);
		if (!hasDiffs) {
			_summary->setText(QStringLiteral("Files are identical"));
		}
		else {
			_currentBlock = 0;
			updateSummary(added, deleted, changed);
			scrollToRow(_diffBlocks[0]);
		}
		_addedCount = added;
		_deletedCount = deleted;
		_changedCount = changed;
	}

	int _addedCount = 0;
	int _deletedCount = 0;
	int _changedCount = 0;

	void updateSummary(int added, int deleted, int changed)
	{
		_summary->setText(QStringLiteral("Diff %1 / %2  (+%3 -%4 ~%5)")
			.arg(_currentBlock + 1).arg(_diffBlocks.size()).arg(added).arg(deleted).arg(changed));
	}

	void scrollToRow(int row)
	{
		QTextBlock lb = _leftView->document()->findBlockByNumber(row);
		QTextBlock rb = _rightView->document()->findBlockByNumber(row);
		if (lb.isValid()) {
			_leftView->setTextCursor(QTextCursor(lb));
			_leftView->centerCursor();
		}
		if (rb.isValid()) {
			_rightView->setTextCursor(QTextCursor(rb));
			_rightView->centerCursor();
		}
	}

	void stepDiff(int delta)
	{
		if (_diffBlocks.empty())
			return;
		const int count = static_cast<int>(_diffBlocks.size());
		_currentBlock = (_currentBlock + delta + count) % count;
		updateSummary(_addedCount, _deletedCount, _changedCount);
		scrollToRow(_diffBlocks[static_cast<size_t>(_currentBlock)]);
	}
};

QPointer<ComparePlusDialog> compareDialog;

void showCompareDialog(const QString &leftTitle, const QString &leftText,
	const QString &rightTitle, const QString &rightText)
{
	if (!compareDialog) {
		compareDialog = new ComparePlusDialog(findMainWindow());
		compareDialog->setAttribute(Qt::WA_DeleteOnClose);
	}
	compareDialog->setComparison(leftTitle, leftText, rightTitle, rightText);
	compareDialog->show();
	compareDialog->raise();
	compareDialog->activateWindow();
}

// --- Command Callbacks ---

void cmdSetAsFirst(void *)
{
	QMainWindow *window = findMainWindow();
	TabRef cur = activeTabOf(window);
	if (!cur.editor)
		return;
	markedFirst = cur;
	if (host->statusMessage) {
		const QString msg = QStringLiteral("ComparePlus: '%1' set as First to Compare").arg(cur.title);
		host->statusMessage(hostUser, msg.toUtf8().constData());
	}
}

void cmdCompare(void *)
{
	QMainWindow *window = findMainWindow();
	if (!window)
		return;
	auto *mainTabs = window->findChild<QTabWidget *>("mainDocumentTabs");
	auto *subTabs = window->findChild<QTabWidget *>("subDocumentTabs");
	TabRef right = activeTabOf(window);
	if (!right.editor)
		return;

	TabRef left;
	if (markedFirst.editor && markedFirst.editor != right.editor) {
		left = markedFirst;
	}
	else if (subTabs && subTabs->isVisible() && subTabs->count() > 0 && mainTabs && mainTabs->count() > 0) {
		// Both split views open: compare main active tab vs sub active tab.
		left.tabs = mainTabs;
		left.editor = qobject_cast<ScintillaEditBase *>(mainTabs->currentWidget());
		left.title = mainTabs->tabText(mainTabs->currentIndex());
		right.tabs = subTabs;
		right.editor = qobject_cast<ScintillaEditBase *>(subTabs->currentWidget());
		right.title = subTabs->tabText(subTabs->currentIndex());
	}
	else if (right.tabs && right.tabs->count() >= 2) {
		const int idx = right.tabs->currentIndex();
		const int otherIdx = (idx > 0) ? (idx - 1) : 1;
		left.tabs = right.tabs;
		left.editor = qobject_cast<ScintillaEditBase *>(right.tabs->widget(otherIdx));
		left.title = right.tabs->tabText(otherIdx);
	}

	if (!left.editor || left.editor == right.editor) {
		host->messageBox(hostUser, 1, "ComparePlus", "Open at least two documents to compare.");
		return;
	}
	const QString leftText = QString::fromUtf8(readEditorBytes(left.editor));
	const QString rightText = QString::fromUtf8(readEditorBytes(right.editor));
	showCompareDialog(left.title, leftText, right.title, rightText);
}

void cmdCompareWithClipboard(void *)
{
	QMainWindow *window = findMainWindow();
	TabRef cur = activeTabOf(window);
	if (!cur.editor)
		return;
	const QString clip = QApplication::clipboard() ? QApplication::clipboard()->text() : QString();
	const QString curText = QString::fromUtf8(readEditorBytes(cur.editor));
	showCompareDialog(QStringLiteral("Clipboard"), clip, cur.title, curText);
}

void cmdCompareWithSaved(void *)
{
	QMainWindow *window = findMainWindow();
	TabRef cur = activeTabOf(window);
	if (!cur.editor)
		return;
	if (cur.filePath.isEmpty() || !QFileInfo(cur.filePath).isFile()) {
		host->messageBox(hostUser, 1, "ComparePlus", "The active document is not saved on disk yet.");
		return;
	}
	QFile file(cur.filePath);
	if (!file.open(QIODevice::ReadOnly)) {
		const QString msg = QStringLiteral("Cannot read saved file:\n%1").arg(cur.filePath);
		host->messageBox(hostUser, 1, "ComparePlus", msg.toUtf8().constData());
		return;
	}
	const QString diskText = QString::fromUtf8(file.readAll());
	const QString bufText = QString::fromUtf8(readEditorBytes(cur.editor));
	showCompareDialog(cur.title + QStringLiteral(" (Saved)"), diskText, cur.title + QStringLiteral(" (Current)"), bufText);
}

void cmdClearCompare(void *)
{
	markedFirst = {};
	if (compareDialog)
		compareDialog->close();
	if (host->statusMessage)
		host->statusMessage(hostUser, "ComparePlus: cleared");
}

} // namespace

extern "C" int nppPluginEntry(const NppPluginHostV1 *interface, void *user)
{
	if (!interface || !interface->scintilla || !interface->addCommand)
		return 1;
	host = interface;
	hostUser = user;
	interface->addCommand(user, "ComparePlus", "Compare", "Ctrl+Alt+C", cmdCompare, nullptr);
	interface->addCommand(user, "ComparePlus", "Set as First to Compare", "Ctrl+Alt+1", cmdSetAsFirst, nullptr);
	interface->addCommand(user, "ComparePlus", "Compare with Clipboard", nullptr, cmdCompareWithClipboard, nullptr);
	interface->addCommand(user, "ComparePlus", "Compare with Saved", nullptr, cmdCompareWithSaved, nullptr);
	interface->addCommand(user, "ComparePlus", "Clear Active Compare", "Ctrl+Alt+X", cmdClearCompare, nullptr);
	return 0;
}
