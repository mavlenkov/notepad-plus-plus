"""Restore unavailable local files through the editor's real sessions and dialogs."""

from configparser import ConfigParser
from pathlib import Path
import sys
from xml.etree import ElementTree as ET

sys.dont_write_bytecode = True
from sessions import Profile, main

SHARED, NEIGHBOR, SECOND = "общий.rs", "сосед.txt", "второй.txt"
DIRTY, LOCKED, RIGHT = "правка.txt", "защищён.txt", "справа.txt"
SOURCE = b"".join(f"fn row_{n}() {{\n    let number = {n};\n}}\n".encode() for n in range(60))
EDIT = "исходный текст\n".encode()
BACKUP = EDIT + "правка в памяти".encode()
INPUT = "исходная сессия.xml"


def settings(profile, keep=True, detection="no"):
    path = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "linux-preview.ini"
    path.parent.mkdir(exist_ok=True)
    ini = ConfigParser(interpolation=None, strict=False)
    ini.optionxform = str
    ini.read(path, encoding="utf-8")
    for group, key, value in (("Backup", "KeepSessionAbsentFileEntries", str(keep).lower()),
                              ("File", "Auto-detection", detection)):
        if not ini.has_section(group):
            ini.add_section(group)
        ini.set(group, key, value)
    with path.open("w", encoding="utf-8") as stream:
        ini.write(stream, space_around_delimiters=False)


def create(profile):
    directory = profile.directory
    (directory / SHARED).write_bytes(SOURCE)
    for filename in (NEIGHBOR, SECOND, LOCKED, RIGHT):
        (directory / filename).write_text(filename + "\n")
    (directory / DIRTY).write_bytes(EDIT)
    (directory / LOCKED).chmod(0o444)
    (directory / "резерв извне.txt").write_text("manual XML must not load this backup")
    doc = ET.Element("NotepadPlus")
    session = ET.SubElement(doc, "Session", activeView="1")
    for view_name, names, anchor, caret in (("mainView", [SHARED, NEIGHBOR, SECOND, DIRTY, LOCKED], 31, 8),
                                            ("subView", [RIGHT, SHARED], 7, 53)):
        view = ET.SubElement(session, view_name, activeIndex="1")
        for name in names:
            item = ET.SubElement(view, "File", filename=str(directory / name))
            if name == SHARED:
                item.attrib.update(lang="Rust", startPos=str(anchor), endPos=str(caret))
                ET.SubElement(item, "Mark", line="2")
            if name == SECOND:
                item.set("backupFilePath", str(directory / "резерв извне.txt"))
    xml = directory / INPUT
    ET.ElementTree(doc).write(xml, encoding="utf-8", xml_declaration=True)
    return xml.read_bytes()


def rows(xml):
    session = ET.parse(xml).getroot().find("Session")
    return [[(Path(item.get("filename")).name, item) for item in session.find(group).findall("File")]
            for group in ("mainView", "subView")]


def verify_snapshot(profile, kept, present=()):
    paths = rows(profile.session / "session.xml")
    names = [[filename for filename, _ in group] for group in paths]
    main = [name for name in (SHARED, NEIGHBOR, SECOND, DIRTY, LOCKED) if kept or name not in (SHARED, SECOND)]
    assert names == [main, [RIGHT, SHARED] if kept else [RIGHT]], names
    shared_ids = set()
    for index, group in enumerate(paths):
        for filename, item in group:
            ref = item.get("backupFilePath")
            if filename == DIRTY:
                assert item.get("linuxDirty") == "yes" and ref and Path(ref).name == ref, item.attrib
                assert (profile.session / ref).read_bytes() == BACKUP
                continue
            assert item.get("linuxDirty") == "no" and not ref, item.attrib
            if filename == SHARED:
                shared_ids.add(item.get("linuxId"))
                assert (int(item.get("startPos")), int(item.get("endPos"))) == [(31, 8), (7, 53)][index], item.attrib
                assert any(mark.get("line") == "2" for mark in item.findall("Mark")), item.attrib
    assert not kept or len(shared_ids) == 1 and None not in shared_ids
    assert [file.read_bytes() for file in profile.session.glob("buffer-*.utf8")] == [BACKUP], "only the dirty document needs a backup"
    for name in (SHARED, SECOND, DIRTY):
        assert (profile.directory / name).exists() == (name in present), name


def exercise(root, env):
    for decision in ("yes", "no", "off"):
        profile = Profile(root / ("automatic-" + decision), env)
        original_xml = create(profile)
        settings(profile)
        profile.run("seed", "-openSession", INPUT)
        for name in (SHARED, SECOND, DIRTY):
            (profile.directory / name).rename(profile.directory / (name + ".disk"))
        verify_snapshot(profile, True)
        settings(profile, keep=decision != "off")
        profile.run("auto-" + decision)
        verify_snapshot(profile, decision == "yes")
        if decision == "yes":
            exported = rows(profile.directory / "экспорт.xml")
            assert [[name for name, _ in group] for group in exported] == [[NEIGHBOR, LOCKED], [RIGHT]]
            settings(profile, detection="yes")
            profile.run("return-no")
            verify_snapshot(profile, True, (SHARED,))
            settings(profile, detection="auto")
            profile.run("return-silent")
            verify_snapshot(profile, True, (SHARED, SECOND))
            assert (profile.directory / SHARED).read_bytes() == SOURCE
            assert (profile.directory / SECOND).read_text() == SECOND + "\n"
        else:
            profile.run("skipped-again")
            verify_snapshot(profile, False)
        assert (profile.directory / INPUT).read_bytes() == original_xml
        print("PASS automatic session:", decision, "and restart", flush=True)

    for decision in ("yes", "no", "off"):
        profile = Profile(root / ("manual-" + decision), env)
        original_xml = create(profile)
        settings(profile, keep=decision != "off", detection="yes" if decision == "yes" else "no")
        for name in (SHARED, SECOND):
            (profile.directory / name).rename(profile.directory / (name + ".disk"))
        profile.run("manual-" + decision, "-nosession")
        assert (profile.directory / INPUT).read_bytes() == original_xml
        if decision == "yes":
            assert (profile.directory / SHARED).read_bytes() == SOURCE
            second = profile.directory / SECOND
            assert second.read_bytes() == (profile.directory / (SECOND + ".disk")).read_bytes()
            second.unlink()
        else:
            assert not (profile.directory / SHARED).exists()
        assert not (profile.directory / SECOND).exists()
        print("PASS manual session:", decision, "and original XML unchanged", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"))
