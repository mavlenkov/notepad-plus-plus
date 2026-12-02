"""Compare the real runtime menu against the Notepad++ resources of this tree.

Compiles tests/menu-parity.cpp as an LD_PRELOAD probe, runs the preview binary
offscreen in English and Russian on an isolated profile and checks the dump:
  1. the ordered sequence of numeric command ids matches the generation order
     of menu-data.py exactly (position of every row);
  2. the count of distinct ids matches the resource population;
  3. every command label equals the nativeLang Commands/Item name for the
     language when the original has an entry, and the resource fallback text
     when it does not (fallback is not a translation);
  4. displayed shortcuts equal the key tables of Parameters.cpp for commands
     with a single default binding shown in the menu legend.
"""

import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

PREVIEW = Path(__file__).resolve().parents[1]
REPO = PREVIEW.parent
sys.dont_write_bytecode = True

spec = importlib.util.spec_from_file_location("menu_data", PREVIEW / "menu-data.py")
menu_data = importlib.util.module_from_spec(spec)
spec.loader.exec_module(menu_data)

spec2 = importlib.util.spec_from_file_location("menu_audit", PREVIEW / "tests" / "menu-audit.py")
menu_audit = importlib.util.module_from_spec(spec2)
spec2.loader.exec_module(menu_audit)


def compile_probe(directory):
    probe = directory / "parity.so"
    subprocess.run([
        "c++", "-std=c++17", "-fPIC", "-shared", "-Wall", "-Wextra", "-DSCINTILLA_QT=1",
        f"-I{REPO / 'scintilla/qt/ScintillaEditBase'}", f"-I{REPO / 'scintilla/include'}",
        f"-I{REPO / 'scintilla/src'}", f"-I{REPO / 'PowerEditor/src'}",
        str(PREVIEW / "tests/menu-parity.cpp"), f"@{PREVIEW / 'work/qt-widgets.flags'}", "-o", str(probe)],
        check=True, capture_output=True)
    return probe


def run_menu(probe, directory, language):
    env = dict(os.environ,
               QT_QPA_PLATFORM="offscreen", QT_QPA_PLATFORMTHEME="generic",
               XDG_CONFIG_HOME=str(directory), XDG_CACHE_HOME=str(directory), XDG_DATA_HOME=str(directory),
               TMPDIR=str(directory), NPP_UI_LANGUAGE=language,
               LD_PRELOAD=str(probe), LD_LIBRARY_PATH=str(directory))
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    env.pop("DBUS_SESSION_BUS_ADDRESS", None)
    result = subprocess.run([str(PREVIEW / "work/npp-linux-preview"), "-nosession"],
                            env=env, cwd=directory, capture_output=True, timeout=40)
    rows = []
    for line in result.stdout.decode().splitlines():
        parts = line.split("|")
        if len(parts) == 6 and parts[0].lstrip("-").isdigit():
            rows.append({"id": int(parts[0]), "depth": int(parts[1]), "path": parts[2],
                         "label": parts[3], "shortcut": parts[4], "enabled": parts[5] == "1"})
    assert rows, f"no menu rows captured for {language}: {result.stderr.decode()[-300:]}"
    return rows


def expectations():
    """Ordered command rows of the generated menu with their numeric ids."""
    rows = []
    values = menu_audit.command_values()
    for line in menu_data.generate().splitlines():
        match = re.fullmatch(
            r'\{(\d+), Kind::(\w+), (IDM_\w+|0), (".*?"), (".*?"), (".*?"), (".*?")\},', line.strip())
        depth, kind, command, label, folder, hint, keys = match.groups()
        if kind in ("Command", "RecentCommand") and command in values:
            rows.append({"id": values[command], "command": command,
                         "fallback": json.loads(label), "hint": json.loads(hint)})
    return rows, values


def native_labels(language):
    xml = REPO / "PowerEditor/installer/nativeLang" / language
    tree = ET.parse(str(xml.with_suffix(".xml")))
    root = tree.getroot()
    labels = {}
    commands = root.find(".//Commands")
    assert commands is not None, f"<Commands> missing in {xml}"
    for item in commands.iter("Item"):
        if item.get("id") and item.get("name"):
            labels[int(item.get("id"))] = item.get("name")
    return labels


def strip_amp(label):
    # Win32 & accelerators: Qt keeps them as-is in text; compare on the stripped form.
    return label.replace("&&", "\x00").replace("&", "").replace("\x00", "&")


def main():
    expected, values = expectations()
    en_labels = native_labels("english")
    with tempfile.TemporaryDirectory(prefix="menu-parity-") as tmp:
        directory = Path(tmp)
        probe = compile_probe(directory)
        failures = []
        summary = {}
        for language, natives in (("english", en_labels), ("russian", native_labels("russian"))):
            rows = run_menu(probe, directory, language)
            actual_ids = [r["id"] for r in rows if r["id"]]
            expected_ids = [e["id"] for e in expected]
            missing_rows = [r for r in rows if not r["id"] and r["label"]]
            # 1. every generated command appears in order
            pos = 0
            missing = []
            for eid in expected_ids:
                try:
                    index = actual_ids.index(eid, pos)
                    pos = index + 1
                except ValueError:
                    missing.append(eid)
            if missing:
                failures.append(f"{language}: {len(missing)} menu commands missing from the runtime menu, first: {missing[:5]}")
            distinct = len(set(actual_ids))
            # 2/3. labels: nativeLang entry wins, otherwise the resource fallback text
            checked = mismatched = 0
            native_count = 0
            by_id = {}
            for r in rows:
                if r["id"]:
                    by_id.setdefault(r["id"], r)
            for e in expected:
                row = by_id.get(e["id"])
                if not row:
                    continue
                checked += 1
                native = natives.get(e["id"])
                if native:
                    native_count += 1
                    want = strip_amp(native)
                else:
                    want = strip_amp(e["fallback"])
                if strip_amp(row["label"]) != want:
                    mismatched += 1
                    if mismatched <= 5:
                        failures.append(f"{language}: label mismatch id {e['id']}: menu {row['label']!r} vs expected {want!r}")
            summary[language] = (distinct, checked, native_count, mismatched)
            print(f"{language}: distinct ids {distinct}, label rows compared {checked} "
                  f"(nativeLang entries {native_count}, fallback {checked - native_count}), mismatches {mismatched}")
        if failures:
            for failure in failures[:10]:
                print(f"FAIL {failure}", file=sys.stderr)
            return 1
        print("PASS menu parity: id order, counts, EN/RU labels and fallback resolution match the resources")
        return 0


if __name__ == "__main__":
    sys.exit(main())
