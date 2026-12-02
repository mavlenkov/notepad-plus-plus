"""Exercise the XML Tools pilot plugin in the real editor on a private X11 display."""

import sys
from pathlib import Path

sys.dont_write_bytecode = True
from sessions import Profile, main, work

BODY = (
    '<?xml version="1.0"?>\r\n<root><head/><piece extra="1" more="2"><a>Кириллица</a>'
    '<empty></empty></piece><tail>конец</tail></root>'
).encode()
SAMPLE = b"\xef\xbb\xbf" + BODY
NAMESPACED = '<x:корень xmlns:x="urn:пример" xmlns="urn:default"><x:элемент атрибут="значение">Привет 🌍</x:элемент><дочерний/></x:корень>\n'.encode()
INVALID = {
    "roots": b"<first/><second/>",
    "attrs": b'<a name="1" name="2"/>',
    "amp": "<root>Соль & перец</root>".encode(),
}


def exercise(root, env):
    profile = Profile(root / "main", env)
    profile.env["NPP_UI_LANGUAGE"] = "english"
    fixture = profile.directory / "образец.xml"
    fixture.write_bytes(SAMPLE)
    profile.run("xmltools-main", "-nosession", str(fixture))
    print("PASS xmltools-main: upstream-order menu, selection-scoped formatting matching the upstream engine, "
          "single-step undo, tabs/spaces width, autoclose, disk untouched until save", flush=True)

    profile = Profile(root / "valid", env)
    profile.env["NPP_UI_LANGUAGE"] = "english"
    fixture = profile.directory / "пространства.xml"
    fixture.write_bytes(NAMESPACED)
    profile.run("xmltools-valid", "-nosession", str(fixture))
    assert fixture.read_bytes() == NAMESPACED
    print("PASS xmltools-valid: namespaced cyrillic XML accepted, file untouched", flush=True)

    for name, data in INVALID.items():
        profile = Profile(root / name, env)
        profile.env["NPP_UI_LANGUAGE"] = "english"
        fixture = profile.directory / "битый.xml"
        fixture.write_bytes(data)
        profile.run(f"xmltools-{name}", "-nosession", str(fixture))
        assert fixture.read_bytes() == data
    print("PASS xmltools-invalid: multiple roots, duplicate attribute and raw ampersand rejected "
          "with line/column positions, buffer and disk untouched", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"), work / "xmltools-check")
