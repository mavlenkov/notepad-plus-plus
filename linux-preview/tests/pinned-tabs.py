"""Check pinned tabs and colours across real editor windows on a private X11 display."""

from pathlib import Path
import sys
from xml.etree import ElementTree

sys.dont_write_bytecode = True
import sessions


def exported(path):
    view = ElementTree.parse(path).find("./Session/mainView")
    assert view is not None
    return (int(view.get("activeIndex")),
            [(Path(item.get("filename")).name, item.get("tabPinned"), item.get("tabColourId"))
             for item in view.findall("File")])


def exercise(root, env):
    env = dict(env, NPP_PIN_TEST_DISPLAY=env["DISPLAY"])
    overflow = sessions.Profile(root / "overflow", env)
    files = [f"Document-{n:02}.txt" for n in range(1, 19)]
    for name in files:
        (overflow.directory / name).write_text(name + "\n", encoding="utf-8")
    overflow.run("pin-overflow", *files)
    print("PASS narrow bar with 18 files, off-bar drag, both scroll arrows and background pin/close with cancellation")
    names = ["A.txt", "B.txt", "C.txt", "D.txt"]
    for stage in ("pin-moves", "pin-group", "pin-colours", "pin-save"):
        profile = sessions.Profile(root / stage, env)
        for name in names:
            (profile.directory / name).write_text(name + "\n", encoding="utf-8")
        paths = names[:3] if stage == "pin-save" else names
        profile.run(stage, *paths)
        assert all((profile.directory / name).read_text() == name + "\n" for name in names)
        if stage == "pin-moves":
            print("PASS pin button and menu, partitioned drag and shortcuts, MRU, Ctrl+W, middle/close button, single tab")
        elif stage == "pin-group":
            print("PASS close all except pinned, cancel after clean tabs, discard pending edit and normal Close All")
        elif stage == "pin-colours":
            print("PASS five coloured menu icons, active stripes, inactive fills and reset on a pinned document")
        else:
            assert exported(profile.directory / "export.xml") == (1, [
                ("C.txt", "yes", "4"), ("A.txt", "yes", "-1"), ("B.txt", "no", "1")])
            profile.run("pin-reopen")
            profile.run("pin-import", "-nosession")
            profile.run("pin-reopen")
            print("PASS pinned order, active file, visible colours in XML export/import and two restarts")

    profile = sessions.Profile(root / "mixed", env)
    for name in [*names, "E.txt"]:
        (profile.directory / name).write_text(name + "\n", encoding="utf-8")
    document = ElementTree.Element("NotepadPlus")
    session = ElementTree.SubElement(document, "Session", activeView="0")
    view = ElementTree.SubElement(session, "mainView", activeIndex="2")
    for name, pinned, colour in [("C.txt", "no", "-1"), ("E.txt", "yes", "0"),
                                 ("B.txt", "no", "2"), ("A.txt", "yes", "4")]:
        ElementTree.SubElement(view, "File", filename=name, tabPinned=pinned, tabColourId=colour)
    ElementTree.ElementTree(document).write(profile.directory / "mixed.xml", encoding="utf-8", xml_declaration=True)
    profile.run("pin-mixed", *names)
    assert exported(profile.directory / "after-import.xml") == (3, [
        ("D.txt", "yes", "3"), ("A.txt", "yes", "4"), ("E.txt", "yes", "0"),
        ("B.txt", "no", "2"), ("C.txt", "no", "-1")])
    profile.run("pin-mixed-reopen")
    assert (profile.directory / "B.txt").read_text() == "B.txt\n"
    print("PASS interleaved XML merges into open tabs, preserves dirty selection and unrelated pins, changes colours")


if __name__ == "__main__":
    sessions.main(exercise=exercise, probe_source=Path(__file__).with_suffix(".cpp"))
