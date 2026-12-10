#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")" && pwd)
work="$preview/work"
export NPP_UI_CATALOGS="$work/ui-languages.rcc" NPP_UI_LANGUAGE=russian
"$preview/run.sh" --build-only
export TMPDIR="$work/tmp"
# Imported test modules must never leave bytecode caches in the sources.
export PYTHONDONTWRITEBYTECODE=1
# The Qt test binaries below link QtWidgets and some create a QApplication:
# they are GUI processes for isolation purposes even when they never open a
# window. The shared contract gives the whole entry private HOME/XDG, one
# real private minimal bus and a scrubbed session before the first of them
# runs; child harnesses re-apply the same contract for their own trees.
. "$preview/tests/desktop-isolation.sh"
mkdir -p "$work/testsh-isolation"
npp_isolate_begin "$work/testsh-isolation"
trap 'npp_isolate_end' EXIT
PREVIEW_BUILD_DIR="$work" rustc --edition=2024 --test "$preview/main.rs" \
    -L "native=$work" -L "native=$work/engines" -l dylib=preview-window \
    -C "link-arg=-Wl,--enable-new-dtags,-rpath,\$ORIGIN:\$ORIGIN/engines" -o "$work/core-tests"
"$work/core-tests"
c++ -std=c++17 -fPIC -Wall -Wextra "$preview/tests/encoding-detector.cpp" -L"$work" -lpreview-window \
    "@$work/qt-widgets.flags" "-Wl,-rpath,\$ORIGIN" -o "$work/encoding-detector-tests"
for language in english russian; do
    LC_ALL=C NPP_UI_LANGUAGE="$language" "$work/encoding-detector-tests" -1
done
if [[ $(LC_ALL=ru_RU.cp1251 locale charmap 2>/dev/null) == CP1251 ]]; then
    LC_ALL=ru_RU.cp1251 "$work/encoding-detector-tests" 1251
fi
c++ -std=c++17 -fPIC -Wall -Wextra "$preview/tests/window-order.cpp" "@$work/qt-widgets.flags" -o "$work/window-order-tests"
"$work/window-order-tests"
c++ -std=c++17 -fPIC -Wall -Wextra "$preview/tests/log-monitor.cpp" "@$work/qt-widgets.flags" -o "$work/log-monitor-tests"
"$work/log-monitor-tests"
c++ -std=c++17 -fPIC -Wall -Wextra "$preview/tests/file-rename.cpp" "@$work/qt-widgets.flags" -o "$work/file-rename-tests"
"$work/file-rename-tests"
c++ -std=c++17 -fPIC -pthread -Wall -Wextra "$preview/tests/find-file-paths.cpp" "@$work/qt-widgets.flags" -o "$work/find-file-path-tests"
"$work/find-file-path-tests"
python3 -B "$preview/tests/startup.py"
python3 -B "$preview/tests/private-desktop-check.py"
"$preview/tests/isolation-restart.sh"
"$preview/tests/documents.sh"
"$preview/tests/documents.sh" line-sort
"$preview/tests/documents.sh" run
python3 -B "$preview/tests/run-native-kde.py"
python3 -B "$preview/tests/run-native-kde-wayland.py"
python3 -B "$preview/tests/run-native-lifecycle.py"
"$preview/tests/documents.sh" blank-operations
"$preview/tests/documents.sh" comments
"$preview/tests/documents.sh" autocompletion
"$preview/tests/documents.sh" multiselect
"$preview/tests/documents.sh" binary-clipboard
"$preview/tests/documents.sh" binary-refusal
"$preview/tests/documents.sh" edit-extras
"$preview/tests/documents.sh" hash-tools
"$preview/tests/documents.sh" about-tools
"$preview/tests/documents.sh" print
"$preview/tests/documents.sh" column-editor
"$preview/tests/documents.sh" ui-language
"$preview/tests/documents.sh" preferences-language
"$preview/tests/documents.sh" new-document
"$preview/tests/documents.sh" file-language
"$preview/tests/documents.sh" encodings
"$preview/tests/documents.sh" file-status
"$preview/tests/documents.sh" monitoring
"$preview/tests/documents.sh" monitor-async
"$preview/tests/documents.sh" platform-language
"$preview/tests/documents.sh" editor-context
"$preview/tests/documents.sh" find-history
"$preview/tests/documents.sh" find-selection
"$preview/tests/documents.sh" search-extras
"$preview/tests/documents.sh" mark-dialog
"$preview/tests/documents.sh" mark-styles
"$preview/tests/documents.sh" find-in-tabs
"$preview/tests/documents.sh" macros
"$preview/tests/documents.sh" regex-unicode
"$preview/tests/documents.sh" file-history
"$preview/tests/documents.sh" document-list
"$preview/tests/documents.sh" windows-dialog
"$preview/tests/documents.sh" window-order-session
"$preview/tests/documents.sh" clipboard-history
"$preview/tests/documents.sh" character-panel
"$preview/tests/documents.sh" dock-layout
"$preview/tests/documents.sh" document-map
"$preview/tests/documents.sh" function-list
"$preview/tests/documents.sh" user-defined-languages
"$preview/tests/documents.sh" shortcut-mapper
"$preview/tests/documents.sh" mimetools
"$preview/tests/documents.sh" converter
"$preview/tests/documents.sh" jsontools
"$preview/tests/documents.sh" nppexport
"$preview/tests/documents.sh" compareplus
"$preview/tests/documents.sh" tab-context
"$preview/tests/documents.sh" manual-session
python3 -B "$preview/tests/menu-audit.py" --check
python3 -B "$preview/tests/menu-parity.py"
python3 -B "$preview/tests/sessions.py"
python3 -B "$preview/tests/absent-files.py"
python3 -B "$preview/tests/rename.py"
python3 -B "$preview/tests/trash.py"
python3 -B "$preview/tests/desktop-folders.py"
python3 -B "$preview/tests/workspace.py"
python3 -B "$preview/tests/find-in-files.py"
python3 -B "$preview/tests/replace-in-files.py"
python3 -B "$preview/tests/xmltools.py"
python3 -B "$preview/tests/project-panel.py"
python3 -B "$preview/tests/workspace-save-dialog.py"
python3 -B "$preview/tests/default-viewer.py"
python3 -B "$preview/tests/viewer-actions.py"
python3 -B "$preview/tests/session-fallback.py"
python3 -B "$preview/tests/pinned-tabs.py"
python3 -B "$preview/tests/split-views.py"
for suite in edit-commands bookmarks recent-files toolbar test-languages view-options search-results editor-status folding session-file session-store tab-preferences editor-splitter; do
    bash "$preview/tests/$suite.sh"
done
bash "$preview/tests/view-modes.sh"
bash "$preview/tests/new-instance.sh"
python3 -B "$preview/tests/package-publish.py"
python3 -B "$preview/tests/view-modes-compositor.py"
python3 -B "$preview/tests/packaging.py"
python3 -B "$preview/tests/large-files.py"
python3 -B "$preview/tests/upgrade.py"
