# Установка Notepad++ Linux preview (x86_64)

Локальный, не официальный артефакт для проверки текущей версии. Не публиковать.

## Состав тарбола

```
notepad-plus-plus-linux-x86_64-<версия>/
  bin/notepad-plus-plus           символическая ссылка запуска
  lib/notepad-plus-plus/
    npp-linux-preview             исполняемый редактор
    libpreview-window.so          библиотека интерфейса
    ui-languages.rcc              языковые ресурсы интерфейса
    engines/                      Scintilla (libScintillaEditBase) и Lexilla
    plugins/xmltools/xmltools.so  проверенный модуль XML Tools + LICENSE
  share/applications/             .desktop-файл
  share/icons/hicolor/            иконка приложения
  share/doc/notepad-plus-plus/    документация и лицензии
  install.sh / uninstall.sh
```

## Системные зависимости при выполнении (ALT Workstation K 11.5)

Проверено по фактически загружаемым библиотекам и установленным пакетам машины
сборки (имена — пакеты ALT, версия дистрибутива p11/11.5):

- libqt6-widgets (тянет libqt6-core, libqt6-gui), libqt6-dbus, libqt6-concurrent,
  libqt6-core5compat
- libgio (glib2), libX11 — обычно уже установлены в KDE-окружении
- shared-mime-info и xdg-utils — регистрация типов и интеграция «открыть
  в стандартном приложении»; PowerShell — только для команд запуска
  PowerShell в терминале.

Зависимости сборки из чистого дерева перечислены в заголовке `build-package.sh`
(сверено с метаданными apt: qt6-base-devel даёт qmake-qt6 и rcc,
pkgconfig(Qt6Core5Compat) — в qt6-5compat-devel, pkgconfig(gio-2.0) — в
libgio-devel; без devel-пакетов — документированные переменные SDK).

## Установка

```sh
tar -xJf notepad-plus-plus-linux-x86_64-*.tar.xz
cd notepad-plus-plus-linux-x86_64-*/
./install.sh                    # в ~/.local
# либо: ./install.sh --prefix /opt/npp --destdir /tmp/stage   (для тестов/пакетирования)
```

После установки в пользовательский префикс редактор доступен как
`~/.local/bin/notepad-plus-plus`; аргументы командной строки совпадают со
штатными (`-nosession`, `-monitor`, файлы и каталоги). Проверка установки:

```sh
~/.local/bin/notepad-plus-plus --version   # печатает версию и выходит без GUI
~/.local/bin/notepad-plus-plus -nosession файл.xml
```

Установка в общий префикс безопасна: манифест содержит только файлы самого
пакета, при столкновении с чужим файлом в точном месте установки скрипт
отказывает до начала копирования (ничего не изменяется), а удаление убирает
только файлы манифеста и опустевшие собственные каталоги. Чужие файлы внутри
`lib/notepad-plus-plus/plugins/` и `share/doc/notepad-plus-plus/`, настройки
и независимо установленные модули не удаляются и не перезаписываются; общие
кэши freedesktop регенерируются, а не удаляются.

## Удаление

```sh
./uninstall.sh                # тот же --prefix/--destdir, что при установке
```

Удаляются только файлы из манифеста установки. Настройки, сессии и резервные
копии в `~/.config/notepad-plus-plus` не удаляются.

## Воспроизводимая сборка

```sh
linux-preview/packaging/build-package.sh [/путь/к/git-дереву]
```

Собирает редактор в свежем клоне дерева и выводит тарбол и SHA-256 в
`linux-preview/work/packages/`.
