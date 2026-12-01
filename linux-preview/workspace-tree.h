#pragma once

#include "session-file.h"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSet>
#include <QSignalBlocker>
#include <QStyle>
#include <QTreeWidget>
#include <array>
#include <functional>
#include <sys/stat.h>

class WorkspaceTree final : public QTreeWidget
{
	using Identity = QPair<quint64, quint64>;
	struct Node final : QTreeWidgetItem
	{
		QString path;
		bool folder, cycle, loaded = false;
		Identity identity;
		QSet<QString> watches;

		Node(const QString &name, const QString &fullPath, bool isFolder, Identity id, bool isCycle)
			: path(fullPath), folder(isFolder), cycle(isCycle), identity(id)
		{
			setText(0, name);
			setData(0, Qt::UserRole, path);
			setData(0, Qt::UserRole + 1, folder);
			setToolTip(0, path);
			setChildIndicatorPolicy(folder && !cycle ? ShowIndicator : DontShowIndicatorWhenChildless);
		}
		bool operator<(const QTreeWidgetItem &other) const override
		{
			const auto &right = static_cast<const Node &>(other);
			if (folder != right.folder)
				return folder;
			const int order = text(0).compare(right.text(0), Qt::CaseInsensitive);
			return order == 0 ? text(0) < right.text(0) : order < 0;
		}
	};

public:
	explicit WorkspaceTree(QWidget *parent = nullptr) : QTreeWidget(parent)
	{
		setObjectName(QStringLiteral("workspaceTree"));
		setHeaderHidden(true);
		setColumnCount(1);
		setUniformRowHeights(true);
		setExpandsOnDoubleClick(false);
		setEditTriggers(QAbstractItemView::NoEditTriggers);
		setSelectionMode(QAbstractItemView::SingleSelection);
		updateIcons();
		connect(this, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
			auto *node = static_cast<Node *>(item);
			if (!node->loaded || !_active.contains(QFileInfo(node->path).canonicalFilePath()))
				readDirectory(node);
			if (!node->folder || !node->childCount())
				node->setExpanded(false);
			else
				_expanded.insert(node->path);
			setNodeIcon(node);
		});
		connect(this, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item) {
			auto *node = static_cast<Node *>(item);
			_expanded.remove(node->path);
			setNodeIcon(node);
		});
		connect(&_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &path) {
			if (!_watcher.directories().contains(path))
				_active.remove(path);
			const auto observers = _observers.value(path);
			for (const auto &observed : observers)
			{
				auto *node = _nodes.value(observed);
				if (!node)
					continue;
				const auto id = directoryId(node->path);
				if (node->identity != id)
				{
					if (auto *parent = static_cast<Node *>(node->parent()))
					{
						readDirectory(parent);
						continue;
					}
					node->identity = id;
					while (node->childCount())
						discard(static_cast<Node *>(node->child(node->childCount() - 1)));
				}
				// A root's parent also reports unrelated siblings.
				else if (!node->parent() && QFileInfo(node->path).canonicalFilePath() != path)
				{
					watch(node);
					continue;
				}
				if (node->loaded)
					readDirectory(node);
				else
					watch(node);
			}
		});
	}

	std::function<void(const QString &)> parentRootConflict;

	bool addRoot(const QString &absolute)
	{
		const auto path = clean(absolute);
		if (path.isEmpty() || !QFileInfo(path).isDir())
			return false;
		for (int i = 0; i < topLevelItemCount(); ++i)
		{
			const auto &root = static_cast<Node *>(topLevelItem(i))->path;
			if (root == path)
				return true;
			if (within(root, path))
				return selectPath(path);
			if (within(path, root))
			{
				if (parentRootConflict && !_restoring)
					parentRootConflict(path);
				return false;
			}
		}
		const auto name = QFileInfo(path).fileName();
		auto *node = new Node(name.isEmpty() ? path : name, path, true, directoryId(path), false);
		addTopLevelItem(node);
		_nodes.insert(path, node);
		setNodeIcon(node);
		watch(node);
		if (!currentItem())
			setCurrentItem(node);
		return true;
	}

	bool selectPath(const QString &absolute)
	{
		auto *item = resolve(clean(absolute));
		if (!item)
			return false;
		for (auto *parent = item->parent(); parent; parent = parent->parent())
			parent->setExpanded(true);
		setCurrentItem(item);
		scrollToItem(item);
		return true;
	}
	QString selectedPath() const { return currentItem() ? static_cast<Node *>(currentItem())->path : QString(); }
	QString rootForSelection() const
	{
		auto *item = currentItem();
		if (!item)
			return {};
		while (item->parent())
			item = item->parent();
		return static_cast<Node *>(item)->path;
	}
	void removeRoot(const QString &absolute)
	{
		auto *node = _nodes.value(clean(absolute));
		if (node && !node->parent())
			discard(node);
	}
	void clearRoots()
	{
		while (topLevelItemCount())
			discard(static_cast<Node *>(topLevelItem(topLevelItemCount() - 1)));
	}
	NppSession::FileBrowser state() const
	{
		NppSession::FileBrowser browser;
		browser.selected = selectedPath();
		for (int i = 0; i < topLevelItemCount(); ++i)
		{
			NppSession::Folder root{static_cast<Node *>(topLevelItem(i))->path, {}};
			for (const auto &path : _expanded)
				if (within(root.name, path))
					root.expanded.append(path);
			root.expanded.sort();
			browser.roots.append(std::move(root));
		}
		return browser;
	}
	void restore(const NppSession::FileBrowser &browser)
	{
		_restoring = true;
		clearRoots();
		for (const auto &root : browser.roots)
		{
			const auto name = clean(root.name);
			if (!addRoot(name))
				continue;
			for (const auto &expanded : root.expanded)
			{
				const auto path = clean(expanded);
				if (within(name, path))
					if (auto *node = resolve(path); node && node->folder && !node->cycle)
						node->setExpanded(true);
			}
		}
		if (!browser.selected.isEmpty())
			selectPath(browser.selected);
		else
			setCurrentItem(nullptr);
		_restoring = false;
	}
	void setAllowSymlinks(bool allow)
	{
		if (_allowSymlinks == allow)
			return;
		_allowSymlinks = allow;
		const auto paths = _nodes.keys();
		for (const auto &path : paths)
			if (auto *node = _nodes.value(path); node && node->loaded)
				readDirectory(node);
	}
	void expandFolders()
	{
		QList<Node *> pending;
		for (int i = 0; i < topLevelItemCount(); ++i)
			pending.append(static_cast<Node *>(topLevelItem(i)));
		while (!pending.isEmpty())
		{
			auto *node = pending.takeLast();
			if (!node->loaded)
				readDirectory(node);
			if (node->childCount())
				node->setExpanded(true);
			for (int i = 0; i < node->childCount(); ++i)
				if (auto *child = static_cast<Node *>(node->child(i)); child->folder && !child->cycle)
					pending.append(child);
		}
	}
	void collapseFolders()
	{
		const auto expanded = _expanded;
		for (const auto &path : expanded)
			if (auto *node = _nodes.value(path))
				node->setExpanded(false);
	}

protected:
	bool event(QEvent *event) override
	{
		if (event->type() == QEvent::ShortcutOverride)
		{
			const auto *key = static_cast<QKeyEvent *>(event);
			if (!(key->modifiers() & ~Qt::KeypadModifier) &&
				(key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Delete))
			{
				event->accept();
				return true;
			}
		}
		return QTreeWidget::event(event);
	}
	void keyPressEvent(QKeyEvent *event) override
	{
		if (!(event->modifiers() & ~Qt::KeypadModifier))
		{
			if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
			{
				if (auto *node = static_cast<Node *>(currentItem()))
					activate(node);
				event->accept();
				return;
			}
			if (event->key() == Qt::Key_Delete)
			{
				if (currentItem() && !currentItem()->parent())
					removeRoot(selectedPath());
				event->accept();
				return;
			}
		}
		QTreeWidget::keyPressEvent(event);
	}
	void mouseDoubleClickEvent(QMouseEvent *event) override
	{
		if (event->button() == Qt::LeftButton)
			if (auto *node = static_cast<Node *>(itemAt(event->position().toPoint())))
			{
				activate(node);
				event->accept();
				return;
			}
		QTreeWidget::mouseDoubleClickEvent(event);
	}
	void mouseReleaseEvent(QMouseEvent *event) override
	{
		// A single click selects the row even with Plasma's single-click activation style.
		if (event->button() == Qt::LeftButton && style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick, nullptr, this))
		{
			const QSignalBlocker block(this);
			QTreeWidget::mouseReleaseEvent(event);
			return;
		}
		QTreeWidget::mouseReleaseEvent(event);
	}
	void changeEvent(QEvent *event) override
	{
		QTreeWidget::changeEvent(event);
		if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
			updateIcons();
	}

private:
	static QString clean(const QString &path)
	{
		return path.contains(QChar::Null) || !QDir::isAbsolutePath(path) ? QString() : QDir::cleanPath(path);
	}
	static bool within(const QString &root, const QString &path)
	{
		return !root.isEmpty() && (path == root || path.startsWith(root.endsWith('/') ? root : root + '/'));
	}
	static Identity directoryId(const QString &path)
	{
		struct stat st{};
		if (::stat(QFile::encodeName(path).constData(), &st) == 0 && S_ISDIR(st.st_mode))
			return {st.st_dev, st.st_ino};
		return {};
	}
	void activate(Node *node)
	{
		if (!node->folder)
			Q_EMIT itemActivated(node, 0);
		else if (!node->cycle)
			node->setExpanded(!node->isExpanded());
	}
	void setNodeIcon(Node *node)
	{
		const size_t index = !node->folder ? 4 : (node->parent() ? 2 : 0) + (node->isExpanded() ? 1 : 0);
		node->setIcon(0, _icons[index]);
	}
	void updateIcons()
	{
		const auto base = palette().color(QPalette::Base).lightness() < 128 ? QStringLiteral(":/workspace/dark/") : QStringLiteral(":/workspace/light/");
		const std::array<const char *, 5> names{"root-closed", "root-open", "folder-closed", "folder-open", "file"};
		const std::array<QStyle::StandardPixmap, 5> fallback{QStyle::SP_DriveHDIcon, QStyle::SP_DirOpenIcon, QStyle::SP_DirClosedIcon, QStyle::SP_DirOpenIcon, QStyle::SP_FileIcon};
		for (size_t i = 0; i < names.size(); ++i)
		{
			const QString path = base + QLatin1String(names[i]) + QStringLiteral(".ico");
			_icons[i] = QFile::exists(path) ? QIcon(path) : style()->standardIcon(fallback[i]);
		}
		for (auto *node : _nodes)
			setNodeIcon(node);
	}
	void setWatches(Node *node, const QSet<QString> &next)
	{
		for (const auto &path : node->watches - next)
		{
			auto it = _observers.find(path);
			if (it != _observers.end() && it->remove(node->path) && it->isEmpty())
			{
				_observers.erase(it);
				if (_active.remove(path))
					_watcher.removePath(path);
			}
		}
		for (const auto &path : next)
		{
			_observers[path].insert(node->path);
			if (!_active.contains(path) && _watcher.addPath(path))
				_active.insert(path);
		}
		node->watches = next;
	}
	void watch(Node *node)
	{
		QSet<QString> next;
		if (node->loaded && !node->cycle)
			next.insert(QFileInfo(node->path).canonicalFilePath());
		if (!node->parent())
		{
			QString ancestor = QFileInfo(node->path).absolutePath();
			while (ancestor != QLatin1String("/"))
			{
				const QFileInfo parent(ancestor);
				if (parent.isDir() && parent.isReadable())
					break;
				ancestor = parent.absolutePath();
			}
			next.insert(QFileInfo(ancestor).canonicalFilePath());
		}
		next.remove(QString());
		setWatches(node, next);
	}
	void discard(Node *node)
	{
		while (node->childCount())
			discard(static_cast<Node *>(node->child(node->childCount() - 1)));
		setWatches(node, {});
		_expanded.remove(node->path);
		_nodes.remove(node->path);
		delete node;
	}
	void readDirectory(Node *node)
	{
		if (!node->folder || node->cycle)
			return;
		node->loaded = true;
		watch(node);
		const auto entries = QDir(node->path).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Unsorted);
		QSet<QString> present;
		for (const auto &entry : entries)
		{
			const bool folder = entry.isDir();
			if ((!_allowSymlinks && entry.isSymLink()) || (folder ? entry.isHidden() : !entry.isFile()))
				continue;
			const auto path = entry.filePath();
			const auto id = folder ? directoryId(path) : Identity{};
			if (folder && id == Identity{})
				continue;
			present.insert(path);
			auto *child = _nodes.value(path);
			if (child && (child->folder != folder || child->identity != id))
			{
				discard(child);
				child = nullptr;
			}
			if (child)
				continue;
			bool cycle = false;
			for (auto *ancestor = node; folder && ancestor; ancestor = static_cast<Node *>(ancestor->parent()))
				if (ancestor->identity == id)
				{
					cycle = true;
					break;
				}
			child = new Node(entry.fileName(), path, folder, id, cycle);
			node->addChild(child);
			_nodes.insert(path, child);
			setNodeIcon(child);
		}
		for (int i = node->childCount() - 1; i >= 0; --i)
			if (auto *child = static_cast<Node *>(node->child(i)); !present.contains(child->path))
				discard(child);
		node->sortChildren(0, Qt::AscendingOrder);
		// A directory without a watch can gain new children while it is collapsed.
		const bool watched = _active.contains(QFileInfo(node->path).canonicalFilePath());
		node->setChildIndicatorPolicy(watched ? QTreeWidgetItem::DontShowIndicatorWhenChildless : QTreeWidgetItem::ShowIndicator);
	}
	Node *resolve(const QString &path)
	{
		if (auto *found = _nodes.value(path))
			return found;
		for (int i = 0; i < topLevelItemCount(); ++i)
		{
			auto *node = static_cast<Node *>(topLevelItem(i));
			if (!within(node->path, path))
				continue;
			const auto components = QDir(node->path).relativeFilePath(path).split('/', Qt::SkipEmptyParts);
			for (const auto &part : components)
			{
				if (!node->folder || node->cycle)
					return nullptr;
				const auto next = QDir(node->path).filePath(part);
				if (!_nodes.contains(next))
					readDirectory(node);
				node = _nodes.value(next);
				if (!node)
					return nullptr;
			}
			return node;
		}
		return nullptr;
	}

	bool _allowSymlinks = false, _restoring = false;
	QFileSystemWatcher _watcher;
	QHash<QString, Node *> _nodes;
	QHash<QString, QSet<QString>> _observers;
	QSet<QString> _active, _expanded;
	std::array<QIcon, 5> _icons;
};
