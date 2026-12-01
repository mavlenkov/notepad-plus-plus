#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
export NPP_UI_CATALOGS="$preview/work/ui-languages.rcc" NPP_UI_LANGUAGE=${NPP_UI_LANGUAGE:-russian}
python3 "$preview/ui-language-data.py"
repo=$(dirname -- "$preview")
engines="$preview/work/engines"
mkdir -p -- "$preview/work/split-check"
case_dir=$(mktemp -d "$preview/work/split-check/component-XXXXXX")
trap 'rm -rf -- "$case_dir"' EXIT
export TMPDIR="$case_dir" XDG_CONFIG_HOME="$case_dir" XDG_RUNTIME_DIR="$case_dir" XDG_CACHE_HOME="$case_dir"
if [[ ! -e "$engines/libScintillaEditBase.so.5" ]]; then
    "$preview/run.sh" --build-only
fi
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$case_dir/qt.flags"
c++ -std=c++17 -fPIC -Wall -Wextra -Wpedantic -DSCINTILLA_QT=1 \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    "$preview/tests/editor-splitter.cpp" -L"$engines" -lScintillaEditBase "@$case_dir/qt.flags" \
    "-Wl,-rpath,$engines" -o "$case_dir/check"
QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic QT_STYLE_OVERRIDE=Fusion \
    DBUS_SESSION_BUS_ADDRESS="unix:path=$case_dir/unused" "$case_dir/check" "$case_dir/preferences.ini"
