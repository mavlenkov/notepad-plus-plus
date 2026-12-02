"""Exercise the XML Tools pilot plugin in the real editor on a private X11 display."""

import sys
from pathlib import Path

sys.dont_write_bytecode = True
from sessions import Profile, main, work

SAMPLE = (
    '<корень атрибут="значение" второй="два"><элемент имя="первый">Привет мир</элемент>'
    '<элемент имя="второй"><вложенный>текст 🌍</вложенный></элемент></корень>\n'
).encode()
BROKEN = '<корень><элемент>текст</корень>\n'.encode()


def make(profile, name, data):
    fixture = profile.directory / name
    fixture.write_bytes(data)
    return fixture


def exercise(root, env):
    profile = Profile(root / "main", env)
    profile.env["NPP_UI_LANGUAGE"] = "english"
    fixture = make(profile, "образец.xml", SAMPLE)
    profile.run("xmltools-main", "-nosession", str(fixture))
    saved = fixture.read_bytes()
    assert any(line[:1] in (b" ", b"\t") and line.lstrip().startswith(b"<") for line in saved.split(b"\n")), \
        "the saved file keeps the formatted bytes"
    print("PASS xmltools-main: pretty print/indent/linearize edit the buffer with single-step undo, "
          "disk stays untouched until save, cyrillic UTF-8 survives, path and syntax checks answer", flush=True)

    profile = Profile(root / "broken", env)
    profile.env["NPP_UI_LANGUAGE"] = "english"
    fixture = make(profile, "битый.xml", BROKEN)
    profile.run("xmltools-broken", "-nosession", str(fixture))
    assert fixture.read_bytes() == BROKEN, "the broken fixture is never modified"
    print("PASS xmltools-broken: mismatched tags reported with position, buffer and disk untouched", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"), work / "xmltools-check")
