"""Verify batch replacement in files against buffers, encodings, permissions and cancellation."""

from pathlib import Path
import sys
from xml.etree import ElementTree as ET

sys.dont_write_bytecode = True
from sessions import Profile, main, work

PROJECT = "Проект замены #1"
DIRTY = "открытый.rs"
UTF16 = "модуль/данные.txt"
CLOSED = "модуль/закрытый.rs"
READONLY = "модуль/защищённый.rs"
WORD = "МЕТКА"
REPLACEMENT = "ЗАМЕНА🌨"
DISK_ORIGINAL = "диск МЕТКА\r\n".encode()
UTF16_ORIGINAL = b"\xff\xfe" + "зима\r\n🌨 МЕТКА температура\r\n".encode("utf-16-le")
CLOSED_ORIGINAL = "закрытый МЕТКА\n".encode()
READONLY_ORIGINAL = "read-only МЕТКА\n".encode()


def write_file(project, name, data):
    path = project / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def make_files(profile):
    project = profile.directory / PROJECT
    write_file(project, DIRTY, DISK_ORIGINAL)
    write_file(project, UTF16, UTF16_ORIGINAL)
    write_file(project, CLOSED, CLOSED_ORIGINAL)
    locked = write_file(project, READONLY, READONLY_ORIGINAL)
    locked.chmod(0o444)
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
    return xml, project


def replaced(data):
    return data.replace(WORD.encode(), REPLACEMENT.encode())


def utf16_replaced(data):
    body = data[2:].decode("utf-16-le").replace(WORD, REPLACEMENT)
    return data[:2] + body.encode("utf-16-le")


def assert_main_results(project):
    dirty_expected = replaced(DISK_ORIGINAL + "память МЕТКА\r\nчерновик\r\n".encode())
    assert (project / DIRTY).read_bytes() == dirty_expected
    assert (project / UTF16).read_bytes() == utf16_replaced(UTF16_ORIGINAL)
    assert (project / UTF16).read_bytes().startswith(b"\xff\xfe")
    assert (project / CLOSED).read_bytes() == replaced(CLOSED_ORIGINAL)
    assert (project / READONLY).read_bytes() == READONLY_ORIGINAL


def exercise(root, env):
    for language in ("english", "russian"):
        profile = Profile(root / language, env)
        profile.env["NPP_UI_LANGUAGE"] = language
        xml, project = make_files(profile)
        profile.run("replace-files-main", "-openSession", str(xml))
        assert_main_results(project)
        write_file(project, DIRTY, DISK_ORIGINAL)
        profile.run("replace-files-ignore", "-nosession", str(project / DIRTY))
        assert (project / DIRTY).read_bytes() == replaced(DISK_ORIGINAL)
        assert (project / READONLY).read_bytes() == READONLY_ORIGINAL
        print(f"PASS {language}: confirmation, safe Cancel default, dirty shared buffer, UTF-16 BOM/CRLF, read-only skip, history and disk-only mode", flush=True)

    safety = Profile(root / "safety", env)
    base = safety.directory / "Безопасность"
    alias = base / "ссылки"
    alias.mkdir(parents=True)
    (alias / "цель.txt").write_text("HIT\n", encoding="utf-8")
    (alias / "связь.txt").symlink_to("цель.txt")
    blocked = base / "заблокировано"
    blocked.mkdir()
    (blocked / "цель.txt").write_text("HIT\n", encoding="utf-8")
    (blocked / "цель.txt").chmod(0o666)
    blocked.chmod(0o555)
    race = base / "гонка"
    race.mkdir()
    (race / "цель.txt").write_text("HIT\n", encoding="utf-8")
    safety.run("replace-files-safety", "-nosession")
    blocked.chmod(0o755)
    assert (alias / "цель.txt").read_text(encoding="utf-8") == "HIT+\n"
    assert (blocked / "цель.txt").read_text(encoding="utf-8") == "HIT\n"
    assert (race / "цель.txt").read_text(encoding="utf-8") == "EXTERNAL\n"
    print("PASS replacement safety: physical target once, write failure and external revision are reported", flush=True)

    slow = Profile(root / "cancel", env)
    folder = slow.directory / "ЗадержкаЗамены"
    folder.mkdir()
    for name in ("первый.txt", "второй.txt"):
        (folder / name).write_text("ОБЩИЙ_ТЕКСТ\n", encoding="utf-8")
    slow.run("replace-files-cancel", "-nosession")
    changed = sum(REPLACEMENT.encode() in (folder / name).read_bytes() for name in ("первый.txt", "второй.txt"))
    unchanged = sum("ОБЩИЙ_ТЕКСТ".encode() in (folder / name).read_bytes() for name in ("первый.txt", "второй.txt"))
    assert changed == 1 and unchanged == 1, (changed, unchanged)
    print("PASS Cancel during replacement keeps the completed file and leaves the pending file unchanged", flush=True)

    exercise_stale(root, env)
    exercise_races(root, env)
    exercise_responsive(root, env)


def exercise_stale(root, env):
    # An externally modified open document: no matches means no write and no conflict
    # warning at all, while a real replacement must yield to the newer disk version.
    for mode in ("stale-nomatch", "stale-match", "disguised"):
        profile = Profile(root / mode, env)
        profile.env["NPP_UI_LANGUAGE"] = "english"
        folder = profile.directory / "targets"
        folder.mkdir()
        document = folder / "document.txt"
        document.write_bytes(b"alpha HIT\n")
        settings = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus/linux-preview.ini"
        settings.parent.mkdir(exist_ok=True)
        settings.write_text("[File]\nAuto-detection=no\n")
        profile.run(f"replace-files-{mode}", "-nosession", str(document))
        if mode == "disguised":
            assert document.read_bytes() == b"alpha HIT\x21"
        else:
            assert document.read_bytes() == b"EXTERNAL EDIT TO KEEP\nalpha HIT\n"
    print("PASS stale open documents: no false conflict without matches, external version kept with matches, "
          "same-size same-timestamp substitution detected", flush=True)


def exercise_races(root, env):
    # A concurrent writer edits the target inode while the background reader is working:
    # the replacement computed from the older snapshot must be skipped with a warning,
    # never overwriting the newer bytes. append-race lands mid-read of a multi-chunk file,
    # rewrite-race rewrites in place after the last old byte was read.
    profile = Profile(root / "append-race", env)
    profile.env["NPP_UI_LANGUAGE"] = "english"
    folder = profile.directory / "targets"
    folder.mkdir()
    document = folder / "document.txt"
    filler = (bytes(range(256)) * 4096)[:1024 * 1024]
    original = b"HIT\n" + filler + filler
    document.write_bytes(original)
    profile.env["NPP_RACE_TARGET"] = str(document)
    profile.run("replace-files-append-race", "-nosession")
    assert document.read_bytes() == original + b"other process appended a line\n"
    print("PASS append race: external append during the read survives, conflict reported, nothing written", flush=True)

    profile = Profile(root / "rewrite-race", env)
    profile.env["NPP_UI_LANGUAGE"] = "english"
    folder = profile.directory / "targets"
    folder.mkdir()
    document = folder / "document.txt"
    document.write_bytes(b"alpha HIT\n")
    profile.env["NPP_RACE_TARGET"] = str(document)
    profile.run("replace-files-rewrite-race", "-nosession")
    assert document.read_bytes() == b"rewritten!"
    print("PASS rewrite race: in-place rewrite during the read survives, conflict reported, nothing written", flush=True)


def exercise_responsive(root, env):
    profile = Profile(root / "responsive", env)
    profile.env["NPP_UI_LANGUAGE"] = "english"
    folder = profile.directory / "БольшиеФайлы"
    folder.mkdir()
    chunk = bytes(range(256)) * 4096
    with (folder / "большой.bin").open("wb") as large:
        for _ in range(64):
            large.write(chunk)
    assert (folder / "большой.bin").stat().st_size == 64 * 1024 * 1024
    before = (folder / "большой.bin").read_bytes()
    profile.run("replace-files-responsive", "-nosession")
    assert (folder / "большой.bin").read_bytes() == before
    print("PASS responsive: 64 MiB read and hash stay off the interface thread, Cancel during the read, bytes intact", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"), work / "replace-files-check")
