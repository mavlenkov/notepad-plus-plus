"""Export the built-in toolbar order, separators and default light/dark images."""

import os
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def write_if_changed(path, data):
    if path.exists() and path.read_bytes() == data:
        return
    pending = path.with_name(path.name + ".new")
    pending.write_bytes(data)
    pending.replace(path)


def generate(data_path, qrc_path):
    src = Path(__file__).resolve().parent.parent / "PowerEditor" / "src"
    cpp = (src / "Notepad_plus.cpp").read_text(encoding="utf-8-sig")
    table = re.search(r"ToolBarButtonUnit\s+toolBarIcons\[\]\s*\{(.*?)\n\s*\};", cpp, re.S)
    if not table:
        raise ValueError("toolBarIcons[] not found")
    # Strip comments before splitting the flat rows of ToolBarButtonUnit.
    body = re.sub(r"//[^\n]*", "", table[1])
    rc = (src / "Notepad_plus.rc").read_text(encoding="utf-8-sig")
    images = dict(re.findall(r'^\s*(\w+)\s+(?:ICON|BITMAP)\s+"([^"]+)"', rc, re.M))
    root = ET.Element("RCC")
    resource = ET.SubElement(root, "qresource", prefix="/toolbar")
    aliases = {}

    def icon(key):
        path = src / images[key]
        if not path.is_file():
            raise FileNotFoundError(path)
        alias = path.relative_to(src / "icons").as_posix()
        if alias not in aliases:
            ET.SubElement(resource, "file", alias=alias).text = os.path.relpath(path, qrc_path.parent)
            aliases[alias] = f'":/toolbar/{alias}"'
        return aliases[alias]

    rows = []
    for line in body.splitlines():
        if not line.strip():
            continue
        match = re.fullmatch(r"\s*\{([^{}]+)\},?\s*", line)
        if not match:
            raise ValueError(f"Unexpected toolbar row: {line}")
        columns = [value.strip() for value in match[1].split(",")]
        if len(columns) != 10:
            raise ValueError(f"Expected ten fields in toolbar row: {line}")
        command, dark, disabled, standard = (columns[i] for i in (0, 5, 6, 9))
        if command == "0":
            rows.append("{0, nullptr, nullptr, nullptr},")
        else:
            dark_disabled = "nullptr" if disabled == dark else icon(disabled)
            rows.append(f"{{{command}, {icon(standard)}, {icon(dark)}, {dark_disabled}}},")
    if not rows:
        raise ValueError("Empty toolbar")
    ET.indent(root, space="    ")
    write_if_changed(data_path, ("\n".join(rows) + "\n").encode())
    write_if_changed(qrc_path, ET.tostring(root, encoding="utf-8") + b"\n")


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
