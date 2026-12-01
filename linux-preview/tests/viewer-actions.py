"""Exercise all default-viewer actions using a private MIME association and recorder."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from sessions import Profile, main, preview, work

FOLDER = "Файлы #1 100%"
FILES = ("из меню #0 %.txt", "вкладка #1 %20.txt", "только в дереве #2 %.txt")
DATA = (b"from menu\r\n", b"\xef\xbb\xbf" + "из вкладки\r\n".encode(), "только на диске\n".encode())
DESKTOP = "org.example.NppViewerFixture.desktop"


def quote_exec(path):
    # Desktop Entry Exec has both string escapes and field-code expansion.
    value = str(path).replace("\\", "\\\\\\\\").replace('"', '\\\\"').replace("%", "%%")
    return '"' + value + '"'


def setup(profile, mode):
    data = Path(profile.env["XDG_DATA_HOME"])
    system = profile.directory / "system"
    system.mkdir()
    # Share MIME type definitions without exposing any system desktop entries.
    mimes = [Path(folder) / "mime" for folder in os.environ.get("XDG_DATA_DIRS", "/usr/local/share:/usr/share").split(":")]
    mime_db = next((path for path in mimes if (path / "mime.cache").is_file()), None)
    if mime_db:
        (system / "mime").symlink_to(mime_db, target_is_directory=True)
    profile.env.update(XDG_CONFIG_DIRS=str(system), XDG_DATA_DIRS=str(system), GIO_USE_VFS="local",
                       GSETTINGS_BACKEND="memory", GTK_USE_PORTAL="0", LC_ALL="C.UTF-8")
    for key in ("GIO_LAUNCHED_DESKTOP_FILE", "GIO_LAUNCHED_DESKTOP_FILE_PID", "NPP_PREVIEW_LAUNCHER"):
        profile.env.pop(key, None)
    dest = profile.directory / FOLDER
    dest.mkdir()
    files = [dest / name for name in FILES]
    for path, contents in zip(files, DATA):
        path.write_bytes(contents)
    log = profile.directory / "viewer.jsonl"
    profile.env["NPP_VIEWER_RECEIPTS"] = str(log)
    recorder = profile.directory / "record-viewer"
    recorder.write_text(f"""#!{sys.executable}
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
record = [args, Path(args[0]).read_bytes().hex() if len(args) == 1 else None]
with open(os.environ["NPP_VIEWER_RECEIPTS"], "a", encoding="utf-8") as stream:
    stream.write(json.dumps(record) + "\\n")
""")
    recorder.chmod(0o700)
    program = recorder
    if mode == "self-binary":
        program = work / "npp-linux-preview"
    elif mode == "self-launcher":
        program = preview / "run.sh"
    applications = data / "applications"
    applications.mkdir()
    if mode != "no-handler":
        # GIO reports a missing working directory before handing off the child process.
        working_dir = "Path=" + str(profile.directory / "absent-cwd") + "\n" if mode == "broken" else ""
        (applications / DESKTOP).write_text(
            "[Desktop Entry]\nType=Application\nName=Fixture viewer\nTerminal=false\nDBusActivatable=false\n"
            + working_dir + "MimeType=text/plain;\nExec=" + quote_exec(program) + " %f\n")
        (Path(profile.env["XDG_CONFIG_HOME"]) / "mimeapps.list").write_text(
            f"[Default Applications]\ntext/plain={DESKTOP};\n[Added Associations]\ntext/plain={DESKTOP};\n")
    # The underlying bus points to an unused socket in the private session harness.
    assert profile.env["DBUS_SESSION_BUS_ADDRESS"].startswith("unix:path=")
    assert not any(system.glob("applications/*.desktop"))
    gio = shutil.which("gio")
    if gio:
        env = {k: v for k, v in profile.env.items() if k != "LD_PRELOAD"}
        answer = subprocess.check_output([gio, "mime", "text/plain"], env=env, text=True)
        if mode == "no-handler":
            assert DESKTOP not in answer and ".desktop" not in answer, answer
        else:
            assert DESKTOP in answer.splitlines()[0], answer
    prefs = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus/linux-preview.ini"
    prefs.parent.mkdir()
    prefs.write_text("[File]\nAuto-detection=no\n")
    return files, log


def exercise(root, env):
    for language, mode in (("english", "actions"), ("russian", "actions"), ("russian", "self-binary"),
                           ("english", "self-launcher"), ("english", "broken"), ("russian", "broken"),
                           ("russian", "no-handler")):
        profile = Profile(root / (language + "-" + mode), env)
        profile.env["NPP_UI_LANGUAGE"] = language
        files, log = setup(profile, mode)
        stage = "viewer-" + mode
        if mode == "self-launcher":
            # Exercise the actual launcher that supplies its identity to the editor.
            subprocess.run([preview / "run.sh", "-nosession", files[0]], cwd=profile.directory,
                           env=dict(profile.env, NPP_SESSION_TEST_STAGE=stage), check=True, timeout=35)
        elif mode == "actions":
            profile.run(stage, str(files[0]), str(files[1]))
        else:
            profile.run(stage, "-nosession", str(files[0]))
        assert [p.read_bytes() for p in files] == list(DATA)
        if mode == "actions":
            records = [json.loads(line) for line in log.read_text().splitlines()]
            assert records == [[[str(p)], body.hex()] for p, body in zip(files, DATA)], records
        else:
            assert not log.exists(), log
        print(f"PASS {language} {mode}", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"))
