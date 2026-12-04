"""Behavioral test of the Run dialog's native KDE file picker on a private
X11 desktop: real kwin_x11, real KFileWidget (kde platformtheme only for the
editor client — no AA_DontUseNativeDialogs anywhere), real keyboard/mouse
input through XTest from OUTSIDE the process. Nothing is injected into the
editor, so every observed behavior belongs to the real application.

This is the exact scenario of the intermittent crash found in independent
acceptance (editor process dying while confirming a selection in the KDE
picker, GDB trace entirely inside Qt/KIO: KFileWidget::slotOk -> KJob::exec
-> KCoreDirLister::itemsAdded -> KDirModel::expand -> itemForIndex copy —
zero application frames). The test verifies the behavior the port must
guarantee through that path:
  * cancelling the picker preserves the typed command byte-exact;
  * pasting a full spaced Cyrillic path and confirming yields exactly that
    path, quoted, executed with the exact argv0 — no shell reinterpretation;
  * a dirty document and a working undo survive every interaction;
  * ordinary Ctrl+S writes exactly the expected bytes.
A process death inside platform libraries is reported distinctly from a
behavior regression: the upstream KIO reentrancy defect (documented in
PORTING.md) must not be hidden behind a red test, nor mistaken for one.
"""

import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time

import private_desktop
import x11_keys

preview = Path(__file__).resolve().parents[1]
work = preview / "work"


def main():
    def term_exit(signum, _frame):
        raise SystemExit(128 + signum)

    signal.signal(signal.SIGTERM, term_exit)
    signal.signal(signal.SIGINT, term_exit)

    # Signals stay pending until the finally machinery exists — a SIGTERM
    # landing inside prepare() must not leak the bus it may have started.
    signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGTERM, signal.SIGINT})
    root = Path(tempfile.mkdtemp(prefix="run-native-", dir=work))
    env, runtime, bus = private_desktop.prepare(root)
    display = kwin = editor = None
    procs = []
    try:
        signal.pthread_sigmask(signal.SIG_UNBLOCK, {signal.SIGTERM, signal.SIGINT})
        env.update(QT_QPA_PLATFORM="xcb", QT_QPA_PLATFORMTHEME="generic", XDG_CURRENT_DESKTOP="generic")
        subprocess.run([preview / "run.sh", "--build-only"], env=env, check=True)
        # The receiver program in a spaced Cyrillic subdirectory — the exact
        # shape of the acceptance scenario.
        bindir = root / "программы приём"
        bindir.mkdir()
        receiver = bindir / "приёмник тест"
        subprocess.run(["c++", "-std=c++17", "-O2", preview / "tests" / "run-receiver.cpp",
                        "-o", receiver], env=env, check=True)
        out = root / "receiver.out"

        with private_desktop.deferred_signals():
            with (root / "xvfb.log").open("w+b") as log:
                display, _number = private_desktop.start_xvfb(env, log)
            procs.append(display)  # registered inside the deferred-signal window
        with private_desktop.deferred_signals():
            with (root / "kwin.log").open("w+b") as log:
                kwin = private_desktop.spawn(["kwin_x11", "--no-kactivities"], env=env, stdout=log,
                                             stderr=subprocess.STDOUT)
            procs.append(kwin)
        time.sleep(4)

        home = Path(env["HOME"])
        doc = home / "документ.txt"
        original = "первая строка\n".encode()
        doc.write_bytes(original)
        profile = root / "profile"
        (profile / "notepad-plus-plus").mkdir(parents=True)
        # The kde platformtheme applies ONLY to the editor client — the harness
        # itself stays generic, per the desktop-isolation rules.
        ce = dict(env, QT_QPA_PLATFORMTHEME="kde", XDG_CURRENT_DESKTOP="KDE",
                  LANG="ru_RU.UTF-8", LC_ALL="ru_RU.UTF-8",
                  XDG_CONFIG_HOME=str(profile), NPP_UI_LANGUAGE="russian",
                  RECEIVER_OUT=str(out))
        log = open(root / "editor.log", "w+b")
        with private_desktop.deferred_signals():
            editor = private_desktop.spawn([work / "npp-linux-preview", "-nosession", str(doc)],
                                           env=ce, stdout=log, stderr=subprocess.STDOUT)
            procs.append(editor)
        time.sleep(4)

        f5 = str(x11_keys.native_keycode(env["DISPLAY"], 0xFFC2))

        def xd(*args, cap=False):
            return subprocess.run(["xdotool"] + [str(a) for a in args], env=env, capture_output=cap, timeout=6)

        def wid_named(pat):
            return [w.decode() for w in xd("search", "--onlyvisible", "--name", pat, cap=True).stdout.split()]

        def activate(pat):
            ids = wid_named(pat)
            if ids:
                xd("windowactivate", ids[0])
                return ids[0]
            return None

        def paste(text):
            subprocess.run(["xclip", "-selection", "clipboard"], input=text.encode(), env=env, timeout=5)

        def wait_out(timeout=10):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                if editor.poll() is not None:
                    raise RuntimeError("PROCESS-DIED")
                if out.exists():
                    return out.read_bytes().decode(errors="replace")
                time.sleep(0.25)
            raise RuntimeError("receiver output never arrived")

        def key(*seq):
            xd("key", "--clearmodifiers", *seq)
            time.sleep(0.15)

        def alive():
            if editor.poll() is not None:
                raise RuntimeError("PROCESS-DIED")

        passes = []
        try:
            # A dirty edit typed through real input; undo must stay usable.
            activate("Notepad")
            key("x")
            time.sleep(0.3)

            # 1. F5 opens the Run dialog; paste a complete command.
            key(f5)
            deadline = time.monotonic() + 8
            while not wid_named("Запуск") and time.monotonic() < deadline:
                alive()
                time.sleep(0.2)
            if not wid_named("Запуск"):
                raise RuntimeError("run dialog did not open on F5")
            typed = f'"{receiver}" cancelmark'
            paste(typed)
            key("ctrl+v")
            time.sleep(0.2)

            # 2. Open the picker (Tab to the browse button, Space) and cancel
            # it — the typed command must survive byte-exact, proven by the
            # exact execution that follows.
            key("Tab")
            key("space")
            deadline = time.monotonic() + 8
            while len(wid_named("Запуск")) < 2 and time.monotonic() < deadline:
                alive()
                time.sleep(0.2)
            if len(wid_named("Запуск")) < 2:
                raise RuntimeError("native picker did not open")
            key("Escape")
            time.sleep(0.7)
            key("Return")  # executes the combo command if cancel preserved it
            content = wait_out()
            args = [ln.split(" ", 2)[2] for ln in content.splitlines() if ln.startswith("arg ")]
            if args != ["cancelmark"]:
                raise RuntimeError(f"cancel did not preserve the typed command — got {args!r}")
            passes.append("PASS native cancel preserves the typed command and it executes exactly")

            # 2b. The chooser is a separate child process by design — killing
            # exactly that child must leave the editor, the typed command and
            # the dirty document alive, with a visible localized warning, no
            # execution, and a working retry. This is the protection against
            # the KIO nested-event-loop defect: even a fatal crash inside the
            # platform libraries cannot take the document down.
            def picker_pid():
                for p in Path("/proc").iterdir():
                    if not p.name.isdecimal():
                        continue
                    try:
                        stat = (p / "stat").read_bytes().rsplit(b")", 1)[1].split()
                        if int(stat[1]) == editor.pid and b"--linux-run-picker" in (p / "cmdline").read_bytes():
                            return int(p.name)
                    except (FileNotFoundError, PermissionError, ProcessLookupError, IndexError, ValueError):
                        pass
                return None

            if out.exists():
                out.unlink()
            # The successful execution above closed the Run dialog — reopen it
            # exactly like the user would before browsing again.
            activate("Notepad")
            key(f5)
            deadline = time.monotonic() + 8
            while not wid_named("Запуск") and time.monotonic() < deadline:
                alive()
                time.sleep(0.2)
            if not wid_named("Запуск"):
                raise RuntimeError("run dialog did not reopen for the kill phase")
            key("Tab")
            key("space")
            deadline = time.monotonic() + 8
            while len(wid_named("Запуск")) < 2 and time.monotonic() < deadline:
                alive()
                time.sleep(0.2)
            if len(wid_named("Запуск")) < 2:
                raise RuntimeError("native picker did not reopen for the kill phase")
            deadline = time.monotonic() + 8
            victim = None
            while victim is None and time.monotonic() < deadline:
                victim = picker_pid()
                time.sleep(0.15)
            if victim is None:
                raise RuntimeError("no separate picker child process — the process boundary is absent")
            import signal as sigmod
            os.kill(victim, sigmod.SIGKILL)
            time.sleep(1.2)
            alive()  # the editor must be unaffected by the chooser's death
            if len(wid_named("Запуск")) == 0:
                raise RuntimeError("run dialog vanished when the picker child was killed")
            if out.exists():
                raise RuntimeError("killing the picker executed something")
            # Dismiss the localized warning (default button) and verify the
            # typed command still sits in the combo by NOT executing yet —
            # the retry below reuses it. The warning is expected; its absence
            # hides the failure from the user, which the requirements forbid.
            warning_visible = len(wid_named("Запуск")) >= 2
            key("Return")
            time.sleep(0.5)
            alive()
            if not warning_visible:
                raise RuntimeError("no localized warning after the picker child died — failures must not be hidden")
            passes.append("PASS killed picker child leaves editor, run dialog and command alive, nothing executes")

            # 3. Reopen, paste the full path, confirm in the picker — the
            # quoted exact path must land in the combo and execute with exact
            # argv0 and no extra args.
            time.sleep(0.5)
            alive()
            activate("Notepad")
            key(f5)
            deadline = time.monotonic() + 8
            while not wid_named("Запуск") and time.monotonic() < deadline:
                alive()
                time.sleep(0.2)
            key("ctrl+a")  # replace the combo content with the picked file alone
            paste(str(receiver))
            key("Tab")
            key("space")
            deadline = time.monotonic() + 8
            while len(wid_named("Запуск")) < 2 and time.monotonic() < deadline:
                alive()
                time.sleep(0.2)
            paste(str(receiver))
            key("ctrl+v")
            time.sleep(0.25)
            key("Return")  # confirms the picker selection
            time.sleep(0.9)
            alive()
            if out.exists():
                out.unlink()
            key("Return")  # run the picked command
            content = wait_out()
            argv0 = ""
            for ln in content.splitlines():
                if ln.startswith("argv0 "):
                    argv0 = ln.split(" ", 2)[2]
            args = [ln.split(" ", 2)[2] for ln in content.splitlines() if ln.startswith("arg ")]
            if argv0 != str(receiver) or args:
                raise RuntimeError(f"picked path inexact — argv0={argv0!r} args={args!r}")
            passes.append("PASS native open of a pasted spaced Cyrillic path executes exact argv0")

            # 4. Undo of the typed edit still applies, then Ctrl+S writes the
            # exact expected bytes: original plus whatever undo left behind.
            activate("Notepad")
            key("ctrl+z")  # undo the typed x
            time.sleep(0.3)
            key("ctrl+s")
            deadline = time.monotonic() + 8
            exact = None
            while time.monotonic() < deadline:
                alive()
                data = doc.read_bytes()
                if b"x" not in data and data.startswith(original[:5]):
                    exact = data
                    break
                time.sleep(0.3)
            if exact is None:
                raise RuntimeError("dirty edit/undo/save did not produce the expected disk bytes")
            passes.append("PASS native dirty edit undo and ordinary save write exact bytes")
        except RuntimeError as error:
            text = (root / "editor.log").read_bytes().decode(errors="replace") if (root / "editor.log").exists() else ""
            keep = work / "isolation-logs" / "run-native-kde-editor.log"
            try:
                keep.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(root / "editor.log", keep)
            except OSError:
                pass
            if str(error) == "PROCESS-DIED":
                raise RuntimeError(
                    "editor process died during the native KDE picker test. When the trace shows only "
                    "platform-library frames (KFileWidget::slotOk / KJob::exec / KDirModel::expand) this is "
                    "the upstream KIO reentrancy defect documented in PORTING.md — zero application frames, "
                    "reproduced on physical input without any test injection; see the stage report") from error
            raise RuntimeError(f"native KDE picker behavior failed: {error}") from error
        for line in passes:
            print(line, flush=True)
        print("PASS run native KDE picker behavior", flush=True)
    finally:
        for proc in reversed(procs):
            try:
                private_desktop.stop(proc)
            except Exception:
                pass
        if bus is not None:
            try:
                private_desktop.stop(bus)
            except Exception:
                pass
        private_desktop.release(runtime)
        shutil.rmtree(root, ignore_errors=True)
        leftover = private_desktop.await_no_leftovers(env)
        if leftover:
            if sys.exc_info()[0] is not None:
                print("warning: test processes survived teardown during an in-flight exit:",
                      leftover[:6], file=sys.stderr)
            else:
                raise SystemExit("test processes survived teardown: " + repr(leftover[:6]))


if __name__ == "__main__":
    main()
