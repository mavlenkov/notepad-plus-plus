#!/usr/bin/env bash
# shellcheck disable=SC2016  # qmake and make expand the variables in their arguments.
set -euo pipefail

preview=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(dirname -- "$preview")
build="$preview/work/engines-build"
engines="$preview/work/engines"
mkdir -p -- "$build"/{qt,lexilla/src,lib,tmp} "$engines"
export TMPDIR="$build/tmp"
exec 9>"$build/build.lock"
flock 9

# No hand-written input checklist decides freshness here: the fast path IS
# the dependency graph of the real build. The upstream Qt backend is
# transformed into a patched copy by rtl-backend.py, which rewrites a file
# only when its content actually changes, so the timestamps make(1) compares
# are honest; the same holds for the content-compared Lexilla.cxx filter
# below. An unchanged run is then a quick make no-op covering EVERY real
# input — Scintilla core/UI headers and sources, the lexers, the lexlib,
# boostregex, the build files and this transformation — while a changed or
# corrupted input simply rebuilds exactly what the graph says. Nothing is
# ever stamped ready: an interrupted or failed run leaves no marker that a
# later run could mistake for completion, and the flock above serializes
# concurrent invocations.
backend="$repo/scintilla/qt/ScintillaEditBase"

# Patched copy of the Qt backend: the .pro references ../../src and
# ../../include, mirrored here with symlinks to the untouched upstream.
mirror="$build/scintilla-mirror"
mkdir -p -- "$mirror/qt"
ln -sfnT -- "$repo/scintilla/src" "$mirror/src"
ln -sfnT -- "$repo/scintilla/include" "$mirror/include"
python3 "$preview/rtl-backend.py" "$backend" "$mirror/qt/ScintillaEditBase"

if ! qmake=$(command -v qmake6 || command -v qmake-qt6); then
	printf '%s\n' 'Install Qt 6 qmake and the Qt Widgets and Core5Compat development files.' >&2
	exit 1
fi

qt_args=()
if [[ -n ${NPP_QT_CORE5COMPAT_INCLUDE:-} ]]; then
	if [[ ! -r "$NPP_QT_CORE5COMPAT_INCLUDE/QTextCodec" ]]; then
		printf 'Expected QTextCodec in NPP_QT_CORE5COMPAT_INCLUDE=%s\n' "$NPP_QT_CORE5COMPAT_INCLUDE" >&2
		exit 1
	fi
	if [[ ! -r "$("$qmake" -query QT_INSTALL_LIBS)/libQt6Core5Compat.so.6" ]]; then
		printf 'Missing libQt6Core5Compat.so.6 for %s\n' "$qmake" >&2
		exit 1
	fi
	headers=$(cd -- "$NPP_QT_CORE5COMPAT_INCLUDE" && pwd)
	mkdir -p -- "$build/qt/compat-sdk"
	ln -sfnT -- "$headers" "$build/qt/compat-sdk/QtCore5Compat"
	qt_args=('QT -= core5compat' 'INCLUDEPATH += $$quote($$OUT_PWD/compat-sdk/QtCore5Compat) $$quote($$OUT_PWD/compat-sdk)'
		'LIBS += $$quote($$[QT_INSTALL_LIBS]/libQt6Core5Compat.so.6)')
fi

cd -- "$build/qt"
ln -sfnT -- "$repo/boostregex" boostregex
"$qmake" "$mirror/qt/ScintillaEditBase/ScintillaEditBase.pro" -after \
	'DESTDIR = ../lib' 'QMAKE_CXXFLAGS_RELEASE = -O0' 'QMAKE_CXXFLAGS += -include stdint.h' \
	'DEFINES += SCI_OWNREGEX BOOST_REGEX_STANDALONE' \
	'INCLUDEPATH += $$quote($$OUT_PWD/boostregex)' \
	'SOURCES += $$quote($$OUT_PWD/boostregex/BoostRegExSearch.cxx) $$quote($$OUT_PWD/boostregex/UTF8DocumentIterator.cxx)' \
	"${qt_args[@]}"
make -j"${JOBS:-4}"

cd -- "$build/lexilla/src"
ln -sfnT -- "$repo/scintilla" ../../scintilla
for dir in include lexlib lexers; do
	ln -sfnT -- "$repo/lexilla/$dir" "../$dir"
done
ln -sfnT -- "$repo/lexilla/src/deps.mak" deps.mak
# The fork's user-defined lexer includes windows.h. Filter just its registry entry in this copy.
sed '/\blmUserDefine\b/d' "$repo/lexilla/src/Lexilla.cxx" > Lexilla.pending
if ! cmp -s Lexilla.pending Lexilla.cxx; then
	mv -f -- Lexilla.pending Lexilla.cxx
else
	rm -f -- Lexilla.pending
fi
make -j"${JOBS:-4}" -f "$repo/lexilla/src/makefile" \
	'LEXERS=$(filter-out LexUser.cxx,$(notdir $(wildcard ../lexers/Lex*.cxx)))' \
	'CPPFLAGS=-include stdint.h' CXXFLAGS=-O0 DIR_BIN=../../lib ../../lib/liblexilla.so

for lib in libScintillaEditBase.so.5 liblexilla.so; do
	if ! cmp -s -- "$build/lib/$lib" "$engines/$lib"; then
		install -m755 -- "$build/lib/$lib" "$build/$lib.ready"
		mv -fT -- "$build/$lib.ready" "$engines/$lib"
	fi
done
ln -sfnT libScintillaEditBase.so.5 "$engines/libScintillaEditBase.so"
printf 'Built editor libraries in %s\n' "$engines"
