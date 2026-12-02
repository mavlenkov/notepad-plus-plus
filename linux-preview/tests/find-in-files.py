"""Verify directory searches against editor buffers and real files on a private X11 display."""

from pathlib import Path
import sys
from xml.etree import ElementTree as ET

sys.dont_write_bytecode = True
from sessions import Profile, main, work

PROJECT = "Проект поиска #1"
DIRTY = "открытый.rs"
UTF16 = "модуль/данные.txt"
ORIGINAL = "только версия на диске\r\n".encode()
UNICODE = b"\xff\xfe" + "зима\r\n🌨 МЕТКА температура\r\n".encode("utf-16-le")


def make_files(profile):
    project = profile.directory / PROJECT
    files = {
        DIRTY: ORIGINAL,
        UTF16: UNICODE,
        "модуль/tests/вложенный.rs": b"// " + "МЕТКА\n".encode(),
        ".видимый.rs": "МЕТКА\n".encode(),
        "старый-черновик.rs": "МЕТКА\n".encode(),
        "tests/верхний.rs": "МЕТКА\n".encode(),
        "кэш/первый.rs": "МЕТКА\n".encode(),
        "модуль/кэш-2/второй.rs": "МЕТКА\n".encode(),
        "модуль/.тайник/скрытый.rs": "МЕТКА ТОЛЬКО_СКРЫТЫЙ\n".encode(),
        "README": "без расширения БЕЗ_ТОЧКИ\n".encode(),
    }
    for name, data in files.items():
        path = project / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    neighbor = profile.directory / "сосед.txt"
    neighbor.write_text("соседний документ\n")
    document = ET.Element("NotepadPlus")
    session = ET.SubElement(document, "Session", activeView="0")
    for view, entries in (("mainView", (project / DIRTY, neighbor)), ("subView", (project / DIRTY,))):
        group = ET.SubElement(session, view, activeIndex="0")
        for entry in entries:
            ET.SubElement(group, "File", filename=str(entry))
    xml = profile.directory / "views.xml"
    ET.ElementTree(document).write(xml, encoding="utf-8")
    return xml, project, files


def exercise(root, env):
    for language in ("english", "russian"):
        profile = Profile(root / language, env)
        profile.env["NPP_UI_LANGUAGE"] = language
        xml, project, files = make_files(profile)
        profile.run("find-files-search", "-openSession", str(xml))
        profile.run("find-files-history", "-nosession", str(project / DIRTY))
        assert all((project / name).read_bytes() == data for name, data in files.items())
        print(f"PASS {language}: Ctrl+Shift+F, workspace folders, dirty clone, UTF-16 result navigation, exclusions, hidden folders and independent histories", flush=True)
    spelling = Profile(root / "spellings", env)
    spelling.directory.joinpath("spelled.txt").write_bytes(bytes.fromhex("eeeffa4061") + b" replaceME")
    spelling.run("find-files-replace", "-nosession")
    assert spelling.directory.joinpath("spelled.txt").read_bytes() == bytes.fromhex("eeeffa4061") + b" done"
    print("PASS batch replacement in files keeps untouched ambiguous CP932 bytes exact", flush=True)

    slow = Profile(root / "cancel", env)
    folder = slow.directory / "Задержка"
    folder.mkdir()
    for name in ("первый.txt", "второй.txt"):
        (folder / name).write_text("ОБЩИЙ_ТЕКСТ\n", encoding="utf-8")
    slow.run("find-files-cancel", "-nosession")
    print("PASS Cancel returns while a disk read is blocked, keeping the previous group and completed matches", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"), work / "find-files-check")
