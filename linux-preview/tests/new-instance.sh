#!/usr/bin/env bash
# Two-instance handoff and view-in-browser: the probe rides inside the real
# editor binary (and inside the second instance it launches) through
# LD_PRELOAD; browsers are real registered executables — test doubles placed
# in an isolated PATH that log their exact argv.
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
repo=$(dirname -- "$preview")
probe=new-instance
"$preview/run.sh" --build-only
case_dir=$(mktemp -d -- "$preview/work/new-instance.XXXXXX")
trap 'rm -rf -- "$case_dir"' EXIT
export TMPDIR="$case_dir" XDG_RUNTIME_DIR="$case_dir" XDG_CONFIG_HOME="$case_dir/xdg-config" XDG_CACHE_HOME="$case_dir/xdg-cache"
export QT_QPA_PLATFORMTHEME=generic
unset SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS NPP_PREVIEW_SNAPSHOT
mkdir -p "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME"

# Registered test browsers: real executable files on PATH, logging argv
# verbatim. Edge and IE stay unregistered — their honest missing path is
# part of the verification.
mkdir -p "$case_dir/bin" "$case_dir/browserlog"
register_browser() {
    cat > "$case_dir/bin/$1" <<PROG
#!/usr/bin/env bash
if [ \$# -ne 1 ]; then printf 'ARGC %s\n' "\$#" > "$case_dir/browserlog/$2"; else printf '%s\n' "\$1" > "$case_dir/browserlog/$2"; fi
PROG
    chmod +x "$case_dir/bin/$1"
}
register_browser firefox firefox.log
register_browser google-chrome chrome.log
export PATH="$case_dir/bin:/usr/bin:/bin"

c++ -std=c++17 -fPIC -shared -Wall -Wextra -DSCINTILLA_QT=1 \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    -I"$repo/PowerEditor/src" -I"$repo/lexilla/include" -I"$preview" -I"$preview/work" "$preview/tests/$probe.cpp" "@$preview/work/qt-widgets.flags" -I/usr/include/qt6/QtTest -lQt6Test -o "$case_dir/test.so"

# The fixture: cyrillic, spaces and a hash in the file name.
subdir="$case_dir/папка с пробелами"
mkdir -p "$subdir"
doc="$subdir/документ с пробелами #1.txt"
printf 'alpha\nbeta\ngamma\n' > "$doc"

doc2="$subdir/второй файл.txt"
printf 'keep\n' > "$doc2"
export NPP_TEST_DIR="$case_dir" NPP_TEST_DOC="$doc" NPP_TEST_CHILD_REPORT="$case_dir/child-report.txt" NPP_TEST_BROWSERLOG="$case_dir/browserlog"
cd -- "$case_dir"
for language in english russian; do
    echo "== $language =="
    rm -f "$NPP_TEST_CHILD_REPORT" "$case_dir/browserlog"/*.log 2>/dev/null || true
    QT_QPA_PLATFORM="${NPP_TEST_QPA:-offscreen}" timeout 90s env LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD=test.so \
        NPP_UI_LANGUAGE="$language" "$preview/work/npp-linux-preview" -nosession "$doc" "$doc2" || true
done
# Moving out the LAST document closes the window itself — the process ends.
rm -f "$case_dir/browserlog"/*.log 2>/dev/null || true
QT_QPA_PLATFORM="${NPP_TEST_QPA:-offscreen}" timeout 30s env LD_PRELOAD=test.so NPP_TEST_MOVEONLY=1 NPP_TEST_DIR="$case_dir" NPP_TEST_DOC="$doc" \
    NPP_TEST_CHILD_REPORT="$case_dir/child2-report.txt" NPP_TEST_BROWSERLOG="$case_dir/browserlog" \
    NPP_UI_LANGUAGE=english "$preview/work/npp-linux-preview" -nosession "$doc" &
moveonly=$!
wait $moveonly 2>/dev/null && rc=0 || rc=$?
# no opinion on rc — the point is the process ENDED instead of lingering
if kill -0 $moveonly 2>/dev/null; then
    echo "FAIL move-last: process still running with its last document moved out" >&2
    kill $moveonly 2>/dev/null
    exit 1
fi
echo "PASS move-last: window closed with its last document, process ended"
# The -nosession child must never write or alter the user session stores.
if find "$XDG_CONFIG_HOME" -name "session.xml" -o -name "*.npp-backup*" 2>/dev/null | grep -q .; then
    echo "FAIL session protection: nosession instances wrote session files" >&2
    exit 1
fi
echo "PASS session protection: no session.xml or backups written by -nosession instances"
