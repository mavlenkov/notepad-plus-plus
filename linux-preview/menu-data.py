"""Generate the Qt menu table from the Notepad++ resources in this checkout."""

import argparse
from collections import defaultdict
from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET


SRC = Path(__file__).resolve().parents[1] / "PowerEditor" / "src"


@dataclass
class Entry:
    kind: str
    label: str = ""
    command: str = ""
    children: list = field(default_factory=list)


def read_menu(lines):
    if next(lines) != "BEGIN":
        raise ValueError("Missing BEGIN in the Notepad++ menu resource")
    entries = []
    for line in lines:
        if line == "END":
            return entries
        if line == "MENUITEM SEPARATOR":
            entries.append(Entry("Separator"))
            continue
        item = re.fullmatch(r'POPUP "((?:[^"]|"")*)"', line)
        if item:
            entries.append(Entry("Menu", item[1].replace('""', '"'), children=read_menu(lines)))
            continue
        item = re.fullmatch(r'MENUITEM\s+"((?:[^"]|"")*)"\s*,\s*(\w+)(?:,\s*\w+)*', line)
        if not item:
            raise ValueError(f"Unexpected Notepad++ menu resource line: {line}")
        entries.append(Entry("Command", item[1].replace('""', '"'), item[2]))
    raise ValueError("Missing END in the Notepad++ menu resource")


def read_ids():
    ids = {}
    for line in (SRC / "menuCmdID.h").read_text(encoding="utf-8").splitlines():
        definition = re.match(r"\s*#define\s+(\w+)\s+([^/]+)", line)
        if definition:
            terms = definition[2].strip().strip("()").split("+")
            ids[definition[1]] = sum(int(t, 0) if t[0].isdigit() else ids[t]
                                     for t in map(str.strip, terms))
    return ids


def read_positions():
    source = (SRC / "localization.cpp").read_text(encoding="utf-8")
    table = source.split("g_menuFolderPositions[]{", 1)[1].split("};", 1)[0]
    positions = {}
    for x, y, z, key in re.findall(r'{\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*"([^"]+)"\s*}', table):
        positions[key] = tuple(n for n in map(int, (x, y, z)) if n >= 0)
    return positions


def read_keys():
    source = (SRC / "Parameters.cpp").read_text(encoding="utf-8")
    names_source = (SRC / "WinControls/shortcut/shortcut.cpp").read_text(encoding="utf-8")
    names = dict((key, name) for name, key in re.findall(r'^\s*{\s*"([^"]+)",\s*(VK_\w+)\s*}', names_source, re.M))
    aliases = {
        "BACK": "Backspace", "TAB": "Tab", "RETURN": "Return", "SPACE": "Space",
        "PRIOR": "PgUp", "NEXT": "PgDown", "INSERT": "Ins", "DELETE": "Del",
        "ADD": "Num++", "SUBTRACT": "Num+-", "DIVIDE": "Num+/",
        "UP": "Up", "DOWN": "Down", "LEFT": "Left", "RIGHT": "Right",
    }

    def key_pair(vkey, ctrl, alt, shift):
        prefix = "".join(name + "+" for name, enabled in zip(("Ctrl", "Alt", "Shift"), (ctrl, alt, shift))
                         if enabled == "true")
        code = vkey.removeprefix("VK_")
        if code.startswith("NUMPAD"):
            portable = "Num+" + code.removeprefix("NUMPAD")
        else:
            portable = aliases.get(code, names[vkey])
        return prefix + portable, prefix + names[vkey]

    # Win32 menu text shows the last assignment for a command. Earlier assignments
    # (e.g. Ctrl+Insert for Copy) still work as alternate shortcuts.
    keys = defaultdict(list)
    display = {}
    win = source.split("WinMenuKeyDefinition winKeyDefs[]", 1)[1].split("};", 1)[0]
    for match in re.finditer(r"^\s*{\s*(VK_\w+),\s*(IDM_\w+),\s*(\w+),\s*(\w+),\s*(\w+),", win, re.M):
        vkey, command, *modifiers = match.groups()
        if vkey != "VK_NULL":
            portable, display[command] = key_pair(vkey, *modifiers)
            keys[command].insert(0, portable)

    # Scintilla forwards some of its commands to the menu. Subsequent definitions
    # with the same SCI id supply aliases even when their menu id field is zero.
    sci = source.split("ScintillaKeyDefinition scintKeyDefs[]", 1)[1].split("};", 1)[0]
    redirected = {}
    shortcuts = defaultdict(list)
    pattern = r'^\s*{L"[^"]*",\s*(SCI_\w+),\s*(\w+),\s*(\w+),\s*(\w+),\s*(\w+),\s*(\w+)\s*}'
    for sci_id, ctrl, alt, shift, vkey, command in re.findall(pattern, sci, re.M):
        if command != "0":
            redirected[sci_id] = command
        if vkey != "0":
            shortcuts[sci_id].append((vkey, ctrl, alt, shift))
    for sci_id, command in redirected.items():
        pairs = [key_pair(*shortcut) for shortcut in shortcuts[sci_id]]
        if pairs:
            keys[command] = [portable for portable, _ in pairs]
            display[command] = " / ".join(label for _, label in pairs)
    return keys, display


def tab_context():
    source = (SRC / "NppNotification.cpp").read_text(encoding="utf-8")
    block = source.split("else // default tab context menu", 1)[1].split("_tabPopupMenu.create", 1)[0]
    ids = read_ids()
    labels = {int(item.attrib["CMDID"]): item.attrib for item in
              ET.parse(SRC.parent / "installer/nativeLang/russian.xml").findall(".//Menu/TabBar/Item")}
    groups = {}
    rows = []
    calls = re.findall(r'itemUnitArray\.push_back\(MenuItemUnit\((.*?)\)\);', block)
    if not calls:
        raise ValueError("Missing default tab context menu")
    for call in calls:
        command, default, folder = re.fullmatch(r'(\w+), (?:L"([^"]+)"|NULL)(?:, L"([^"]+)")?', call).groups()
        group = ""
        if folder:
            index = groups.setdefault(folder, len(groups))
            group = labels[index]["name"]
        item = labels.get(ids.get(command), {})
        values = (item.get("name", default or ""), group, item.get("alternativeName", ""))
        strings = ", ".join(json.dumps(s, ensure_ascii=False) for s in values)
        rows.append(f"{{{command}, {strings}}},")
    return "\n".join(rows) + "\n"


def generate():
    resource = (SRC / "Notepad_plus.rc").read_text(encoding="utf-8-sig")
    rows = resource.split("IDR_M30_MENU MENU", 1)[1].splitlines()
    menu = read_menu(iter(line.strip() for line in rows if line.strip() and not line.lstrip().startswith("//")))
    language = ET.parse(SRC.parent / "installer/nativeLang/russian.xml").find(".//Menu/Main")
    ids = read_ids()
    positions = read_positions()
    commands = {int(item.attrib["id"]): item.attrib["name"] for item in language.findall("./Commands/Item")}
    folders = {positions[item.attrib[key]]: item.attrib["name"]
               for section, key in (("Entries", "menuId"), ("SubEntries", "subMenuId"))
               for item in language.findall(f"./{section}/Item") if item.attrib[key] in positions}
    keys, display = read_keys()

    # The Win32 resource contains both layouts. init() removes one before
    # localization so MenuPosition indices refer to the 13 remaining main menus.
    language_index = positions["language"][0]
    defaults = (SRC / "Parameters.h").read_text(encoding="utf-8")
    compact = re.search(r"\b_isLangMenuCompact\s*=\s*(true|false)\b", defaults)[1] == "true"
    if menu[language_index].label != menu[language_index + 1].label:
        raise ValueError("Expected the normal and compact language menus side by side")
    del menu[language_index if compact else language_index + 1]
    hide_right = re.search(r"\b_hideMenuRightShortcuts\s*=\s*(true|false)\b", defaults)[1] == "true"

    # LastRecentFileList inserts these commands at runtime before Exit.
    file_items = menu[positions["file"][0]].children
    exit_index = next(i for i, item in enumerate(file_items) if item.command == "IDM_FILE_EXIT")
    recent = ("IDM_FILE_RESTORELASTCLOSEDFILE", "IDM_OPEN_ALL_RECENT_FILE", "IDM_CLEAN_RECENT_FILE_LIST")
    file_items[exit_index:exit_index] = [Entry("RecentCommand", command=command) for command in recent]

    def entries(items, parent=()):
        for index, item in enumerate(items):
            path = parent + (index,)
            label = item.label
            kind = item.kind
            hint = ""
            bindings = ""
            if item.command in ("IDM_WINDOW_MRU_FIRST", "IDM_DROPLIST_LIST"):
                continue  # The two lists are populated with the user's open tabs.
            if path == positions["Window"]:
                kind = "Window"
            if not parent and label in ("＋", "▼", "✕"):
                if hide_right:
                    continue
                kind = "DropList" if item.kind == "Menu" else "QuickCommand"
            elif item.kind in ("Command", "RecentCommand"):
                label = commands.get(ids[item.command], label)
                hint = display.get(item.command, "")
                bindings = "; ".join(keys[item.command])
            else:
                label = folders.get(path, label)
            strings = ", ".join(json.dumps(s, ensure_ascii=False) for s in (label, hint, bindings))
            yield f"{{{len(parent)}, Kind::{kind}, {item.command or '0'}, {strings}}},"
            yield from entries(item.children, path)

    return "\n".join(entries(menu)) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", nargs="?", type=Path, help="Write to this file (default: stdout)")
    parser.add_argument("--tab-context", action="store_true", help="Emit the default tab context menu")
    args = parser.parse_args()
    output = args.output
    table = tab_context() if args.tab_context else generate()
    if output:
        output.write_text(table, encoding="utf-8")
    else:
        sys.stdout.write(table)
