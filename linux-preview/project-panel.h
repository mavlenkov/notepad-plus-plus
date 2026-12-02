#pragma once

#include <functional>
#include <utility>

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include "../PowerEditor/src/WinControls/ProjectPanel/ProjectPanel_rc.h"
#include "find-file-paths.h"
#include "ui-language.h"

inline QString normalizedWorkspaceExtension(const QString &configured)
{
	if (configured.isEmpty())
		return {};
	return configured.startsWith(u'.') ? configured : u'.' + configured;
}

class ProjectTree final : public QTreeWidget
{
public:
	enum Kind { Root = 0, Project = 1, Folder = 2, File = 3 };
	static constexpr int TypeRole = Qt::UserRole;
	static constexpr int PathRole = Qt::UserRole + 1;

	std::function<void()> moved;

	explicit ProjectTree(QWidget *parent = nullptr) : QTreeWidget(parent)
	{
		setHeaderHidden(true);
		setColumnCount(1);
		setUniformRowHeights(true);
		setExpandsOnDoubleClick(false);
		setEditTriggers(QAbstractItemView::NoEditTriggers);
		setSelectionMode(QAbstractItemView::SingleSelection);
		setDragDropMode(QAbstractItemView::InternalMove);
		setDefaultDropAction(Qt::MoveAction);
	}

	static int kind(const QTreeWidgetItem *item) { return item ? item->data(0, TypeRole).toInt() : -1; }
	static QString path(const QTreeWidgetItem *item) { return item ? item->data(0, PathRole).toString() : QString(); }

	QTreeWidgetItem *root() const { return topLevelItemCount() ? topLevelItem(0) : nullptr; }

	QTreeWidgetItem *addNode(Kind kind, const QString &name, QTreeWidgetItem *parent, const QString &path = {})
	{
		auto *item = new QTreeWidgetItem(parent);
		item->setText(0, name);
		item->setData(0, TypeRole, kind);
		item->setData(0, PathRole, path);
		item->setToolTip(0, kind == File ? path : QString());
		auto flags = item->flags() | Qt::ItemIsDropEnabled;
		if (kind != Root)
			flags |= Qt::ItemIsEditable | Qt::ItemIsDragEnabled;
		else
			flags &= ~Qt::ItemIsDragEnabled;
		if (kind == File)
			flags &= ~Qt::ItemIsDropEnabled;
		item->setFlags(flags);
		return item;
	}

	bool moveNode(QTreeWidgetItem *item, int direction)
	{
		if (!item || kind(item) == Root || !item->parent())
			return false;
		auto *parent = item->parent();
		const int index = parent->indexOfChild(item);
		const int target = index + direction;
		if (target < 0 || target >= parent->childCount())
			return false;
		item = parent->takeChild(index);
		parent->insertChild(target, item);
		setCurrentItem(item);
		return true;
	}

protected:
	void startDrag(Qt::DropActions supportedActions) override
	{
		if (kind(currentItem()) != Project)
			QTreeWidget::startDrag(supportedActions);
	}

	bool event(QEvent *event) override
	{
		if (event->type() == QEvent::ShortcutOverride)
		{
			const auto *key = static_cast<QKeyEvent *>(event);
			const auto code = key->key();
			const auto modifiers = key->modifiers() & ~Qt::KeypadModifier;
			if ((!modifiers && (code == Qt::Key_Return || code == Qt::Key_Enter || code == Qt::Key_Delete || code == Qt::Key_F2))
				|| (modifiers == Qt::ControlModifier && (code == Qt::Key_Up || code == Qt::Key_Down)))
			{
				event->accept();
				return true;
			}
		}
		return QTreeWidget::event(event);
	}

	void dropEvent(QDropEvent *event) override
	{
		auto *target = itemAt(event->position().toPoint());
		auto *dragged = currentItem();
		if (!target || !dragged || target == dragged || kind(target) == Root || kind(dragged) == Root || kind(dragged) == Project || kind(target) == File)
		{
			event->ignore();
			return;
		}
		// The native tree inserts a dragged folder or file inside the target container.
		auto *source = dragged->parent();
		if (!source || source == target)
		{
			event->ignore();
			return;
		}
		for (auto *parent = target; parent; parent = parent->parent())
			if (parent == dragged)
			{
				event->ignore();
				return;
			}
		const int index = source->indexOfChild(dragged);
		dragged = source->takeChild(index);
		target->addChild(dragged);
		setCurrentItem(target);
		event->accept();
		if (moved)
			moved();
	}
};

class ProjectPanel final : public QDockWidget
{
public:
	ProjectPanel(QWidget *parent, int index, std::function<void(const QString &)> openFile, std::function<void(int)> findProjects,
		std::function<QString()> workspaceExtension)
		: QDockWidget(NppUiLanguage::panel("ProjectManager", "PanelTitle") + u' ' + QString::number(index + 1), parent),
		_index(index), _openFile(std::move(openFile)), _findProjects(std::move(findProjects)), _workspaceExtension(std::move(workspaceExtension))
	{
		setObjectName(QStringLiteral("projectPanel%1").arg(index + 1));
		auto *body = new QWidget(this);
		auto *layout = new QVBoxLayout(body);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(0);
		auto *toolbar = new QToolBar(body);
		toolbar->setObjectName(objectName() + QStringLiteral("Toolbar"));
		toolbar->setMovable(false);
		toolbar->setFloatable(false);
		toolbar->setIconSize(QSize(16, 16));
		layout->addWidget(toolbar);
		_tree = new ProjectTree(body);
		_tree->setObjectName(objectName() + QStringLiteral("Tree"));
		layout->addWidget(_tree, 1);
		setWidget(body);
		setFocusProxy(_tree);

		_workspaceMenu = makeMenu(workspaceEntries(), QStringLiteral("projectWorkspaceMenu"));
		_projectMenu = makeMenu(editEntries(false), QStringLiteral("projectProjectMenu"));
		_folderMenu = makeMenu(editEntries(false), QStringLiteral("projectFolderMenu"));
		_fileMenu = makeMenu(editEntries(true), QStringLiteral("projectFileMenu"));
		_workspaceButton = menuButton(toolbar, menuEntry(0), QStringLiteral("projectWorkspaceButton"), _workspaceMenu);
		_editButton = menuButton(toolbar, menuEntry(1), QStringLiteral("projectEditButton"), nullptr);
		connect(_editButton, &QToolButton::clicked, this, [this] {
			if (auto *menu = editMenuFor(_tree->currentItem()))
				menu->popup(_editButton->mapToGlobal(QPoint(0, _editButton->height())));
		});
		for (auto *menu : {_workspaceMenu, _projectMenu, _folderMenu, _fileMenu})
			connect(menu, &QMenu::triggered, this, [this](QAction *action) { execute(action->data().toInt()); });

		connect(_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) { activate(item); });
		connect(_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) { updateIcon(item); });
		connect(_tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item) { updateIcon(item); });
		connect(_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item) { finishRename(item); });
		_tree->moved = [this] { setDirty(true); };
		_tree->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(_tree, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
			auto *item = _tree->itemAt(pos);
			if (!item)
				return;
			_tree->setCurrentItem(item);
			if (auto *menu = menuFor(item))
				menu->popup(_tree->viewport()->mapToGlobal(pos));
		});
		_tree->installEventFilter(this);
		newWorkspace();
		refreshIcons();
	}

	ProjectTree *tree() const { return _tree; }
	QString workspaceFilePath() const { return _workspaceFilePath; }
	bool isDirty() const { return _dirty; }

	void focusTree()
	{
		show();
		raise();
		window()->activateWindow();
		_tree->setFocus(Qt::ShortcutFocusReason);
	}

	bool openWorkspace(const QString &path, bool force = false)
	{
		if (path.isEmpty())
			return false;
		if (!force)
		{
			if (path == _workspaceFilePath)
				return true;
			if (!saveWorkspaceRequest())
				return true;
		}
		QFile input(path);
		if (!input.open(QIODevice::ReadOnly))
			return false;
		QXmlStreamReader document(&input);
		if (!document.readNextStartElement() || document.qualifiedName() != QLatin1String("NotepadPlus"))
			return false;
		ProjectTree scratch;
		QList<QTreeWidgetItem *> projects;
		const auto absolute = QFileInfo(path).absoluteFilePath();
		while (document.readNextStartElement())
		{
			if (document.qualifiedName() == QLatin1String("Project"))
			{
				auto *project = scratch.addNode(ProjectTree::Project, document.attributes().value("name").toString(), nullptr);
				projects.append(project);
				readProjectNodes(document, project, scratch, absolute);
			}
			else
				document.skipCurrentElement();
		}
		if (document.hasError() || projects.isEmpty())
		{
			qDeleteAll(projects);
			return false;
		}
		clearTree();
		_workspaceFilePath = absolute;
		auto *root = addRoot(QFileInfo(_workspaceFilePath).fileName());
		for (auto *project : projects)
			root->addChild(project);
		for (QTreeWidgetItemIterator it(_tree); *it; ++it)
			updateIcon(*it);
		setDirty(false);
		root->setExpanded(true);
		return true;
	}

	void newWorkspace()
	{
		clearTree();
		addRoot(attribute("WorkspaceRootName", QStringLiteral("Workspace")));
		_workspaceFilePath.clear();
		setDirty(false);
	}

	bool saveWorkspace()
	{
		if (_workspaceFilePath.isEmpty())
			return saveWorkspaceAs(false);
		if (!writeWorkspace(_workspaceFilePath, true))
			return false;
		setDirty(false);
		return true;
	}

	QString workspaceFileExtension() const
	{
		return _workspaceExtension ? normalizedWorkspaceExtension(_workspaceExtension()) : QString();
	}
	QString workspaceFileFilter() const
	{
		QStringList filters;
		const auto extension = workspaceFileExtension();
		if (!extension.isEmpty())
			filters.append(NppUiLanguage::port("project.workspace-filter") + u" (*" + extension + u')');
		filters.append(NppUiLanguage::port("project.all-files-filter"));
		return filters.join(u";;");
	}

	bool saveWorkspaceAs(bool copy)
	{
		QString directory = _workspaceFilePath;
		if (directory.isEmpty())
			directory = _lastDirectory;
		QFileDialog dialog(window(), menuLabel(IDM_PROJECT_SAVEASWS), directory, workspaceFileFilter());
		dialog.setAcceptMode(QFileDialog::AcceptSave);
		dialog.setFileMode(QFileDialog::AnyFile);
		// Native dialogs validate only the typed name, while the default extension is appended
		// after that check. On KDE typing a bare "existing" silently targets "existing.nppwsp".
		// Suppress the dialog confirmation and confirm the final path ourselves exactly once.
		dialog.setOption(QFileDialog::DontConfirmOverwrite, true);
		const auto extension = workspaceFileExtension();
		if (!extension.isEmpty())
			dialog.setDefaultSuffix(extension.mid(1));
		QString path;
		for (;;)
		{
			if (dialog.exec() != QDialog::Accepted)
				return false;
			const auto selected = dialog.selectedFiles();
			if (selected.isEmpty())
				return false;
			path = selected.constFirst();
			if (!QFileInfo::exists(path) || confirmWorkspaceOverwrite(path))
				break;
			dialog.selectFile(path);
		}
		if (!writeWorkspace(path, !copy))
			return false;
		_lastDirectory = QFileInfo(path).absolutePath();
		if (!copy)
		{
			_workspaceFilePath = QFileInfo(path).absoluteFilePath();
			setDirty(false);
		}
		return true;
	}

	bool checkIfNeedSave()
	{
		if (!_dirty)
			return true;
		const QString title = !_workspaceFilePath.isEmpty() ? QFileInfo(_workspaceFilePath).fileName() : windowTitle();
		const auto answer = ask("ProjectPanelChanged", title, QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
		if (answer == QMessageBox::Cancel)
			return false;
		return answer != QMessageBox::Yes || saveWorkspace();
	}

	using FileEntry = QPair<QString, QString>;
	QList<FileEntry> fileEntries() const
	{
		QList<FileEntry> files;
		collectFiles(_tree->root(), files);
		return files;
	}
	QStringList filePaths() const
	{
		QStringList paths;
		for (const auto &entry : fileEntries())
			paths.append(entry.second);
		return paths;
	}

	bool matchesFiles(const QString &filters, QStringList &paths) const
	{
		const NppFindFiles::detail::Masks masks(filters);
		for (const auto &entry : fileEntries())
			if (masks.file(entry.first))
				paths.append(entry.second);
		return true;
	}

protected:
	bool eventFilter(QObject *object, QEvent *event) override
	{
		if (object == _tree && event->type() == QEvent::KeyPress)
		{
			auto *key = static_cast<QKeyEvent *>(event);
			const auto code = key->key();
			const auto modifiers = key->modifiers() & ~Qt::KeypadModifier;
			if ((code == Qt::Key_Menu && !modifiers) || (code == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier))
			{
				if (auto *item = _tree->currentItem())
					if (auto *menu = menuFor(item))
						menu->popup(_tree->viewport()->mapToGlobal(_tree->visualItemRect(item).center()));
				return true;
			}
			if (!modifiers && code == Qt::Key_Delete)
			{
				removeCurrent();
				return true;
			}
			if (!modifiers && code == Qt::Key_F2)
			{
				renameCurrent();
				return true;
			}
			if (!modifiers && (code == Qt::Key_Return || code == Qt::Key_Enter))
			{
				activate(_tree->currentItem());
				return true;
			}
			if (modifiers == Qt::ControlModifier && (code == Qt::Key_Up || code == Qt::Key_Down))
			{
				moveCurrent(code == Qt::Key_Up ? -1 : 1);
				return true;
			}
		}
		return QDockWidget::eventFilter(object, event);
	}

	void closeEvent(QCloseEvent *event) override
	{
		if (checkIfNeedSave())
			QDockWidget::closeEvent(event);
		else
			event->ignore();
	}

	void changeEvent(QEvent *event) override
	{
		QDockWidget::changeEvent(event);
		if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
			refreshIcons();
	}

private:
	int _index;
	std::function<void(const QString &)> _openFile;
	std::function<void(int)> _findProjects;
	std::function<QString()> _workspaceExtension;
	ProjectTree *_tree;
	QMenu *_workspaceMenu, *_projectMenu, *_folderMenu, *_fileMenu;
	QToolButton *_workspaceButton, *_editButton;
	QString _workspaceFilePath, _lastDirectory;
	bool _dirty = false, _updating = false;
	QHash<QString, QIcon> _icons;

	static QString attribute(const char *key, const QString &fallback)
	{
		const auto text = NppUiLanguage::panel("ProjectManager", key);
		return text.isEmpty() ? fallback : text;
	}
	static QString menuEntry(int index)
	{
		const auto text = NppUiLanguage::panel("ProjectManager/Entries", QString::number(index).toUtf8().constData());
		return text;
	}
	static QString menuLabel(int id)
	{
		for (const char *group : {"WorkspaceMenu", "ProjectMenu", "FolderMenu", "FileMenu"})
		{
			const auto text = NppUiLanguage::panel((QStringLiteral("ProjectManager/") + group).toUtf8().constData(), QString::number(id).toUtf8().constData());
			if (!text.isEmpty())
				return text;
		}
		return QString::number(id);
	}

	static QList<int> workspaceEntries()
	{
		return {IDM_PROJECT_NEWWS, IDM_PROJECT_OPENWS, IDM_PROJECT_RELOADWS, IDM_PROJECT_SAVEWS,
			IDM_PROJECT_SAVEASWS, IDM_PROJECT_SAVEACOPYASWS, 0, IDM_PROJECT_NEWPROJECT, 0, IDM_PROJECT_FINDINPROJECTSWS};
	}
	static QList<int> editEntries(bool file)
	{
		if (file)
			return {IDM_PROJECT_MOVEUP, IDM_PROJECT_MOVEDOWN, 0, IDM_PROJECT_RENAME, IDM_PROJECT_DELETEFILE, IDM_PROJECT_MODIFYFILEPATH};
		return {IDM_PROJECT_MOVEUP, IDM_PROJECT_MOVEDOWN, 0, IDM_PROJECT_RENAME, IDM_PROJECT_NEWFOLDER,
			IDM_PROJECT_ADDFILES, IDM_PROJECT_ADDFILESRECUSIVELY, IDM_PROJECT_DELETEFOLDER};
	}

	QMenu *makeMenu(const QList<int> &ids, const QString &name)
	{
		auto *menu = new QMenu(this);
		menu->setObjectName(name);
		for (int id : ids)
		{
			if (!id)
			{
				menu->addSeparator();
				continue;
			}
			auto *action = menu->addAction(menuLabel(id));
			action->setData(id);
		}
		return menu;
	}
	QToolButton *menuButton(QToolBar *toolbar, const QString &text, const QString &name, QMenu *menu)
	{
		auto *button = new QToolButton(toolbar);
		button->setObjectName(name);
		button->setText(text);
		button->setAutoRaise(true);
		if (menu)
		{
			button->setMenu(menu);
			button->setPopupMode(QToolButton::InstantPopup);
		}
		toolbar->addWidget(button);
		return button;
	}

	void clearTree()
	{
		_updating = true;
		_tree->clear();
		_updating = false;
	}
	QTreeWidgetItem *addRoot(const QString &name)
	{
		_updating = true;
		auto *root = _tree->addNode(ProjectTree::Root, name, nullptr);
		_tree->addTopLevelItem(root);
		root->setToolTip(0, _workspaceFilePath);
		_updating = false;
		updateIcon(root);
		return root;
	}
	QTreeWidgetItem *addNode(ProjectTree::Kind kind, const QString &name, QTreeWidgetItem *parent, const QString &path = {})
	{
		_updating = true;
		auto *item = _tree->addNode(kind, name, parent, path);
		_updating = false;
		updateIcon(item);
		return item;
	}

	void refreshIcons()
	{
		const QString base = palette().color(QPalette::Base).lightness() < 128 ? QStringLiteral(":/project/dark/") : QStringLiteral(":/project/light/");
		for (const auto *name : {"panel", "root", "workspace", "workspace-dirty", "folder-open", "folder-closed", "file", "file-invalid"})
			_icons.insert(QString::fromLatin1(name), QIcon(base + QString::fromLatin1(name) + QStringLiteral(".ico")));
		for (QTreeWidgetItemIterator it(_tree); *it; ++it)
			updateIcon(*it);
		setWindowIcon(_icons.value(QStringLiteral("panel")));
	}
	void updateIcon(QTreeWidgetItem *item)
	{
		if (!item)
			return;
		QString key;
		switch (ProjectTree::kind(item))
		{
			case ProjectTree::Root: key = _dirty ? QStringLiteral("workspace-dirty") : QStringLiteral("workspace"); break;
			case ProjectTree::Project: key = QStringLiteral("root"); break;
			case ProjectTree::Folder: key = item->isExpanded() ? QStringLiteral("folder-open") : QStringLiteral("folder-closed"); break;
			case ProjectTree::File: key = QFileInfo(ProjectTree::path(item)).isFile() ? QStringLiteral("file") : QStringLiteral("file-invalid"); break;
		}
		item->setIcon(0, _icons.value(key));
	}
	void setDirty(bool dirty)
	{
		_dirty = dirty;
		updateIcon(_tree->root());
	}

	void readProjectNodes(QXmlStreamReader &xml, QTreeWidgetItem *parent, ProjectTree &nodes, const QString &workspace)
	{
		while (xml.readNextStartElement())
		{
			const auto name = xml.attributes().value("name").toString();
			if (xml.qualifiedName() == QLatin1String("Folder"))
			{
				auto *folder = nodes.addNode(ProjectTree::Folder, name, parent);
				readProjectNodes(xml, folder, nodes, workspace);
				if (!xml.isEndElement())
					xml.skipCurrentElement();
			}
			else if (xml.qualifiedName() == QLatin1String("File"))
			{
				QString localName = name;
				localName.replace('\\', '/');
				nodes.addNode(ProjectTree::File, QFileInfo(localName).fileName(), parent, absoluteFilePath(localName, workspace));
				xml.skipCurrentElement();
			}
			else
				xml.skipCurrentElement();
		}
	}
	static QString absoluteFilePath(QString name, const QString &workspace)
	{
		name.replace('\\', '/');
		if (QDir::isAbsolutePath(name))
			return QDir::cleanPath(name);
		const auto base = QFileInfo(workspace).absolutePath();
		return QDir::cleanPath(base + u'/' + name);
	}
	static QString writtenPath(QString path, const QString &workspace)
	{
		const auto base = QFileInfo(workspace).absolutePath();
		const QString prefix = base.endsWith('/') ? base : base + '/';
		if (path.startsWith(prefix))
			path = path.mid(prefix.size());
		path.replace('/', '\\');
		return path;
	}
	void writeNodes(QXmlStreamWriter &xml, QTreeWidgetItem *parent, const QString &target)
	{
		for (int i = 0; i < parent->childCount(); ++i)
		{
			auto *item = parent->child(i);
			switch (ProjectTree::kind(item))
			{
				case ProjectTree::Project:
					xml.writeStartElement(QStringLiteral("Project"));
					xml.writeAttribute(QStringLiteral("name"), item->text(0));
					writeNodes(xml, item, target);
					xml.writeEndElement();
					break;
				case ProjectTree::Folder:
					xml.writeStartElement(QStringLiteral("Folder"));
					xml.writeAttribute(QStringLiteral("name"), item->text(0));
					writeNodes(xml, item, target);
					xml.writeEndElement();
					break;
				case ProjectTree::File:
					xml.writeEmptyElement(QStringLiteral("File"));
					xml.writeAttribute(QStringLiteral("name"), writtenPath(ProjectTree::path(item), target));
					break;
			}
		}
	}
	bool confirmWorkspaceOverwrite(const QString &path)
	{
		QMessageBox box(QMessageBox::Warning, NppUiLanguage::port("project.confirm-overwrite-title"),
			NppUiLanguage::port("project.confirm-overwrite-message").replace("%1", QFileInfo(path).fileName()),
			QMessageBox::NoButton, window());
		box.setObjectName(QStringLiteral("workspaceOverwriteConfirm"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
		box.setOption(QMessageBox::Option::DontUseNativeDialog);
#endif
		box.setTextFormat(Qt::PlainText);
		auto *overwrite = box.addButton(NppUiLanguage::port("project.confirm-overwrite-overwrite"), QMessageBox::AcceptRole);
		auto *cancel = box.addButton(NppUiLanguage::port("project.confirm-overwrite-cancel"), QMessageBox::RejectRole);
		box.setDefaultButton(cancel);
		box.setEscapeButton(cancel);
		box.exec();
		return box.clickedButton() == overwrite;
	}
	bool writeWorkspace(const QString &target, bool updateRoot)
	{
		QByteArray data;
		QXmlStreamWriter xml(&data);
		xml.setAutoFormatting(true);
		xml.setAutoFormattingIndent(4);
		xml.writeStartElement(QStringLiteral("NotepadPlus"));
		if (auto *root = _tree->root())
			writeNodes(xml, root, target);
		xml.writeEndElement();
		if (xml.hasError())
			return false;
		QSaveFile output(target);
		if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() || !output.commit())
		{
			const QString title = !_workspaceFilePath.isEmpty() ? QFileInfo(_workspaceFilePath).fileName() : windowTitle();
			showMessage("ProjectPanelSaveError", title, QMessageBox::Ok);
			return false;
		}
		if (updateRoot)
			if (auto *root = _tree->root())
			{
				_updating = true;
				root->setText(0, QFileInfo(target).fileName());
				root->setToolTip(0, target);
				_updating = false;
			}
		return true;
	}

	static void collectFiles(QTreeWidgetItem *item, QList<FileEntry> &files)
	{
		if (!item)
			return;
		if (ProjectTree::kind(item) == ProjectTree::File)
		{
			files.append({item->text(0), ProjectTree::path(item)});
			return;
		}
		for (int i = 0; i < item->childCount(); ++i)
			collectFiles(item->child(i), files);
	}

	QMessageBox::StandardButton ask(const char *id, const QString &title, QMessageBox::StandardButtons buttons,
		QMessageBox::StandardButton fallback)
	{
		QMessageBox box(QMessageBox::Question, NppUiLanguage::message(id, "title").replace("$STR_REPLACE$", title),
			NppUiLanguage::message(id, "message"), buttons, window());
		box.setTextFormat(Qt::PlainText);
		box.setDefaultButton(fallback);
		if (buttons & QMessageBox::Cancel)
			box.setEscapeButton(QMessageBox::Cancel);
		return static_cast<QMessageBox::StandardButton>(box.exec());
	}
	void showMessage(const char *id, const QString &title, QMessageBox::StandardButtons buttons)
	{
		QMessageBox box(QMessageBox::Warning, NppUiLanguage::message(id, "title").replace("$STR_REPLACE$", title),
			NppUiLanguage::message(id, "message"), buttons, window());
		box.setTextFormat(Qt::PlainText);
		box.exec();
	}
	bool saveWorkspaceRequest()
	{
		if (!_dirty)
			return true;
		const auto answer = ask("ProjectPanelOpenDoSaveDirtyWsOrNot", {}, QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
		if (answer == QMessageBox::Cancel)
			return false;
		return answer != QMessageBox::Yes || saveWorkspace();
	}

	QMenu *menuFor(QTreeWidgetItem *item) const
	{
		switch (ProjectTree::kind(item))
		{
			case ProjectTree::Root: return _workspaceMenu;
			case ProjectTree::Project: return _projectMenu;
			case ProjectTree::Folder: return _folderMenu;
			case ProjectTree::File: return _fileMenu;
		}
		return nullptr;
	}
	QMenu *editMenuFor(QTreeWidgetItem *item) const
	{
		const auto kind = ProjectTree::kind(item);
		return kind == ProjectTree::Project ? _projectMenu : kind == ProjectTree::Folder ? _folderMenu : kind == ProjectTree::File ? _fileMenu : nullptr;
	}
	void activate(QTreeWidgetItem *item)
	{
		if (!item)
			return;
		if (ProjectTree::kind(item) == ProjectTree::File)
		{
			const auto path = ProjectTree::path(item);
			updateIcon(item);
			if (QFileInfo(path).isFile())
				_openFile(path);
		}
		else
			item->setExpanded(!item->isExpanded());
	}
	void renameCurrent()
	{
		auto *item = _tree->currentItem();
		if (item && ProjectTree::kind(item) != ProjectTree::Root)
		{
			_editing = item;
			_oldName = item->text(0);
			_tree->editItem(item, 0);
		}
	}
	void finishRename(QTreeWidgetItem *item)
	{
		if (_updating || item != _editing)
			return;
		_editing = nullptr;
		if (ProjectTree::kind(item) == ProjectTree::File)
		{
			QString path = ProjectTree::path(item);
			const int at = path.lastIndexOf(_oldName);
			if (at >= 0)
				path.replace(at, _oldName.size(), item->text(0));
			else
				path = QFileInfo(path).absolutePath() + u'/' + item->text(0);
			item->setData(0, ProjectTree::PathRole, path);
			item->setToolTip(0, path);
		}
		setDirty(true);
		updateIcon(item);
	}
	void moveCurrent(int direction)
	{
		if (_tree->moveNode(_tree->currentItem(), direction))
			setDirty(true);
	}
	void removeCurrent()
	{
		auto *item = _tree->currentItem();
		if (!item)
			return;
		const auto kind = ProjectTree::kind(item);
		if (kind == ProjectTree::Project || kind == ProjectTree::Folder)
			execute(IDM_PROJECT_DELETEFOLDER);
		else if (kind == ProjectTree::File)
			execute(IDM_PROJECT_DELETEFILE);
	}

	void execute(int id)
	{
		auto *item = _tree->currentItem();
		switch (id)
		{
			case IDM_PROJECT_NEWWS:
			{
				if (_dirty)
				{
					const auto answer = ask("ProjectPanelNewDoSaveDirtyWsOrNot", {}, QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
					if (answer == QMessageBox::Cancel || (answer == QMessageBox::Yes && !saveWorkspace()))
						return;
				}
				clearTree();
				newWorkspace();
				break;
			}
			case IDM_PROJECT_OPENWS:
			{
				if (!saveWorkspaceRequest())
					return;
				const auto path = QFileDialog::getOpenFileName(window(), menuLabel(id), _lastDirectory,
					workspaceFileFilter());
				if (!path.isEmpty() && !openWorkspace(path, true))
					showMessage("ProjectPanelOpenFailed", {}, QMessageBox::Ok);
				break;
			}
			case IDM_PROJECT_RELOADWS:
			{
				if (_dirty)
				{
					const auto answer = ask("ProjectPanelReloadDirty", {}, QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
					if (answer != QMessageBox::Yes)
						return;
				}
				if (!_workspaceFilePath.isEmpty() && QFileInfo(_workspaceFilePath).isFile())
					openWorkspace(_workspaceFilePath, true);
				else
					showMessage("ProjectPanelReloadError", {}, QMessageBox::Ok);
				break;
			}
			case IDM_PROJECT_SAVEWS: saveWorkspace(); break;
			case IDM_PROJECT_SAVEASWS: saveWorkspaceAs(false); break;
			case IDM_PROJECT_SAVEACOPYASWS: saveWorkspaceAs(true); break;
			case IDM_PROJECT_FINDINPROJECTSWS: _findProjects(1 << _index); break;
			case IDM_PROJECT_NEWPROJECT:
			{
				auto *root = _tree->root();
				if (!root)
					return;
				auto *project = addNode(ProjectTree::Project, attribute("NewProjectName", QStringLiteral("Project Name")), root);
				root->setExpanded(true);
				setDirty(true);
				_tree->setCurrentItem(project);
				renameCurrent();
				break;
			}
			case IDM_PROJECT_RENAME: renameCurrent(); break;
			case IDM_PROJECT_NEWFOLDER:
				if (item && (ProjectTree::kind(item) == ProjectTree::Project || ProjectTree::kind(item) == ProjectTree::Folder))
				{
					auto *folder = addNode(ProjectTree::Folder, attribute("NewFolderName", QStringLiteral("Folder Name")), item);
					item->setExpanded(true);
					setDirty(true);
					_tree->setCurrentItem(folder);
					renameCurrent();
				}
				break;
			case IDM_PROJECT_MOVEUP: moveCurrent(-1); break;
			case IDM_PROJECT_MOVEDOWN: moveCurrent(1); break;
			case IDM_PROJECT_ADDFILES:
				if (item && (ProjectTree::kind(item) == ProjectTree::Project || ProjectTree::kind(item) == ProjectTree::Folder))
					addFiles(item);
				break;
			case IDM_PROJECT_ADDFILESRECUSIVELY:
				if (item && (ProjectTree::kind(item) == ProjectTree::Project || ProjectTree::kind(item) == ProjectTree::Folder))
					addFilesFromDirectory(item);
				break;
			case IDM_PROJECT_DELETEFOLDER:
				if (item && (ProjectTree::kind(item) == ProjectTree::Project || ProjectTree::kind(item) == ProjectTree::Folder))
				{
					bool remove = true;
					if (item->childCount())
						remove = ask("ProjectPanelRemoveFolderFromProject", {}, QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;
					if (remove)
					{
						auto *parent = item->parent();
						delete item;
						setDirty(true);
						updateIcon(parent);
					}
				}
				break;
			case IDM_PROJECT_DELETEFILE:
				if (item && ProjectTree::kind(item) == ProjectTree::File
					&& ask("ProjectPanelRemoveFileFromProject", {}, QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes)
				{
					auto *parent = item->parent();
					delete item;
					setDirty(true);
					updateIcon(parent);
				}
				break;
			case IDM_PROJECT_MODIFYFILEPATH: modifyFilePath(item); break;
		}
	}
	void addFiles(QTreeWidgetItem *parent)
	{
		const auto paths = QFileDialog::getOpenFileNames(window(), menuLabel(IDM_PROJECT_ADDFILES), _lastDirectory,
			NppUiLanguage::port("project.all-files-filter"));
		if (paths.isEmpty())
			return;
		_lastDirectory = QFileInfo(paths.first()).absolutePath();
		for (const auto &path : paths)
			addNode(ProjectTree::File, QFileInfo(path).fileName(), parent, QFileInfo(path).absoluteFilePath());
		parent->setExpanded(true);
		setDirty(true);
	}
	void addFilesFromDirectory(QTreeWidgetItem *parent)
	{
		QString initial = _lastDirectory;
		if (initial.isEmpty() && !_workspaceFilePath.isEmpty())
			initial = QFileInfo(_workspaceFilePath).absolutePath();
		const auto path = QFileDialog::getExistingDirectory(window(), menuLabel(IDM_PROJECT_ADDFILESRECUSIVELY), initial,
			QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
		if (path.isEmpty())
			return;
		_lastDirectory = QFileInfo(path).absoluteFilePath();
		recursiveAddFiles(_lastDirectory, parent);
		parent->setExpanded(true);
		setDirty(true);
	}
	void recursiveAddFiles(const QString &path, QTreeWidgetItem *parent)
	{
		QStringList files;
		const auto entries = QDir(path).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Unsorted);
		for (const auto &entry : entries)
		{
			if (entry.isDir())
			{
				if (entry.isHidden())
					continue;
				auto *folder = addNode(ProjectTree::Folder, entry.fileName(), parent);
				recursiveAddFiles(entry.absoluteFilePath(), folder);
			}
			else if (entry.isFile())
				files.append(entry.absoluteFilePath());
		}
		for (const auto &file : files)
			addNode(ProjectTree::File, QFileInfo(file).fileName(), parent, file);
	}
	void modifyFilePath(QTreeWidgetItem *item)
	{
		if (!item || ProjectTree::kind(item) != ProjectTree::File)
			return;
		QDialog dialog(window());
		dialog.setObjectName(QStringLiteral("projectFileRelocalizer"));
		dialog.setWindowTitle(QStringLiteral("Change file full path name"));
		auto *layout = new QVBoxLayout(&dialog);
		auto *edit = new QLineEdit(ProjectTree::path(item), &dialog);
		edit->setObjectName(QStringLiteral("projectFilePathEdit"));
		layout->addWidget(edit);
		auto *buttons = new QHBoxLayout;
		buttons->addStretch(1);
		auto *ok = new QPushButton(QStringLiteral("OK"), &dialog);
		auto *cancel = new QPushButton(QStringLiteral("Cancel"), &dialog);
		ok->setDefault(true);
		buttons->addWidget(ok);
		buttons->addWidget(cancel);
		layout->addLayout(buttons);
		connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
		connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
		if (dialog.exec() != QDialog::Accepted)
			return;
		const auto path = QDir::cleanPath(edit->text());
		if (path.isEmpty() || path == ProjectTree::path(item))
			return;
		_updating = true;
		item->setText(0, QFileInfo(path).fileName());
		_updating = false;
		item->setData(0, ProjectTree::PathRole, path);
		item->setToolTip(0, path);
		setDirty(true);
		updateIcon(item);
	}

	QTreeWidgetItem *_editing = nullptr;
	QString _oldName;
};
