#!/usr/bin/env python3
"""Compositor-level verification of the window display modes on real private
KWin instances — X11 (Xvfb + kwin_x11) and headless Wayland (kwin_wayland
--virtual). The editor never observes itself: the X11 measurement reads
_NET_WM_STATE with xprop, the Wayland measurement uses the KWin scripting
interface exactly like the external acceptance observer (test-only, no
scripts are ever installed into the product or the user session). System KWin
and user settings are untouched: private server, private dbus, private
runtime dir."""
import os
from pathlib import Path
import re
import resource
import select
import shutil
import signal
import subprocess
import sys
import threading
import tempfile
import time

preview = Path(__file__).resolve().parent.parent
work = preview / "work"

failures = []


def check(label, ok, detail=""):
    print(("PASS" if ok else "FAIL"), label, detail, flush=True)
    if not ok:
        failures.append(label)


def stop(proc, timeout=5):
    """Reap one of our own child processes for certain: SIGTERM first, then
    SIGKILL. Never blocks indefinitely and never touches foreign processes —
    only the exact Popen handles this test spawned."""
    if proc is None:
        return True
    if proc.poll() is not None:
        return True
    proc.terminate()
    try:
        proc.wait(timeout)
    except subprocess.TimeoutExpired:
        proc.kill()
        try:
            proc.wait(timeout)
        except subprocess.TimeoutExpired:
            return False
    return True


# xvfb binary is injectable purely to regression-test the startup-failure
# cleanup path (VM_XVFB_BIN); production runs never set it.
XVFB_BIN = os.environ.get("VM_XVFB_BIN", "Xvfb")


def start_dbus(env):
    proc = subprocess.Popen(["dbus-daemon", "--session", "--print-address=1", "--print-pid=1", "--nofork"],
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)
    address = proc.stdout.readline().decode().strip()
    pid = int(proc.stdout.readline().decode().strip())
    return proc, address, pid


SCRIPT = """var list = workspace.clientList ? workspace.clientList() : workspace.windowList();
for (var i = 0; i < list.length; i++) {
  var c = list[i];
  var caption = "";
  try { caption = String(c.caption); } catch (e) { caption = ""; }
  if (caption.toLowerCase().indexOf("notepad") < 0)
    continue;
  var keepAbove = "?", fullScreen = "?", w = "?", h = "?";
  try { keepAbove = c.keepAbove; } catch (e) {}
  try { fullScreen = c.fullScreen; } catch (e) {}
  try { w = c.frameGeometry.width; h = c.frameGeometry.height; } catch (e) {}
  print("VMOBS keepAbove=" + keepAbove + " fullScreen=" + fullScreen + " w=" + w + " h=" + h + " caption=" + caption);
}
print("VMOBS-END");
"""


def kwin_observe(env, script_path, tag):
    """Load and start the observer script inside the private KWin; output is
    captured from the compositor log. Returns the latest VMOBS line or None."""
    subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.loadScript",
                    str(script_path), "vmobs" + tag], env=env, capture_output=True, timeout=5)
    subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.start"],
                   env=env, capture_output=True, timeout=5)


def run_editor(env, stage, root, probe):
    # Every stage gets a pristine HOME/XDG profile: otherwise the editor would
    # restore the window geometry/state persisted by the previous stage and
    # the measurement would observe the leak, not the command under test.
    home = root / f"home-{stage}"
    for sub in ("config", "data", "cache"):
        (home / f"xdg-{sub}").mkdir(parents=True, exist_ok=True)
    env = dict(env, LD_PRELOAD=probe.name, LD_LIBRARY_PATH=str(root), PREVIEW_VM_STAGE=stage, NPP_UI_LANGUAGE="english",
               HOME=str(home), XDG_CONFIG_HOME=str(home / "xdg-config"),
               XDG_DATA_HOME=str(home / "xdg-data"), XDG_CACHE_HOME=str(home / "xdg-cache"))
    log = (root / f"editor-{stage}.log").open("wb")
    return subprocess.Popen([str(preview / "work/npp-linux-preview"), "-nosession"],
                            env=env, stdout=log, stderr=subprocess.STDOUT), log


def await_state(poll, needle=None, timeout=14):
    # The window exists and is active long before the probe fires — polling
    # must continue until the EXPECTED state appears, not the first non-empty
    # snapshot; the last snapshot is returned for diagnostics either way.
    deadline = time.monotonic() + timeout
    last = None
    while time.monotonic() < deadline:
        result = poll()
        if result is not None:
            last = result
            if needle is None or needle in result:
                return result, True
        time.sleep(0.4)
    return last, False


def xprop_state(env):
    # xwininfo is not packaged here; the editor is the only client window, so
    # the active window of the private session is the one to measure.
    active = subprocess.run(["xprop", "-root", "_NET_ACTIVE_WINDOW"], env=env,
                            capture_output=True, text=True, timeout=5).stdout
    m = re.search(r"window id # (0x[0-9a-fA-F]+)", active)
    if not m or m.group(1) == "0x0":
        clients = subprocess.run(["xprop", "-root", "_NET_CLIENT_LIST"], env=env,
                                 capture_output=True, text=True, timeout=5).stdout
        ids = re.findall(r"(0x[0-9a-fA-F]+)", clients.split("#")[-1]) if "#" in clients else []
        ids = [x for x in ids if x != "0x0"]
        if not ids:
            return None
        m = re.match(r"()", ids[0])
        wid = ids[0]
    else:
        wid = m.group(1)
    out = subprocess.run(["xprop", "-id", wid, "_NET_WM_STATE"], env=env,
                         capture_output=True, text=True, timeout=5).stdout
    return out


def scenario_x11(root, env, probe):
    print("== X11: Xvfb + private kwin_x11 ==", flush=True)
    env = dict(env, QT_QPA_PLATFORM="xcb")
    # Xvfb is a long-running server: a `with Popen(...)` block would hang in
    # waitpid forever on scope exit because nothing ever terminates it (the
    # exact bug observed as a stuck do_wait after the X11 checks). Lifecycle
    # is therefore fully explicit: children die in reverse startup order in
    # `finally`, including partial-startup failure paths.
    display = None
    dbus = None
    kwin = None
    editors = []
    log = (root / "xvfb.log").open("w+b")
    try:
        display = subprocess.Popen(
            [XVFB_BIN, "-displayfd", "1", "-screen", "0", "1280x800x24", "-nolisten", "tcp", "-noreset"],
            stdout=subprocess.PIPE, stderr=log, env=env)
        number = display.stdout.readline().strip() if select.select([display.stdout], [], [], 10)[0] else b""
        if not number.isdigit():
            raise RuntimeError("private Xvfb did not start")
        env["DISPLAY"] = ":" + number.decode()
        dbus, address, dbus_pid = start_dbus(env)
        env["DBUS_SESSION_BUS_ADDRESS"] = address
        kwin_log = (root / "kwin-x11.log").open("wb")
        env.update(LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1")
        kwin = subprocess.Popen(["kwin_x11", "--no-kactivities", "--replace"], env=env, stdout=kwin_log, stderr=subprocess.STDOUT)
        time.sleep(6)  # compositor settles
        editor, elog = run_editor(env, "baseline", root, probe)
        editors.append(editor)
        state, matched = await_state(lambda: xprop_state(env), "_NET_WM_STATE")
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("x11 baseline: no fullscreen/above atoms without a mode command",
              state is not None and "_NET_WM_STATE_FULLSCREEN" not in state and "_NET_WM_STATE_ABOVE" not in state,
              (state or "no xprop line").strip()[:130])
        for stage, needle in (("fullscreen", "_NET_WM_STATE_FULLSCREEN"),
                              ("alwaysontop", "_NET_WM_STATE_ABOVE"),
                              ("postit", "_NET_WM_STATE_ABOVE"),
                              ("distractionfree", "_NET_WM_STATE_FULLSCREEN")):
            editor, elog = run_editor(env, stage, root, probe)
            editors.append(editor)
            state, matched = await_state(lambda: xprop_state(env), needle)
            editor.terminate()
            try:
                editor.wait(4)
            except subprocess.TimeoutExpired:
                editor.kill()
                editor.wait()
            ok = matched
            detail = (state.strip().splitlines() or [""])[0][:120] if state else "no window found"
            check(f"x11 {stage}: {needle} in _NET_WM_STATE", ok, detail)
            if not ok:
                elog.close()
                print("  editor log:", (root / f"editor-{stage}.log").read_text(errors="replace")[:300], flush=True)
                print("  active:", subprocess.run(["xprop", "-root", "_NET_ACTIVE_WINDOW"], env=env,
                                                   capture_output=True, text=True).stdout.strip(), flush=True)
            if stage in ("distractionfree",) and state is not None:
                check("x11 distractionfree: also keep-above", "_NET_WM_STATE_ABOVE" in state)
    finally:
        # Reverse startup order, every cleanup path included: editors first,
        # then compositor, private dbus and finally the Xvfb server itself.
        # The teardown is verified — a reaped child is part of the contract.
        reaped = [stop(editor) for editor in editors]
        reaped.append(stop(kwin))
        reaped.append(stop(dbus))
        reaped.append(stop(display))
        log.close()
        check("x11 teardown: own editors/kwin/private dbus/Xvfb all reaped",
              bool(reaped) and all(reaped),
              f"{sum(reaped)}/{len(reaped)} reaped")


def scenario_wayland(root, env, probe):
    print("== Wayland: private kwin_wayland --virtual + scripting observer ==", flush=True)
    wl = dict(env)
    for n in ("DISPLAY", "XAUTHORITY", "QT_QPA_PLATFORM", "WAYLAND_DISPLAY", "XDG_SESSION_ID", "XDG_SEAT", "SESSION_MANAGER"):
        wl.pop(n, None)
    runtime = Path(tempfile.mkdtemp(prefix="nppvm-wl-", dir="/tmp"))
    runtime.chmod(0o700)
    dbus, address, dbus_pid = start_dbus(wl)
    # KWin suppresses script print() output by default; the observer needs it.
    wl.update(XDG_SESSION_TYPE="wayland", LIBGL_ALWAYS_SOFTWARE="1", QT_QUICK_BACKEND="software",
              KWIN_COMPOSE="Q", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1",
              QT_LOGGING_RULES="*.debug=true",
              XDG_RUNTIME_DIR=str(runtime), DBUS_SESSION_BUS_ADDRESS=address)
    wl.pop("LD_PRELOAD", None)
    wl.pop("LD_LIBRARY_PATH", None)
    socket = "npp-vm-wl"
    script = root / "vmobs.js"
    script.write_text(SCRIPT)
    kwin_log = (root / "kwin-wl.log").open("wb")
    wm = subprocess.Popen(["kwin_wayland", "--virtual", "--width", "1280", "--height", "800",
                           "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
                           "--socket", socket], env=wl, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    editors = []
    observer_output = []

    # With the broad debug rule KWin writes far more than a pipe buffer holds;
    # a foreground drain would deadlock the compositor, so a daemon thread
    # reads it continuously.
    def reader():
        for line in wm.stdout:
            observer_output.append(line.decode(errors="replace"))

    reader_thread = threading.Thread(target=reader, daemon=True)
    reader_thread.start()

    def drain():
        pass

    def poll(stage=None):
        kwin_observe(wl, script, str(time.monotonic_ns() % 100000))
        time.sleep(0.6)
        drain()
        tag = "[vm-%s]" % stage if stage else None
        for line in reversed(observer_output):
            # KWin script print() arrives prefixed (qml/js debug category).
            marker = line.find("VMOBS ")
            if marker < 0:
                continue
            if tag is not None and tag not in line:
                continue  # stale measurement of the previous stage's window
            return line[marker:]
        return None

    try:
        deadline = time.monotonic() + 10
        while not (runtime / socket).is_socket():
            if time.monotonic() > deadline or wm.poll() is not None:
                kwin_log.close()
                raise RuntimeError("private KWin Wayland compositor startup failed")
            time.sleep(.05)
        wle = dict(wl, WAYLAND_DISPLAY=socket, QT_QPA_PLATFORM="wayland")
        # Measured protocol remainder, documented honestly instead of faked
        # readiness: xdg-shell has no always-on-top state at all (the toplevel
        # state enum is maximized/fullscreen/resizing/activated/tiled), so a
        # Wayland client cannot request keep-above — Qt::WindowStaysOnTopHint
        # is set inside the product (verified by the offscreen probe) but the
        # compositor never receives anything. X11 honors it through
        # _NET_WM_STATE_ABOVE. The keepAbove stages therefore assert the
        # honest negative here and the positive only where the protocol has
        # the state (fullscreen).
        editor, elog = run_editor(wle, "baseline", root, probe)
        editors.append(editor)
        state, matched = await_state(lambda: poll("baseline"), "VMOBS")
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("wayland baseline: keepAbove=false fullScreen=false without a mode command",
              state is not None and "fullScreen=false" in state and "keepAbove=false" in state,
              (state or "no VMOBS line").strip()[:130])
        for stage, needle in (("fullscreen", "fullScreen=true"),
                              ("alwaysontop", "keepAbove=false"),
                              ("postit", "keepAbove=false"),
                              ("distractionfree", "fullScreen=true")):
            editor, elog = run_editor(wle, stage, root, probe)
            editors.append(editor)
            state, matched = await_state(lambda: poll(stage), needle)
            editor.terminate()
            try:
                editor.wait(4)
            except subprocess.TimeoutExpired:
                editor.kill()
                editor.wait()
            ok = matched
            label = f"wayland {stage}: {needle} via KWin scripting"
            if needle == "keepAbove=false":
                label = f"wayland {stage}: keep-above absent — measured xdg-shell protocol remainder"
            check(label, ok, (state or "no VMOBS line").strip()[:130])
            if not ok:
                qprobe = subprocess.run(["qdbus", "org.kde.KWin", "/Scripting"], env=wl,
                                        capture_output=True, text=True, timeout=5)
                print("  scripting iface:", qprobe.stdout[:150].replace("\n", " | "), qprobe.stderr[:100], flush=True)
                drain()
                tail = "".join(observer_output[-8:])[:400]
                print("  compositor output tail:", tail, flush=True)
            if stage == "distractionfree" and state is not None:
                check("wayland distractionfree: keep-above honestly absent (protocol remainder)",
                      "keepAbove=false" in state)
    finally:
        reaped = [stop(editor) for editor in editors]
        reaped.append(stop(wm))
        reaped.append(stop(dbus))
        # The journal reader must finish once the compositor is gone: the
        # pipe write end dies with KWin, so the thread sees EOF and exits.
        reader_thread.join(5)
        check("wayland teardown: own editors/KWin/private dbus reaped, journal reader stopped",
              bool(reaped) and all(reaped) and not reader_thread.is_alive(),
              f"{sum(reaped)}/{len(reaped)} reaped, reader alive={reader_thread.is_alive()}")
        shutil.rmtree(runtime, ignore_errors=True)


def main():
    scratch = work / "view-modes-compositor"
    scratch.mkdir(parents=True, exist_ok=True)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory(prefix="vmcomp-", dir=scratch) as temp:
        root = Path(temp)
        env = dict(os.environ, TMPDIR=temp, QT_QPA_PLATFORMTHEME="generic",
                   DBUS_SESSION_BUS_ADDRESS="unix:path=" + temp + "/unused")
        for var in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "SESSION_MANAGER", "NPP_PREVIEW_SNAPSHOT",
                    "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE", "LD_PRELOAD", "LD_LIBRARY_PATH"):
            env.pop(var, None)
        subprocess.run([preview / "run.sh", "--build-only"], env=env, check=True)
        scintilla = preview.parent / "scintilla"
        probe = root / "libvm-probe.so"
        subprocess.run(["c++", "-std=c++17", "-fPIC", "-shared", "-Wall", "-Wextra", "-DSCINTILLA_QT=1",
                        "-I" + str(scintilla / "qt/ScintillaEditBase"), "-I" + str(scintilla / "include"),
                        "-I" + str(scintilla / "src"), "-I" + str(preview.parent / "PowerEditor/src"),
                        str(preview / "tests/view-modes-compositor.cpp"), "@" + str(work / "qt-widgets.flags"),
                        "-o", probe], env=env, check=True)
        if not os.environ.get("VM_ONLY_WAYLAND"):
            scenario_x11(root, env, probe)
        scenario_wayland(root, env, probe)
    if failures:
        print("FAIL view-modes-compositor:", failures, flush=True)
        return 1
    print("PASS view-modes-compositor: real KWin state matches every display mode on X11 and Wayland", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
