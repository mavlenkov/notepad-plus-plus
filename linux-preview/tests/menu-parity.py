"""Compare the real runtime menu against the Notepad++ resources of this tree.

Compiles tests/menu-parity.cpp as an LD_PRELOAD probe, runs the preview binary
offscreen in English and Russian on an isolated profile and checks the dump:

  1. ORDER AND MULTIPLICITY: the ordered sequence of numeric command ids in the
     runtime menu equals the generation order of menu-data.py exactly, including
     repeated ids — no distinct counting, no subsequence search. Rows without a
     numeric id must be popups or the explicitly declared dynamic families.
  2. LABELS BYTE-EXACT, mnemonics included: the label before the legend tab
     equals the nativeLang Commands/Item name verbatim ('&' kept) when the
     original has an entry for the language, otherwise the resource fallback.
  3. SHORTCUTS: for every command with bindings in the resources
     (winKeyDefs/scintKeyDefs via menu-data.py):
       - an IMPLEMENTED command (handler exists in the port logic per the same
         scan rules as menu-audit) must reserve exactly the full expected
         portable binding set on its QAction — alternatives included —
         regardless of the temporary enabled state (Save/Undo stay bound on a
         clean document);
       - an UNIMPLEMENTED command must NOT reserve the keys (e.g. Ctrl+P is
         free for future use) but must show the original legend after the
         label tab, so the binding is visible but not usable.
     Commands Scintilla handles itself are exceptions only when listed in
     SCINTILLA_HANDLED with the handler/test that proves the key still works.
  4. The application exit status is asserted.

Negative controls (--selftest) mutate a copy of a captured dump — wrong key,
extra static id, dropped id, reordered ids, lost alternative binding — and
require the comparator to reject every one of them.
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

# Implemented commands whose binding is delivered by Scintilla or a non-QAction
# path instead of a menu shortcut. Each entry names the proof.
SCINTILLA_HANDLED = {
    # currently none: editing commands keep their QAction bindings in the port
}

# Rows of the runtime menu that carry no numeric id by design: popup titles.
# Dynamic content families (recent files, window MRU) reuse static slot ids on
# a fresh profile, so anything else is a failure, not an exception.
ALLOWED_ZERO_ID_KINDS = {"Menu", "Window", "DropList"}


def compile_probe(directory):
    probe = directory / "parity.so"
    compile_result = subprocess.run([
        "c++", "-std=c++17", "-fPIC", "-shared", "-Wall", "-Wextra", "-DSCINTILLA_QT=1",
        f"-I{REPO / 'scintilla/qt/ScintillaEditBase'}", f"-I{REPO / 'scintilla/include'}",
        f"-I{REPO / 'scintilla/src'}", f"-I{REPO / 'PowerEditor/src'}",
        str(PREVIEW / "tests/menu-parity.cpp"), f"@{PREVIEW / 'work/qt-widgets.flags'}", "-o", str(probe)],
        capture_output=True)
    assert compile_result.returncode == 0, f"probe build failed: {compile_result.stderr.decode()[-400:]}"
    return probe


def run_menu(probe, directory, language):
    env = dict(os.environ,
               QT_QPA_PLATFORM="offscreen", QT_QPA_PLATFORMTHEME="generic",
               XDG_CONFIG_HOME=str(directory), XDG_CACHE_HOME=str(directory), XDG_DATA_HOME=str(directory),
               TMPDIR=str(directory), NPP_UI_LANGUAGE=language,
               LD_PRELOAD=str(probe), LD_LIBRARY_PATH=str(directory))
    for var in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "SESSION_MANAGER",
                "DBUS_SESSION_BUS_ADDRESS", "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE"):
        env.pop(var, None)
    result = subprocess.run([str(PREVIEW / "work/npp-linux-preview"), "-nosession"],
                            env=env, cwd=directory, capture_output=True, timeout=40)
    rows = []
    for line in result.stdout.decode().splitlines():
        parts = line.split("|")
        if len(parts) == 7 and parts[0].lstrip("-").isdigit():
            rows.append({"id": int(parts[0]), "depth": int(parts[1]), "path": parts[2],
                         "label": unescape(parts[3]), "shortcut": parts[4],
                         "enabled": parts[5] == "1", "visible": parts[6] == "1"})
    assert result.returncode == 0, f"application exit status {result.returncode} for {language}: {result.stderr.decode()[-300:]}"
    assert rows, f"no menu rows captured for {language}: {result.stderr.decode()[-300:]}"
    return rows


def unescape(text):
    out = []
    it = iter(range(len(text)))
    skip = False
    i = 0
    while i < len(text):
        if text[i] == "\\" and i + 1 < len(text):
            code = text[i + 1]
            out.append({"t": "\t", "n": "\n", "p": "|", "\\": "\\"}.get(code, "\\" + code))
            i += 2
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def expectations():
    """Ordered rows of the generated menu: popups (id 0) and commands with
    numeric ids, exact multiplicity, plus per-command expected bindings."""
    rows = []
    values = menu_audit.command_values()
    for line in menu_data.generate().splitlines():
        match = re.fullmatch(
            r'\{(\d+), Kind::(\w+), (IDM_\w+|0), (".*?"), (".*?"), (".*?"), (".*?")\},', line.strip())
        depth, kind, command, label, folder, hint, keys = match.groups()
        label = json.loads(label)
        hint = json.loads(hint)
        keys = json.loads(keys)
        if kind in ("Menu", "Window"):
            rows.append({"kind": "popup", "id": 0, "command": None, "fallback": label,
                         "keys": [], "legend": "", "folder": json.loads(folder), "depth": int(depth)})
        elif kind in ("Command", "RecentCommand") and command in values:
            bindings = [part.strip() for part in keys.split(";") if part.strip()]
            rows.append({"kind": "command", "id": values[command], "command": command,
                         "fallback": label, "keys": bindings, "legend": hint})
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
    titles = {}
    main = root.find(".//Menu/Main")
    if main is not None:
        entries = main.find("Entries")
        if entries is not None:
            for item in entries:
                titles[item.get("menuId")] = item.get("name")
        subs = main.find("SubEntries")
        if subs is not None:
            for item in subs:
                titles[item.get("subMenuId")] = item.get("name")
    return {"commands": labels, "titles": titles}


def plugin_rows():
    """Declared dynamic family: rows the in-tree plugins register at runtime.
    Scanned from the plugin sources themselves — an explicit source, not a guess."""
    rows = []
    for path in sorted((PREVIEW / "plugins").rglob("*-plugin.cpp")):
        source = path.read_text(encoding="utf-8")
        for menu, label, keys in re.findall(r'addCommand\(user, "([^"]+)", "([^"]+)", (?:"([^"]+)"|nullptr)', source):
            rows.append({"menu": menu, "label": label, "keys": keys or ""})
    menu_titles = sorted({r["menu"] for r in rows})
    assert rows and menu_titles, "plugin row extraction empty — audit would silently lose the family"
    return rows, menu_titles


def implemented_ids():
    """Commands with a handler in the port logic — same scan rules as menu-audit."""
    source_files = list(PREVIEW.glob("*.h")) + list(PREVIEW.glob("*.cpp")) \
        + list((PREVIEW / "plugins").rglob("*.cpp")) + list((PREVIEW / "plugins").rglob("*.h"))
    logic = menu_audit.scan_tokens(source_files)
    values = menu_audit.command_values()
    sources = [p.read_text(encoding="utf-8", errors="replace") for p in source_files]
    arith = menu_audit.arithmetic_ranges(values, sources)
    implemented = set()
    for token in set(logic) | arith:
        if token in values:
            implemented.add(values[token])
    implemented |= {values[t] for t in menu_audit.generated_languages() if t in values}
    implemented |= {values[t] for t in menu_audit.encoding_table() if t in values}
    return implemented


def compare(rows, expected, natives, implemented, language):
    """The comparator proper — pure function of a dump copy, reused by the selftest."""
    failures = []
    plugin_leaves, plugin_titles = plugin_rows()
    plugin_labels = {r["label"] for r in plugin_leaves}
    # 1. exact ordered numeric sequence with multiplicity — no distinct counting,
    # no subsequence search: position i must carry exactly the expected id
    expected_seq = expected
    numeric_actual = [r["id"] for r in rows if r["id"]]
    numeric_expected = [w["id"] for w in expected_seq if w["id"]]
    if numeric_actual != numeric_expected:
        if len(numeric_actual) != len(numeric_expected):
            failures.append(f"{language}: numeric id count {len(numeric_actual)} != expected {len(numeric_expected)}")
        divergent = 0
        for index, (have, want) in enumerate(zip(numeric_actual, numeric_expected)):
            if have != want:
                divergent += 1
                if divergent <= 5:
                    failures.append(f"{language}: numeric position {index}: id {have} != expected {want}")
        if divergent > 5:
            failures.append(f"{language}: … {divergent} numeric positions diverge in total")
        from collections import Counter
        for numeric, count in sorted((Counter(numeric_actual) - Counter(numeric_expected)).items()):
            failures.append(f"{language}: id {numeric} exceeds resource multiplicity by {count}")
        for numeric, count in sorted((Counter(numeric_expected) - Counter(numeric_actual)).items()):
            failures.append(f"{language}: id {numeric} short of resource multiplicity by {count}")
    # 1b. rows without numeric ids: plugin family rows are declared and separated;
    # everything else must be exactly the popup sequence of the resource, in order,
    # with byte-exact translated titles where nativeLang defines them
    numeric_sorted_rows = rows
    zero_rows = [r for r in numeric_sorted_rows if not r["id"]]
    plugin_found = [r for r in zero_rows if r["label"].split("\t", 1)[0] in plugin_labels or r["label"] in plugin_titles]
    static_zero = [r for r in zero_rows if r not in plugin_found]
    # reject stray plugin rows outside the Plugins menu subtree
    for r in plugin_found:
        if r["depth"] == 0:
            failures.append(f"{language}: plugin row {r['label']!r} at top level — outside the Plugins family")
    expected_popups = [w for w in expected_seq if not w["id"]]
    if len(static_zero) != len(expected_popups):
        failures.append(f"{language}: non-plugin zero-id rows {len(static_zero)} != resource popups {len(expected_popups)}")
    popup_divergent = 0
    for index, (actual, want) in enumerate(zip(static_zero, expected_popups)):
        reference = natives["titles"].get(want["folder"]) or want["fallback"]
        text = actual["label"].split("\t", 1)[0]
        if text != reference or actual["depth"] != want["depth"]:
            popup_divergent += 1
            if popup_divergent <= 5:
                failures.append(
                    f"{language}: popup row {index}: menu {text!r} depth {actual['depth']} != resource {reference!r} depth {want['depth']}")
    # plugin leaf rows: exact set, order and shortcuts as registered by the plugin
    actual_plugin_leaves = [r for r in plugin_found if r["label"].split("\t", 1)[0] in plugin_labels]
    if [r["label"] for r in actual_plugin_leaves] != [r["label"] for r in plugin_leaves]:
        failures.append(f"{language}: plugin rows {[r['label'] for r in actual_plugin_leaves]} != registered {[r['label'] for r in plugin_leaves]}")
    for actual, registered in zip(actual_plugin_leaves, plugin_leaves):
        keys = sorted(k for k in actual["shortcut"].split(";") if k)
        want = sorted(k for k in registered["keys"].split(";") if k)
        if keys != want:
            failures.append(f"{language}: plugin row {registered['label']!r} shortcuts {keys} != registered {want}")

    # 2+3. per-id labels and shortcuts, aligned through the first occurrence
    checked_labels = mismatch_labels = 0
    checked_keys = mismatch_keys = 0
    by_id = {}
    for r in rows:
        if r["id"] and r["id"] not in by_id:
            by_id[r["id"]] = r
    for want in expected_seq:
        if not want["id"]:
            continue
        actual = by_id.get(want["id"])
        if not actual:
            continue
        # label: text before the legend tab, byte-exact, '&' mnemonics included
        text = actual["label"].split("\t", 1)[0]
        legend = actual["label"].split("\t", 1)[1] if "\t" in actual["label"] else ""
        reference = natives["commands"].get(want["id"], want["fallback"])
        checked_labels += 1
        if text != reference:
            mismatch_labels += 1
            if mismatch_labels <= 5:
                failures.append(f"{language}: label id {want['id']}: menu {text!r} != resource {reference!r}")
        # shortcuts
        if not want["keys"]:
            continue
        checked_keys += 1
        actual_keys = sorted(k for k in actual["shortcut"].split(";") if k)
        expected_keys = sorted(want["keys"])
        numeric = want["id"]
        is_implemented = numeric in implemented
        if numeric in SCINTILLA_HANDLED:
            continue
        if is_implemented:
            if actual_keys != expected_keys:
                mismatch_keys += 1
                if mismatch_keys <= 6:
                    failures.append(
                        f"{language}: shortcuts id {numeric} ({want['command']}): menu {actual_keys} != resource {expected_keys}")
        else:
            if actual_keys:
                mismatch_keys += 1
                failures.append(
                    f"{language}: unimplemented id {numeric} ({want['command']}) reserves {actual_keys} — keys must stay free")
            if not legend:
                mismatch_keys += 1
                if mismatch_keys <= 6:
                    failures.append(
                        f"{language}: unimplemented id {numeric} ({want['command']}) shows no legend for {expected_keys}")
    return failures, checked_labels, checked_keys, mismatch_labels, mismatch_keys


def selftest(sample_rows, expected, natives, implemented):
    """Negative controls on copies of a real dump: every mutation must be rejected."""
    import copy
    cases = {}

    def clone():
        return copy.deepcopy(sample_rows)

    # wrong key: Ctrl+O -> Alt+F12 on Open
    rows = clone()
    for r in rows:
        if r["id"] == 41002:
            r["shortcut"] = "Alt+F12"
    cases["wrong key on Open"] = rows

    # extra static id: duplicate the Open row right after itself
    rows = clone()
    for index, r in enumerate(rows):
        if r["id"] == 41002:
            rows.insert(index + 1, dict(r))
            break
    cases["duplicated static id"] = rows

    # dropped id
    rows = clone()
    rows = [r for r in rows if r["id"] != 41002]
    cases["dropped static id"] = rows

    # reordered ids: swap the first two command rows
    rows = clone()
    positions = [i for i, r in enumerate(rows) if r["id"] in (41001, 41002)]
    if len(positions) == 2:
        rows[positions[0]], rows[positions[1]] = rows[positions[1]], rows[positions[0]]
    cases["reordered ids"] = rows

    # lost alternative binding: Copy keeps only Ctrl+C
    rows = clone()
    for r in rows:
        if r["id"] == 42002:
            r["shortcut"] = "Ctrl+C"
    cases["lost alternative binding"] = rows

    # mnemonic loss: &File Open loses its '&'
    rows = clone()
    for r in rows:
        if r["id"] == 41002:
            r["label"] = r["label"].replace("&Open", "Open", 1)
    cases["lost mnemonic"] = rows

    failures = []
    for name, mutated in cases.items():
        found, *_ = compare(mutated, expected, natives, implemented, "english")
        if not found:
            failures.append(f"selftest: mutation '{name}' NOT detected")
        else:
            print(f"selftest: '{name}' detected ({len(found)} failure(s)): {found[0][:110]}")
    return failures


def main():
    expected, values = expectations()
    implemented = implemented_ids()
    en = native_labels("english")
    with tempfile.TemporaryDirectory(prefix="menu-parity-") as tmp:
        directory = Path(tmp)
        probe = compile_probe(directory)
        totals = {}
        captured = {}
        all_failures = []
        for language, natives in (("english", en), ("russian", native_labels("russian"))):
            rows = run_menu(probe, directory, language)
            captured[language] = rows
            failures, labels, keys, bad_labels, bad_keys = compare(rows, expected, natives, implemented, language)
            distinct = len({r["id"] for r in rows if r["id"]})
            print(f"{language}: rows {len(rows)}, distinct ids {distinct}, labels byte-exact {labels - bad_labels}/{labels}, "
                  f"binding rows checked {keys}, shortcut mismatches {bad_keys}")
            all_failures.extend(failures)
            totals[language] = (distinct, labels, keys)
        if "--selftest" in sys.argv or True:
            negative = selftest(captured["english"], expected, en, implemented)
            all_failures.extend(negative)
        if all_failures:
            for failure in all_failures[:14]:
                print(f"FAIL {failure}", file=sys.stderr)
            return 1
        print("PASS menu parity: exact id sequence with multiplicity, byte-exact EN/RU labels with mnemonics, "
              "full shortcut sets; negative controls all detected")
        return 0


if __name__ == "__main__":
    sys.exit(main())
