"""Behavioral test of the Run dialog's process-isolated native KDE file
picker on a real private Wayland session: a nested kwin_wayland compositor
rendering into its own private outer Xvfb (no window manager on the outer
display), its own wayland socket in a private runtime, an activation-free
private bus, and real external input — XTest keys/mouse on the OUTER X
display, which the compositor forwards into the wayland seat. Nothing is
injected into the editor or the picker processes.

The scenario is the full acceptance path:
  * dirty CRLF document, F5, native chooser cancelled — typed command and
    history preserved byte-exact, command executes exactly;
  * chooser reopened, its own child process killed through a pidfd after
    strict ownership verification — editor, dialog, command and dirty
    document survive, a localized warning appears, nothing executes, and
    the retained command still runs exactly when the user asks;
  * chooser opened again, full spaced Cyrillic path pasted from an
    independent clipboard-owning wayland window, confirmed — exact argv0;
  * undo/redo and Ctrl+S write exactly the expected bytes.
Window observation comes from KWin itself: a private script reports pid,
caption, active state and geometry of every wayland window over the
private bus. After every chooser exit the test waits for the OS-level
completion of the picker process (pidfd) AND the window disappearance AND
the focus return before sending more input — the compositor can present
the parent before Qt has collected the child's result.
"""

import ctypes
import json
import os
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import private_desktop

preview = Path(__file__).resolve().parents[1]
work = preview / "work"


def press(display, *keysyms):
    """Keysym-level XTest input on the outer X display — the compositor's
    output window is the only client there, so this lands in the wayland
    seat of the nested session exactly like physical input would."""
    x11 = ctypes.CDLL("libX11.so.6")
    xtst = ctypes.CDLL("libXtst.so.6")
    x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
    x11.XStringToKeysym.restype = ctypes.c_ulong
    x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x11.XKeysymToKeycode.restype = ctypes.c_uint
    xtst.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
    xtst.XTestFakeKeyEvent.restype = ctypes.c_int
    x11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    connection = x11.XOpenDisplay(display.encode())
    if not connection:
        raise RuntimeError("cannot open outer display " + display)
    try:
        codes = [x11.XKeysymToKeycode(connection, x11.XStringToKeysym(k.encode())) for k in keysyms]
        if not codes or not all(codes):
            raise RuntimeError("unmapped keysym on outer display: " + repr(keysyms))
        for pressed, keys in [(1, codes), (0, list(reversed(codes)))]:
            for code in keys:
                if not xtst.XTestFakeKeyEvent(connection, code, pressed, 0):
                    raise RuntimeError("XTest key event refused on outer display")
                x11.XSync(connection, 0)
                time.sleep(.025)
    finally:
        x11.XCloseDisplay(connection)


def main():
    import dbus
    import dbus.service
    from dbus.mainloop.glib import DBusGMainLoop
    from gi.repository import GLib

    def term_exit(signum, _frame):
        raise SystemExit(128 + signum)

    signal.signal(signal.SIGTERM, term_exit)
    signal.signal(signal.SIGINT, term_exit)

    # Signals stay pending until the finally machinery exists — a SIGTERM
    # landing inside prepare() must not leak the bus it may have started.
    signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGTERM, signal.SIGINT})
    root = Path(tempfile.mkdtemp(prefix="run-native-wl-", dir=work))
    env, runtime, bus = private_desktop.prepare(root)
    procs = []
    failure = None
    helper_fd = None
    mainloop = None
    receiver = None
    bus_name = None
    sys_bus = None
    scripting_name = "npp-run-picker-seat"
    try:
        signal.pthread_sigmask(signal.SIG_UNBLOCK, {signal.SIGTERM, signal.SIGINT})
        env.update(KWIN_COMPOSE="Q", QT_QUICK_BACKEND="software", LIBGL_ALWAYS_SOFTWARE="1",
                   GALLIUM_DRIVER="llvmpipe", XDG_SESSION_TYPE="wayland", GVFS_DISABLE_FUSE="1",
                   NO_AT_BRIDGE="1", XDG_CURRENT_DESKTOP="KDE")
        profile = root / "profile"
        profile.mkdir()
        editor_log = (root / "editor.log").open("w+b")
        # Outer private X server: the nested compositor's only output. It
        # must be nonzero/private exactly like every other X target; no
        # window manager runs on it.
        outer_errors = []
        outer_display = None
        display = None
        with private_desktop.deferred_signals():
            for _attempt in range(4):
                candidate = str(private_desktop.free_display_base())
                proc = private_desktop.spawn(
                    ["Xvfb", ":" + candidate, "-displayfd", "1", "-screen", "0", "1400x900x24",
                     "-nolisten", "tcp", "-noreset"],
                    stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)
                try:
                    ready = select.select([proc.stdout], [], [], 10)[0]
                    number = private_desktop.valid_display_number(proc.stdout.readline()) if ready else None
                    if number is None:
                        raise RuntimeError("no usable nonzero outer display on displayfd")
                    outer_display = ":" + number
                    if outer_display in (":0", ":0.0"):
                        raise RuntimeError("refusing zero X display target " + outer_display)
                    display = proc
                    break
                except BaseException as exc:
                    # BaseException on purpose: a pending SIGTERM unwinding as
                    # SystemExit must not leave the half-started server behind.
                    outer_errors.append(str(exc))
                    private_desktop.stop(proc)
                    if not isinstance(exc, Exception):
                        raise
            if display is None:
                raise RuntimeError("private outer Xvfb did not start: " + "; ".join(outer_errors))
            procs.append(display)  # registered inside the deferred-signal window
        seat_env = dict(env, DISPLAY=outer_display)

        socket_name = "npp-wl-" + os.urandom(3).hex()
        kwin_env = dict(env, DISPLAY=outer_display, WAYLAND_DISPLAY=socket_name)
        with private_desktop.deferred_signals():
            with (root / "kwin.log").open("w+b") as kwinlog:
                kwin = private_desktop.spawn(
                    ["kwin_wayland", "--x11-display", outer_display, "--width", "1280", "--height", "800",
                     "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities", "--socket", socket_name],
                    env=kwin_env, stdout=kwinlog, stderr=subprocess.STDOUT)
            procs.append(kwin)
        deadline = time.monotonic() + 15
        while not (runtime / socket_name).is_socket():
            if kwin.poll() is not None or time.monotonic() > deadline:
                raise RuntimeError("private nested kwin_wayland did not create its socket")
            time.sleep(.04)

        # Window observation: KWin reports pid/caption/active/geometry of
        # every window over the private bus. The observer connection must
        # reach THIS run's bus — point the process-level session pointer at
        # it before opening the shared connection.
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = env["DBUS_SESSION_BUS_ADDRESS"]
        DBusGMainLoop(set_as_default=True)
        sys_bus = dbus.SessionBus()
        bus_name = dbus.service.BusName("local.NppRunPicker.Seat", sys_bus, do_not_queue=True)
        windows = []

        class Receiver(dbus.service.Object):
            @dbus.service.method("local.NppRunPicker.Seat", in_signature="s", out_signature="")
            def State(self, data):
                windows[:] = json.loads(str(data))

        receiver = Receiver(bus_name, "/watch")
        ctx = GLib.MainContext.default()

        deadline = time.monotonic() + 12
        while not sys_bus.name_has_owner("org.kde.KWin"):
            if time.monotonic() > deadline:
                raise RuntimeError("private nested KWin did not acquire its bus name")
            time.sleep(.04)
        scripting = dbus.Interface(sys_bus.get_object("org.kde.KWin", "/Scripting"),
                                   "org.kde.kwin.Scripting")
        js = root / "seat-objects.js"
        js.write_text("""
function report(){
  const rows=workspace.windowList().filter(w=>w.caption && !w.deleted).map(w=>{
    const g=w.clientGeometry || w.frameGeometry;
    return {id:String(w.internalId),pid:w.pid,title:w.caption,active:w.active,x:g.x,y:g.y,width:g.width,height:g.height};
  });
  callDBus('local.NppRunPicker.Seat','/watch','local.NppRunPicker.Seat','State',JSON.stringify(rows));
}
function observe(w){w.captionChanged.connect(report);w.frameGeometryChanged.connect(report);w.activeChanged.connect(report);}
workspace.windowAdded.connect(w=>{observe(w);report();});
workspace.windowRemoved.connect(report);
workspace.windowActivated.connect(report);
workspace.windowList().forEach(observe);
report();
""")
        script = scripting.loadScript(str(js), scripting_name, signature="ss")
        if int(script) < 0:
            raise RuntimeError("KWin refused the observation script")
        dbus.Interface(sys_bus.get_object("org.kde.KWin", "/Scripting/Script" + str(script)),
                       "org.kde.kwin.Script").run()

        doc = profile / "пример.txt"
        original = b"one\r\ntwo\r\n"
        doc.write_bytes(original)
        folder = profile / "мои программы"
        folder.mkdir()
        exe = folder / "получатель команд"
        record = profile / "receiver.jsonl"
        retained = profile / "retained.jsonl"
        before = profile / "before"
        before.write_text("#!/usr/bin/python3\nimport json,sys\nwith open(" + repr(str(retained)) +
                          ',"w") as f: json.dump(sys.argv[1:],f)\n')
        before.chmod(0o755)
        exe.write_text("#!/usr/bin/python3\nimport json,sys\nwith open(" + repr(str(record)) +
                       ',"a") as f: f.write(json.dumps(sys.argv[1:])+"\\n")\n')
        exe.chmod(0o755)
        (profile / "payload").write_bytes(str(exe).encode())

        binary = preview / "work" / "npp-linux-preview"
        client = dict(env, XDG_RUNTIME_DIR=str(runtime), HOME=str(profile),
                      XDG_CONFIG_HOME=str(profile / ".config"), XDG_DATA_HOME=str(profile / ".local/share"),
                      QT_QPA_PLATFORM="wayland", WAYLAND_DISPLAY=socket_name,
                      QT_QPA_PLATFORMTHEME="kde", NPP_UI_LANGUAGE="russian",
                      LANG="ru_RU.UTF-8", LC_ALL="ru_RU.UTF-8", LANGUAGE="ru")
        client.pop("DISPLAY", None)
        token = os.urandom(8).hex()

        sender_binary = root / "clip-sender"
        flags = (work / "qt-widgets.flags").read_text().split()
        compile_env = dict(os.environ)
        for var in ("PKG_CONFIG_PATH", "NPP_QT_CORE5COMPAT_INCLUDE"):
            if os.environ.get(var):
                compile_env[var] = os.environ[var]
        cxx = shutil.which("g++") or shutil.which("c++")
        subprocess.run([cxx, "-O1", "-fPIC", "-o", str(sender_binary),
                        str(preview / "tests" / "clip-sender.cpp"), *flags],
                       check=True, env=compile_env, cwd=profile)

        phase = "startup"
        editor = None

        def wait(what, fn, timeout=12):
            nonlocal phase
            phase = what
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                while ctx.pending():
                    ctx.iteration(False)
                if editor is not None and editor.poll() is not None:
                    raise RuntimeError("editor process died during " + what)
                v = fn()
                if v:
                    return v
                time.sleep(.03)
            raise AssertionError((what, [(w["title"], w["pid"], w["active"]) for w in windows]))

        def pick(predicate):
            return next((w for w in windows if predicate(w)), None)

        def mouse(w, x, y):
            subprocess.run(["xdotool", "mousemove", str(round(w["x"] + x)), str(round(w["y"] + y)),
                            "click", "1"], env=seat_env, check=True)

        def field(w):
            mouse(w, w["width"] / 4, w["height"] / 2 - 8)

        def key(*symbols):
            press(outer_display, *symbols)

        def type_ascii(text):
            subprocess.run(["xdotool", "type", "--clearmodifiers", "--delay", "12", text],
                           env=seat_env, check=True)

        # Clipboard sender: independent small wayland window owning the
        # payload, activated by a real click of external input.
        peer_env = dict(client, QT_QPA_PLATFORMTHEME="generic")
        with private_desktop.deferred_signals():
            with (root / "peer.log").open("w+b") as peerlog:
                peer = private_desktop.spawn([str(sender_binary)], env=peer_env, cwd=profile,
                                             stdout=peerlog, stderr=subprocess.STDOUT)
            procs.append(peer)
        pw = wait("clipboard peer mapped", lambda: pick(lambda w: w["pid"] == peer.pid))
        mouse(pw, pw["width"] / 2, pw["height"] / 2)
        wait("clipboard supplied", lambda: (profile / "sender-ready").exists())

        with private_desktop.deferred_signals():
            editor = private_desktop.spawn(
                [str(binary), "-nosession", str(doc)],
                env=dict(client, NPP_ACCEPT_PICKER_TOKEN=token),
                cwd=profile, stdout=editor_log, stderr=subprocess.STDOUT)
            procs.append(editor)
        main_window = wait("real document mapped", lambda: pick(lambda w: doc.name in w["title"]))
        mouse(main_window, main_window["width"] / 2, main_window["height"] / 2)
        key("Control_L", "End")
        key("Shift_L", "m")
        wait("dirty document", lambda: pick(lambda w: w["id"] == main_window["id"] and "*" in w["title"]))
        key("F5")
        run = wait("F5 window", lambda: pick(
            lambda w: w["active"] and "Запуск" in w["title"] and w["id"] != main_window["id"]))
        field(run)
        type_ascii("./before retained")

        count = 0
        previous_chooser = None

        def browse():
            nonlocal helper_fd, count, previous_chooser
            count += 1
            key("Tab")
            key("space")
            w = wait("native chooser " + str(count), lambda: pick(
                lambda w: w["active"] and w["id"] not in (pw["id"], main_window["id"], run["id"])
                          and w["width"] > 400 and w["height"] > 270), timeout=15)
            previous_chooser = w["id"]
            helper_fd = os.pidfd_open(w["pid"]) if w["pid"] != main_window["pid"] else None
            if helper_fd is None:
                raise AssertionError("the native chooser shares the editor process — "
                                     "the process boundary is absent")
            print("native chooser", count, "pid", w["pid"], flush=True)
            return w

        def chooser_closed():
            nonlocal helper_fd
            if helper_fd is not None:
                # OS-level completion of exactly this picker child first —
                # the compositor can present the parent before Qt has
                # collected the child's result.
                wait("native helper completed", lambda: select.select([helper_fd], [], [], 0)[0])
                os.close(helper_fd)
                helper_fd = None
            wait("native window disappeared", lambda: not pick(lambda w: w["id"] == previous_chooser))

        def back():
            chooser_closed()
            return wait("Run has focus after chooser",
                        lambda: pick(lambda w: w["id"] == run["id"] and w["active"]))

        first = browse()
        mouse(first, first["width"] - 50, first["height"] - 24)
        field(back())
        key("Return")
        wait("retained command executed after cancel",
             lambda: retained.exists() and json.loads(retained.read_text()) == ["retained"])
        retained.unlink()
        print("PASS native wayland cancel preserves the typed command and it executes exactly", flush=True)

        key("F5")
        run = wait("Run opened again", lambda: pick(
            lambda w: w["active"] and "Запуск" in w["title"] and w["id"] != main_window["id"]))
        field(run)
        second = browse()

        # Forced termination of exactly this test's own picker child:
        # strict ownership verification before any signal, by saved pidfd.
        pid = second["pid"]
        if pid in (main_window["pid"], peer.pid, os.getpid()) or pid < 2:
            raise AssertionError("picker shares an editing or harness process; no signal sent")
        procpath = Path("/proc") / str(pid)
        fd = os.pidfd_open(pid)
        try:
            owned = (b"NPP_ACCEPT_PICKER_TOKEN=" + token.encode()) in (procpath / "environ").read_bytes().split(b"\0")
            if not owned or procpath.stat().st_uid != os.getuid():
                raise AssertionError("picker ownership token mismatch; no signal sent")
            if (procpath / "ns/pid").stat().st_ino != Path("/proc/self/ns/pid").stat().st_ino:
                raise AssertionError("picker pid namespace mismatch; no signal sent")
            signal.pidfd_send_signal(fd, signal.SIGKILL)
        finally:
            os.close(fd)
        chooser_closed()
        outcome = wait("parent presents the native helper failure", lambda: pick(
            lambda w: w["active"] and w["pid"] == main_window["pid"]
                      and w["id"] not in (main_window["id"], run["id"])))
        print("localised picker failure message:", outcome["title"], flush=True)
        key("Return")
        previous = back()
        if record.exists():
            raise AssertionError("killed picker must not execute anything")
        field(previous)
        key("Return")
        wait("pre-existing command retained exactly after helper death",
             lambda: retained.exists() and json.loads(retained.read_text()) == ["retained"])
        wait("dirty document after explicitly launching retained command", lambda: pick(
            lambda w: w["id"] == main_window["id"] and w["active"] and "*" in w["title"]))
        print("PASS killed wayland picker child leaves editor, run dialog and command alive, nothing executes",
              flush=True)

        key("F5")
        run = wait("Run reopened for selection", lambda: pick(
            lambda w: w["active"] and "Запуск" in w["title"] and w["id"] != main_window["id"]))
        field(run)
        third = browse()
        mouse(third, third["width"] / 2, third["height"] - 105)
        key("Control_L", "a")
        key("Control_L", "v")
        mouse(third, third["width"] - 146, third["height"] - 24)
        field(back())
        key("End")
        type_ascii(' "through seat"')
        key("Return")
        wait("exact command executed",
             lambda: record.exists() and record.read_text().strip() == json.dumps(["through seat"]))
        if doc.read_bytes() != original:
            raise AssertionError("document bytes changed before save")
        wait("document retains focus",
             lambda: pick(lambda w: w["id"] == main_window["id"] and w["active"]))
        print("PASS wayland native open of a pasted spaced Cyrillic path executes exact argv0", flush=True)
        key("Control_L", "z")
        wait("ordinary Undo restored clean buffer",
             lambda: pick(lambda w: w["id"] == main_window["id"] and "*" not in w["title"]))
        key("Control_L", "y")
        wait("ordinary Redo restored pending edit",
             lambda: pick(lambda w: w["id"] == main_window["id"] and "*" in w["title"]))
        key("Control_L", "s")
        wait("exact dirty buffer saved", lambda: doc.read_bytes() == original + b"M")
        print("PASS wayland native dirty edit undo and ordinary save write exact bytes", flush=True)
        print("PASS run native KDE picker behavior on wayland", flush=True)
    except (RuntimeError, AssertionError) as exc:
        failure = exc
    finally:
        if helper_fd is not None:
            os.close(helper_fd)
        for proc in reversed(procs):
            private_desktop.stop(proc)
        # Owned D-Bus objects first, while the private bus is still alive:
        # the exported object, the well-known name and then the connection
        # itself. Releasing them after the daemon is gone is what produced
        # the BusName.__del__ disconnection noise on the normal path.
        if receiver is not None:
            try:
                receiver.remove_from_connection()
            except Exception:
                pass
            receiver = None
        if bus_name is not None:
            try:
                del bus_name
            except Exception:
                pass
            bus_name = None
        try:
            sys_bus.close()
        except Exception:
            pass
        private_desktop.stop(bus)
        private_desktop.release(runtime)
        if failure is None:
            shutil.rmtree(root, ignore_errors=True)
        else:
            keep = work / ("run-native-wl-keep-" + root.name.split("-")[-1])
            shutil.rmtree(keep, ignore_errors=True)
            try:
                root.rename(keep)
                print("failure artifacts preserved at", keep)
            except OSError:
                pass
        leftover = private_desktop.await_no_leftovers(env)
        if leftover:
            if sys.exc_info()[0] is not None:
                print("warning: test processes survived teardown during an in-flight exit:",
                      leftover[:6], file=sys.stderr)
            else:
                raise SystemExit("test processes survived teardown: " + repr(leftover[:6]))
    if failure is not None:
        print("run native KDE picker wayland:", failure)
        raise SystemExit(1)


if __name__ == "__main__":
    main()
