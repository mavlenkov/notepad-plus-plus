"""Export the original control characters, nonprinting marks and view colours."""

import argparse
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET


def representations(source, name):
    declaration = rf"const char\*,\s*3>,\s*(\d+)>\s+{name}\s*\{{\s*\{{(.*?)\n\s*\}}\s*\}};"
    table = re.search(declaration, source, re.S)
    if table is None:
        raise ValueError(f"Missing {name}")
    rows = []
    for line in table[2].splitlines():
        row = line.split("//", 1)[0].strip()
        if not row:
            continue
        match = re.fullmatch(r'\{\s*("[^"]+"),\s*("[^"]+"),\s*"U\+[0-9A-F]+"\s*\},?', row)
        if not match:
            raise ValueError(f"Invalid {name} entry: {row}")
        rows.append(f"{{{match[1]}, {match[2]}}},")
    if len(rows) != int(table[1]):
        raise ValueError(f"Incomplete {name}")
    return rows


def colours(path):
    root = ET.parse(path)

    def scintilla_colour(style, attribute):
        colour = root.find(f".//GlobalStyles/WidgetStyle[@name='{style}']").attrib[attribute]
        return "0x" + colour[4:6] + colour[2:4] + colour[:2]

    return ", ".join((scintilla_colour("White space symbol", "fgColor"),
                      scintilla_colour("Indent guideline style", "fgColor"),
                      scintilla_colour("Indent guideline style", "bgColor")))


def generate():
    src = Path(__file__).resolve().parent.parent / "PowerEditor/src"
    source = (src / "ScintillaComponent/ScintillaEditView.cpp").read_text(encoding="utf-8-sig")
    result = []
    for identifier, name in (("controlCharacters", "g_ccUniEolChars"), ("nonPrinting", "g_nonPrintingChars")):
        result.append(f"static constexpr Representation {identifier}[]{{")
        result.extend(representations(source, name))
        result.append("};")
    result.append("static constexpr Colours colours[]{")
    for path in (src / "stylers.model.xml", src.parent / "installer/themes/DarkModeDefault.xml"):
        result.append("{" + colours(path) + "},")
    result.append("};")
    return "\n".join(result) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, nargs="?")
    output = parser.parse_args().output
    data = generate()
    if output is None:
        sys.stdout.write(data)
    elif not output.exists() or output.read_text(encoding="utf-8") != data:
        pending = output.with_name(output.name + ".new")
        pending.write_text(data, encoding="utf-8")
        pending.replace(output)
