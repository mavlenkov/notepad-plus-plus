"""Exercise Move to Recycle Bin with a private home, XDG trash and editor session."""

from configparser import ConfigParser
from datetime import datetime
import os
from pathlib import Path
import sys
from stat import S_IMODE
from urllib.parse import unquote_to_bytes
from xml.etree import ElementTree as ET

sys.dont_write_bytecode = True
from sessions import Profile, main, work

FILE = "черновик & итог #1.rs"
LEFT, RIGHT = "сосед слева.txt", "сосед справа.txt"
BODY = b"fn main() {}\r\n" + "Кириллица".encode() + b"\0end\r\n"
DISK = b"\xef\xbb\xbf" + BODY
EDIT = "только в памяти\r\n".encode()


def prepare(directory, env, language):
    profile = Profile(directory, env)
    profile.env["NPP_UI_LANGUAGE"] = language
    ini = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus/linux-preview.ini"
    ini.parent.mkdir()
    ini.write_text("[Backup]\nKeepSessionAbsentFileEntries=true\n[File]\nAuto-detection=no\n")
    for name in (LEFT, RIGHT):
        (directory / name).write_text(name + "\n")
    (directory / FILE).write_bytes(DISK)
    # Keep the desktop trash private and on the same volume as the source.
    data = Path(profile.env["XDG_DATA_HOME"]).resolve()
    home = Path(profile.env["HOME"]).resolve()
    source = (directory / FILE).resolve()
    assert directory.resolve().is_relative_to(work.resolve()) and data.is_relative_to(directory) and home.is_relative_to(directory)
    trash = data / "Trash"
    trash.mkdir(mode=0o700)
    for sub in ("files", "info"):
        (trash / sub).mkdir(mode=0o700)
    assert source.stat().st_dev == home.stat().st_dev == (trash / "files").stat().st_dev
    return profile, trash


def session_xml(profile, missing=False):
    root = ET.Element("NotepadPlus")
    session = ET.SubElement(root, "Session", activeView="0")
    for tag, files, active in (("mainView", [LEFT, FILE], "1" if missing else "0"), ("subView", [FILE, RIGHT], "1")):
        view = ET.SubElement(session, tag, activeIndex=active)
        for name in files:
            ET.SubElement(view, "File", filename=str(profile.directory / name))
    path = profile.directory / "work.xml"
    ET.ElementTree(root).write(path, encoding="utf-8")
    return path


def snapshot(path):
    root = ET.parse(path).find("Session")
    return [[(Path(item.get("filename")).name, item) for item in root.find(view).findall("File")] for view in ("mainView", "subView")]


def inspect_trash(trash, source, *, contents=DISK, link=None):
    files = list((trash / "files").iterdir())
    assert len(files) == 1, files
    if link is None:
        assert files[0].read_bytes() == contents
    else:
        assert files[0].is_symlink() and os.readlink(files[0]) == link
    infos = list((trash / "info").iterdir())
    assert len(infos) == 1 and infos[0].name == files[0].name + ".trashinfo", infos
    metadata = ConfigParser(interpolation=None)
    metadata.read(infos[0], encoding="utf-8")
    info = metadata["Trash Info"]
    assert unquote_to_bytes(info["Path"]) == os.fsencode(source), info["Path"]
    assert datetime.fromisoformat(info["DeletionDate"])


def refusal(profile, source):
    if os.geteuid() == 0:
        # A privileged test process can bypass directory permissions. Only that
        # process receives a service stub, with the real XDG trash still isolated.
        stub = profile.directory / "test-bin"
        stub.mkdir()
        command = stub / "gio"
        command.write_text('#!/bin/sh\n[ "$1" = trash ] || exit 2\nfor arg do last="$arg"; done\n'
                           '[ "$last" = "$NPP_TEST_TRASH_SOURCE" ] || exit 2\n'
                           'printf "%s" "$last" > refused-call\nexit 1\n')
        command.chmod(0o700)
        prior = profile.env["PATH"]
        profile.env.update(PATH=str(stub) + os.pathsep + prior, NPP_TEST_TRASH_SOURCE=str(source))
        try:
            profile.run("refusal")
        finally:
            profile.env["PATH"] = prior
            del profile.env["NPP_TEST_TRASH_SOURCE"]
        assert (profile.directory / "refused-call").read_bytes() == os.fsencode(source)
    else:
        mode = S_IMODE(profile.directory.stat().st_mode)
        profile.directory.chmod(0o500)
        try:
            assert not os.access(profile.directory, os.W_OK)
            profile.run("refusal")
        finally:
            profile.directory.chmod(mode)


def exercise(directory, env):
    for language in ("english", "russian"):
        profile, trash = prepare(directory / language, env, language)
        source = profile.directory / FILE
        xml = session_xml(profile)
        profile.run("prepare", "-openSession", str(xml))
        groups = snapshot(profile.session / "session.xml")
        a, b = groups[0][1][1], groups[1][0][1]
        backup = profile.session / a.get("backupFilePath")
        assert a.get("linuxId") == b.get("linuxId") and a.get("backupFilePath") == b.get("backupFilePath") and backup.read_bytes() == BODY + EDIT
        if language == "russian":
            refusal(profile, source)
            assert source.read_bytes() == DISK and not any((trash / "files").iterdir())
            print("PASS trash refusal reports the localized error and preserves both dirty views, disk and history", flush=True)
            profile.run("changed-during-question")
            assert source.read_bytes() == b"external replacement\n" and not any((trash / "files").iterdir())
            source.write_bytes(DISK)
            print("PASS file replaced while confirmation is open survives unchanged in the source directory", flush=True)
        profile.run("trash")
        assert not source.exists() and not backup.exists()
        for edition in ("session.xml", "session.xml.bak"):
            assert [[name for name, _ in view] for view in snapshot(profile.session / edition)] == [[LEFT], [RIGHT]], edition
        inspect_trash(trash, source)
        profile.run("restart")
        missing = session_xml(profile, missing=True)
        profile.run("placeholder", "-nosession", "-openSession", str(missing))
        inspect_trash(trash, source)
        assert not source.exists()
        assert all((profile.directory / name).read_text() == name + "\n" for name in (LEFT, RIGHT))
        print(f"PASS {language}: menu, Escape, secondary tab context menu, localized confirmation, exact trash bytes and metadata, private snapshots, restart, missing file and draft", flush=True)

    appended, trash = prepare(directory / "append", env, "russian")
    source = appended.directory / FILE
    appended.run("prepare", "-openSession", str(session_xml(appended)))
    appended.run("append-during-question")
    assert not source.exists()
    inspect_trash(trash, source, contents=DISK + b"external append\r\n")
    print("PASS append during confirmation preserves the inode and moves the current disk bytes, excluding the unsaved buffer", flush=True)

    links, trash = prepare(directory / "links", env, "russian")
    source = links.directory / FILE
    backing = "исходные байты"
    source.rename(links.directory / backing)
    source.symlink_to(backing)
    links.run("link", "-nosession", "-openSession", str(session_xml(links)))
    assert not source.is_symlink() and (links.directory / backing).is_symlink()
    inspect_trash(trash, source, link=backing)
    print("PASS a dangling open link remains eligible; after a symlink loop forms only the requested link enters Trash", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"))
