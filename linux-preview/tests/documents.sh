#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
repo=$(dirname -- "$preview")
probe=${1:-documents}
"$preview/run.sh" --build-only
case_dir=$(mktemp -d -- "$preview/work/documents.XXXXXX")
# Tearing down the print scheduler must reap the python supervisor and,
# through it, the private cupsd child before the case directory is removed —
# otherwise cupsd is still writing its spool while rm walks the tree.
# `wait` after an intentional TERM reports the death we asked for, so its
# status is not an error to propagate; the termination itself is what matters.
# Returns nonzero when the supervisor did not finish cleanly: a nonzero exit
# of the supervisor itself means the private queue died unexpectedly mid-test
# and the print evidence is not trustworthy, and a supervisor still alive past
# the bounded watch means the directory cleanup would race cupsd writes.
stop_scheduler() {
    [[ -n ${scheduler_pid:-} ]] || return 0
    local rc=0
    if kill -0 "$scheduler_pid" 2>/dev/null; then
        kill "$scheduler_pid" 2>/dev/null
    fi
    # Reap before returning, so the case directory is removed only after cupsd
    # finished writing. In a normal exit `wait` blocks until the supervisor is
    # gone; while the shell itself is dying of a signal it may return early, so
    # a bounded reactive watch covers the gap. The watch ends as soon as the
    # process is gone or a zombie (zombies still answer kill -0), never after a
    # fixed delay.
    wait "$scheduler_pid" 2>/dev/null || rc=$?
    for _ in $(seq 1 200); do
        stat=$(cat "/proc/$scheduler_pid/stat" 2>/dev/null) || break
        rest=${stat##*) }
        [[ ${rest:0:1} == Z ]] && break
        sleep 0.05
    done
    if stat=$(cat "/proc/$scheduler_pid/stat" 2>/dev/null); then
        rest=${stat##*) }
        [[ ${rest:0:1} != Z ]] && rc=1
    fi
    scheduler_pid=
    return $rc
}
trap 'npp_isolate_end; stop_scheduler || true; rm -rf -- "$case_dir"' EXIT
. "$preview/tests/desktop-isolation.sh"
# binary-clipboard proves the cross-process X11 clipboard on the private Xvfb
# the supervisor then owns; every other probe is offscreen.
isolation_mode=offscreen
if [[ $probe == binary-clipboard ]] && command -v Xvfb >/dev/null; then
    isolation_mode=x11
fi
npp_isolate_begin "$case_dir" "$isolation_mode"
export TMPDIR="$case_dir"
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=generic
unset NPP_PREVIEW_SNAPSHOT
probe_flags=()
if [[ $probe == run || $probe == document-list || $probe == windows-dialog || $probe == window-order-session || $probe == file-status || $probe == monitoring || $probe == new-document || $probe == hash-tools || $probe == about-tools || $probe == search-extras || $probe == macros || $probe == document-map || $probe == function-list || $probe == character-panel || $probe == user-defined-languages || $probe == shortcut-mapper ]]; then
    pkg-config --cflags --libs Qt6Test > "$case_dir/qt-test.flags"
    probe_flags+=("@$case_dir/qt-test.flags")
fi
if [[ $probe == print ]]; then
    pkg-config --cflags --libs Qt6PrintSupport > "$case_dir/qt-print.flags"
    probe_flags+=("@$case_dir/qt-print.flags")
fi
c++ -std=c++17 -fPIC -shared -Wall -Wextra -DSCINTILLA_QT=1 \
    -I"$repo/scintilla/qt/ScintillaEditBase" -I"$repo/scintilla/include" -I"$repo/scintilla/src" -I"$repo/lexilla/include" -I"$repo/lexilla/lexlib" \
    -I"$repo/PowerEditor/src" -I"$preview" -I"$preview/work" "$preview/tests/$probe.cpp" "@$preview/work/qt-widgets.flags" "${probe_flags[@]}" -o "$case_dir/test.so"
cd -- "$case_dir"
printf '\xFF\xFE\x2F\x04\x3C\xD8\x0D\xDF\x0D\x00\x0A\x00' > unicode.txt
touch second.txt
# ld.so treats spaces in LD_PRELOAD as separators even when the shell quotes the path.
probe_env=(env LD_LIBRARY_PATH="$case_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD=test.so)
if [[ $probe == function-list ]]; then
    # Behavioural fixtures: two syntax families, Unicode identifiers, false
    # declarations inside comments and strings.
    cat > "классы.cpp" <<'CPPX'
#include <cstdio>
// class Fake { void notReal(); }
/* int ghostFunc() { return 0; } */
class Метео {
public:
	void измерить() { }
	int температура() const { return 1; }
};
struct Station {
	void read() { }
	void читать() { }
};
class Ελληνικά {
public:
	void μέτρο() { }
};
class  {
public:
	void () { }
};
static void helper() { }
int main() { return 0; }
const char *s = "void inString() { }";
CPPX
    cat > "датчики.py" <<'PYX'
# комментарий с ложным def призрак():
class Датчик:
	def измерить(self):
		return 1
	def имя(self):
		return "датчик"

def читать(путь):
	return open(путь)

def alpha():
	pass
PYX
    printf 'plain text without any parser association\n' > plain.txt
    # A large python document: thousands of functions, proves no crash and a
    # bounded parse time.
    python3 - <<'PYFIX'
with open("большой.py", "w", encoding="utf-8") as out:
    for i in range(4000):
        out.write(f"def функция_{i:04}(аргумент):\n    return аргумент + {i}\n\n")
PYFIX
    for language in english russian; do
        timeout 30s "${probe_env[@]}" PREVIEW_FL_STAGE=behave NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview" -multiInst -nosession "классы.cpp" "датчики.py" plain.txt
    done
    timeout 40s "${probe_env[@]}" PREVIEW_FL_STAGE=big NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" -multiInst -nosession "большой.py"

    # The original command-line language route: getLangIDFromStr resolves the
    # hidden embedded-JavaScript name "javascript" before the standalone
    # javascript.js row, and the Function List then sees all 18 fixture
    # entries. The extension-detection route of an adjacent .js file remains
    # covered by the same real executable and visible tree comparison.
    mkdir -p jscli
    cp -- "$repo/PowerEditor/Test/FunctionList/javascript/unitTest" jscli/unitTest
    cp -- "$repo/PowerEditor/Test/FunctionList/javascript/unitTest" jscli/unitTest.js
    cp -- "$repo/PowerEditor/Test/FunctionList/javascript/unitTest.expected.result" jscli/expected-cli.json
    python3 - <<'JSEXPECTED'
import json
from pathlib import Path
expected = json.loads(Path("jscli/expected-cli.json").read_text(encoding="utf-8-sig"))
expected["root"] = "unitTest.js"
Path("jscli/expected-extension.json").write_text(json.dumps(expected, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
JSEXPECTED
    timeout 30s "${probe_env[@]}" PREVIEW_FL_STAGE=cli-javascript PREVIEW_FL_ROUTE=cli \
        PREVIEW_FL_EXPECTED=jscli/expected-cli.json NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" -nosession -ljavascript jscli/unitTest
    timeout 30s "${probe_env[@]}" PREVIEW_FL_STAGE=cli-javascript PREVIEW_FL_ROUTE=extension \
        PREVIEW_FL_EXPECTED=jscli/expected-extension.json NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" -nosession jscli/unitTest.js

    # The user profile functionList directory wins over the installed rules
    # for its language; every other language keeps the installed definition.
    ovrcfg="$case_dir/ovrcfg"
    user_rules="$ovrcfg/notepad-plus-plus/functionList"
    mkdir -m 700 -p "$user_rules"
    cat > "$user_rules/python.xml" <<'OVRX'
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus>
	<functionList>
		<parser displayName="Python" id="python_syntax" commentExpr="">
			<function mainExpr="^##\x20\K[^\r\n]+">
				<functionName>
					<nameExpr expr=".*" />
				</functionName>
			</function>
		</parser>
	</functionList>
</NotepadPlus>
OVRX
    printf '## MARKER-CUSTOM-RULE\ndef alpha():\n    pass\n' > "замена.py"
    printf 'int installedAlpha() { return 0; }\n' > "установленный.cpp"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$ovrcfg" PREVIEW_FL_STAGE=override NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" -nosession "замена.py" "установленный.cpp"

    # Layout boundary of the original in ordinary and temporary windows.
    cfg="$case_dir/flcfg"
    mkdir -m 700 -p "$cfg"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_FL_STAGE=layout NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" "классы.cpp"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_FL_STAGE=layout PREVIEW_FL_EXPECT_VISIBLE=1 NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_FL_STAGE=nosession-off NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" -nosession
    for language in english russian; do
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_FL_STAGE=layout PREVIEW_FL_EXPECT_VISIBLE=1 PREVIEW_FL_SET_KEEP=1 NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview"
    done
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_FL_STAGE=nosession-on NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" -nosession

    # Upstream fixture coverage: every language directory of
    # PowerEditor/Test/FunctionList with a unitTest pair is parsed through the
    # shipped definitions and the visible tree compared with the expected JSON.
    covered=0
    skipped=""
    for dir in "$repo/PowerEditor/Test/FunctionList"/*/; do
        name=$(basename -- "$dir")
        [[ $name == udl-* ]] && { skipped="$skipped $name(udl)"; continue; }
        [[ -f "$dir/unitTest" && -f "$dir/unitTest.expected.result" ]] || continue
        cov="$case_dir/cov-$name"
        mkdir -p "$cov"
        # The upstream harness generates the expected results from the CRLF
        # checkout of a Windows working copy; feeding the parser the same EOL
        # shape keeps zone-boundary artifacts (bash) and multi-line captures
        # (sql) byte-faithful to the reference environment.
        python3 -c "import sys; data = open(sys.argv[1], 'rb').read().replace(b'\r\n', b'\n'); open(sys.argv[2], 'wb').write(data.replace(b'\n', b'\r\n'))" "$dir/unitTest" "$cov/unitTest"
        cp -- "$dir/unitTest.expected.result" "$cov/expected.json"
        # The embedded-javascript directory exercises the parser association
        # the original reaches through the L_JS_EMBEDDED remap; the menu
        # language carrying it is the standalone javascript.js.
        langname="$name"
        [[ $name == javascript ]] && langname="javascript.js"
        if timeout 30s "${probe_env[@]}" PREVIEW_FL_STAGE=coverage PREVIEW_FL_LANG_NAME="$langname" \
            PREVIEW_FL_EXPECTED="$cov/expected.json" NPP_UI_LANGUAGE=english \
            "$preview/work/npp-linux-preview" -nosession "$cov/unitTest" > "$cov/out.log" 2>&1; then
            covered=$((covered + 1))
        else
            echo "COVERAGE-FAIL $name" >&2
            cat "$cov/out.log" >&2
            exit 1
        fi
    done
    # Byte-exact EOL sensitivity of the original Windows editor, confirmed by
    # its own export: the LF checkout of bash/unitTest produces six functions
    # and omits setenv, while the CRLF form above produces the seven entries
    # of the checked-in expected JSON. This is an original-engine boundary,
    # not a port normalization: compare the LF bytes against the independent
    # LF result as strictly as every other fixture.
    lf="$case_dir/cov-bash-lf"
    mkdir -p "$lf"
    cp -- "$repo/PowerEditor/Test/FunctionList/bash/unitTest" "$lf/unitTest"
    python3 - <<'LFEXPECTED' "$repo/PowerEditor/Test/FunctionList/bash/unitTest.expected.result" "$lf/expected.json"
import json, sys
from pathlib import Path
expected = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8-sig"))
expected["leaves"].remove("setenv")
Path(sys.argv[2]).write_text(json.dumps(expected, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
LFEXPECTED
    timeout 30s "${probe_env[@]}" PREVIEW_FL_STAGE=coverage PREVIEW_FL_LANG_NAME=bash \
        PREVIEW_FL_EXPECTED="$lf/expected.json" NPP_UI_LANGUAGE=english \
        "$preview/work/npp-linux-preview" -nosession "$lf/unitTest" > "$lf/out.log" 2>&1 || {
            echo "COVERAGE-FAIL bash-lf" >&2
            cat "$lf/out.log" >&2
            exit 1
        }
    echo "PASS coverage bash LF original boundary"
    echo "PASS coverage languages: $covered${skipped:+ skipped:$skipped}"
    exit 0
fi

if [[ $probe == document-map ]]; then
    python3 - <<'FIXTURE'
from pathlib import Path
for title, seed in [("Первый.txt", 3), ("Второй.txt", 11)]:
    lines = [("line " + str(i) + " " + ("mn" if i < 100 else "+") * (1 + (i * seed) % 58)) for i in range(560)]
    lines[115] += "\0with tail"
    Path(title).write_bytes(b"\xef\xbb\xbf" + "\r\n".join(lines).encode())
    Path("код.cpp").write_bytes(
        "// комментарий образца\n"
        "class Образец {\n"
        "public:\n"
        "\tint поле = 42;\n"
        "\tvoid метод() {\n"
        "\t\tif (поле) {\n"
        "\t\t\tполе = 7;\n"
        "\t\t}\n"
        "\t}\n"
        "\tconst char *текст = \"строка\";\n"
        "};\n".encode())
# Long lines that wrap into several sublines at ordinary editor widths; the
# wrap divergence between the editor and the miniature is what the document
# map navigation must survive. One more file is a single huge logical line.
wrap_lines = []
for i in range(900):
    wrap_lines.append("line-%04d " % i + "wrapping-words-fill-the-visual-line-with-more-text-" * 8 + " tail-%04d" % i)
Path("перенос.txt").write_bytes("\n".join(wrap_lines).encode() + b"\n")
Path("одна-строка.txt").write_bytes(("single-logical-line-segment-" * 1100).encode())
FIXTURE
    for clone in no yes; do
        for language in english russian; do
            timeout 30s "${probe_env[@]}" PREVIEW_MAP_STAGE=operate PREVIEW_MAP_CLONE="$clone" NPP_UI_LANGUAGE="$language" \
                "$preview/work/npp-linux-preview" -multiInst -nosession "Первый.txt" "Второй.txt" "код.cpp" "перенос.txt" "одна-строка.txt"
        done
    done
    # The docking boundary of the original on ordinary and temporary windows,
    # each chain in its own profile: ordinary open/verify, temporary with
    # keep off, ordinary again (layout preserved), keep on, temporary again;
    # plus the fresh-profile chain whose first-ever run is the temporary one.
    for language in english russian; do
        cfg="$case_dir/mapcfg-$language"
        mkdir -m 700 -p "$cfg"
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_MAP_STAGE=layoutopen NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview" "Первый.txt"
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_MAP_STAGE=layoutverify NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview"
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_MAP_STAGE=tempoff NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview" -nosession
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_MAP_STAGE=layoutverify PREVIEW_MAP_SET_KEEP=1 NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview"
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$cfg" PREVIEW_MAP_STAGE=tempon NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview" -nosession
        fresh="$case_dir/mapfresh-$language"
        mkdir -m 700 -p "$fresh"
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$fresh" PREVIEW_MAP_STAGE=freshtemp NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview" -nosession
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$fresh" PREVIEW_MAP_STAGE=layoutverify NPP_UI_LANGUAGE="$language" \
            "$preview/work/npp-linux-preview"
    done
    exit 0
fi
if [[ $probe == window-order-session ]]; then
    mkdir -p notepad-plus-plus
    printf '[Backup]\nIntervalSeconds=1\n' > notepad-plus-plus/linux-preview.ini
    touch -d '@1700000000.123456800' second.txt
    touch -d '@1700000000.123456700' unicode.txt
    timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE=english "$preview/work/npp-linux-preview" second.txt unicode.txt
    timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE=english PREVIEW_TEST_RESTART=1 "$preview/work/npp-linux-preview"
    exit 0
fi
if [[ $probe == dock-layout ]]; then
    for stage in save isolated keep-document keep-clipboard restore closed; do
        args=()
        case $stage in isolated|keep-document) args=(-nosession) ;; esac
        timeout 30s "${probe_env[@]}" PREVIEW_DOCK_STAGE="$stage" NPP_UI_LANGUAGE=english \
            "$preview/work/npp-linux-preview" "${args[@]}"
    done
    exit 0
fi
if [[ $probe == platform-language ]]; then
    mkdir -p -m 700 home
    # The KDE platformtheme probe keeps its own per-probe profile home and
    # desktop identity; the private runtime, bus and scrubbed session come
    # from the shared isolation — short enough for every socket already.
    export XDG_CACHE_HOME="$case_dir/home/.cache" XDG_DATA_HOME="$case_dir/home/.local/share" XDG_STATE_HOME="$case_dir/home/.local/state"
    export XDG_CURRENT_DESKTOP=KDE QT_QPA_PLATFORMTHEME=kde GVFS_DISABLE_FUSE=1
    for language in english russian; do
        desktop=ru_RU
        [[ $language == english ]] || desktop=en_US
        timeout 20s env HOME="$case_dir/home" "${probe_env[@]}" LC_ALL="$desktop.UTF-8" LANGUAGE="$desktop" \
            NPP_UI_LANGUAGE="$language" "$preview/work/npp-linux-preview" -nosession second.txt
    done
    exit 0
fi
if [[ $probe == new-document ]]; then
    for language in english russian german; do
        export NPP_UI_LANGUAGE="$language" XDG_CONFIG_HOME="$case_dir/$language"
        mkdir -m 700 "$XDG_CONFIG_HOME"
        for stage in setup restart; do
            timeout 30s "${probe_env[@]}" LC_ALL=C.UTF-8 PREVIEW_NEW_DOCUMENT_STAGE="$stage" "$preview/work/npp-linux-preview" -nosession
        done
    done
    if [[ $(LC_ALL=ru_RU.cp1251 locale charmap 2>/dev/null) == CP1251 ]]; then
        mkdir -m 700 "$case_dir/ansi"
        timeout 30s "${probe_env[@]}" LC_ALL=ru_RU.cp1251 NPP_UI_LANGUAGE=russian XDG_CONFIG_HOME="$case_dir/ansi" \
            PREVIEW_NEW_DOCUMENT_STAGE=ansi "$preview/work/npp-linux-preview" -nosession
    fi
    exit 0
fi
if [[ $probe == preferences-language || $probe == file-language || $probe == editor-context || $probe == document-list || $probe == windows-dialog || $probe == clipboard-history || $probe == encodings || $probe == file-status || $probe == monitoring ]]; then
    languages=(english russian)
    if [[ $probe == preferences-language ]]; then
        languages+=(german welsh)
    fi
    for index in "${!languages[@]}"; do
        timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE="${languages[index]}" PREVIEW_FILE_DETECTION_STAGE="$((index + 1))" \
            "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt
    done
    if [[ $probe == encodings && $(LC_ALL=ru_RU.cp1251 locale charmap 2>/dev/null) == CP1251 ]]; then
        timeout 30s "${probe_env[@]}" LC_ALL=ru_RU.cp1251 NPP_UI_LANGUAGE=russian PREVIEW_TEST_SYSTEM_ANSI=1 \
            "$preview/work/npp-linux-preview" -nosession second.txt
    fi
    exit 0
fi
if [[ $probe == ui-language ]]; then
    unset NPP_UI_LANGUAGE LANGUAGE
    for expected in german russian welsh arabic english; do
        case $expected in
            german) choice=russian ;;
            russian) choice=welsh ;;
            welsh) choice=arabic ;;
            arabic) choice="" ;;  # Restore the system language, then launch with an English locale.
            english) choice=english ;;
        esac
        locale_name=de_DE.UTF-8
        [[ $expected != english ]] || locale_name=en_US.UTF-8
        timeout 30s "${probe_env[@]}" LC_ALL="$locale_name" PREVIEW_EXPECT_LANGUAGE="$expected" \
            PREVIEW_SELECT_LANGUAGE="$choice" "$preview/work/npp-linux-preview" -nosession --demo
    done
    exit 0
fi
export NPP_UI_LANGUAGE=${NPP_UI_LANGUAGE:-russian}
if [[ $probe == autocompletion ]]; then
    mkdir -p "пути автодополнения/подкаталог"
    printf 'x' > "пути автодополнения/файл с пробелом.txt"
    printf 'x' > "пути автодополнения/подкаталог/внутри.txt"
    mkdir -p "Зона набора" "abs зона"
    printf 'x' > "Зона набора/фигура.dat"
    printf 'x' > "Зона набора/фигура2.dat"
    printf 'x' > "abs зона/фигура.dat"
    printf 'x' > "abs зона/фигура2.dat"
    printf '\x09\xee\xef\x09\xfa\x40\x0d\x0a' > cp932ac.txt
    first=1
    for run in "${NPP_UI_LANGUAGE:-russian}" english; do
        restart_env=()
        [[ $first == 1 ]] || restart_env=(PREVIEW_AC_RESTART=1)
        timeout 120s "${probe_env[@]}" "${restart_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932ac.txt
        first=0
    done
    exit 0
fi
if [[ $probe == multiselect ]]; then
    printf '\x09\xee\xef\x09\xfa\x40\x0d\x0a' > cp932ms.txt
    for run in "${NPP_UI_LANGUAGE:-russian}" english; do
        timeout 60s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932ms.txt
    done
    exit 0
fi
if [[ $probe == binary-refusal ]]; then
    printf '\xef\xbb\xbfvalid start\n' > bomdoc.txt
    for run in "${NPP_UI_LANGUAGE:-russian}" english; do
        printf '\xef\xbb\xbfvalid start\n' > bomdoc.txt
        rm -rf "cfg-$run" && mkdir -p "cfg-$run/notepad-plus-plus"
        printf '[Backup]\nIntervalSeconds=1\n' > "cfg-$run/notepad-plus-plus/linux-preview.ini"
        # Stage 1 hard-exits simulating a crash after the refusal proofs.
        timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/cfg-$run" NPP_UI_LANGUAGE="$run"             "$preview/work/npp-linux-preview" bomdoc.txt
        timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/cfg-$run" NPP_UI_LANGUAGE="$run" PREVIEW_REFUSAL_RESTART=1             "$preview/work/npp-linux-preview"
    done
    exit 0
fi
if [[ $probe == edit-extras ]]; then
    printf 'keep ab cd tail\n' > cp1251red.txt
    printf 'keep ab cd tail\n' > cp932red.txt
    printf 'keep ab cd tail\n' > big5red.txt
    for run in "${NPP_UI_LANGUAGE:-russian}" english; do
        printf 'keep ab cd tail\n' > cp1251red.txt
        printf 'keep ab cd tail\n' > cp932red.txt
        printf 'keep ab cd tail\n' > big5red.txt
        timeout 90s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp1251red.txt cp932red.txt big5red.txt
    done
    exit 0
fi
if [[ $probe == binary-clipboard ]]; then
    printf '\x09\xee\xef\x09\xfa\x40\x0d\x0a' > cp932bc.txt
    if [[ -n ${DISPLAY:-} ]]; then
        # The display belongs to the isolation supervisor: nonzero, proven
        # from the server's own displayfd before any client runs, reaped
        # with the supervisor. DISPLAY arrived through the environment
        # fragment already — this phase only flips the platform to xcb.
        # First pass: offscreen in-process semantics in both languages.
        for run in "${NPP_UI_LANGUAGE:-russian}" english; do
            timeout 60s env -u DISPLAY "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932bc.txt
        done
        # Cross-process proof on the real X11 clipboard: writer then reader.
        export QT_QPA_PLATFORM=xcb
        # Writer stays alive in the background holding the X11 selection.
        NPP_BINCLIP_WRITE=1 timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE=english "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932bc.txt &
        writer_pid=$!
        sleep 8
        timeout 60s "${probe_env[@]}" NPP_BINCLIP_READ=1 NPP_UI_LANGUAGE=english "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932bc.txt
        kill "$writer_pid" 2>/dev/null || true
        wait "$writer_pid" 2>/dev/null || true
    else
        for run in "${NPP_UI_LANGUAGE:-russian}" english; do
            timeout 60s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932bc.txt
        done
        echo "SKIP cross-process clipboard (Xvfb unavailable)"
    fi
    exit 0
fi
if [[ $probe == comments ]]; then
    for run in "$NPP_UI_LANGUAGE" english; do
        printf '\x09\xee\xef\x09\xfa\x40\x0d\x0a' > cp932c.txt
        printf '\x09\xa2\xa4\x09\xf9\xf9\x0d\x0a' > cp950c.txt
        printf '  #cS word #Ce\r\n' > a.au3
        timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932c.txt cp950c.txt a.au3
    done
    exit 0
fi
if [[ $probe == print ]]; then
    # The isolated profile has no cups server, so the print dialog offers only
    # Qt devices; printing is redirected into private pdf files by the probe.
    # When NPP_PRINT_TEST_CUPSD points at a test cupsd binary, a private
    # scheduler with a capturing backend is started and Print Now is validated
    # physically through the real cups transport — never any system queue.
    scheduler_pid=
    capture_env=()
    if [[ -n ${NPP_PRINT_TEST_CUPSD:-} && -x ${NPP_PRINT_TEST_CUPSD:-} ]]; then
        python3 "$preview/tests/print-scheduler.py" "$case_dir/scheduler" > "$case_dir/scheduler.sock" &
        scheduler_pid=$!
        for _ in $(seq 1 80); do [[ -s $case_dir/scheduler.sock ]] && break; sleep 0.1; done
        cups_sock=$(head -1 "$case_dir/scheduler.sock")
        if [[ -z $cups_sock ]]; then
            echo "FAIL private cups scheduler did not start" >&2
            stop_scheduler
            exit 1
        fi
        capture_env=(CUPS_SERVER="$cups_sock" PREVIEW_PRINT_CAPTURE="$case_dir/scheduler/received.prn")
    fi
    for run in "$NPP_UI_LANGUAGE" english; do
        # Two passes per language: the second proves the page layout survives a restart.
        for pass in first restart; do
            restart_env=()
            [[ $pass == restart ]] && restart_env=(PREVIEW_PRINT_RESTART=1)
            timeout 300s env "${capture_env[@]}" "${restart_env[@]}" LD_LIBRARY_PATH="$case_dir" LD_PRELOAD=test.so                 NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt || {
                stop_scheduler; exit 1; }
        done
    done
    stop_scheduler || {
        echo "FAIL private cups scheduler did not terminate cleanly" >&2; exit 1; }
    exit 0
fi
if [[ $probe == hash-tools ]]; then
    for run in "$NPP_UI_LANGUAGE" english; do
        python3 -c "
import sys
sys.stdout.buffer.write(bytes(range(256)) + b'\x00TAIL-AFTER-NUL\xff\xfe' + bytes(range(256)) * 3)" > 'hash binary.bin'
        printf 'spaces in name content\x00\x01\x02tail' > 'name with spaces.txt'
        timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt
    done
    exit 0
fi
if [[ $probe == about-tools ]]; then
    # Headless regressions: --help/--version answer before Qt and its platform
    # plugin exist, so a terminal without any display must not abort.
    for args in --help --version; do
        env -u DISPLAY -u WAYLAND_DISPLAY -u QT_QPA_PLATFORM timeout 15s "$preview/work/npp-linux-preview" "$args" > "headless-$args.out" || {
            echo "FAIL headless $args" >&2; exit 1; }
    done
    cmp --silent "headless---help.out" "$preview/help-text.txt" || { echo "FAIL --help differs from canonical help-text.txt" >&2; exit 1; }
    grep -q '^Notepad++ Linux preview ' "headless---version.out" || { echo "FAIL --version format" >&2; exit 1; }
    # A file literally called --help after the separator opens as a document:
    # the process keeps running the GUI instead of printing and exiting.
    touch -- ./--help
    if env -u DISPLAY -u WAYLAND_DISPLAY timeout 15s "$preview/work/npp-linux-preview" -nosession -- --help < /dev/null > /dev/null 2>&1; then
        echo "FAIL file named --help after the separator did not open as a document" >&2; exit 1
    fi
    for run in "$NPP_UI_LANGUAGE" english; do
        timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt
    done
    exit 0
fi
if [[ $probe == run ]]; then
    # The receiver is the only payload the feature ever executes: a private
    # test binary in a directory with spaces and Cyrillic, recording argv as
    # delivered. No network, shell scripts or system services are involved.
    mkdir -p "probe bin"
    c++ -std=c++17 -O2 -Wall -Wextra "$preview/tests/run-receiver.cpp" -o "probe bin/receiver"
    cp -- "probe bin/receiver" before
    mkdir -p "документы probe"
    printf 'hello \xd0\xbc\xd0\xb8\xd1\x80 testword\n' > "документы probe/файл тест.txt"
    printf 'multi\n' > "документы probe/архив тест.tar.GZ"
    export NPP_RUN_RECEIVER="$case_dir/probe bin/receiver" RECEIVER_OUT="$case_dir/receiver.out" RECEIVER_LOG="$case_dir/receiver.log"
    export NPP_RUN_DOC="$case_dir/документы probe/файл тест.txt"
    export NPP_RUN_DOC2="$case_dir/документы probe/архив тест.tar.GZ"
    for run in english russian; do
        rm -rf "runprof-$run" && mkdir -p "runprof-$run/notepad-plus-plus"
        for stage in main restart; do
            echo "run-harness: starting $run/$stage"
            timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-$run" NPP_UI_LANGUAGE="$run" \
                PREVIEW_RUN_STAGE="$stage" "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt" "документы probe/архив тест.tar.GZ"
            echo "run-harness: finished $run/$stage rc=$?"
        done
    done
    # Foreign profile: a hand-written shortcuts.xml with foreign sections and a
    # user command the instance never confirmed.
    rm -rf runprof-foreign && mkdir -p runprof-foreign/notepad-plus-plus
    cat > runprof-foreign/notepad-plus-plus/shortcuts.xml <<EOFXML
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus>
	<Macros>
		<Macro name="ForeignMacro" Ctrl="no" Alt="no" Shift="no" Key="0">
			<Action type="1" message="2170" wParam="0" lParam="0" s="z" />
		</Macro>
	</Macros>
	<UnknownSection keep="yes"><inner /></UnknownSection>
	<UserDefinedCommands>
		<Command name="Foreign Cmd" Ctrl="no" Alt="yes" Shift="yes" Key="71" customColour="синий">"$NPP_RUN_RECEIVER" foreign</Command>
	</UserDefinedCommands>
</NotepadPlus>
EOFXML
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-foreign" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=foreign "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # Corrupted file: never overwritten, commands never load.
    rm -rf runprof-corrupt && mkdir -p runprof-corrupt/notepad-plus-plus
    printf '<<< broken xml not a document' > runprof-corrupt/notepad-plus-plus/shortcuts.xml
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-corrupt" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=corrupt "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # Concurrent modification is never clobbered; peer-instance saves merge.
    rm -rf runprof-concurrent && mkdir -p runprof-concurrent/notepad-plus-plus
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-concurrent" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=concurrent "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # Valid XML with a foreign root element: never replaced.
    rm -rf runprof-wrongroot && mkdir -p runprof-wrongroot/notepad-plus-plus
    cat > runprof-wrongroot/notepad-plus-plus/shortcuts.xml <<'EOFROOT'
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlusPlus>
	<UserDefinedCommands>
		<Command name="Anywhere" Ctrl="no" Alt="no" Shift="no" Key="0">"ignore" x</Command>
	</UserDefinedCommands>
</NotepadPlusPlus>
EOFROOT
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-wrongroot" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=wrongroot "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # A correct but never confirmed file: listed, blocked, then validated.
    rm -rf runprof-unreviewed && mkdir -p runprof-unreviewed/notepad-plus-plus
    cat > runprof-unreviewed/notepad-plus-plus/shortcuts.xml <<EOFUNREV
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus>
	<UserDefinedCommands>
		<Command name="Legacy Cmd" Ctrl="no" Alt="yes" Shift="no" Key="76" customColour="синий">"$NPP_RUN_RECEIVER" legacy</Command>
	</UserDefinedCommands>
</NotepadPlus>
EOFUNREV
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-unreviewed" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=unreviewed "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # The file appears while the save dialog is open: never overwritten.
    rm -rf runprof-latecreate && mkdir -p runprof-latecreate/notepad-plus-plus
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-latecreate" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=latecreate "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # The ordinary case: a pre-confirmed file gains exactly one node.
    rm -rf runprof-regular && mkdir -p runprof-regular/notepad-plus-plus
    cat > runprof-regular/notepad-plus-plus/shortcuts.xml <<EOFREG
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus>
	<Macros>
		<Macro name="ForeignMacro" Ctrl="no" Alt="no" Shift="no" Key="0">
			<Action type="1" message="2170" wParam="0" lParam="0" s="z" />
		</Macro>
	</Macros>
	<UserDefinedCommands>
		<!-- user review comment -->
		<Command name="Trusted Cmd" Ctrl="yes" Alt="no" Shift="no" Key="84" customColour="синий">"$NPP_RUN_RECEIVER" trusted</Command>
	</UserDefinedCommands>
</NotepadPlus>
EOFREG
    hash=$(sha256sum runprof-regular/notepad-plus-plus/shortcuts.xml | cut -d' ' -f1)
    printf '[run]\nshortcutsTrustedHash=%s\n' "$hash" > runprof-regular/notepad-plus-plus/linux-preview.ini
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-regular" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=regular "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # Two real instances of one profile saving through their own dialogs.
    rm -rf runprof-pair && mkdir -p runprof-pair/notepad-plus-plus
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-pair" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=pair-a "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt" &
    pair_a=$!
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-pair" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=pair-b "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt" &
    pair_b=$!
    rc_a=0; rc_b=0
    wait "$pair_a" || rc_a=$?
    wait "$pair_b" || rc_b=$?
    echo "run-harness: pair instances rc=$rc_a/$rc_b"
    [[ $rc_a == 0 && $rc_b == 0 ]] || { echo "FAIL pair instances rc=$rc_a/$rc_b" >&2; exit 1; }
    # UTF-16 shortcuts.xml with BOM, cyrillic, macro, comment and foreign
    # whitespace: the saved file must stay consistently encoded.
    rm -rf runprof-utfxml && mkdir -p runprof-utfxml/notepad-plus-plus
    NPP_RUN_RECEIVER="$NPP_RUN_RECEIVER" python3 - <<'EOFUTF'
import os
receiver = os.environ["NPP_RUN_RECEIVER"]
xml = """<?xml version="1.0" encoding="UTF-16" ?>
<NotepadPlus>
	<Macros>
		<Macro name="МакросКириллица" Ctrl="no" Alt="no" Shift="no" Key="0">
			<Action type="1" message="2170" wParam="0" lParam="0" s="я" />
		</Macro>
	</Macros>
	<!-- заметка пользователя -->
	<UnknownSection keep="yes">  <inner/>  </UnknownSection>
	<UserDefinedCommands>
		<Command name="Старая команда" Ctrl="no" Alt="yes" Shift="no" Key="83" customColour="синий">"%s" старое</Command>
	</UserDefinedCommands>
</NotepadPlus>
""" % receiver
data = b"\xff\xfe" + xml.encode("utf-16-le")
open("runprof-utfxml/notepad-plus-plus/shortcuts.xml", "wb").write(data)
import hashlib
digest = hashlib.sha256(data).hexdigest()
open("runprof-utfxml/notepad-plus-plus/linux-preview.ini", "w").write("[run]\nshortcutsTrustedHash=%s\n" % digest)
EOFUTF
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-utfxml" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=utfxml "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    # Independent verification with python's expat: the file parses whole.
    python3 -c "
import xml.dom.minidom
with open('runprof-utfxml/notepad-plus-plus/shortcuts.xml','rb') as f: data=f.read()
doc=xml.dom.minidom.parseString(data)
names=[n.getAttribute('name') for n in doc.getElementsByTagName('Command')]
assert any('Команда сохранена' in n for n in names), names
assert any('Старая команда' in n for n in names), names
macros=[n.getAttribute('name') for n in doc.getElementsByTagName('Macro')]
assert any('МакросКириллица' in m for m in macros), macros
print('PASS run utf16 independent expat parse')
"
    # Confirmed replacement racing an open save dialog: only the intended
    # command joins; execution binds the confirmed version.
    rm -rf runprof-reviewedreplace && mkdir -p runprof-reviewedreplace/notepad-plus-plus
    NPP_RUN_RECEIVER="$NPP_RUN_RECEIVER" python3 - <<'EOFRR'
import os, hashlib
receiver = os.environ["NPP_RUN_RECEIVER"]
xml = """<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus>
	<UserDefinedCommands>
		<Command name="существующая" Ctrl="no" Alt="no" Shift="no" Key="0">"%s" stalearg</Command>
	</UserDefinedCommands>
</NotepadPlus>
""" % receiver
data = xml.encode("utf-8")
open("runprof-reviewedreplace/notepad-plus-plus/shortcuts.xml", "wb").write(data)
digest = hashlib.sha256(data).hexdigest()
open("runprof-reviewedreplace/notepad-plus-plus/linux-preview.ini", "w").write("[run]\nshortcutsTrustedHash=%s\n" % digest)
EOFRR
    timeout 90s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/runprof-reviewedreplace" NPP_UI_LANGUAGE=english \
        PREVIEW_RUN_STAGE=reviewedreplace "$preview/work/npp-linux-preview" -nosession "документы probe/файл тест.txt"
    exit 0
fi
if [[ $probe == blank-operations ]]; then
    for run in "$NPP_UI_LANGUAGE" english; do
        printf '\x09\xee\xef\x09\xfa\x40\x09\x0d\x0a' > cp932.txt
        printf '\x09\xa2\xa4\x09\xf9\xf9\x09\x0d\x0a' > cp950.txt
        timeout 30s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt cp932.txt cp950.txt
    done
    exit 0
fi
if [[ $probe == user-defined-languages ]]; then
    cfg="$case_dir/udlcfg/notepad-plus-plus"
    mkdir -m 700 -p "$cfg/functionList" "$cfg/userDefineLangs"
    cat > "$cfg/userDefineLangs/regexGlobalTest.xml" <<'UDLX'
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus><UserLang name="regexGlobalTest" ext="rgt" udlVersion="2.1"><Settings><Global caseIgnored="no" allowFoldOfComments="no" foldCompact="no" forcePureLC="0" decimalSeparator="0" /><Prefix Keywords1="no" Keywords2="no" Keywords3="no" Keywords4="no" Keywords5="no" Keywords6="no" Keywords7="no" Keywords8="no" /></Settings><KeywordLists><Keywords name="Comments">00// 01 02 03/* 04*/</Keywords><Keywords name="Numbers, prefix1"></Keywords><Keywords name="Numbers, prefix2"></Keywords><Keywords name="Numbers, extras1"></Keywords><Keywords name="Numbers, extras2"></Keywords><Keywords name="Numbers, suffix1"></Keywords><Keywords name="Numbers, suffix2"></Keywords><Keywords name="Numbers, range"></Keywords><Keywords name="Operators1"></Keywords><Keywords name="Operators2"></Keywords><Keywords name="Folders in code1, open"></Keywords><Keywords name="Folders in code1, middle"></Keywords><Keywords name="Folders in code1, close"></Keywords><Keywords name="Folders in code2, open"></Keywords><Keywords name="Folders in code2, middle"></Keywords><Keywords name="Folders in code2, close"></Keywords><Keywords name="Folders in comment, open"></Keywords><Keywords name="Folders in comment, middle"></Keywords><Keywords name="Folders in comment, close"></Keywords><Keywords name="Keywords1">alpha beta</Keywords><Keywords name="Keywords2"></Keywords><Keywords name="Keywords3"></Keywords><Keywords name="Keywords4"></Keywords><Keywords name="Keywords5"></Keywords><Keywords name="Keywords6"></Keywords><Keywords name="Keywords7"></Keywords><Keywords name="Keywords8"></Keywords><Keywords name="Delimiters">00( 01 02) 03 04 05 06 07 08 09 10 11 12 13 14 15 16 17 18 19 20 21 22 23</Keywords></KeywordLists><Styles><WordsStyle name="DEFAULT" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="COMMENTS" fgColor="008000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="LINE COMMENTS" fgColor="008000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="NUMBERS" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="KEYWORDS1" fgColor="FF0000" bgColor="FFFFFF" fontStyle="1" nesting="0" /><WordsStyle name="KEYWORDS2" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="KEYWORDS3" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="KEYWORDS4" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="KEYWORDS5" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="KEYWORDS6" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="KEYWORDS7" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="KEYWORDS8" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="OPERATORS" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="FOLDER IN CODE1" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="FOLDER IN CODE2" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="FOLDER IN COMMENT" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS1" fgColor="0000FF" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS2" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS3" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS4" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS5" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS6" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS7" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /><WordsStyle name="DELIMITERS8" fgColor="000000" bgColor="FFFFFF" fontStyle="0" nesting="0" /></Styles></UserLang></NotepadPlus>
UDLX
    python3 - "$cfg/userDefineLangs/regexGlobalTest.xml" <<'PYFOREIGN'
import sys
from pathlib import Path
path = Path(sys.argv[1])
text = path.read_text(encoding="utf-8")
text = text.replace('<NotepadPlus>', '<NotepadPlus rootKeep="yes"><!--root-comment--><ForeignRoot keep="yes" />', 1)
text = text.replace('</KeywordLists>', '</KeywordLists><!--inside-language-comment--><ForeignInLang keep="yes"><nested value="1" /></ForeignInLang>', 1)
path.write_text(text, encoding="utf-8")
# The common default file intentionally carries the same foreign data shape.
default = text.replace('name="regexGlobalTest"', 'name="DefaultLang"').replace('ext="rgt"', 'ext="dfu"')
(path.parent.parent / "userDefineLang.xml").write_text(default, encoding="utf-8")
PYFOREIGN
    cat > "$cfg/userDefineLangs/Sparse.xml" <<'SPARSEX'
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus sparseRoot="kept"><UserLang name="Sparse" ext="sps" udlVersion="2.1"><Settings><Global caseIgnored="no" /></Settings><KeywordLists><Keywords name="Keywords1">sparseword</Keywords></KeywordLists><Styles /></UserLang></NotepadPlus>
SPARSEX
    cp "$repo/PowerEditor/installer/filesForTesting/overrideMap.xml" "$cfg/functionList/overrideMap.xml"
    cp "$repo/PowerEditor/installer/filesForTesting/regexGlobalTest.xml" "$cfg/functionList/regexGlobalTest.xml"
    printf 'alpha // note\n(outer (inner x))\n(second)\n' > sample.rgt
    python3 - "$cfg/userDefineLangs/regexGlobalTest.xml" "$cfg/userDefineLangs/NppExec.xml" <<'PYNPPUDL'
import sys
from pathlib import Path
text = Path(sys.argv[1]).read_text(encoding="utf-8")
text = text.replace('name="regexGlobalTest"', 'name="NppExec"').replace('ext="rgt"', 'ext=""')
Path(sys.argv[2]).write_text(text, encoding="utf-8")
PYNPPUDL
    mkdir regexcase nppexeccase
    cp "$repo/PowerEditor/Test/FunctionList/udl-regexGlobalTest/unitTest" regexcase/unitTest
    cp "$repo/PowerEditor/Test/FunctionList/udl-regexGlobalTest/unitTest.expected.result" regex-expected.json
    cp "$repo/PowerEditor/Test/FunctionList/udl-NppExec/unitTest" nppexeccase/unitTest
    cp "$repo/PowerEditor/Test/FunctionList/udl-NppExec/unitTest.expected.result" nppexec-expected.json
    cp "$repo/PowerEditor/bin/userDefineLangs/markdown._preinstalled.udl.xml" markdown-import.xml
    sha256sum "$cfg/userDefineLangs/regexGlobalTest.xml" "$cfg/userDefineLangs/NppExec.xml" "$cfg/functionList/overrideMap.xml" > xml-before.sha
    for run in english russian; do
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/udlcfg" NPP_UI_LANGUAGE="$run" PREVIEW_UDL_MODE=lex \
            "$preview/work/npp-linux-preview" -nosession sample.rgt
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/udlcfg" NPP_UI_LANGUAGE="$run" PREVIEW_UDL_MODE=function PREVIEW_UDL_NAME=regexGlobalTest PREVIEW_UDL_EXPECTED="$case_dir/regex-expected.json" \
            "$preview/work/npp-linux-preview" -nosession -udl=regexGlobalTest regexcase/unitTest
        timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/udlcfg" NPP_UI_LANGUAGE="$run" PREVIEW_UDL_MODE=function PREVIEW_UDL_NAME=NppExec PREVIEW_UDL_EXPECTED="$case_dir/nppexec-expected.json" \
            "$preview/work/npp-linux-preview" -nosession -udl=NppExec nppexeccase/unitTest
    done
    # Ordinary session round trip (not -nosession): the UDL is serialized by
    # its NAME, restored after restart, and the cloned second view is restored too.
    mkdir -p "$case_dir/sessionudlcfg"
    cp -a "$case_dir/udlcfg/notepad-plus-plus" "$case_dir/sessionudlcfg/"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/sessionudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=lex \
        "$preview/work/npp-linux-preview" sample.rgt
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/sessionudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=lex \
        "$preview/work/npp-linux-preview"
    mkdir -p "$case_dir/editudlcfg"
    cp -a "$case_dir/udlcfg/notepad-plus-plus" "$case_dir/editudlcfg/"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/editudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=editor \
        "$preview/work/npp-linux-preview" -nosession sample.rgt
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/editudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=preservation \
        "$preview/work/npp-linux-preview" -nosession second.txt
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/editudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=restart \
        "$preview/work/npp-linux-preview" -nosession sample.rgt
    # Two simultaneous editor processes sharing one profile. A holds an open
    # dirty dialog, B commits first; A must get a freshness refusal without
    # erasing B's accepted edit or exposing neither input nor foreign bytes.
    mkdir -p "$case_dir/concurrentudlcfg" "$case_dir/udl-sync"
    cp -a "$case_dir/udlcfg/notepad-plus-plus" "$case_dir/concurrentudlcfg/"
    timeout 40s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/concurrentudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=concurrent PREVIEW_UDL_ROLE=a PREVIEW_UDL_SYNC="$case_dir/udl-sync" \
        "$preview/work/npp-linux-preview" -multiInst -nosession second.txt >proc-a.log 2>&1 & pid_a=$!
    timeout 40s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/concurrentudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=concurrent PREVIEW_UDL_ROLE=b PREVIEW_UDL_SYNC="$case_dir/udl-sync" \
        "$preview/work/npp-linux-preview" -multiInst -nosession second.txt >proc-b.log 2>&1 & pid_b=$!
    rc_a=0; rc_b=0
    wait "$pid_a" || rc_a=$?
    wait "$pid_b" || rc_b=$?
    cat proc-a.log proc-b.log
    [[ $rc_a == 0 && $rc_b == 0 ]] || { echo "FAIL concurrent UDL processes rc_a=$rc_a rc_b=$rc_b" >&2; cat proc-a.log proc-b.log >&2; exit 1; }
    mkdir -p "$case_dir/operationudlcfg"
    cp -a "$case_dir/udlcfg/notepad-plus-plus" "$case_dir/operationudlcfg/"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/operationudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=operation-safety \
        "$preview/work/npp-linux-preview" -nosession second.txt
    # Destructive-file boundaries in separate profiles: malformed XML is never
    # rewritten, and a refused write rolls back instead of leaving a memory-only UDL.
    printf '<NotepadPlus><UserLang name="broken"' > invalid-import.xml
    badroot="$case_dir/badudlcfg/notepad-plus-plus"
    mkdir -m 700 -p "$badroot"
    printf '<NotepadPlus><UserLang name="broken"' > "$badroot/userDefineLang.xml"
    badbefore=$(sha256sum "$badroot/userDefineLang.xml" | cut -d' ' -f1)
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/badudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=safety PREVIEW_UDL_SAFETY=malformed \
        "$preview/work/npp-linux-preview" -nosession second.txt
    badafter=$(sha256sum "$badroot/userDefineLang.xml" | cut -d' ' -f1)
    [[ $badbefore == $badafter ]] || { echo "FAIL malformed UDL XML was rewritten" >&2; exit 1; }
    nowriteroot="$case_dir/nowriteudlcfg/notepad-plus-plus"
    mkdir -m 700 -p "$nowriteroot"
    printf '<NotepadPlus/>\n' > "$nowriteroot/userDefineLang.xml"
    writebefore=$(sha256sum "$nowriteroot/userDefineLang.xml" | cut -d' ' -f1)
    chmod 555 "$nowriteroot"
    timeout 30s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/nowriteudlcfg" NPP_UI_LANGUAGE=english PREVIEW_UDL_MODE=safety PREVIEW_UDL_SAFETY=nowrite \
        "$preview/work/npp-linux-preview" -nosession second.txt
    write_rc=$?
    chmod 700 "$nowriteroot"
    [[ $write_rc == 0 ]] || exit "$write_rc"
    writeafter=$(sha256sum "$nowriteroot/userDefineLang.xml" | cut -d' ' -f1)
    [[ $writebefore == $writeafter ]] || { echo "FAIL unwritable UDL XML was changed" >&2; exit 1; }
    sha256sum "$cfg/userDefineLangs/regexGlobalTest.xml" "$cfg/userDefineLangs/NppExec.xml" "$cfg/functionList/overrideMap.xml" > xml-after-readonly.sha
    python3 - <<'PYUDLCMP'
from pathlib import Path
before = {line.split()[1]: line.split()[0] for line in Path("xml-before.sha").read_text().splitlines()}
after = {line.split()[1]: line.split()[0] for line in Path("xml-after-readonly.sha").read_text().splitlines()}
for key, digest in after.items():
    assert before[key] == digest, f"opening/editing rewrote {key}"
PYUDLCMP
    exit 0
fi
if [[ $probe == shortcut-mapper ]]; then
    printf 'alpha beta gamma\nsecond line\n' > sm-doc.txt
    for lang in english russian; do
        cfg="$case_dir/sm-$lang/notepad-plus-plus"
        mkdir -m 700 -p "$cfg"
        cat > "$cfg/shortcuts.xml" <<'EOFSM'
<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus foreignRoot="kept">
    <!--root-comment-->
    <ForeignSection keep="yes"><Nested answer="42" /></ForeignSection>
    <InternalCommands />
    <Macros>
        <Macro name="Macro Edit" Ctrl="yes" Alt="yes" Shift="yes" Key="66" custom="keep">
            <Action type="1" message="2170" wParam="0" lParam="0" sParam="X" />
        </Macro>
        <Macro name="Macro Clear" Ctrl="yes" Alt="no" Shift="yes" Key="115" custom="keep">
            <Action type="1" message="2170" wParam="0" lParam="0" sParam="Y" />
        </Macro>
        <Macro name="Macro Delete" Ctrl="no" Alt="no" Shift="no" Key="0" custom="keep">
            <Action type="1" message="2170" wParam="0" lParam="0" sParam="Z" />
        </Macro>
    </Macros>
    <UserDefinedCommands>
        <Command name="Run Edit" Ctrl="no" Alt="no" Shift="no" Key="0" custom="keep">/bin/echo fixture</Command>
        <Command name="Run Clear" Ctrl="yes" Alt="yes" Shift="no" Key="116" custom="keep">/bin/echo fixture</Command>
        <Command name="Run Delete" Ctrl="no" Alt="no" Shift="no" Key="0" custom="keep">/bin/echo fixture</Command>
    </UserDefinedCommands>
    <PluginCommands />
    <ScintillaKeys />
</NotepadPlus>
EOFSM
        hash=$(sha256sum "$cfg/shortcuts.xml" | cut -d' ' -f1)
        printf '[run]\nshortcutsTrustedHash=%s\n' "$hash" > "$cfg/linux-preview.ini"
        timeout 60s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/sm-$lang" LC_ALL=C.UTF-8 \
            NPP_UI_LANGUAGE="$lang" PREVIEW_SM_STAGE=main \
            "$preview/work/npp-linux-preview" -nosession sm-doc.txt
        timeout 60s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/sm-$lang" LC_ALL=C.UTF-8 \
            NPP_UI_LANGUAGE="$lang" PREVIEW_SM_STAGE=restart \
            "$preview/work/npp-linux-preview" -nosession sm-doc.txt

        corrupt_cfg="$case_dir/sm-corrupt-$lang/notepad-plus-plus"
        mkdir -m 700 -p "$corrupt_cfg"
        printf '<<< broken xml not a document' > "$corrupt_cfg/shortcuts.xml"
        timeout 60s "${probe_env[@]}" XDG_CONFIG_HOME="$case_dir/sm-corrupt-$lang" LC_ALL=C.UTF-8 \
            NPP_UI_LANGUAGE="$lang" PREVIEW_SM_STAGE=corrupt \
            "$preview/work/npp-linux-preview" -nosession sm-doc.txt
    done
    exit 0
fi
if [[ $probe == compareplus ]]; then
    for lang in english russian; do
        export XDG_CONFIG_HOME="$case_dir/cmp-$lang"
        mkdir -m 700 -p "$XDG_CONFIG_HOME"
        timeout 30s "${probe_env[@]}" LC_ALL=C.UTF-8 NPP_UI_LANGUAGE="$lang" \
            "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt
    done
    exit 0
fi
if [[ $probe == mimetools || $probe == converter || $probe == jsontools || $probe == nppexport ]]; then
    for lang in english russian; do
        export XDG_CONFIG_HOME="$case_dir/$probe-$lang"
        mkdir -m 700 -p "$XDG_CONFIG_HOME"
        timeout 30s "${probe_env[@]}" LC_ALL=C.UTF-8 NPP_UI_LANGUAGE="$lang" \
            "$preview/work/npp-linux-preview" -nosession second.txt
    done
    exit 0
fi
if [[ $probe == character-panel ]]; then
    python3 - <<'EOFCHARFIX'
from pathlib import Path
Path("target.txt").write_bytes(b"\xef\xbb\xbfTARGET\r\n")
EOFCHARFIX
    for run in russian english; do
        rm -f legacy.txt
        timeout 60s "${probe_env[@]}" LC_ALL=C.UTF-8 NPP_UI_LANGUAGE="$run" \
            "$preview/work/npp-linux-preview" -nosession second.txt target.txt
    done
    exit 0
fi
if [[ $probe == regex-unicode ]]; then
    make_user_fixtures() {
        python3 - <<'EOFUSERFIX'
from pathlib import Path
text = "Latin_42 Привет мир Δείγμα 和文 —!?"
Path("regexwords.txt").write_bytes(b"\xef\xbb\xbf" + (text + "\r\n").encode("utf-8"))
Path("second-regex.txt").write_bytes("second\r\n".encode("utf-8"))
EOFUSERFIX
    }
    make_macro_fixtures() {
        rm -rf unicode-macro-targets
        python3 - <<'EOFMACROFIX'
from pathlib import Path
text = "Latin_42 Привет мир Δείγμα 和文 —!?"
Path("regexmacro-doc.txt").write_bytes((text + "\r\n").encode("utf-8"))
root = Path("unicode-macro-targets")
root.mkdir(exist_ok=True)
(root / "Первый.txt").write_bytes(b"\xef\xbb\xbf" + (text + "\r\n").encode("utf-8"))
(root / "Второй.txt").write_bytes("βeta 和文 123.\n".encode("utf-8"))
EOFMACROFIX
    }
    for run in russian english; do
        make_user_fixtures
        timeout 60s "${probe_env[@]}" NPP_UI_LANGUAGE="$run" PREVIEW_REGEX_STAGE=user \
            "$preview/work/npp-linux-preview" -nosession regexwords.txt second-regex.txt
        make_macro_fixtures
        prof="$case_dir/macroprof-$run"
        mkdir -p -m 700 "$prof/notepad-plus-plus"
        python3 - "$PWD" "$prof" <<'EOFMACROXML'
import hashlib
import sys
from pathlib import Path
cwd, prof = map(Path, sys.argv[1:])
folder = cwd / "unicode-macro-targets"
xml = f'''<?xml version="1.0" encoding="UTF-8" ?>
<NotepadPlus>
    <InternalCommands />
    <Macros>
        <Macro name="unicode-current-regex" Ctrl="no" Alt="no" Shift="no" Key="0">
            <Action type="3" message="1700" wParam="0" lParam="0" sParam="" />
            <Action type="3" message="1601" wParam="0" lParam="0" sParam="\\w+" />
            <Action type="3" message="1625" wParam="0" lParam="2" sParam="" />
            <Action type="3" message="1602" wParam="0" lParam="0" sParam="X" />
            <Action type="3" message="1702" wParam="0" lParam="768" sParam="" />
            <Action type="3" message="1701" wParam="0" lParam="1609" sParam="" />
        </Macro>
        <Macro name="unicode-files-regex" Ctrl="no" Alt="no" Shift="no" Key="0">
            <Action type="3" message="1700" wParam="0" lParam="0" sParam="" />
            <Action type="3" message="1601" wParam="0" lParam="0" sParam="\\w+" />
            <Action type="3" message="1625" wParam="0" lParam="2" sParam="" />
            <Action type="3" message="1602" wParam="0" lParam="0" sParam="X" />
            <Action type="3" message="1653" wParam="0" lParam="0" sParam="{folder}" />
            <Action type="3" message="1652" wParam="0" lParam="0" sParam="*.txt" />
            <Action type="3" message="1702" wParam="0" lParam="32" sParam="" />
            <Action type="3" message="1701" wParam="0" lParam="1660" sParam="" />
        </Macro>
    </Macros>
    <UserDefinedCommands />
    <PluginCommands />
    <ScintillaKeys />
</NotepadPlus>
'''
data = xml.encode("utf-8")
target = prof / "notepad-plus-plus"
(target / "shortcuts.xml").write_bytes(data)
digest = hashlib.sha256(data).hexdigest()
(target / "linux-preview.ini").write_text("[run]\nshortcutsTrustedHash=%s\n" % digest, encoding="utf-8")
EOFMACROXML
        timeout 60s "${probe_env[@]}" XDG_CONFIG_HOME="$prof" NPP_UI_LANGUAGE="$run" PREVIEW_REGEX_STAGE=macro \
            "$preview/work/npp-linux-preview" -nosession regexmacro-doc.txt
    done
    exit 0
fi
probe_timeout=30s
if [[ $probe == macros ]]; then
    probe_timeout=160s
fi
timeout "$probe_timeout" "${probe_env[@]}" "$preview/work/npp-linux-preview" -nosession second.txt unicode.txt
if [[ $probe == file-history || $probe == find-history || $probe == column-editor || $probe == mark-styles || $probe == search-extras || $probe == macros ]]; then
    timeout "$probe_timeout" "${probe_env[@]}" PREVIEW_TEST_RESTART=1 "$preview/work/npp-linux-preview" -nosession
fi
if [[ $probe == find-history ]]; then
    for limit in 0 30; do
        timeout 30s "${probe_env[@]}" PREVIEW_FIND_HISTORY_LIMIT="$limit" "$preview/work/npp-linux-preview" -nosession
    done
fi
