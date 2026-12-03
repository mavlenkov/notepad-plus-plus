#!/usr/bin/env bash
# Offscreen logic probe of the View display modes; the compositor-level
# verification lives in tests/view-modes-compositor.sh (X11 + Wayland).
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
repo=$(dirname -- "$preview")
probe=view-modes
"$preview/run.sh" --build-only
case_dir=$(mktemp -d -- "$preview/work/view-modes.XXXXXX")
trap 'rm -rf -- "$case_dir"' EXIT
export TMPDIR="$case_dir" XDG_RUNTIME_DIR="$case_dir" XDG_CONFIG_HOME="$case_dir" XDG_CACHE_HOME="$case_dir"
export QT_QPA_PLATFORMTHEME=generic
unset SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS NPP_PREVIEW_SNAPSHOT
c++ -std=c++17 -fPIC -shared -Wall -Wextra -DSCINTILLA_QT=1 \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    -I"$repo/PowerEditor/src" -I"$repo/lexilla/include" -I"$preview" -I"$preview/work" "$preview/tests/$probe.cpp" "@$preview/work/qt-widgets.flags" -I/usr/include/qt6/QtTest -lQt6Test -o "$case_dir/test.so"
cd -- "$case_dir"
touch fixture.txt
QT_QPA_PLATFORM=offscreen timeout 60s env LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD=test.so \
    NPP_UI_LANGUAGE=english "$preview/work/npp-linux-preview" -nosession fixture.txt
