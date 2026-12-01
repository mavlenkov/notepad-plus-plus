#!/usr/bin/env bash
set -euo pipefail

preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
export NPP_UI_CATALOGS="$preview/work/ui-languages.rcc" NPP_UI_LANGUAGE=${NPP_UI_LANGUAGE:-russian}
python3 "$preview/ui-language-data.py"
repo=$(dirname -- "$preview")
testdir="$preview/work/bookmarks-check"
engines="$preview/work/engines"
install -d -m 700 -- "$testdir" "$testdir/runtime"
if [[ ! -s "$engines/libScintillaEditBase.so.5" ]]; then
    "$preview/build-engines.sh"
fi
export TMPDIR="$testdir"
python3 "$preview/menu-data.py" "$testdir/menu-data.inc"
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$testdir/qt.flags"
c++ -std=c++17 -O1 -fPIC -DSCINTILLA_QT=1 \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" -I"$testdir" \
    "$preview/tests/bookmarks.cpp" -L"$engines" -lScintillaEditBase "@$testdir/qt.flags" "-Wl,-rpath,$engines" -o "$testdir/bookmarks"
env QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic XDG_RUNTIME_DIR="$testdir/runtime" \
    DBUS_SESSION_BUS_ADDRESS="unix:path=$testdir/unused" BOOKMARK_SNAPSHOT="$testdir/bookmarks.png" "$testdir/bookmarks"
