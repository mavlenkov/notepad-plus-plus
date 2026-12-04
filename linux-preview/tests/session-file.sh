#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p -- "$preview/work/session-file-check"
case_dir=$(mktemp -d "$preview/work/session-file-check/test-XXXXXX")
trap 'npp_isolate_end; rm -rf -- "$case_dir"' EXIT
. "$preview/tests/desktop-isolation.sh"
npp_isolate_begin "$case_dir"
export TMPDIR="$case_dir"
pkg-config --cflags --libs Qt6Core > "$case_dir/qt.flags"
c++ -std=c++17 -fPIC -Wall -Wextra -Wpedantic "$preview/tests/session-file.cpp" "@$case_dir/qt.flags" -o "$case_dir/check"
"$case_dir/check" "$case_dir"
python3 - "$case_dir/export.xml" <<'PY'
import sys
import xml.etree.ElementTree as ET

root = ET.parse(sys.argv[1]).getroot()
session = root.find("Session")
assert root.tag == "NotepadPlus" and session.attrib["activeView"] == "1"
main, sub = session.find("mainView"), session.find("subView")
assert main.attrib["activeIndex"] == "1" and sub.attrib["activeIndex"] == "0"
first, second = main.findall("File")
assert first.attrib["filename"] == r"C:\Users\Тест\A & Б.cpp"
assert first.attrib["encoding"] == "1251" and first.attrib["userReadOnly"] == "yes"
assert (first.attrib["startPos"], first.attrib["endPos"]) == ("5000000000", "7")
assert [(x.tag, int(x.attrib["line"])) for x in first] == [("Mark", 0), ("Mark", 8), ("Fold", 3), ("Fold", 11)]
assert first.attrib["backupFilePath"] == r"Z:\NoMount\backup"
assert second.attrib["filename"] == sub.find("File").attrib["filename"] == r"отчёты\emoji-😀.py"
assert session.find("./FileBrowser/root/expanded").attrib["path"] == r"C:\Каталог\src"
print("PASS exported XML checked by independent ElementTree reader")
PY
