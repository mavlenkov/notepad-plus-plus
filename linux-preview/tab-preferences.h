#pragma once

#include "document-tabs.h"

#include <QCheckBox>
#include <QGroupBox>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>

class TabPreferences
{
public:
	TabPreferences(QSettings &settings, DocumentTabs &tabs, DocumentTabs *other = nullptr) : _settings(settings), _views{&tabs}
	{
		if (other)
			_views.append(other);
		applyDrag();
		applyAppearance();
		applyButtons();
	}

	QWidget *page(QWidget *parent)
	{
		auto *page = new QWidget(parent);
		auto *layout = new QVBoxLayout(page);
		auto group = [layout, page](const QString &name) {
			auto *box = new QGroupBox(name, page);
			layout->addWidget(box);
			return new QVBoxLayout(box);
		};
		auto checkbox = [this, page](QVBoxLayout *group, const QString &label, Setting option,
			void (TabPreferences::*apply)(), bool inverted = false) {
			auto *box = new QCheckBox(label, group->parentWidget());
			box->setChecked(value(option) != inverted);
			group->addWidget(box);
			QObject::connect(box, &QCheckBox::toggled, page, [this, option, apply, inverted](bool checked) {
				_settings.setValue(option.key, checked != inverted);
				(this->*apply)();
			});
			return box;
		};

		auto *behavior = group(QObject::tr("Поведение"));
		checkbox(behavior, QObject::tr("Запретить перетаскивание"), dragAndDrop, &TabPreferences::applyDrag, true);
		auto *appearance = group(QObject::tr("Внешний Вид и Эргономика"));
		checkbox(appearance, QObject::tr("Сменить цвет неактивной вкладки"), drawInactive, &TabPreferences::applyAppearance);
		checkbox(appearance, QObject::tr("Оранжевая линия над активной"), drawTopBar, &TabPreferences::applyAppearance);
		auto *close = checkbox(appearance, QObject::tr("Кнопка закрытия"), closeButton, &TabPreferences::applyButtons);
		auto *pin = checkbox(appearance, QObject::tr("Возможность закрепления вкладки"), pinButton, &TabPreferences::applyButtons);
		auto *only = checkbox(appearance, QObject::tr("Отображать только закрепленные кнопки"), onlyPinned, &TabPreferences::applyButtons);
		auto *inactive = checkbox(appearance, QObject::tr("Отображать кнопки неактивных вкладок"), inactiveButtons, &TabPreferences::applyButtons);
		auto updateControls = [close, pin, only, inactive] {
			only->setEnabled(pin->isChecked());
			const bool hasButtons = pin->isChecked() || close->isChecked();
			inactive->setEnabled(hasButtons);
			if (!hasButtons)
			{
				const QSignalBlocker blocker(inactive);
				inactive->setChecked(false);
			}
		};
		QObject::connect(close, &QCheckBox::toggled, page, updateControls);
		QObject::connect(pin, &QCheckBox::toggled, page, updateControls);
		updateControls();
		layout->addStretch();
		return page;
	}

private:
	struct Setting
	{
		const char *key;
		bool defaultValue;
	};
	static constexpr Setting dragAndDrop{"TabBar/dragAndDrop", true};
	static constexpr Setting drawInactive{"TabBar/drawInactiveTab", true};
	static constexpr Setting drawTopBar{"TabBar/drawTopBar", true};
	static constexpr Setting closeButton{"TabBar/closeButton", true};
	static constexpr Setting pinButton{"TabBar/pinButton", true};
	static constexpr Setting onlyPinned{"TabBar/showOnlyPinnedButton", false};
	static constexpr Setting inactiveButtons{"TabBar/buttonsOninactiveTabs", false};

	QSettings &_settings;
	QList<DocumentTabs *> _views;

	bool value(Setting option) const { return _settings.value(option.key, option.defaultValue).toBool(); }

	void applyDrag()
	{
		for (auto *tabs : _views)
			tabs->setMovable(value(dragAndDrop));
	}

	void applyAppearance()
	{
		for (auto *tabs : _views)
		{
			auto *bar = tabs->tabBar();
			bar->setProperty("nppDrawTabTopBar", value(drawTopBar));
			bar->setProperty("nppDrawInactiveTab", value(drawInactive));
			bar->update();
		}
	}

	void applyButtons()
	{
		const bool close = value(closeButton);
		const bool pin = value(pinButton);
		bool inactive = value(inactiveButtons);
		if (!close && !pin && inactive)
		{
			inactive = false;
			_settings.setValue(inactiveButtons.key, false);
		}
		for (auto *tabs : _views)
			tabs->setButtonOptions(close, pin, value(onlyPinned), inactive);
	}
};
