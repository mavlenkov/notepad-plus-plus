#!/usr/bin/env python3
"""Pack the upstream autoCompletion API dictionaries of PowerEditor/installer/APIs
into a binary Qt resource shipped with the package, like ui-language-data.py does
for translations. The XML files are validated while packing so a corrupt dictionary
cannot ship silently."""

import fcntl
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

preview = Path(__file__).resolve().parent
upstream = preview.parent / "PowerEditor"


def build():
    work = preview / "work"
    work.mkdir(exist_ok=True)
    directory = upstream / "installer" / "APIs"
    inputs = [Path(__file__), directory, *sorted(directory.glob("*.xml"))]
    pack = work / "api-dictionaries.rcc"
    with (work / "api-dictionaries.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if pack.is_file() and pack.stat().st_size and all(path.stat().st_mtime_ns <= pack.stat().st_mtime_ns for path in inputs):
            return
        output = work / "api-dictionaries"
        output.mkdir(exist_ok=True)
        resource = ET.Element("RCC")
        entries = ET.SubElement(resource, "qresource", prefix="/npp/apis")
        count = 0
        for path in sorted(directory.glob("*.xml")):
            root = ET.parse(path).getroot()
            if root.tag != "NotepadPlus" or root.find("AutoComplete") is None:
                raise ValueError(f"Malformed API dictionary {path}")
            target = output / path.name
            target.write_bytes(path.read_bytes())
            ET.SubElement(entries, "file").text = path.name
            count += 1
        if count < 30:
            raise ValueError(f"Only {count} API dictionaries found, the installer set is larger")
        ET.ElementTree(resource).write(output / "api-dictionaries.qrc", encoding="utf-8")
        libexec = subprocess.check_output(["pkg-config", "--variable=libexecdir", "Qt6Core"], text=True).strip()
        pending = pack.with_suffix(".rcc.new")
        subprocess.run([Path(libexec) / "rcc", "--binary", output / "api-dictionaries.qrc", "-o", pending], check=True)
        pending.replace(pack)


if __name__ == "__main__":
    build()
