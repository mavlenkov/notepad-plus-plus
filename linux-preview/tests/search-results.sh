#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
export NPP_UI_CATALOGS="$preview/work/ui-languages.rcc" NPP_UI_LANGUAGE=${NPP_UI_LANGUAGE:-russian}
python3 "$preview/ui-language-data.py"
repo=$(dirname -- "$preview")
suite="$preview/work/search-results-check"
engines="$preview/work/engines"
mkdir -p "$suite/tmp" "$suite/cache" "$suite/config"
install -d -m 700 "$suite/runtime"
export TMPDIR="$suite/tmp"
if [[ ! -s "$engines/libScintillaEditBase.so.5" ]]; then
    "$preview/build-engines.sh"
fi
sed -nE 's/^#define ((SCI_|SCFIND_|SC_CP_|SC_EOL_)[A-Z0-9_]+)[[:blank:]]+(0x[[:xdigit:]]+|[0-9]+)[[:space:]]*$/pub const \1: u32 = \3;/p' \
    "$repo/scintilla/include/Scintilla.h" "$repo/scintilla/include/BoostRegexSearch.h" > "$suite/messages.rs"
PREVIEW_BUILD_DIR="$suite" rustc --edition=2024 --crate-type=staticlib "$preview/tests/search-results-ffi.rs" -o "$suite/libresults-test.a"
pkg-config --cflags --libs Qt6Widgets Qt6Test > "$suite/qt-test.flags"
c++ -std=c++17 -fPIC -DSCINTILLA_QT=1 -I"$preview" -I"$repo/scintilla/include" -I"$repo/scintilla/src" \
    -I"$repo/scintilla/qt/ScintillaEditBase" "$preview/tests/search-results.cpp" "$suite/libresults-test.a" \
    @"$suite/qt-test.flags" -L"$engines" -lScintillaEditBase -lm -ldl -lpthread "-Wl,-rpath,\$ORIGIN/../engines" -o "$suite/test-results"
unset DISPLAY WAYLAND_DISPLAY XAUTHORITY SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE AT_SPI_BUS_ADDRESS
QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic XDG_CURRENT_DESKTOP=generic XDG_RUNTIME_DIR="$suite/runtime" \
    XDG_CONFIG_HOME="$suite/config" XDG_CACHE_HOME="$suite/cache" timeout 25 "$suite/test-results"
