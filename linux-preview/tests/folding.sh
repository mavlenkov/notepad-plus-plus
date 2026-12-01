#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
export NPP_UI_CATALOGS="$preview/work/ui-languages.rcc" NPP_UI_LANGUAGE=${NPP_UI_LANGUAGE:-russian}
python3 "$preview/ui-language-data.py"
repo=$(dirname -- "$preview")
engines="$preview/work/engines"
mkdir -p -- "$preview/work/folding-check"
case_dir=$(mktemp -d "$preview/work/folding-check/test-XXXXXX")
trap 'rm -rf -- "$case_dir"' EXIT
export TMPDIR="$case_dir" XDG_CONFIG_HOME="$case_dir" XDG_RUNTIME_DIR="$case_dir" XDG_CACHE_HOME="$case_dir"
if [[ ! -e "$engines/libScintillaEditBase.so.5" || ! -e "$engines/liblexilla.so" ]]; then
    "$preview/run.sh" --build-only
fi
python3 "$preview/menu-data.py" "$case_dir/menu-data.inc"
python3 "$preview/language-data.py" > "$case_dir/language-data.inc"
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$case_dir/qt.flags"
c++ -std=c++17 -fPIC -Wall -Wextra -Wpedantic -DSCINTILLA_QT=1 \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    -I"$repo/lexilla/include" -I"$case_dir" "$preview/tests/folding.cpp" -L"$engines" \
    -lScintillaEditBase -llexilla "@$case_dir/qt.flags" "-Wl,-rpath,$engines" -o "$case_dir/check"
QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic QT_STYLE_OVERRIDE=Fusion \
    DBUS_SESSION_BUS_ADDRESS="unix:path=$case_dir/unused" "$case_dir/check"
