"""Exercise the public launcher on a private X11 display (requires Xvfb and xdotool)."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
from x11_keys import native_keycode
import private_desktop

preview = Path(__file__).resolve().parents[1]
work = preview / "work"
subprocess.run([preview / "run.sh", "--build-only"], check=True)
with tempfile.TemporaryDirectory(dir=work) as directory:
    root = Path(directory)
    env, _runtime, bus = private_desktop.prepare(root)
    env.update(NPP_UI_LANGUAGE="russian", QT_QPA_PLATFORM="xcb", QT_QPA_PLATFORMTHEME="generic")
    server = None
    try:
        server, _number = private_desktop.start_xvfb(env, open(root / "xvfb.log", "w+b"))
        assert env["DISPLAY"] != os.environ.get("DISPLAY")
        if True:

            def verify(args, expected, switch="ctrl+Page_Up"):
                with subprocess.Popen([preview / "run.sh", *args], cwd=root, env=env) as app:
                    def xdo(*args):
                        return subprocess.check_output(["xdotool", *args], env=env, text=True, timeout=10).strip()

                    try:
                        window = xdo("search", "--sync", "--onlyvisible", "--pid", str(app.pid),
                                     "--name", r"Notepad\+\+ для Linux").splitlines()[0]
                        xdo("windowfocus", "--sync", window)
                        for index, title in enumerate(expected):
                            if index:
                                xdo("key", switch)
                            deadline = time.monotonic() + 3
                            while not xdo("getwindowname", window).startswith(title + " — "):
                                assert time.monotonic() < deadline, (title, xdo("getwindowname", window))
                                time.sleep(.04)
                    finally:
                        app.terminate()
            verify([], ["новый 1"])
            verify(["--demo"], ["пример.rs"])
            for name in ("один файл.txt", "--demo"):
                (root / name).write_text(name)
            verify(["--", "один файл.txt", "--demo", "./один файл.txt"],
                   [str(root / "один файл.txt"), str(root / "--demo"), str(root / "один файл.txt")])
            (root / "проект.xml").write_text(
                '<NotepadPlus><Session activeView="1"><mainView activeIndex="0">'
                '<File filename="--demo"/></mainView><subView activeIndex="0">'
                '<File filename="один файл.txt"/></subView></Session></NotepadPlus>', encoding="utf-8")
            # xdotool's keysym lookup can turn F8 into Alt+F8 on the Xvfb keymap.
            f8 = native_keycode(env["DISPLAY"], 0xFFC5)
            verify(["-nosession", "-openSession", "проект.xml"],
                   [str(root / "один файл.txt"), str(root / "--demo")], switch=str(f8))
            (root / "-openSession").write_text("literal filename")
            verify(["-nosession", "--", "-openSession"], [str(root / "-openSession")])
            print("PASS blank startup, demo, relative paths, Unicode, option-like filenames, duplicate tabs and -openSession")
    finally:
        private_desktop.stop(server)
        private_desktop.stop(bus)
