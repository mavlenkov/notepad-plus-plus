#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
repo=$(dirname -- "$preview")
"$preview/run.sh" --build-only
mkdir -p "$preview/work/tab-preferences-check"
case_dir=$(mktemp -d "$preview/work/tab-preferences-check/test-XXXXXX")
trap 'rm -rf -- "$case_dir"' EXIT
export TMPDIR="$case_dir" XDG_RUNTIME_DIR="$case_dir" XDG_CONFIG_HOME="$case_dir" XDG_CACHE_HOME="$case_dir"
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic NPP_UI_LANGUAGE=russian
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER XAUTHORITY DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE NPP_PREVIEW_SNAPSHOT PREVIEW_TEST_RESTART
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$case_dir/qt.flags"
c++ -std=c++17 -fPIC -shared -Wall -Wextra -I"$repo/PowerEditor/src" "$preview/tests/tab-preferences.cpp" \
    "@$case_dir/qt.flags" -o "$case_dir/test.so"
cd -- "$case_dir"
touch first.txt second.txt
probe=(env LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD=test.so)
editor=("$preview/work/npp-linux-preview" -nosession first.txt second.txt)
timeout 20s "${probe[@]}" "${editor[@]}"
timeout 20s "${probe[@]}" PREVIEW_TEST_RESTART=1 "${editor[@]}"
