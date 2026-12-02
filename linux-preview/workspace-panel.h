#pragma once

#include <functional>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QToolBar>
#include <QVBoxLayout>

#include "../PowerEditor/src/WinControls/FileBrowser/fileBrowser_rc.h"
#include "default-viewer.h"
#include "desktop-folders.h"
#include "ui-language.h"
#include "workspace-tree.h"

class WorkspacePanel final : public QDockWidget
{
public:
	WorkspacePanel(QWidget *parent, std::function<void(const QString &)> openFile, std::function<QString()> currentFile,
		std::function<void(const QString &)> findFiles) : QDockWidget(caption("PanelTitle"), parent),
		_openFile(std::move(openFile)), _currentFile(std::move(currentFile)), _findFiles(std::move(findFiles))
	{
		setObjectName(QStringLiteral("folderWorkspace"));
		auto *body = new QWidget(this);
		auto *layout = new QVBoxLayout(body);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(0);
		_toolbar = new QToolBar(body);
		_toolbar->setObjectName(QStringLiteral("workspaceToolbar"));
		_toolbar->setAccessibleName(windowTitle());
		_toolbar->setIconSize(QSize(16, 16));
		_toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
		_toolbar->setLayoutDirection(Qt::RightToLeft); // The native toolbar puts Locate at the far right.
		_toolbar->setMovable(false);
		layout->addWidget(_toolbar);
		_tree = new WorkspaceTree(body);
		_tree->setObjectName(QStringLiteral("workspaceTree"));
		_tree->setAccessibleName(windowTitle());
		layout->addWidget(_tree, 1);
		setWidget(body);
		setFocusProxy(_tree);

		_locate = tool("workspaceLocate", "LocateCurrentFileTip");
		_collapse = tool("workspaceCollapse", "CollapseAllFoldersTip");
		_expand = tool("workspaceExpand", "ExpandAllFoldersTip");
		connect(_locate, &QAction::triggered, this, [this] {
			const QString path = _currentFile();
			if (!path.isEmpty())
				_tree->selectPath(path);
		});
		connect(_collapse, &QAction::triggered, _tree, &WorkspaceTree::collapseFolders);
		connect(_expand, &QAction::triggered, _tree, &WorkspaceTree::expandFolders);
		refreshIcons();
		_tree->parentRootConflict = [this](const QString &path) {
			const char *id = "FolderAsWorspaceSubfolderExists";
			QMessageBox box(QMessageBox::NoIcon, NppUiLanguage::message(id, "title"),
				NppUiLanguage::message(id, "message").replace("$STR_REPLACE$", path), QMessageBox::Ok, window());
			box.setTextFormat(Qt::PlainText);
			box.exec();
		};
		connect(_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
			if (item && !item->data(0, Qt::UserRole + 1).toBool())
				open(item->data(0, Qt::UserRole).toString());
		});
		_context = new QMenu(this);
		_context->setObjectName(QStringLiteral("workspaceContext"));
		_tree->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(_tree, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
			showContext(_tree->itemAt(pos), _tree->viewport()->mapToGlobal(pos));
		});
		_tree->installEventFilter(this);
	}

	WorkspaceTree *tree() const { return _tree; }
	bool addRoot(const QString &path) { return _tree->addRoot(path); }

	void chooseRoot()
	{
		const auto path = QFileDialog::getExistingDirectory(window(), caption("SelectFolderFromBrowserString"), {},
			QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
		if (!path.isEmpty())
		{
			focusTree();
			addRoot(path);
		}
	}

	void focusTree()
	{
		show();
		raise();
		window()->activateWindow();
		_tree->setFocus(Qt::ShortcutFocusReason);
	}

protected:
	void changeEvent(QEvent *event) override
	{
		QDockWidget::changeEvent(event);
		if (_expand && event->type() == QEvent::PaletteChange)
			refreshIcons();
	}

	bool eventFilter(QObject *object, QEvent *event) override
	{
		if (object == _tree && event->type() == QEvent::KeyPress)
		{
			auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_Menu || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier))
			{
				auto *item = _tree->currentItem();
				const auto pos = item ? _tree->visualItemRect(item).center() : _tree->viewport()->rect().center();
				showContext(item, _tree->viewport()->mapToGlobal(pos));
				return true;
			}
		}
		return QDockWidget::eventFilter(object, event);
	}

private:
	std::function<void(const QString &)> _openFile;
	std::function<QString()> _currentFile;
	std::function<void(const QString &)> _findFiles;
	WorkspaceTree *_tree;
	QMenu *_context;
	QToolBar *_toolbar;
	QAction *_locate = nullptr, *_collapse = nullptr, *_expand = nullptr;

	static QString caption(const char *key) { return NppUiLanguage::panel("FolderAsWorkspace", key); }
	static QString menuLabel(int id) { return NppUiLanguage::dialog("FolderAsWorkspace/Menu", id); }

	QAction *tool(const char *name, const char *key)
	{
		const auto text = caption(key);
		auto *action = _toolbar->addAction(text);
		action->setObjectName(QString::fromLatin1(name));
		action->setToolTip(text);
		auto *button = _toolbar->widgetForAction(action);
		button->setObjectName(action->objectName() + QStringLiteral("Button"));
		button->setAccessibleName(text);
		return action;
	}

	void refreshIcons()
	{
		const QString base = palette().color(QPalette::Base).lightness() < 128 ?
			QStringLiteral(":/workspace/dark/") : QStringLiteral(":/workspace/light/");
		setWindowIcon(QIcon(base + "panel.ico"));
		_locate->setIcon(QIcon(base + "locate.ico"));
		_collapse->setIcon(QIcon(base + "collapse.ico"));
		_expand->setIcon(QIcon(base + "expand.ico"));
	}

	void open(const QString &path)
	{
		if (QFileInfo(path).isFile())
			_openFile(path);
	}

	void showContext(QTreeWidgetItem *item, const QPoint &global)
	{
		_context->clear();
		if (item)
			_tree->setCurrentItem(item);
		const bool folder = item && item->data(0, Qt::UserRole + 1).toBool();
		const auto path = item ? item->data(0, Qt::UserRole).toString() : QString();
		QList<int> ids;
		if (!item)
			ids = {IDM_FILEBROWSER_ADDROOT, IDM_FILEBROWSER_REMOVEALLROOTS};
		else
		{
			if (!item->parent())
				ids << IDM_FILEBROWSER_REMOVEROOTFOLDER << 0;
			if (folder)
				ids << IDM_FILEBROWSER_COPYPATH << IDM_FILEBROWSER_FINDINFILES;
			else
				ids << IDM_FILEBROWSER_OPENINNPP << 0 << IDM_FILEBROWSER_COPYPATH << IDM_FILEBROWSER_COPYFILENAME << IDM_FILEBROWSER_SHELLEXECUTE;
			ids << 0 << IDM_FILEBROWSER_EXPLORERHERE << IDM_FILEBROWSER_CMDHERE << IDM_FILEBROWSER_POWERSHELLHERE;
		}
		for (int id : ids)
		{
			if (!id)
			{
				_context->addSeparator();
				continue;
			}
			auto *action = _context->addAction(menuLabel(id));
			action->setData(id);
			connect(action, &QAction::triggered, this, [this, id, path, folder] { execute(id, path, folder); });
		}
		_context->popup(global);
	}

	void execute(int id, const QString &path, bool folder)
	{
		switch (id)
		{
			case IDM_FILEBROWSER_ADDROOT: chooseRoot(); break;
			case IDM_FILEBROWSER_REMOVEALLROOTS: _tree->clearRoots(); break;
			case IDM_FILEBROWSER_REMOVEROOTFOLDER: _tree->removeRoot(path); break;
			case IDM_FILEBROWSER_OPENINNPP: open(path); break;
			case IDM_FILEBROWSER_FINDINFILES: _findFiles(path); break;
			case IDM_FILEBROWSER_SHELLEXECUTE: NppDefaultViewer::open(path, NppDefaultViewer::Source::Workspace); break;
			case IDM_FILEBROWSER_COPYPATH: QApplication::clipboard()->setText(path); break;
			case IDM_FILEBROWSER_COPYFILENAME: QApplication::clipboard()->setText(QFileInfo(path).fileName()); break;
			case IDM_FILEBROWSER_POWERSHELLHERE:
			{
				const QString directory = folder ? path : QFileInfo(path).absolutePath();
				if (!QFileInfo(directory).isDir() || !NppDesktopFolders::openPowerShell(directory))
				{
					QMessageBox box(QMessageBox::Warning, menuLabel(id),
						NppUiLanguage::port("file.terminal-open-failed"), QMessageBox::Ok, window());
					box.setTextFormat(Qt::PlainText);
					box.setInformativeText(directory);
					box.exec();
				}
				break;
			}
			case IDM_FILEBROWSER_EXPLORERHERE:
			case IDM_FILEBROWSER_CMDHERE:
			{
				const QString directory = folder ? path : QFileInfo(path).absolutePath();
				const bool explorer = id == IDM_FILEBROWSER_EXPLORERHERE;
				const auto failed = [this, id, explorer, directory] {
					QMessageBox box(QMessageBox::Warning, menuLabel(id),
						NppUiLanguage::port(explorer ? "file.folder-open-failed" : "file.terminal-open-failed"), QMessageBox::Ok, window());
					box.setTextFormat(Qt::PlainText);
					box.setInformativeText(directory);
					box.exec();
				};
				if (explorer && !folder)
					NppDesktopFolders::revealFile(path, this, failed);
				else if (QFileInfo(directory).isDir() && !(explorer
					? QDesktopServices::openUrl(QUrl::fromLocalFile(directory)) : NppDesktopFolders::openTerminal(directory)))
					failed();
				break;
			}
		}
	}
};
