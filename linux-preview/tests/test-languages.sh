#!/usr/bin/env bash
set -euo pipefail

preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
repo=$(dirname -- "$preview")
work="$preview/work/language-check"
engines="$preview/work/engines"
mkdir -p "$work/tmp" "$work/cache" "$work/config"
install -d -m 700 "$work/runtime"
export TMPDIR="$work/tmp"
if [[ ! -e "$engines/libScintillaEditBase.so" || ! -e "$engines/liblexilla.so" ]]; then
    "$preview/build-engines.sh"
fi
python3 "$preview/language-data.py" > "$work/language-data.inc"
pkg-config --cflags --libs Qt6Widgets > "$work/qt.flags"
c++ -std=c++17 -fPIC -DSCINTILLA_QT=1 \
    -I"$preview" -I"$work" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/lexilla/include" \
    "$preview/tests/languages.cpp" @"$work/qt.flags" -L"$engines" -lScintillaEditBase -llexilla \
    "-Wl,-rpath,\$ORIGIN/../engines" -o "$work/test-languages"
unset DISPLAY WAYLAND_DISPLAY XAUTHORITY SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE AT_SPI_BUS_ADDRESS
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic XDG_CURRENT_DESKTOP=generic
export XDG_RUNTIME_DIR="$work/runtime" XDG_CACHE_HOME="$work/cache" XDG_CONFIG_HOME="$work/config"
"$work/test-languages" "$repo"
