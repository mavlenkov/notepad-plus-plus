#pragma once

#include <algorithm>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleOptionTab>
#include <QTabBar>

#include "upstream-menu.h"

class TabColours final : public QProxyStyle
{
public:
	TabColours(QTabBar &bar, UpstreamMenu &menus) : QProxyStyle(bar.style()->name()), _bar(bar), _menus(menus)
	{
		setParent(&bar);
		bar.setStyle(this);
		bar.installEventFilter(this);
		updateMenuIcons();
	}

	static int colourId(const QTabBar &bar, int index)
	{
		const auto value = bar.tabData(index);
		return value.isValid() ? value.toInt() : -1;
	}

	static QColor background(const QTabBar &bar, int id)
	{
		return id >= 0 && id < 5 ? QColor::fromRgb(themeFor(bar).backgrounds[id]) : QColor();
	}

	void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter, const QWidget *widget) const override
	{
		const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
		if (element != CE_TabBarTab || !tab || tab->tabIndex < 0 || widget != &_bar)
		{
			QProxyStyle::drawControl(element, option, painter, widget);
			return;
		}
		const auto &theme = themeFor(_bar);
		const int id = colourId(_bar, tab->tabIndex);
		const bool coloured = id >= 0 && id < 5;
		if (tab->state & State_Selected)
		{
			QProxyStyle::drawControl(element, option, painter, widget);
			if (_bar.property("nppDrawTabTopBar").toBool())
			{
				const bool focused = !_bar.property("nppInactiveView").toBool();
				const auto stripe = coloured ? (focused ? swatch(id) : QColor::fromRgb(theme.backgrounds[id])) :
					QColor::fromRgb(focused ? theme.focused : theme.unfocused);
				painter->fillRect(QRect(tab->rect.topLeft(), QSize(tab->rect.width(), 4)), stripe);
			}
			return;
		}
		auto fill = option->palette.color(QPalette::Window);
		if (coloured)
			fill = QColor::fromRgb(theme.backgrounds[id]);
		else if (_bar.property("nppDrawInactiveTab").toBool())
			fill = QColor::fromRgb(theme.inactiveBackground);
		if ((tab->state & State_MouseOver) && fill != option->palette.color(QPalette::Window))
			fill = QColor::fromHslF(fill.hslHueF(), fill.hslSaturationF(), std::min(1.0f, fill.lightnessF() + 15.0f / 240));
		painter->fillRect(tab->rect.adjusted(0, 1, -1, 0), fill);
		auto label = *tab;
		const auto ink = QColor::fromRgb(theme.inactiveText);
		label.palette.setColor(QPalette::WindowText, ink);
		label.palette.setColor(QPalette::ButtonText, ink);
		QProxyStyle::drawControl(CE_TabBarTabLabel, &label, painter, widget);
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (watched == &_bar && event->type() == QEvent::PaletteChange)
			updateMenuIcons();
		return QProxyStyle::eventFilter(watched, event);
	}

private:
	struct Theme { QRgb backgrounds[5], focused, unfocused, inactiveBackground, inactiveText; };
	QTabBar &_bar;
	UpstreamMenu &_menus;

	bool dark() const { return _bar.palette().color(QPalette::Base).lightness() < 128; }
	static const Theme &themeFor(const QTabBar &bar)
	{
		static constexpr Theme themes[]{
#include "tab-colours.inc"
		};
		return themes[bar.palette().color(QPalette::Base).lightness() < 128];
	}

	QColor swatch(int id) const
	{
		// Notepad++ computes menu swatches and the selected tab stripe in Win32 HLS units (0..240).
		const auto base = background(_bar, id);
		const auto saturation = std::min(240, qRound(base.hslSaturationF() * 240) + (dark() ? 100 : 30));
		return QColor::fromHslF(base.hslHueF(), saturation / 240.0f, (dark() ? 146 : 140) / 240.0f);
	}

	void updateMenuIcons()
	{
		for (int i = 0; i < 5; ++i)
		{
			QPixmap image(16, 16);
			image.fill(Qt::black);
			QPainter painter(&image);
			painter.fillRect(1, 1, 14, 14, swatch(i));
			painter.end();
			auto *action = _menus.command(IDM_VIEW_TAB_COLOUR_1 + i);
			action->setIcon(QIcon(image));
			action->setIconVisibleInMenu(true);
		}
	}
};
