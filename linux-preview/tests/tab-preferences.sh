#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
repo=$(dirname -- "$preview")
"$preview/run.sh" --build-only
mkdir -p "$preview/work/tab-preferences-check"
case_dir=$(mktemp -d "$preview/work/tab-preferences-check/test-XXXXXX")
trap 'npp_isolate_end; rm -rf -- "$case_dir"' EXIT
. "$preview/tests/desktop-isolation.sh"
npp_isolate_begin "$case_dir"
export TMPDIR="$case_dir"
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic NPP_UI_LANGUAGE=russian
unset NPP_PREVIEW_SNAPSHOT PREVIEW_TEST_RESTART
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$case_dir/qt.flags"
c++ -std=c++17 -fPIC -shared -Wall -Wextra -I"$repo/PowerEditor/src" "$preview/tests/tab-preferences.cpp" \
    "@$case_dir/qt.flags" -o "$case_dir/test.so"
cd -- "$case_dir"
touch first.txt second.txt
probe=(env LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD=test.so)
editor=("$preview/work/npp-linux-preview" -nosession first.txt second.txt)
timeout 20s "${probe[@]}" "${editor[@]}"
timeout 20s "${probe[@]}" PREVIEW_TEST_RESTART=1 "${editor[@]}"
