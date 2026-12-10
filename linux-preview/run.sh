#!/usr/bin/env bash
set -euo pipefail

preview=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(dirname -- "$preview")
work="$preview/work"
engines="$work/engines"
mkdir -p -- "$work/tmp"
# The shipped Function List parser definitions of the original tree, at the
# same executable-relative location the installed package uses.
mkdir -p -- "$work/functionList"
cp -f -- "$repo/PowerEditor/installer/functionList/"*.xml "$work/functionList/"

(
    # KDE uses the desktop session's temporary directory for local IPC sockets.
    export TMPDIR="$work/tmp"
    flock 9
    "$preview/build-engines.sh"

    bridge="$work/libpreview-window.so"
    started="$work/tmp/compile-started"
    tab_icons="$work/tab-icons.cpp"
    qt_libexec=$(pkg-config --variable=libexecdir Qt6Core)
    python3 "$preview/ui-language-data.py"
    python3 "$preview/api-dictionaries.py"
    python3 "$preview/toolbar-data.py" "$work/toolbar-data.inc" "$work/toolbar-icons.qrc"
    "$qt_libexec/rcc" --name preview_tabs "$preview/tab-icons.qrc" "$work/toolbar-icons.qrc" -o "$tab_icons.new"
    if cmp -s -- "$tab_icons.new" "$tab_icons"; then
        rm -- "$tab_icons.new"
    else
        mv -- "$tab_icons.new" "$tab_icons"
    fi
    generate_table() {
        local generator=$1 table=$2
        shift 2
        python3 "$generator" "$@" > "$table.new"
        if cmp -s -- "$table.new" "$table"; then
            rm -- "$table.new"
        else
            mv -- "$table.new" "$table"
        fi
    }
    menu_data="$work/menu-data.inc"
    generate_table "$preview/menu-data.py" "$menu_data"
    generate_table "$preview/menu-data.py" "$work/tab-context.inc" --tab-context
    generate_table "$preview/language-data.py" "$work/language-data.inc"
    generate_table "$preview/view-data.py" "$work/view-data.inc"
    generate_table "$preview/view-data.py" "$work/tab-colours.inc" --tab-colours
    generate_table "$preview/view-data.py" "$work/mark-colours.inc" --mark-colours
    generate_table "$preview/legacy-codec-data.py" "$work/legacy-tables.rs"
    detector_sources="$repo/PowerEditor/src/uchardet"
    detector="$work/libpreview-uchardet.a"
    for input in "$detector_sources"/*.{cpp,h,tab} "$preview/run.sh"; do
        if [[ ! -s "$detector" || "$input" -nt "$detector" ]]; then
            (
                objects=$(mktemp -d -- "$work/tmp/uchardet.XXXXXX")
                trap 'rm -rf -- "$objects"' EXIT
                cd -- "$objects"
                touch started
                # nsCharSetProber.cpp uses the global uintptr_t supplied by the Windows build.
                c++ -std=c++17 -O2 -fPIC -include stdint.h -c "$detector_sources"/*.cpp
                ar rcs uchardet.a ./*.o
                touch -r started uchardet.a
                mv -- uchardet.a "$detector"
            )
            break
        fi
    done
    {
        printf 'inline const char *nppHelpTextBytes = R"NPPHELP('
        cat -- "$preview/help-text.txt"
        printf ')NPPHELP";\n'
    } > "$work/help-text.inc.new"
    if cmp -s -- "$work/help-text.inc.new" "$work/help-text.inc"; then rm -- "$work/help-text.inc.new"; else mv -- "$work/help-text.inc.new" "$work/help-text.inc"; fi
    scih="$repo/scintilla/include/Scintilla.h"
    boosth="$repo/scintilla/include/BoostRegexSearch.h"
    lexh="$repo/lexilla/include/SciLexer.h"
    if [[ ! -s "$bridge" || "$preview/window.cpp" -nt "$bridge" || "$preview/ui-language.h" -nt "$bridge" ||
        "$repo/PowerEditor/src/WinControls/Preference/preference_rc.h" -nt "$bridge" ||
        "$repo/PowerEditor/src/ScintillaComponent/FindReplaceDlg_rc.h" -nt "$bridge" || "$preview/search-messages.h" -nt "$bridge" || "$preview/view-modes.h" -nt "$bridge" || "$preview/kwin-keepabove.h" -nt "$bridge" || "$preview/upstream-menu.h" -nt "$bridge" || "$preview/shortcut-mapper.h" -nt "$bridge" || "$preview/document-tabs.h" -nt "$bridge" || "$preview/find-dialog.h" -nt "$bridge" || "$preview/find-history.h" -nt "$bridge" || "$preview/find-chars-in-range.h" -nt "$bridge" || "$preview/incremental-find.h" -nt "$bridge" || "$preview/change-history.h" -nt "$bridge" || "$preview/macro.h" -nt "$bridge" || "$preview/macro-menu-ids.inc" -nt "$bridge" ||
        "$preview/editor-splitter.h" -nt "$bridge" || "$preview/tab-preferences.h" -nt "$bridge" || "$preview/tab-colours.h" -nt "$bridge" || "$work/tab-colours.inc" -nt "$bridge" ||
        "$preview/document-list.h" -nt "$bridge" || "$preview/document-map.h" -nt "$bridge" || "$preview/function-list.h" -nt "$bridge" || "$preview/regex-unicode.h" -nt "$bridge" || "$preview/character-panel.h" -nt "$bridge" || "$preview/clipboard-history.h" -nt "$bridge" ||
        "$preview/workspace-panel.h" -nt "$bridge" || "$preview/workspace-tree.h" -nt "$bridge" ||
        "$preview/project-panel.h" -nt "$bridge" ||
        "$repo/PowerEditor/src/WinControls/FileBrowser/fileBrowser_rc.h" -nt "$bridge" ||
        "$preview/windows-dialog.h" -nt "$bridge" || "$preview/window-order.h" -nt "$bridge" ||
        "$preview/file-status.h" -nt "$bridge" || "$preview/file-status-preferences.h" -nt "$bridge" || "$preview/new-document-preferences.h" -nt "$bridge" ||
        "$preview/absent-files.h" -nt "$bridge" || "$preview/file-rename.h" -nt "$bridge" || "$preview/desktop-folders.h" -nt "$bridge" ||
        "$preview/default-viewer.h" -nt "$bridge" || "$preview/find-file-paths.h" -nt "$bridge" ||
        "$preview/log-monitor.h" -nt "$bridge" || "$preview/encodings.h" -nt "$bridge" ||
        "$preview/encoding-detect.cpp" -nt "$bridge" || "$detector" -nt "$bridge" ||
        "$preview/session-store.h" -nt "$bridge" || "$preview/session-file.h" -nt "$bridge" || "$preview/session-view.h" -nt "$bridge" ||
        "$preview/search-results.h" -nt "$bridge" || "$preview/view-options.h" -nt "$bridge" || "$work/view-data.inc" -nt "$bridge" ||
        "$preview/bookmarks.h" -nt "$bridge" || "$preview/editor-status.h" -nt "$bridge" || "$preview/folding.h" -nt "$bridge" || "$preview/recent-files.h" -nt "$bridge" || "$repo/PowerEditor/src/rgba_icons.h" -nt "$bridge" ||
        "$preview/navigation.h" -nt "$bridge" || "$preview/editor-toolbar.h" -nt "$bridge" || "$work/toolbar-data.inc" -nt "$bridge" || "$preview/edit-commands.h" -nt "$bridge" ||
        "$preview/line-sort.h" -nt "$bridge" || "$preview/locale-sort.h" -nt "$bridge" || "$preview/blank-operations.h" -nt "$bridge" || "$preview/comments.h" -nt "$bridge" || "$preview/hash-tools.h" -nt "$bridge" || "$preview/about-tools.h" -nt "$bridge" || "$preview/print-support.h" -nt "$bridge" || "$preview/print-preferences.h" -nt "$bridge" || "$preview/autocompletion.h" -nt "$bridge" || "$preview/autocompletion-preferences.h" -nt "$bridge" || "$preview/quotes-data.inc" -nt "$bridge" || "$preview/about-licence.inc" -nt "$bridge" || "$work/bridge-version.inc" -nt "$bridge" || "$work/help-text.inc" -nt "$bridge" ||
        "$preview/column-edit.h" -nt "$bridge" || "$preview/column-dialog.h" -nt "$bridge" || "$preview/mark.h" -nt "$bridge" ||
        "$preview/mark-styles.h" -nt "$bridge" || "$work/mark-colours.inc" -nt "$bridge" ||
        "$preview/languages.h" -nt "$bridge" || "$preview/user-defined-languages.h" -nt "$bridge" || "$preview/windows.h" -nt "$bridge" || "$repo/lexilla/lexers/LexUser.cxx" -nt "$bridge" || "$work/language-data.inc" -nt "$bridge" ||
        "$preview/upstream-menu.h" -nt "$bridge" || "$preview/tab-context.h" -nt "$bridge" || "$work/tab-context.inc" -nt "$bridge" || "$menu_data" -nt "$bridge" || "$repo/PowerEditor/src/menuCmdID.h" -nt "$bridge" ||
        "$tab_icons" -nt "$bridge" || "$scih" -nt "$bridge" || "$boosth" -nt "$bridge" || "$lexh" -nt "$bridge" || "$0" -nt "$bridge" ]]; then
        # An edit during compilation must still be newer than the published output.
        touch -- "$started"
        pkg-config --cflags --libs Qt6Widgets Qt6Concurrent Qt6DBus Qt6PrintSupport Qt6Xml xcb > "$work/qt-widgets.flags"
        # g_desktop_app_info_new is a gio-unix-2.0 API: that module — not the
        # plain gio-2.0 — owns gdesktopappinfo.h in a properly separated
        # pkg-config layout (gio-unix-2.0.pc Requires gio-2.0, so one query
        # covers both include sets and the link line).
        if ! pkg-config --exists gio-unix-2.0 && [[ -d "$work/pkgconfig" ]]; then
            export PKG_CONFIG_PATH="${PKG_CONFIG_PATH:+$PKG_CONFIG_PATH:}$work/pkgconfig"
        fi
        pkg-config --cflags --libs gio-unix-2.0 > "$work/gio.flags"
        upstream=$(sed -nE 's/^#define VERSION_PRODUCT_VALUE L"([0-9.]+).*/\1/p' "$repo/PowerEditor/src/resource.h")
        describe=$(git -C "$repo" describe --tags --always --dirty 2>/dev/null || echo unknown)
        sciver=$(sed -E 's/^([0-9])([0-9])([0-9]).*/\1.\2.\3/' "$repo/scintilla/version.txt")
        lexver=$(sed -E 's/^([0-9])([0-9])([0-9]).*/\1.\2.\3/' "$repo/lexilla/version.txt")
        verinc="$work/bridge-version.inc"
        {
            printf '#define NPP_VERSION_TEXT "%s (%s)"\n' "$upstream" "$describe"
            printf '#define NPP_SCINTILLA_TEXT "%s"\n' "$sciver"
            printf '#define NPP_LEXILLA_TEXT "%s"\n' "$lexver"
        } > "$verinc.new"
        if cmp -s -- "$verinc.new" "$verinc"; then rm -- "$verinc.new"; else mv -- "$verinc.new" "$verinc"; fi
        c++ -std=c++17 -O1 -fPIC -shared -Wl,-z,defs -DSCINTILLA_QT=1 -DSCI_OWNREGEX \
            -include cstdint -include cstring -include "$verinc" \
            -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" \
            -I"$repo/scintilla/src" -I"$repo/lexilla/include" -I"$repo/lexilla/lexlib" -I"$preview" -I"$work" "$preview/window.cpp" "$preview/encoding-detect.cpp" "$tab_icons" "$detector" "$repo/lexilla/lexers/LexUser.cxx" $repo/lexilla/lexlib/*.cxx \
            -L"$engines" -lScintillaEditBase -llexilla "@$work/qt-widgets.flags" "@$work/gio.flags" \
            "-Wl,--enable-new-dtags,-rpath,\$ORIGIN/engines" -o "$bridge.new"
        touch -r "$started" -- "$bridge.new"
        mv -- "$bridge.new" "$bridge"
    fi

    plugin="$work/plugins/xmltools/xmltools.so"
    plugin_source="$preview/plugins/xmltools/xmltools-plugin.cpp"
    plugin_engine="$preview/plugins/xmltools/quickxml"
    if [[ -f "$plugin_source" ]] && { [[ ! -f "$plugin" ]] || [[ "$plugin_source" -nt "$plugin" ]] || [[ -n $(find "$plugin_engine" -newer "$plugin" -print -quit 2>/dev/null) ]]; }; then
        mkdir -p "$work/plugins/xmltools"
        c++ -std=c++17 -O2 -w -fPIC -shared -include cstring -include cctype -I"$repo/scintilla/include" $(pkg-config --cflags Qt6Core) "$plugin_source" "$plugin_engine/XmlParser.cpp" "$plugin_engine/XmlFormater.cpp" $(pkg-config --libs Qt6Core) -o "$plugin.new"
        mv -- "$plugin.new" "$plugin"
    fi

    mime_plugin="$work/plugins/mimetools/mimetools.so"
    mime_source="$preview/plugins/mimetools/mimetools-plugin.cpp"
    if [[ -f "$mime_source" ]] && { [[ ! -f "$mime_plugin" ]] || [[ "$mime_source" -nt "$mime_plugin" ]] || [[ "$preview/plugin-api.h" -nt "$mime_plugin" ]]; }; then
        mkdir -p "$work/plugins/mimetools"
        c++ -std=c++17 -O2 -Wall -Wextra -fPIC -shared -I"$repo/scintilla/include" "$mime_source" -ldl -o "$mime_plugin.new"
        mv -- "$mime_plugin.new" "$mime_plugin"
    fi

    conv_plugin="$work/plugins/converter/converter.so"
    conv_source="$preview/plugins/converter/converter-plugin.cpp"
    if [[ -f "$conv_source" ]] && { [[ ! -f "$conv_plugin" ]] || [[ "$conv_source" -nt "$conv_plugin" ]] || [[ "$preview/plugin-api.h" -nt "$conv_plugin" ]]; }; then
        mkdir -p "$work/plugins/converter"
        c++ -std=c++17 -O2 -Wall -Wextra -fPIC -shared -I"$repo/scintilla/include" $(pkg-config --cflags Qt6Widgets) "$conv_source" $(pkg-config --libs Qt6Widgets) -o "$conv_plugin.new"
        mv -- "$conv_plugin.new" "$conv_plugin"
    fi

    json_plugin="$work/plugins/jsontools/jsontools.so"
    json_source="$preview/plugins/jsontools/jsontools-plugin.cpp"
    if [[ -f "$json_source" ]] && { [[ ! -f "$json_plugin" ]] || [[ "$json_source" -nt "$json_plugin" ]] || [[ "$preview/plugin-api.h" -nt "$json_plugin" ]]; }; then
        mkdir -p "$work/plugins/jsontools"
        c++ -std=c++17 -O2 -Wall -Wextra -fPIC -shared -I"$repo/scintilla/include" $(pkg-config --cflags Qt6Widgets) "$json_source" $(pkg-config --libs Qt6Widgets) -o "$json_plugin.new"
        mv -- "$json_plugin.new" "$json_plugin"
    fi

    export_plugin="$work/plugins/nppexport/nppexport.so"
    export_source="$preview/plugins/nppexport/nppexport-plugin.cpp"
    if [[ -f "$export_source" ]] && { [[ ! -f "$export_plugin" ]] || [[ "$export_source" -nt "$export_plugin" ]] || [[ "$preview/plugin-api.h" -nt "$export_plugin" ]]; }; then
        mkdir -p "$work/plugins/nppexport"
        c++ -std=c++17 -O2 -Wall -Wextra -fPIC -shared -I"$repo/scintilla/include" $(pkg-config --cflags Qt6Widgets) "$export_source" $(pkg-config --libs Qt6Widgets) -o "$export_plugin.new"
        mv -- "$export_plugin.new" "$export_plugin"
    fi

    cmp_plugin="$work/plugins/compareplus/compareplus.so"
    cmp_source="$preview/plugins/compareplus/compareplus-plugin.cpp"
    if [[ -f "$cmp_source" ]] && { [[ ! -f "$cmp_plugin" ]] || [[ "$cmp_source" -nt "$cmp_plugin" ]] || [[ "$preview/plugin-api.h" -nt "$cmp_plugin" ]]; }; then
        mkdir -p "$work/plugins/compareplus"
        c++ -std=c++17 -O2 -Wall -Wextra -fPIC -shared -DSCINTILLA_QT=1 -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" $(pkg-config --cflags Qt6Widgets) "$cmp_source" -L"$engines" -lScintillaEditBase $(pkg-config --libs Qt6Widgets) -Wl,--enable-new-dtags,-rpath,'$ORIGIN/../../engines' -o "$cmp_plugin.new"
        mv -- "$cmp_plugin.new" "$cmp_plugin"
    fi

    binary="$work/npp-linux-preview"
    if [[ ! -x "$binary" || "$preview/main.rs" -nt "$binary" || "$preview/sort_lines.rs" -nt "$binary" || "$preview/summary.rs" -nt "$binary" || "$preview/search_results.rs" -nt "$binary" || "$preview/encoding.rs" -nt "$binary" || "$preview/search.rs" -nt "$binary" || "$preview/пример.rs" -nt "$binary" ||
        "$preview/legacy.rs" -nt "$binary" || "$work/legacy-tables.rs" -nt "$binary" || "$work/version.rs" -nt "$binary" || ! -s "$work/version.rs" ||
        "$scih" -nt "$binary" || "$boosth" -nt "$binary" || "$bridge" -nt "$binary" ]]; then
        touch -- "$started"
        sed -nE 's/^#define ((SCI_|SCFIND_|SC_CP_|SC_EOL_)[A-Z0-9_]+)[[:blank:]]+(0x[[:xdigit:]]+|[0-9]+)[[:space:]]*$/pub const \1: u32 = \3;/p' \
            "$scih" "$boosth" > "$work/messages.rs"
        upstream=$(sed -nE 's/^#define VERSION_PRODUCT_VALUE L"([0-9.]+).*/\1/p' "$repo/PowerEditor/src/resource.h")
        describe=$(git -C "$repo" describe --tags --always --dirty 2>/dev/null || echo unknown)
        printf 'pub const VERSION_TEXT: &str = "%s (%s)";\n' "$upstream" "$describe" > "$work/version.rs.new"
        if cmp -s -- "$work/version.rs.new" "$work/version.rs"; then
            rm -- "$work/version.rs.new"
        else
            mv -- "$work/version.rs.new" "$work/version.rs"
        fi
        PREVIEW_BUILD_DIR="$work" rustc --edition=2024 "$preview/main.rs" \
            -L "native=$work" -L "native=$engines" -l dylib=preview-window \
            -C "link-arg=-Wl,--enable-new-dtags,-rpath,\$ORIGIN:\$ORIGIN/engines" -o "$binary.new"
        touch -r "$started" -- "$binary.new"
        mv -- "$binary.new" "$binary"
    fi
) 9>"$work/preview-build.lock"

if [[ $# == 1 && $1 == --build-only ]]; then
    exit 0
fi
export NPP_PREVIEW_LAUNCHER="$preview/run.sh"
exec "$work/npp-linux-preview" "$@"
