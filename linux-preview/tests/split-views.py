"""Exercise two-pane editing and sessions through the real Linux editor on a private Xvfb."""

from pathlib import Path
import sys
from xml.etree import ElementTree

sys.dont_write_bytecode = True
import sessions
from x11_keys import native_keycode


keeper = "keeper.txt"
shared = "общий.txt"
manual = "две области.xml"
draft_bytes = "draft 0123456789 — между панелями".encode()
named_edit = b" + unsaved session edit"
original = b"".join(f"shared line {line:03d}\n".encode() for line in range(450))


def profile_at(root, env, name):
    profile = sessions.Profile(root / name, env)
    (profile.directory / keeper).write_bytes(b"needle left\n")
    (profile.directory / shared).write_bytes(original)
    return profile


def entries(path):
    session = ElementTree.parse(path).find("Session")
    assert session is not None and session.get("activeView") == "1", path
    panes = [session.find(tag) for tag in ("mainView", "subView")]
    return session, [(int(pane.get("activeIndex")), pane.findall("File")) for pane in panes]


def selection(entry):
    return int(entry.get("startPos")), int(entry.get("endPos"))


def check_xml(profile):
    document, [(left_active, left), (right_active, right)] = entries(profile.session / "session.xml")
    assert document.get("linuxSnapshotVersion") == "2"
    assert [Path(row.get("filename")).name for row in left[:2]] == [keeper, shared]
    assert len(left) == 3 and len(right) == 2 and (left_active, right_active) == (1, 1)
    assert [selection(row) for row in (left[1], right[0], left[2], right[1])] == [(26, 4), (7, 24), (3, 9), (11, 2)]
    assert [int(row.get("firstVisibleLine")) for row in (left[1], right[0])] == [43, 96]
    for a, b, data in ((left[1], right[0], original + named_edit), (left[2], right[1], draft_bytes)):
        assert a.get("filename") == b.get("filename")
        assert a.get("linuxId") and a.get("linuxId") == b.get("linuxId")
        backup = a.get("backupFilePath")
        assert backup and backup == b.get("backupFilePath") and Path(backup).name == backup
        assert (profile.session / backup).read_bytes() == data
    assert left[1].get("backupFilePath") != left[2].get("backupFilePath")

    _, [(left_active, left), (right_active, right)] = entries(profile.directory / manual)
    assert [Path(row.get("filename")).name for row in left] == [keeper, shared]
    assert [Path(row.get("filename")).name for row in right] == [shared]
    assert (left_active, right_active) == (1, 0)
    assert [selection(row) for row in (left[1], right[0])] == [(26, 4), (7, 24)]
    assert [int(row.get("firstVisibleLine")) for row in (left[1], right[0])] == [43, 96]
    assert all(not row.get("backupFilePath") for row in left + right)


def exercise(root, env):
    # xdotool synthesizes Alt+F8 by name on some XKB maps. Send the unmodified physical key.
    env = dict(env, NPP_SPLIT_TEST_DISPLAY=env["DISPLAY"], NPP_SPLIT_F8=str(native_keycode(env["DISPLAY"], 0xFFC5)))
    args = sys.argv[1:]
    if args not in ([], ["--ui"], ["--sessions"]):
        raise SystemExit("use --ui or --sessions")
    if args != ["--sessions"]:
        transfers = profile_at(root, env, "transfers")
        transfers.run("transfer", "-nosession", keeper)
        print("PASS transfer and clone, repeated commands, F8, independent selection and scrolling, shared Undo/Redo and close", flush=True)
        io = profile_at(root, env, "file-io")
        io.run("file-io", "-nosession", keeper, shared)
        assert (io.directory / shared).read_bytes() == original
        assert (io.directory / "новое имя.txt").read_bytes() == b"externally replaced text\n"
        print("PASS read-only, independent and synchronized zoom, shared path, language, dirty captions, Save As, Ctrl+S, reload and original disk bytes", flush=True)
        batch = profile_at(root, env, "batch")
        (batch.directory / shared).write_bytes(b"needle shared\n")
        batch.run("batch", "-nosession", keeper, shared)
        assert (batch.directory / keeper).read_bytes() == b"needle! left\n"
        assert (batch.directory / shared).read_bytes() == b"needle! shared\n"
        assert (batch.directory / "одна запись.txt").read_bytes() == b"one save for both views"
        print("PASS Find/Replace/Save All across two files and three tabs, one undo per file, surviving untitled search result, Cancel/Yes and one Save As for a clone", flush=True)
    if args != ["--ui"]:
        profile = profile_at(root, env, "sessions")
        profile.run("session-prepare", keeper, shared)
        assert (profile.directory / shared).read_bytes() == original
        check_xml(profile)
        profile.run("session-restore")
        fresh = profile_at(root, dict(env, NPP_MANUAL_SESSION=str(profile.directory / manual)), "import")
        fresh.run("session-import", "-nosession")
        assert (profile.directory / shared).read_bytes() == original
        print("PASS automatic recovery of cloned named and untitled edits, independent selections and scroll positions, two-pane manual XML import and export", flush=True)


if __name__ == "__main__":
    sessions.main(exercise=exercise, probe_source=Path(__file__).with_suffix(".cpp"))
