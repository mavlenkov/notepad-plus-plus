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

if ! qmake=$(command -v qmake6 || command -v qmake-qt6); then
	printf '%s\n' 'Install Qt 6 qmake and the Qt Widgets and Core5Compat development files.' >&2
	exit 1
fi

cd -- "$build/qt"
qt_args=()
qt_modules=$("$qmake" -query QT_INSTALL_ARCHDATA)/mkspecs/modules
headers="$preview/work/previous/qt-compat"
if [[ ! -f "$qt_modules/qt_lib_core5compat.pri" && -f "$headers/QTextCodec" &&
	$("$qmake" -query QT_VERSION) == 6.11.2 ]]; then
	# The initial ALT Linux probe kept the matching public headers alongside its binaries.
	ln -sfnT -- "$headers" qt5-headers
	qt_args=('QT -= core5compat' 'INCLUDEPATH += $$quote($$OUT_PWD/qt5-headers)' 'LIBS += -l:libQt6Core5Compat.so.6')
fi

ln -sfnT -- "$repo/boostregex" boostregex
"$qmake" "$repo/scintilla/qt/ScintillaEditBase/ScintillaEditBase.pro" -after \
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
