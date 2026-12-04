#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
export NPP_UI_CATALOGS="$preview/work/ui-languages.rcc"
python3 "$preview/ui-language-data.py"
repo=$(dirname -- "$preview")
work="$preview/work/editor-status-check"
engines="$preview/work/engines"
mkdir -p "$work/tmp" "$work/cache" "$work/config"
install -d -m 700 "$work/runtime"
export TMPDIR="$work/tmp"
if [[ ! -e "$engines/libScintillaEditBase.so" ]]; then
    "$preview/build-engines.sh"
fi
python3 "$preview/language-data.py" > "$work/language-data.inc"
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$work/qt-test.flags"
c++ -std=c++17 -fPIC -DSCINTILLA_QT=1 -I"$preview" -I"$work" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/lexilla/include" "$preview/tests/editor-status.cpp" @"$work/qt-test.flags" \
    -L"$engines" -lScintillaEditBase "-Wl,-rpath,\$ORIGIN/../engines" -o "$work/test-editor-status"
unset DISPLAY WAYLAND_DISPLAY XAUTHORITY SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE AT_SPI_BUS_ADDRESS
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic XDG_CURRENT_DESKTOP=generic XDG_RUNTIME_DIR="$work/runtime"
export XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache"
for language in english russian; do
    NPP_UI_LANGUAGE="$language" "$work/test-editor-status"
done
