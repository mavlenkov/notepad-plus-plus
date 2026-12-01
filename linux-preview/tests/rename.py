"""Exercise file and tab renaming in the editor, including two sessions on disk."""

from pathlib import Path
import sys
from xml.etree import ElementTree as ET

sys.dont_write_bytecode = True
from sessions import Profile, main

SOURCE = "исходный.txt"
OCCUPIED = "открытая цель.txt"
DEST = Path("другая папка") / "новое имя.rs"
DISK = b"\xef\xbb\xbfalpha line\r\n" + "кириллица".encode() + b"\x00end\r\n"
DRAFT = "На проверку.txt"
DRAFT_TEXT = "Первая строка документа\nЗдесь сохранён черновик.\n".encode()


def fixture(directory, env):
    profile = Profile(directory, env)
    ini = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus/linux-preview.ini"
    ini.parent.mkdir()
    ini.write_text("[Backup]\nKeepSessionAbsentFileEntries=true\n[File]\nAuto-detection=no\n"
                   "[NewDocDefaultSettings]\nuseContentAsTabName=true\n")
    return profile


def entries(profile):
    session = ET.parse(profile.session / "session.xml").getroot().find("Session")
    return [view.findall("File") for view in (session.find("mainView"), session.find("subView"))]


def exercise(directory, env):
    files = fixture(directory / "files", env)
    src = files.directory / SOURCE
    target = files.directory / DEST
    occupied = files.directory / OCCUPIED
    target.parent.mkdir()
    src.write_bytes(DISK)
    occupied.write_bytes(b"another opened file\n")
    target.write_bytes(b"target contents before overwrite\n")
    files.run("file", OCCUPIED, SOURCE)
    assert not src.exists() and target.read_bytes() == DISK
    assert occupied.read_bytes() == b"another opened file\n"
    views = entries(files)
    assert [Path(item.get("filename")) for item in views[0]] == [occupied, target]
    assert [Path(item.get("filename")) for item in views[1]] == [target]
    assert views[0][1].get("linuxId") == views[1][0].get("linuxId")
    assert not views[0][1].get("backupFilePath")
    files.run("file-restored")
    print("PASS named file: escape, open target, declined and accepted overwrite, dirty clones, byte-exact move, save, undo and restart", flush=True)

    external = fixture(directory / "external", env)
    (external.directory / SOURCE).write_bytes(DISK)
    (external.directory / OCCUPIED).write_text("other")
    (external.directory / DEST.parent).mkdir()
    external.run("external", OCCUPIED, SOURCE)
    assert not (external.directory / SOURCE).exists()
    assert (external.directory / DEST).read_bytes() == b"independent contents on disk\n"
    print("PASS external change: Rename moves the disk version, explicit language survives, declining Save preserves disk and pending text", flush=True)

    drafts = fixture(directory / "drafts", env)
    drafts.run("draft")
    both = entries(drafts)
    assert all(len(group) == 1 for group in both), "the other, clean empty, draft is omitted"
    a, b = (group[0] for group in both)
    assert all(item.get("untitleTabRenamed") == "yes" and not item.get("linuxContentNamed") for item in (a, b))
    assert a.get("linuxId") == b.get("linuxId") and a.get("backupFilePath") == b.get("backupFilePath")
    assert (drafts.session / a.get("backupFilePath")).read_bytes() == DRAFT_TEXT
    drafts.run("draft-restored")
    assert not (drafts.directory / DRAFT).exists()
    print("PASS manual draft title: whitespace, duplicate, both panes, snapshot and suggested Save As name after restart", flush=True)

    missing = fixture(directory / "absent", env)
    existing = missing.directory / OCCUPIED
    existing.write_text("present")
    doc = ET.Element("NotepadPlus")
    session = ET.SubElement(doc, "Session", activeView="0")
    view = ET.SubElement(session, "mainView", activeIndex="1")
    ET.SubElement(view, "File", filename=str(existing))
    ET.SubElement(view, "File", filename=str(missing.directory / "нет.txt"))
    ET.SubElement(session, "subView", activeIndex="0")
    ET.ElementTree(doc).write(missing.directory / "test.xml", encoding="utf-8")
    missing.run("placeholder", "-nosession", "-openSession", "test.xml")
    assert not (missing.directory / "нет.txt").exists()
    print("PASS Rename disabled for an unavailable placeholder and enabled for the adjacent named file", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"))
