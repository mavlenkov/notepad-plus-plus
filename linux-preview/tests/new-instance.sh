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
    # $1 — file to create, $2 — log name; logs argc and every argument, one per line
    cat > "$1" <<PROG
#!/usr/bin/env bash
{
printf 'argc=%s\n' "\$#"
for argument in "\$@"; do printf '%s\n' "\$argument"; done
} > "$case_dir/browserlog/$2"
PROG
    chmod +x "$1"
}
make_logger "$case_dir/programs/firefox-real" firefox.log
# Desktop-entry quoting of the Exec argument: the specification requires
# double quotes around any argument containing whitespace, with the four
# special characters backslash-escaped inside them — otherwise a checkout or
# scratch path with a space silently misparses the registered command line.
desktop_quote() {
    local s="$1"
    s=${s//\\/\\\\}
    s=${s//\"/\\\"}
    s=${s//\`/\\\`}
    s=${s//\$/\\$}
    printf '"%s"' "$s"
}
cat > "$XDG_DATA_HOME/applications/org.mozilla.firefox.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Firefox Test Double
Exec=$(desktop_quote "$case_dir/programs/firefox-real") @@u %u @@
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
    rm -f "$case_dir/child-report-$language.txt" "$case_dir/browserlog"/*.log 2>/dev/null || true
    printf 'alpha\nbeta\ngamma\n' > "$doc"
    printf 'keep\n' > "$doc2"
    rm -f "$doc2.moved-away"
    QT_QPA_PLATFORM="${NPP_TEST_QPA:-offscreen}" timeout 90s env \
        LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD=test.so \
        NPP_TEST_CHILD_REPORT="$case_dir/child-report-$language.txt" \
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
    if [ ! -s "$case_dir/child-report-$language.txt" ]; then
        echo "FAIL driver: no child report for $language" >&2
        failures=$((failures + 1))
    fi
    if ! grep -q "caret=stable" "$case_dir/child-report-$language.txt" 2>/dev/null; then
        echo "FAIL driver: child caret stability missing for $language" >&2
        failures=$((failures + 1))
    fi
}
for language in english russian; do
    echo "== $language =="
    run_probe "$language"
done

# Moving out the LAST document closes the window itself — the process must
# end with rc==0 AND the actual receiving instance must have confirmed its
# own correct outcome before the scratch goes away.
verify_move_last() {
    # $1 — parent exit code, $2 — child report file; nonzero return means RED
    local parent_rc="$1" report="$2"
    [ "$parent_rc" -eq 0 ] || return 1
    [ -s "$report" ] || return 1
    grep -q "caret=stable" "$report" 2>/dev/null || return 1
    return 0
}
rm -f "$case_dir/browserlog"/*.log "$case_dir/child2-report.txt" 2>/dev/null || true
printf 'alpha\nbeta\ngamma\n' > "$doc"
rc=0
QT_QPA_PLATFORM="${NPP_TEST_QPA:-offscreen}" timeout 30s env \
    LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD=test.so \
    NPP_TEST_MOVEONLY=1 NPP_TEST_DIR="$case_dir" NPP_TEST_DOC="$doc" NPP_TEST_DOC2="$doc2" \
    NPP_TEST_CHILD_REPORT="$case_dir/child2-report.txt" NPP_TEST_BROWSERLOG="$case_dir/browserlog" \
    NPP_UI_LANGUAGE=english "$preview/work/npp-linux-preview" -nosession "$doc" >"$case_dir/out-moveonly.log" 2>&1 &
moveonly=$!
wait "$moveonly" 2>/dev/null || rc=$?
# wait for the receiver's own report — polling the result file, not guessing
waited=0
while [ ! -s "$case_dir/child2-report.txt" ] && [ "$waited" -lt 30 ]; do
    sleep 0.5
    waited=$((waited + 1))
done
sleep 1  # let the stability tail land in the report
while ! grep -q "caret=" "$case_dir/child2-report.txt" 2>/dev/null && [ "$waited" -lt 60 ]; do
    sleep 0.5
    waited=$((waited + 1))
done
if verify_move_last "$rc" "$case_dir/child2-report.txt"; then
    echo "PASS move-last: window closed with its last document (rc==0), receiver confirmed its correct outcome"
else
    echo "FAIL move-last: parent rc=$rc or missing/incorrect receiver report" >&2
    failures=$((failures + 1))
fi
# Reversible negative control: this very verdict logic must go RED on a wrong
# status and on a missing answer — otherwise the PASS above proves nothing.
if verify_move_last 1 "$case_dir/child2-report.txt" 2>/dev/null; then
    echo "FAIL negative control: wrong status accepted" >&2
    failures=$((failures + 1))
elif verify_move_last 0 "$case_dir/absent-report.txt" 2>/dev/null; then
    echo "FAIL negative control: missing answer accepted" >&2
    failures=$((failures + 1))
else
    echo "PASS negative control: wrong status and missing answer both make move-last red"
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
