#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
export NPP_UI_CATALOGS="$preview/work/ui-languages.rcc" NPP_UI_LANGUAGE=${NPP_UI_LANGUAGE:-russian}
python3 "$preview/ui-language-data.py"
mkdir -p -- "$preview/work/recent-check"
case_dir=$(mktemp -d "$preview/work/recent-check/test-XXXXXX")
trap 'npp_isolate_end; rm -rf -- "$case_dir"' EXIT
. "$preview/tests/desktop-isolation.sh"
npp_isolate_begin "$case_dir"
export TMPDIR="$case_dir"
python3 "$preview/menu-data.py" "$case_dir/menu-data.inc"
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$case_dir/qt.flags"
c++ -std=c++17 -fPIC -Wall -Wextra -Wpedantic -I"$case_dir" "$preview/tests/recent-files.cpp" \
    "@$case_dir/qt.flags" -o "$case_dir/check"
QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic QT_STYLE_OVERRIDE=Fusion "$case_dir/check" "$case_dir/history.ini"
