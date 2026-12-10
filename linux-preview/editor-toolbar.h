#pragma once

#include <QBitmap>
#include <QEvent>
#include <QIcon>
#include <QPalette>
#include <QPixmap>
#include <QToolBar>
#include <QToolButton>

#include "upstream-menu.h"

class EditorToolBar final : public QToolBar
{
public:
	explicit EditorToolBar(const UpstreamMenu &menus, QWidget *parent = nullptr) :
		QToolBar(NppUiLanguage::attribute("Preference/Toolbar", "title"), parent)
	{
		setObjectName("editorToolBar");
		setAccessibleName(NppUiLanguage::plainCaption(windowTitle()));
		setMovable(false);
		setFloatable(false);
		setAllowedAreas(Qt::TopToolBarArea);
		setIconSize(QSize(16, 16));
		setToolButtonStyle(Qt::ToolButtonIconOnly);

		for (const auto &entry : entries)
		{
			if (!entry.command)
			{
				addSeparator();
				continue;
			}
			auto *action = menus.command(entry.command);
			if (!action)
				continue;
			const auto label = NppUiLanguage::plainCaption(action->text().section('\t', 0, 0));
			action->setIconVisibleInMenu(false);
			action->setToolTip(label);
			addAction(action);
			if (auto *button = qobject_cast<QToolButton *>(widgetForAction(action)))
			{
				button->setAccessibleName(label);
				if (entry.command == IDM_VIEW_ALL_CHARACTERS)
				{
					auto *menu = new QMenu(button);
					menu->setObjectName(QStringLiteral("showSymbolDropdown"));
					for (int id : {IDM_VIEW_TAB_SPACE, IDM_VIEW_EOL, IDM_VIEW_NPC, IDM_VIEW_NPC_CCUNIEOL, 0, IDM_VIEW_ALL_CHARACTERS})
					{
						if (!id)
							menu->addSeparator();
						else if (auto *sub = menus.command(id))
							menu->addAction(sub);
					}
					button->setMenu(menu);
					button->setPopupMode(QToolButton::MenuButtonPopup);
				}
			}
		}
		updateIcons();
	}

protected:
	void changeEvent(QEvent *event) override
	{
		QToolBar::changeEvent(event);
		if (event->type() == QEvent::PaletteChange)
			updateIcons();
	}

private:
	struct Entry
	{
		int command;
		const char *standard;
		const char *dark;
		const char *darkDisabled;
	};
	static constexpr Entry entries[]{
#include "toolbar-data.inc"
	};

	static QIcon standardIcon(const char *path)
	{
		const QImage image(QString::fromUtf8(path));
		QPixmap pixmap = QPixmap::fromImage(image);
		if (!pixmap.isNull())
		{
			// The classic BMPs use a colour-key background instead of an alpha channel.
			const auto grey = qRgb(192, 192, 192);
			const auto x = image.width() - 1;
			const auto y = image.height() - 1;
			const bool greyCorner = image.pixel(0, 0) == grey || image.pixel(x, 0) == grey
				|| image.pixel(0, y) == grey || image.pixel(x, y) == grey;
			pixmap.setMask(greyCorner ? pixmap.createMaskFromColor(grey) : pixmap.createHeuristicMask());
		}
		return QIcon(pixmap);
	}

	void updateIcons()
	{
		const bool dark = palette().color(QPalette::Window).lightness() < 128;
		QHash<int, QAction *> current;
		for (auto *action : actions())
			current.insert(action->data().toInt(), action);
		for (const auto &entry : entries)
		{
			auto *action = current.value(entry.command);
			if (!entry.command || !action)
				continue;
			QIcon icon = dark ? QIcon(QString::fromUtf8(entry.dark)) : standardIcon(entry.standard);
			if (dark && entry.darkDisabled)
				icon.addFile(QString::fromUtf8(entry.darkDisabled), {}, QIcon::Disabled);
			action->setIcon(icon);
		}
	}
};
