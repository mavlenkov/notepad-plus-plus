#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
export NPP_UI_CATALOGS="$preview/work/ui-languages.rcc" NPP_UI_LANGUAGE=${NPP_UI_LANGUAGE:-russian}
python3 "$preview/ui-language-data.py"
work="$preview/work/toolbar-check"
mkdir -p -- "$work"
case_dir=$(mktemp -d "$work/test-XXXXXX")
trap 'npp_isolate_end; rm -rf -- "$case_dir"' EXIT
. "$preview/tests/desktop-isolation.sh"
npp_isolate_begin "$case_dir"
export TMPDIR="$case_dir"
python3 "$preview/menu-data.py" "$case_dir/menu-data.inc"
python3 "$preview/toolbar-data.py" "$case_dir/toolbar-data.inc" "$case_dir/toolbar-icons.qrc"
qt_libexec=$(pkg-config --variable=libexecdir Qt6Core)
"$qt_libexec/rcc" "$case_dir/toolbar-icons.qrc" -o "$case_dir/resources.cpp"
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$case_dir/qt.flags"
c++ -std=c++17 -fPIC -Wall -Wextra -Wpedantic -I"$case_dir" "$preview/tests/toolbar.cpp" \
    "$case_dir/resources.cpp" "@$case_dir/qt.flags" -o "$case_dir/check"
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic QT_STYLE_OVERRIDE=Fusion
"$case_dir/check"
NPP_UI_LANGUAGE=japanese "$case_dir/check"
