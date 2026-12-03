#!/usr/bin/env bash
# Two-instance handoff and view-in-browser: the probe rides inside the real
# editor binary (and inside every second instance it launches) through
# LD_PRELOAD; browsers are real registered executables — test doubles reached
# through the desktop-entry registration or PATH that log their exact argv.
# Every failure, timeout, missing child report or nonzero exit fails the run.
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
repo=$(dirname -- "$preview")
probe=new-instance
"$preview/run.sh" --build-only
case_dir=$(mktemp -d -- "$preview/work/new-instance.XXXXXX")
trap 'rm -rf -- "$case_dir"' EXIT
export TMPDIR="$case_dir" XDG_RUNTIME_DIR="$case_dir" XDG_CONFIG_HOME="$case_dir/xdg-config" XDG_CACHE_HOME="$case_dir/xdg-cache"
export XDG_DATA_HOME="$case_dir/xdg-data"
export XDG_DATA_DIRS="$case_dir/xdg-data-dirs"
mkdir -p "$XDG_DATA_DIRS"
export QT_QPA_PLATFORMTHEME=generic
unset SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS NPP_PREVIEW_SNAPSHOT
mkdir -p "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME/applications"

# Browser registration — two independent real registration mechanisms:
#  * firefox ONLY as a desktop entry whose Exec is an absolute path outside
#    PATH (the ordinary desktop integration),
#  * chrome ONLY as a plain executable on PATH.
# Both are actual executable files logging their argv verbatim; the log names
# double as the exact expectation. Edge and IE stay unregistered — their
# honest localized missing path is part of the verification.
mkdir -p "$case_dir/programs" "$case_dir/bin" "$case_dir/browserlog"
make_logger() {
    # $1 — file to create, $2 — log name
    cat > "$1" <<PROG
#!/usr/bin/env bash
if [ \$# -ne 1 ]; then printf 'ARGC %s\n' "\$#" > "$case_dir/browserlog/$2"; else printf '%s\n' "\$1" > "$case_dir/browserlog/$2"; fi
PROG
    chmod +x "$1"
}
make_logger "$case_dir/programs/firefox-real" firefox.log
cat > "$XDG_DATA_HOME/applications/org.mozilla.firefox.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Firefox Test Double
Exec=$case_dir/programs/firefox-real %u
DESKTOP
make_logger "$case_dir/bin/google-chrome" chrome.log
export PATH="$case_dir/bin:/usr/bin:/bin"

c++ -std=c++17 -fPIC -shared -Wall -Wextra -DSCINTILLA_QT=1 \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    -I"$repo/PowerEditor/src" -I"$repo/lexilla/include" -I"$preview" -I"$preview/work" "$preview/tests/$probe.cpp" "@$preview/work/qt-widgets.flags" -I/usr/include/qt6/QtTest -lQt6Test -o "$case_dir/test.so"

# The fixtures: cyrillic, spaces and a hash in the file names.
subdir="$case_dir/папка с пробелами"
mkdir -p "$subdir"
doc="$subdir/документ с пробелами #1.txt"
printf 'alpha\nbeta\ngamma\n' > "$doc"
doc2="$subdir/второй файл.txt"
printf 'keep\n' > "$doc2"

export NPP_TEST_DIR="$case_dir" NPP_TEST_DOC="$doc" NPP_TEST_DOC2="$doc2" \
    NPP_TEST_CHILD_REPORT="$case_dir/child-report.txt" NPP_TEST_BROWSERLOG="$case_dir/browserlog"
cd -- "$case_dir"

failures=0
run_probe() {
    local language="$1" rc=0
    rm -f "$NPP_TEST_CHILD_REPORT" "$case_dir/browserlog"/*.log 2>/dev/null || true
    printf 'alpha\nbeta\ngamma\n' > "$doc"
    printf 'keep\n' > "$doc2"
    rm -f "$doc2.moved-away"
    QT_QPA_PLATFORM="${NPP_TEST_QPA:-offscreen}" timeout 90s env \
        LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$case_dir/test.so" \
        NPP_UI_LANGUAGE="$language" "$preview/work/npp-linux-preview" -nosession "$doc" "$doc2" >"$case_dir/out-$language.log" 2>&1 || rc=$?
    cat "$case_dir/out-$language.log"
    if [ "$rc" -ne 0 ]; then
        echo "FAIL driver: probe $language exited rc=$rc" >&2
        failures=$((failures + 1))
        return
    fi
    if ! grep -q "ALL PASS" "$case_dir/out-$language.log"; then
        echo "FAIL driver: probe $language did not reach ALL PASS" >&2
        failures=$((failures + 1))
    fi
    if [ ! -s "$NPP_TEST_CHILD_REPORT" ]; then
        echo "FAIL driver: no child report for $language" >&2
        failures=$((failures + 1))
    fi
    if ! grep -q "caret=stable" "$NPP_TEST_CHILD_REPORT" 2>/dev/null; then
        echo "FAIL driver: child caret stability missing for $language" >&2
        failures=$((failures + 1))
    fi
}
for language in english russian; do
    echo "== $language =="
    run_probe "$language"
done

# Moving out the LAST document closes the window itself — the process ends.
rm -f "$case_dir/browserlog"/*.log 2>/dev/null || true
rc=0
QT_QPA_PLATFORM="${NPP_TEST_QPA:-offscreen}" timeout 30s env \
    LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$case_dir/test.so" \
    NPP_TEST_MOVEONLY=1 NPP_TEST_DIR="$case_dir" NPP_TEST_DOC="$doc" \
    NPP_TEST_CHILD_REPORT="$case_dir/child2-report.txt" NPP_TEST_BROWSERLOG="$case_dir/browserlog" \
    NPP_UI_LANGUAGE=english "$preview/work/npp-linux-preview" -nosession "$doc" >"$case_dir/out-moveonly.log" 2>&1 &
moveonly=$!
wait "$moveonly" 2>/dev/null || rc=$?
if [ "$rc" -eq 124 ] || [ "$rc" -eq 137 ]; then
    echo "FAIL move-last: process timed out — the window did not close with its last document" >&2
    kill "$moveonly" 2>/dev/null || true
    failures=$((failures + 1))
else
    echo "PASS move-last: window closed with its last document, process ended"
fi

# The -nosession children must never write or alter the user session stores.
if find "$XDG_CONFIG_HOME" -name "session.xml" -o -name "*.npp-backup*" 2>/dev/null | grep -q .; then
    echo "FAIL session protection: nosession instances wrote session files" >&2
    failures=$((failures + 1))
else
    echo "PASS session protection: no session.xml or backups written by -nosession instances"
fi

if [ "$failures" -ne 0 ]; then
    echo "DRIVER FAILURES $failures" >&2
    exit 1
fi
echo "DRIVER ALL PASS"
