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

- qt6-base (модули Qt6Widgets/Qt6DBus), qt6-core5compat
- glib2 (libgio), libX11, fontconfig
- xdg-utils для интеграции «открыть в стандартном приложении»; PowerShell —
  только для команд запуска PowerShell в терминале.

Зависимости сборки из чистого дерева перечислены в заголовке `build-package.sh`.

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
~/.local/bin/notepad-plus-plus --version 2>/dev/null || echo "запускается как GUI"
~/.local/bin/notepad-plus-plus -nosession файл.xml
```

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
