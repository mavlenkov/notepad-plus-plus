"""Click both recovery choices in the real editor on a private X11 display."""

from pathlib import Path
import signal
import subprocess
import sys
import time
from xml.etree import ElementTree

sys.dont_write_bytecode = True
import sessions


def backed_up(manifest):
    entries = ElementTree.parse(manifest).findall("./Session/mainView/File")
    assert len(entries) == 1
    name = entries[0].get("backupFilePath")
    assert name and Path(name).name == name
    return (manifest.parent / name).read_bytes()


def data_files(directory):
    return {path.name: path.read_bytes() for path in directory.iterdir() if path.is_file() and path.name != ".lock"}


def exercise(root, env):
    profile = sessions.Profile(root / "fallback", env)
    source = profile.directory / sessions.edited
    current = profile.session / "session.xml"
    previous = profile.session / "session.xml.bak"
    config = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "linux-preview.ini"
    config.parent.mkdir()
    config.write_text("[Backup]\nIntervalSeconds=1\n", encoding="utf-8")
    base = source.read_bytes()
    first = "первая генерация\n".encode()
    second = "вторая генерация\n".encode()
    resumed = "после восстановления 🌍\n".encode()

    def stage(name, expected, addition=b"", paths=()):
        profile.env["NPP_FALLBACK_EXPECT"] = expected.decode("utf-8")
        profile.env["NPP_FALLBACK_ADD"] = addition.decode("utf-8")
        profile.run(name, *paths)

    stage("initial", base, first, [sessions.edited])
    assert backed_up(current) == base + first
    stage("second", base + first, second)
    assert backed_up(previous) == base + first and backed_up(current) == base + first + second
    current.write_bytes(b"<NotepadPlus><Session>\0\xff interrupted")
    damaged = data_files(profile.session)
    stage("fallback-open-only", base + first, b"private uncommitted edit\n")
    assert data_files(profile.session) == damaged and not list(profile.session.glob("recovery-*"))
    assert source.read_bytes() == base
    print("PASS actual recovery dialog: Only open keeps both generations, backup bytes and the original file intact")

    env = dict(profile.env, NPP_SESSION_TEST_STAGE="fallback-use", NPP_FALLBACK_EXPECT=(base + first).decode(),
               NPP_FALLBACK_ADD=resumed.decode())
    with subprocess.Popen([sessions.work / "npp-linux-preview"], cwd=profile.directory, env=env) as app:
        try:
            until = time.monotonic() + 15
            while True:
                if app.poll() is not None or time.monotonic() >= until:
                    raise RuntimeError("accepted recovery did not publish the new periodic snapshot")
                try:
                    if backed_up(current) == base + first + resumed:
                        break
                except (FileNotFoundError, ElementTree.ParseError):
                    pass  # Damaged XML is expected until the user explicitly accepts the backup.
                time.sleep(.08)
            app.kill()
            assert app.wait(timeout=5) == -signal.SIGKILL
        finally:
            if app.poll() is None:
                app.kill()
                app.wait()
    archives = list(profile.session.glob("recovery-*"))
    assert len(archives) == 1 and data_files(archives[0]) == damaged
    stage("restart", base + first + resumed)
    assert backed_up(current) == base + first + resumed and data_files(archives[0]) == damaged
    assert source.read_bytes() == base
    print("PASS actual recovery dialog: accepted backup archives every original byte, resumes periodic saving and survives SIGKILL")


if __name__ == "__main__":
    sessions.main(exercise=exercise, probe_source=Path(__file__).with_suffix(".cpp"))
